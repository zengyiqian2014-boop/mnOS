/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "block.h"
#include "usb_platform.h"
#ifdef MNOS_HOST_BLOCK_TEST
uint8_t block_test_inb(uint16_t);
void block_test_outb(uint16_t, uint8_t);
void block_test_read(uint16_t, void *, size_t);
void block_test_write(uint16_t, const void *, size_t);
#define inb block_test_inb
#define outb block_test_outb
#endif
/* A negotiated MULTIPLE block is one DRQ data phase. REP I/O transfers that
 * whole phase, including a short final block, with no per-word VM exits.
 * A controller without MULTIPLE support retains single-sector PIO. */
static void read_words(uint16_t port, void *buffer, size_t words) {
#ifdef MNOS_HOST_BLOCK_TEST
    block_test_read(port, buffer, words);
#else
    __asm__ volatile("cld; rep insw" : "+D"(buffer), "+c"(words) : "d"(port) : "memory", "cc");
#endif
}
static void write_words(uint16_t port, const void *buffer, size_t words) {
#ifdef MNOS_HOST_BLOCK_TEST
    block_test_write(port, buffer, words);
#else
    __asm__ volatile("cld; rep outsw" : "+S"(buffer), "+c"(words) : "d"(port) : "memory", "cc");
#endif
}
static void settle(struct block_device *d) { for (unsigned i = 0; i < 4; ++i) (void)inb(d->control); }
enum phase { IDLE, COMPLETE, DATA };
static bool wait_ready(struct block_device *d, enum phase phase) {
    /* A poll count measures CPU speed, not device latency. In particular,
     * a slow host fsync can outlast millions of polls in a virtual machine.
     * The calibrated monotonic clock is initialized before disk discovery;
     * it also advances while interrupts are disabled. */
    uint64_t start = usb_millis();
    uint8_t status;
    for (;;) {
        status = inb(d->port + 7);
        if (!status || status == 255) return false;
        if (!(status & 0x80)) {
            /* ERR belongs to the preceding command. It may stay latched after
             * an optional SET MULTIPLE MODE is rejected. A new command may be
             * issued only when neither BSY nor DRQ is active; its result must
             * still pass the ordinary error check. Never retry partial I/O. */
            if (phase == IDLE && !(status & 0x28)) return true;
            if (status & 0x21) {
                log_write("ATA: device error; port="); log_hex(d->port);
                log_write(" status="); log_hex(status);
                log_write(" error="); log_hex(inb(d->port + 1)); log_write("\n");
                return false;
            }
            if (phase == DATA ? (status & 8) : !(status & 8)) return true;
        }
        if (usb_millis() - start >= 30000) break;
#ifndef MNOS_HOST_BLOCK_TEST
        __asm__ volatile("pause");
#endif
    }
    log_write("ATA: command timed out after 30 seconds; port="); log_hex(d->port);
    log_write(" status="); log_hex(status); log_write("\n");
    return false;
}
static void negotiate_multiple(struct block_device *d, uint16_t capability) {
    unsigned sectors = capability & 255;
    /* IDENTIFY word 47 has the fixed 0x80 high byte. Accept only advertised
     * powers of two, and use at most 16 sectors (8 KiB) per PIO phase. */
    if ((capability & 0xff00) != 0x8000 || sectors < 2 || (sectors & (sectors - 1))) return;
    if (sectors > 16) sectors = 16;
    if (!wait_ready(d, IDLE)) return;
    outb(d->port + 2, sectors);
    outb(d->port + 7, 0xc6); settle(d);
    if (wait_ready(d, COMPLETE)) {
        d->multiple_sectors = sectors;
        log_write("ATA: negotiated PIO sectors per phase="); log_dec(sectors); log_write("\n");
    }
}
unsigned block_discover(struct block_device *devices, unsigned capacity) {
    unsigned count = 0;
    for (unsigned channel = 0; channel < 2; ++channel) for (unsigned slave = 0; slave < 2; ++slave) {
        struct block_device d = {.port = channel ? 0x170 : 0x1f0,
            .control = channel ? 0x376 : 0x3f6, .drive = slave};
        outb(d.control, 2); /* Polling only, no IRQ14/15 handler. */
        outb(d.port + 6, 0xa0 | (slave << 4)); settle(&d);
        if (!inb(d.port + 7) || inb(d.port + 7) == 255) continue;
        outb(d.port + 2, 0); outb(d.port + 3, 0); outb(d.port + 4, 0); outb(d.port + 5, 0);
        outb(d.port + 7, 0xec); settle(&d);
        if (!wait_ready(&d, DATA) || inb(d.port + 4) || inb(d.port + 5)) continue; /* ATAPI ignored. */
        uint16_t id[256]; read_words(d.port, id, 256);
        settle(&d); if (!wait_ready(&d, COMPLETE)) continue;
        if (!(id[49] & (1u << 9))) continue;
        if ((id[106] & 0xc000) == 0x4000 && (id[106] & (1u << 12)) &&
            ((uint32_t)id[117] | ((uint32_t)id[118] << 16)) != 256) continue; /* 512-byte sectors only. */
        d.lba48 = (id[83] & 0xc000) == 0x4000 && (id[83] & (1u << 10));
        d.sectors = d.lba48 ? (uint64_t)id[100] | ((uint64_t)id[101] << 16) |
            ((uint64_t)id[102] << 32) | ((uint64_t)id[103] << 48) : id[60] | ((uint32_t)id[61] << 16);
        if (!d.sectors || d.sectors > (d.lba48 ? 1ULL << 48 : 1ULL << 28)) continue;
        if (count < capacity) { negotiate_multiple(&d, id[47]); devices[count++] = d; }
    }
    return count;
}
static bool transfer(struct block_device *d, uint64_t lba, unsigned count, void *buffer, bool write) {
    uint64_t limit = d->lba48 ? 1ULL << 48 : 1ULL << 28;
    if (!buffer || !count || count > 255 || lba >= d->sectors || count > d->sectors - lba ||
        lba >= limit || count > limit - lba) return false;
    outb(d->port + 6, 0xe0 | (d->drive << 4) | (d->lba48 ? 0 : (lba >> 24) & 15)); settle(d);
    if (!wait_ready(d, IDLE)) return false;
    if (d->lba48) {
        outb(d->port + 2, 0); outb(d->port + 3, lba >> 24);
        outb(d->port + 4, lba >> 32); outb(d->port + 5, lba >> 40);
    }
    outb(d->port + 2, count); outb(d->port + 3, lba); outb(d->port + 4, lba >> 8); outb(d->port + 5, lba >> 16);
    bool multiple = d->multiple_sectors && count > 1;
    unsigned phase_sectors = multiple ? d->multiple_sectors : 1;
    outb(d->port + 7, multiple ? (d->lba48 ? (write ? 0x39 : 0x29) : (write ? 0xc5 : 0xc4)) :
        (d->lba48 ? (write ? 0x34 : 0x24) : (write ? 0x30 : 0x20)));
    uint8_t *bytes = buffer;
    while (count) {
        unsigned n = count < phase_sectors ? count : phase_sectors;
        settle(d); if (!wait_ready(d, DATA)) return false;
        if (write) write_words(d->port, bytes, (size_t)n * 256);
        else read_words(d->port, bytes, (size_t)n * 256);
        bytes += n * 512; count -= n;
    }
    settle(d); return wait_ready(d, COMPLETE);
}
bool block_read(struct block_device *d, uint64_t lba, unsigned n, void *p) { return transfer(d, lba, n, p, false); }
bool block_write(struct block_device *d, uint64_t lba, unsigned n, const void *p) { return transfer(d, lba, n, (void *)p, true); }
bool block_flush(struct block_device *d) {
    outb(d->port + 6, 0xe0 | (d->drive << 4)); settle(d);
    if (!wait_ready(d, IDLE)) return false;
    outb(d->port + 7, d->lba48 ? 0xea : 0xe7); settle(d);
    return wait_ready(d, COMPLETE);
}
