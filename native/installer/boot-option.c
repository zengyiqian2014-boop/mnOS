/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "boot-option.h"

/* UEFI Runtime Services and EFI_LOAD_OPTION. Only BootOrder and a free
 * Boot#### slot are writable here. Firmware trust databases are unrelated. */
struct variable_services {
    struct header hdr;
    void *clock_reset_map[6];
    status (*get)(const uint16_t *, const struct guid *, uint32_t *, size_t *, void *);
    void *next;
    status (*set)(const uint16_t *, const struct guid *, uint32_t, size_t, const void *);
};
_Static_assert(offsetof(struct variable_services, set) == 88, "UEFI SetVariable offset");
static const struct guid global = {
    0x8be4df61,0x93ca,0x11d2,{0xaa,0x0d,0x00,0xe0,0x98,0x03,0x2b,0x8c}};
static const uint16_t order_name[] = u"BootOrder";
enum { ATTRS = 7, MAX_ORDER = 1024, MAX_OPTION = 4352 };
#define NOT_FOUND (ERROR | 14)
#define SMALL_BUFFER (ERROR | 5)
static uint16_t order[MAX_ORDER], updated[MAX_ORDER + 1];
static uint8_t option[MAX_OPTION], scratch[MAX_OPTION];

static void boot_name(uint16_t name[9], uint16_t id) {
    memcpy(name, u"Boot0000", 18);
    for (unsigned i = 0; i < 4; i++)
        name[7-i] = (uint16_t)"0123456789ABCDEF"[(id >> (4*i)) & 15];
}
/* Keep the exact reviewed controller path, even on a platform lacking a
 * random generator where two same-size disks can have identical GPT IDs. */
static size_t build_option(const struct target *t, const struct disk_boot_plan *plan,
                           const uint8_t guid[16], bool arm64) {
    static const uint16_t amd_file[] = u"\\EFI\\BOOT\\BOOTX64.EFI";
    static const uint16_t arm_file[] = u"\\EFI\\BOOT\\BOOTAA64.EFI";
    static const uint16_t description[] = u"mnOS";
    const uint16_t *file = arm64 ? arm_file : amd_file;
    uint16_t file_len = (uint16_t)(4 + (arm64 ? sizeof arm_file : sizeof amd_file));
    if (!t->path_size || t->path_size > sizeof t->path)
        return 0;
    uint16_t path_len = (uint16_t)(t->path_size + 42 + file_len + 4);
    size_t size = 6 + sizeof description + path_len;
    if (size > sizeof option)
        return 0;
    memset(option, 0, size);
    option[0] = 1; /* LOAD_OPTION_ACTIVE */
    memcpy(option + 4, &path_len, 2);
    memcpy(option + 6, description, sizeof description);
    uint8_t *node = option + 6 + sizeof description;
    memcpy(node, t->path, t->path_size);
    node += t->path_size;
    /* HardDrive(1,GPT,partition GUID,start,size), then the EFI file path. */
    memcpy(node, (uint8_t[]){4,1,42,0,1,0,0,0}, 8);
    const uint64_t start = MN_ESP_START;
    memcpy(node + 8, &start, 8);
    memcpy(node + 16, &plan->esp_sectors, 8);
    memcpy(node + 24, guid, 16);
    node[40] = 2;
    node[41] = 2;
    node += 42;
    node[0] = node[1] = 4;
    memcpy(node + 2, &file_len, 2);
    memcpy(node + 4, file, file_len - 4);
    memcpy(node + file_len, (uint8_t[]){0x7f,0xff,4,0}, 4);
    return size;
}
/* Missing and larger options are normal. A firmware read failure is not a
 * reason to allocate another entry or change the boot order. */
