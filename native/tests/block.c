/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Stateful ATA task-file model: exercise the production polling/PIO driver. */
#include "block.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t registers[8], high[8], disk[512 * 512];
static uint16_t identify[256];
static unsigned mode, remaining, phase_size, phases, commands[256], flushes;
static unsigned fail_after, busy_polls;
static uint64_t address, now;
static bool identify_phase, writing, error, device_fault, reject_mode, stall, missing_drq;

uint64_t usb_millis(void) { return now++; }
void log_write(const char *s) { (void)s; }
void log_hex(uint64_t n) { (void)n; }
void log_dec(uint64_t n) { (void)n; }
static bool selected(void) { return !(registers[6] & 16); }
uint8_t block_test_inb(uint16_t port) {
    if (port != 0x3f6 && (port < 0x1f0 || port > 0x1f7)) return 0;
    if (!selected()) return 0;
    if (port == 0x3f6 || port == 0x1f7) {
        if (stall || busy_polls) { if (busy_polls) --busy_polls; return 0x80; }
        if (device_fault) return 0x60;
        if (error) return 0x51;
        return (identify_phase || (remaining && !missing_drq)) ? 0x58 : 0x50;
    }
    if (port == 0x1f1) return error ? 4 : 0;
    return registers[port - 0x1f0];
}
void block_test_outb(uint16_t port, uint8_t value) {
    if (port < 0x1f0 || port > 0x1f7) return;
    unsigned reg = port - 0x1f0;
    if (reg != 7) { high[reg] = registers[reg]; registers[reg] = value; return; }
    assert(selected());
    commands[value]++; error = false;
    if (value == 0xec) { identify_phase = true; return; }
    if (value == 0xc6) {
        if (reject_mode) { error = true; return; }
        mode = registers[2]; assert(mode >= 2 && mode <= 16 && !(mode & (mode - 1))); return;
    }
    if (value == 0xea || value == 0xe7) { assert(!remaining); ++flushes; return; }
    bool extended = value == 0x24 || value == 0x34 || value == 0x29 || value == 0x39;
    bool multiple = value == 0xc4 || value == 0xc5 || value == 0x29 || value == 0x39;
    writing = value == 0x30 || value == 0x34 || value == 0xc5 || value == 0x39;
    assert(extended || multiple || value == 0x20 || value == 0x30);
    address = registers[3] | (uint64_t)registers[4] << 8 | (uint64_t)registers[5] << 16;
    if (extended) address |= (uint64_t)high[3] << 24 | (uint64_t)high[4] << 32 | (uint64_t)high[5] << 40;
    else address |= (uint64_t)(registers[6] & 15) << 24;
    remaining = registers[2] | (extended ? high[2] << 8 : 0);
    assert(remaining && remaining <= 255);
    assert(!multiple || mode);
    phase_size = multiple ? mode : 1;
    phases = 0;
}
static void transfer(void *buffer, size_t words, bool write) {
    assert(!error && selected());
    if (identify_phase) {
        assert(!write && words == 256); memcpy(buffer, identify, sizeof identify); identify_phase = false; return;
    }
    assert(writing == write && remaining && !missing_drq);
    unsigned sectors = remaining < phase_size ? remaining : phase_size;
    assert(words == (size_t)sectors * 256);
    for (unsigned i = 0; i < sectors; ++i) {
        uint8_t *sector = disk + ((address + i) % 512) * 512;
        if (write) memcpy(sector, (uint8_t *)buffer + i * 512, 512);
        else memcpy((uint8_t *)buffer + i * 512, sector, 512);
    }
    remaining -= sectors; address += sectors; ++phases;
    if (fail_after && phases == fail_after) { error = true; remaining = 0; }
}
void block_test_read(uint16_t port, void *buffer, size_t words) { assert(port == 0x1f0); transfer(buffer, words, false); }
void block_test_write(uint16_t port, const void *buffer, size_t words) { assert(port == 0x1f0); transfer((void *)buffer, words, true); }
static struct block_device discover(uint16_t advertised, bool extended, bool reject) {
    memset(registers, 0, sizeof registers); memset(high, 0, sizeof high);
    memset(identify, 0, sizeof identify); memset(commands, 0, sizeof commands);
    mode = remaining = phases = flushes = fail_after = busy_polls = 0; now = address = 0;
    identify_phase = writing = error = device_fault = stall = missing_drq = false; reject_mode = reject;
    identify[47] = advertised; identify[49] = 1u << 9;
    identify[83] = extended ? 0x4400 : 0x4000;
    identify[61] = 0x1000; /* 2^28 sectors. */
    identify[103] = 1; /* 2^48 sectors. */
    struct block_device d[4] = {0};
    assert(block_discover(d, 4) == 1);
    /* Discovery probed the absent slave last. Real transfers must reselect. */
    assert(d[0].lba48 == extended);
    unsigned n = advertised & 255;
    bool valid = (advertised & 0xff00) == 0x8000 && n >= 2 && !(n & (n - 1));
    assert(d[0].multiple_sectors == (reject || !valid ? 0 : n > 16 ? 16 : n));
    return d[0];
}
int main(void) {
    uint8_t input[255 * 512 + 2], output[sizeof input];
    for (size_t i = 0; i < sizeof input; ++i) input[i] = (uint8_t)(i * 37 + i / 512);
    for (unsigned extended = 0; extended < 2; ++extended) {
        struct block_device d = discover(0x8010, extended, false);
        for (unsigned n = 1; n <= 255; n += n == 1 ? 6 : n == 7 ? 9 : n == 16 ? 1 : n == 17 ? 111 : 127) {
            memset(output, 0xa5, sizeof output); busy_polls = 40;
            assert(block_write(&d, 7, n, input + 1));
            assert(phases == (n == 1 ? 1 : (n + 15) / 16));
            assert(block_flush(&d));
            assert(block_read(&d, 7, n, output + 1));
            assert(!memcmp(input + 1, output + 1, n * 512));
            assert(output[0] == 0xa5 && output[n * 512 + 1] == 0xa5);
        }
        assert(commands[extended ? 0x39 : 0xc5] && commands[extended ? 0x29 : 0xc4]);
        uint64_t end = extended ? 1ULL << 48 : 1ULL << 28;
        assert(block_write(&d, end - 17, 17, input));
        assert(address == end && phases == 2);
        unsigned before = commands[extended ? 0x39 : 0xc5];
        assert(!block_write(&d, end - 16, 17, input));
        assert(!block_write(&d, end, 1, input));
        assert(!block_write(&d, 0, 256, input));
        assert(!block_write(&d, 0, 0, input));
        assert(!block_write(&d, 0, 1, NULL));
        assert(commands[extended ? 0x39 : 0xc5] == before);
        assert(commands[extended ? 0xea : 0xe7] == flushes);
    }
    for (unsigned capability = 0; capability < 4; ++capability) {
        const uint16_t invalid[] = {0, 0x8001, 0x8003, 0x0010};
        struct block_device d = discover(invalid[capability], true, false);
        assert(!commands[0xc6] && !d.multiple_sectors);
        assert(block_write(&d, 1, 128, input) && phases == 128);
        assert(block_flush(&d) && block_read(&d, 1, 128, output));
        assert(!memcmp(input, output, 128 * 512));
    }
    for (unsigned n = 2; n <= 128; n *= 2) {
        struct block_device supported = discover((uint16_t)(0x8000 | n), true, false);
        assert(block_write(&supported, 0, 31, input));
        unsigned chosen = n > 16 ? 16 : n;
        assert(phases == (31 + chosen - 1) / chosen);
    }
    struct block_device d = discover(0x8010, true, true);
    assert(commands[0xc6] == 1 && error);
    assert(block_write(&d, 0, 31, input) && phases == 31);
    assert(block_flush(&d) && block_read(&d, 0, 31, output));
    assert(!memcmp(input, output, 31 * 512));
    d = discover(0x8010, true, false); fail_after = 1;
    assert(!block_write(&d, 0, 31, input));
    assert(phases == 1 && commands[0x39] == 1 && !commands[0x34]);
    d = discover(0x8010, false, false); fail_after = 1;
    assert(!block_read(&d, 0, 31, output));
    assert(phases == 1 && commands[0xc4] == 1 && !commands[0x20]);
    d = discover(0x8010, false, false); missing_drq = true;
    assert(!block_read(&d, 0, 1, output) && now >= 30000);
    d = discover(0x8010, false, false); stall = true;
    assert(!block_read(&d, 0, 1, output) && !commands[0x20] && now >= 30000);
    d = discover(0x8010, false, false); device_fault = true;
    assert(!block_write(&d, 0, 1, input) && !commands[0x30]);
    puts("ATA PASS: negotiated 28/48-bit PIO, short blocks, unaligned buffers, bounds, 128 -> 8 phases, ABRT fallback, no partial-I/O retries and bounded timeout");
}
