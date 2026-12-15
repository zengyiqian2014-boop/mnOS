/* SPDX-License-Identifier: GPL-3.0-or-later
 * Common PE entry for the optional Secure Boot installer and installed image.
 * Firmware authenticates the PE bytes. Require enforcement to still be active
 * before accepting any keyboard input, touching a disk or entering the kernel. */
#include "efi.h"

typedef status (*get_variable_fn)(const uint16_t *, const struct guid *,
                                  uint32_t *, size_t *, void *);
struct runtime_variables {
    struct header hdr;
    void *time_and_mapping[6];
    get_variable_fn get_variable;
};
_Static_assert(__builtin_offsetof(struct runtime_variables, get_variable) == 72,
               "UEFI 64-bit runtime services layout");

static bool flag(get_variable_fn get, const uint16_t *name, uint8_t required) {
    static const struct guid global = {
        0x8be4df61, 0x93ca, 0x11d2, {0xaa,0x0d,0x00,0xe0,0x98,0x03,0x2b,0x8c}};
    uint8_t value = 0xff;
    size_t size = sizeof value;
    uint32_t attributes = 0;
    /* Both UEFI-defined flags are read-only, volatile BS + RT variables. */
    return get(name, &global, &attributes, &size, &value) == 0 &&
           size == 1 && attributes == 6 && value == required;
}

extern status efi_main(void *handle, struct system_table *s);
extern bool mnos_efi_verified;

status secure_entry(void *handle, struct system_table *s) {
    const struct runtime_variables *rt = s ? s->runtime : NULL;
    if (!rt || rt->hdr.signature != 0x56524553544e5552ULL ||
        rt->hdr.size < sizeof *rt || !rt->get_variable ||
        !flag(rt->get_variable, (const uint16_t *)L"SecureBoot", 1) ||
        !flag(rt->get_variable, (const uint16_t *)L"SetupMode", 0)) {
        if (s && s->out && s->out->print)
            s->out->print(s->out, (const uint16_t *)L"mnOS: Secure Boot required. Boot stopped.\r\n");
        return ERROR | 26; /* EFI_SECURITY_VIOLATION */
    }
    if (s->out && s->out->print)
        s->out->print(s->out, (const uint16_t *)L"mnOS: Secure Boot enforced.\r\n");
    mnos_efi_verified = true;
    return efi_main(handle, s);
}