enum comparison { READ_ERROR, DIFFERENT, IDENTICAL };
static enum comparison compare_var(const struct variable_services *rt, const uint16_t *name,
                                   const void *expected, size_t n) {
    size_t size = sizeof scratch;
    uint32_t attrs = 0;
    status rc = rt->get(name, &global, &attrs, &size, scratch);
    if (rc == NOT_FOUND || rc == SMALL_BUFFER) return DIFFERENT;
    if (rc) return READ_ERROR;
    return attrs == ATTRS && size == n && !memcmp(scratch, expected, n) ? IDENTICAL : DIFFERENT;
}
static bool match(const struct variable_services *rt, const uint16_t *name,
                  const void *expected, size_t n) {
    return compare_var(rt, name, expected, n) == IDENTICAL;
}
static bool in_order(uint16_t id, size_t n) {
    for (size_t i = 0; i < n; ++i)
        if (order[i] == id) return true;
    return false;
}
static bool reserved_id(const struct variable_services *rt, const uint16_t *name, unsigned *id) {
    uint16_t value;
    size_t size = sizeof value;
    status rc = rt->get(name, &global, NULL, &size, &value);
    if (rc == NOT_FOUND) {
        *id = MAX_ORDER; /* Not in the candidate range. */
        return true;
    }
    if (rc || size != sizeof value) return false;
    *id = value;
    return true;
}
bool boot_option_first(void *runtime, const struct target *t, const struct disk_boot_plan *plan,
                       const uint8_t guid[16], bool arm64) {
    const struct variable_services *rt = runtime;
    if (!rt || rt->hdr.signature != 0x56524553544e5552ULL ||
        rt->hdr.size < sizeof *rt || !rt->get || !rt->set)
        return false;
    size_t size = build_option(t, plan, guid, arm64);
    if (!size) return false;
    size_t bytes = sizeof order;
    uint32_t attrs = 0;
    status rc = rt->get(order_name, &global, &attrs, &bytes, order);
    bool absent = rc == NOT_FOUND;
    if (absent)
        bytes = 0;
    else if (rc || attrs != ATTRS || bytes > sizeof order || (bytes & 1))
        return false;
    size_t n = bytes / 2;
    uint16_t name[9], id = 0;
    bool found = false, created = false;
    /* Reuse only byte-identical options. Never repurpose another OS's slot. */
    for (size_t i = 0; i < n; i++) {
        boot_name(name, order[i]);
        enum comparison check = compare_var(rt, name, option, size);
        if (check == READ_ERROR) return false;
        if (check == IDENTICAL) {
            if (i == 0) return true;
            id = order[i];
            found = true;
            break;
        }
    }
    if (!found) {
        unsigned current, next;
        if (n == MAX_ORDER || !reserved_id(rt, u"BootCurrent", &current) ||
            !reserved_id(rt, u"BootNext", &next)) return false;
        for (unsigned candidate = 0; candidate < MAX_ORDER; candidate++) {
            id = (uint16_t)candidate;
            if (id == current || id == next || in_order(id, n)) continue;
            boot_name(name, id);
            size_t available = sizeof scratch;
            rc = rt->get(name, &global, NULL, &available, scratch);
            if (rc == 0 || rc == SMALL_BUFFER) continue;
            if (rc != NOT_FOUND) return false;
            if (rt->set(name, &global, ATTRS, size, option) || !match(rt, name, option, size))
                return false;
            created = true;
            break;
        }
        if (!created) return false;
    }
    size_t count = 1;
    updated[0] = id;
    for (size_t i = 0; i < n; ++i)
        if (order[i] != id) updated[count++] = order[i];
    /* Refuse to replace an order that changed since selection. */
    size_t check = sizeof scratch;
    if (!(absent ? rt->get(order_name, &global, NULL, &check, scratch) == NOT_FOUND :
                   match(rt, order_name, order, bytes)))
        return false;
    if (rt->set(order_name, &global, ATTRS, count * 2, updated)) {
        /* A failed SetVariable leaves the previous value in place. Drop only
         * the unreferenced option this invocation just created and verified. */
        if (created && match(rt, name, option, size))
            rt->set(name, &global, 0, 0, NULL);
        return false;
    }
    return match(rt, order_name, updated, count * 2) && match(rt, name, option, size);
}
