/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <stdio.h>
#include "../installer/secure-entry.c"

static unsigned calls, boots, bad;
bool mnos_efi_verified;
static uint8_t enabled, setup;
static status read_flag(const uint16_t *name, const struct guid *space,
                        uint32_t *attrs, size_t *size, void *data) {
    const struct guid expected = {
        0x8be4df61,0x93ca,0x11d2,{0xaa,0x0d,0x00,0xe0,0x98,0x03,0x2b,0x8c}};
    assert(!memcmp(space, &expected, sizeof expected));
    assert(*size == 1);
    int first = !(calls++ & 1);
    const char *wanted = first ? "SecureBoot" : "SetupMode";
    for (size_t i = 0; ; ++i) {
        assert(name[i] == (uint16_t)wanted[i]);
        if (!wanted[i]) break;
    }
    *(uint8_t *)data = first ? enabled : setup;
    *attrs = 6;
    if (bad == calls) return ERROR | 14;
    if (bad == calls + 2) *size = 0;
    if (bad == calls + 4) *size = 2;
    if (bad == calls + 6) *attrs = 7;
    return 0;
}
status efi_main(void *handle, struct system_table *s) {
    assert(handle == &boots && s->runtime);
    ++boots;
    return 42;
}
static void refuse(struct system_table *s) {
    calls = 0;
    assert(secure_entry(&boots, s) == (ERROR | 26));
    assert(boots == 0 && !mnos_efi_verified);
}
int main(void) {
    struct runtime_variables rt = {0};
    struct system_table table = {0};
    refuse(NULL);
    refuse(&table);
    table.runtime = &rt;
    refuse(&table);
    rt.hdr.signature = 0x56524553544e5552ULL;
    rt.hdr.size = sizeof rt;
    refuse(&table);
    rt.get_variable = read_flag;
    enabled = 1;
    --rt.hdr.size;
    refuse(&table);
    ++rt.hdr.size;
    for (bad = 8; bad != 0; --bad) refuse(&table);
    enabled = 0;
    refuse(&table);
    enabled = 2;
    refuse(&table);
    enabled = 1;
    setup = 1;
    refuse(&table);
    setup = 0;
    calls = 0;
    assert(secure_entry(&boots, &table) == 42 && boots == 1 && calls == 2);
    assert(mnos_efi_verified);
    puts("NATIVE SECURE ENTRY PASS enforcement, setup mode, attributes, missing and malformed variables");
}
