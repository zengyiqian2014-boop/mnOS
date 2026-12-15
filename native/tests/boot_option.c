/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Mock the firmware's variable services. No host NVRAM or disk access. */
#include <assert.h>
#include <stdio.h>
#include "../installer/boot-option.c"

static struct target target = {.path_size = 6, .path = {1,1,6,0,0,1}};
static struct disk_boot_plan plan = {.esp_sectors = MN_ESP_SECTORS};
static const uint8_t esp[16] = {11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26};
static struct {
    uint16_t order[MAX_ORDER + 1];
    uint32_t attrs;
    uint8_t slot[MAX_OPTION];
    size_t order_bytes, option_bytes;
    unsigned writes, deletes, order_reads, current_reads, next_reads;
    bool read_fail, reserved_fail, slot_fail, order_fail, stale, bad_option, bad_order;
} fw;

static bool same(const uint16_t *a, const uint16_t *b) {
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}
static status copy_var(size_t *capacity, void *buf, size_t n, const void *data) {
    if (!n) return NOT_FOUND;
    if (n > *capacity) { *capacity = n; return SMALL_BUFFER; }
    *capacity = n;
    memcpy(buf, data, n);
    return 0;
}
static status read_var(const uint16_t *name, const struct guid *guid, uint32_t *attrs,
                       size_t *n, void *buf) {
    assert(guid == &global);
    if (attrs) *attrs = 7;
    if (same(name, u"BootOrder")) {
        if (attrs) *attrs = fw.attrs;
        if (++fw.order_reads == 2 && fw.stale) fw.order[1] = 9;
        return copy_var(n, buf, fw.order_bytes, fw.order);
    }
    if (same(name, u"BootCurrent")) {
        fw.current_reads++;
        return copy_var(n, buf, 2, (uint16_t[]){0});
    }
    if (same(name, u"BootNext")) {
        fw.next_reads++;
        if (fw.reserved_fail) return ERROR | 7;
        return copy_var(n, buf, 2, (uint16_t[]){2});
    }
    if (same(name, u"Boot0001") || same(name, u"Boot0005")) {
        if (fw.read_fail) return ERROR | 7;
        return copy_var(n, buf, 4, "OS1");
    }
    if (same(name, u"Boot0003")) return SMALL_BUFFER;
    if (same(name, u"Boot0004")) return copy_var(n, buf, fw.option_bytes, fw.slot);
    /* The current boot, one-shot boot and existing slot must never be reused. */
    assert(0 && "unexpected read");
    return ERROR;
}
static status write_var(const uint16_t *name, const struct guid *guid, uint32_t attrs,
                        size_t n, const void *buf) {
    assert(guid == &global);
    fw.writes++;
    if (same(name, u"BootOrder")) {
        assert(attrs == 7 && n && n <= sizeof fw.order && fw.option_bytes);
        if (fw.order_fail) return ERROR | 8;
        fw.order_bytes = n;
        memcpy(fw.order, buf, n);
        if (fw.bad_order) fw.order[0] = 9;
        return 0;
    }
    assert(same(name, u"Boot0004"));
    if (!n) {
        assert(!attrs && !buf && fw.option_bytes);
        fw.deletes++;
        fw.option_bytes = 0;
        return 0;
    }
    assert(!fw.option_bytes && attrs == 7 && n <= sizeof fw.slot);
    if (fw.slot_fail) return ERROR | 9;
    fw.option_bytes = n;
    memcpy(fw.slot, buf, n);
    if (fw.bad_option) fw.slot[4] ^= 1;
    return 0;
}
static struct variable_services services = {
    .hdr = {.signature = 0x56524553544e5552ULL, .size = sizeof services},
    .get = read_var, .set = write_var
};
static void reset(void) {
    memset(&fw, 0, sizeof fw);
    fw.attrs = 7;
    fw.order_bytes = 4;
    fw.order[0] = 1;
    fw.order[1] = 5;
}
static bool install(bool arm64) {
    return boot_option_first(&services, &target, &plan, esp, arm64);
}
static void positive(bool arm64) {
    reset();
    plan.esp_sectors = arm64 ? 2 * MN_ESP_SECTORS : MN_ESP_SECTORS;
    assert(install(arm64));
    assert(fw.order_bytes == 6 && !memcmp(fw.order, (uint16_t[]){4,1,5}, 6));
    assert(fw.writes == 2 && !fw.deletes && fw.current_reads == 1 && fw.next_reads == 1);
    assert(!memcmp(fw.slot, (uint8_t[]){1,0,0,0}, 4));
    assert(fw.slot[4] + fw.slot[5] * 256u + 16u == fw.option_bytes);
    assert(!memcmp(fw.slot + 6, u"mnOS", 10));
    assert(!memcmp(fw.slot + 16, target.path, target.path_size));
    const uint8_t *hd = fw.slot + 16 + target.path_size;
    assert(!memcmp(hd, (uint8_t[]){4,1,42,0,1,0,0,0}, 8));
    assert(!memcmp(hd + 8, (uint64_t[]){MN_ESP_START, plan.esp_sectors}, 16));
    assert(!memcmp(hd + 24, esp, 16) && hd[40] == 2 && hd[41] == 2);
    const uint8_t *file = hd + 42;
    const uint16_t *path = arm64 ? u"\\EFI\\BOOT\\BOOTAA64.EFI" : u"\\EFI\\BOOT\\BOOTX64.EFI";
    const size_t bytes = arm64 ? sizeof u"\\EFI\\BOOT\\BOOTAA64.EFI" : sizeof u"\\EFI\\BOOT\\BOOTX64.EFI";
    assert(file[0] == 4 && file[1] == 4 && file[2] == bytes + 4 && !file[3]);
    assert(!memcmp(file + 4, path, bytes));
    assert(!memcmp(file + 4 + bytes, (uint8_t[]){0x7f,0xff,4,0}, 4));
    assert(file + 8 + bytes == fw.slot + fw.option_bytes);
    /* Repeating the same request is a no-op. A matching option farther
     * down can be selected without writing Boot#### again. */
    assert(install(arm64) && fw.writes == 2);
    fw.order[0] = 1;
    fw.order[1] = 4;
    assert(install(arm64) && fw.writes == 3);
    assert(!memcmp(fw.order, (uint16_t[]){4,1,5}, 6));
}
int main(void) {
    positive(false);
    positive(true);
    reset(); fw.order_bytes = 0;
    assert(install(false) && fw.order_bytes == 2 && fw.order[0] == 4);
    reset();
    assert(!boot_option_first(NULL, &target, &plan, esp, false));
    services.hdr.size--;
    assert(!install(false));
    services.hdr.size++;
    target.path_size = 0;
    assert(!install(false) && !fw.writes);
    target.path_size = 6;
    fw.order_bytes = 3;
    assert(!install(false) && !fw.writes);
    fw.order_bytes = sizeof fw.order;
    assert(!install(false) && !fw.writes);
    reset(); fw.attrs = 3;
    assert(!install(false) && !fw.writes);
    reset(); fw.read_fail = true;
    assert(!install(false) && !fw.writes);
    reset(); fw.reserved_fail = true;
    assert(!install(false) && !fw.writes && fw.next_reads == 1);
    reset(); fw.slot_fail = true;
    assert(!install(false) && fw.writes == 1 && !fw.option_bytes);
    reset(); fw.bad_option = true;
    assert(!install(false) && fw.writes == 1 && !fw.deletes);
    reset(); fw.stale = true;
    assert(!install(false) && fw.writes == 1 && fw.order[1] == 9);
    reset(); fw.order_fail = true;
    assert(!install(false) && fw.writes == 3 && fw.deletes == 1 && !fw.option_bytes);
    assert(fw.order_bytes == 4 && !memcmp(fw.order, (uint16_t[]){1,5}, 4));
    reset(); fw.bad_order = true;
    assert(!install(false) && fw.writes == 2 && !fw.deletes);
    puts("BOOT OPTION PASS both paths, preserve entries, reorder, no-op, readback and firmware errors");
}
