/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef MNOS_EFI_RECLAIM_H
#define MNOS_EFI_RECLAIM_H
#include "../installer/efi.h"
/* Only RAM that becomes disposable after ExitBootServices may be overwritten.
 * Never reclaim runtime services, ACPI/NVS, MMIO, holes or malformed ranges. */
static inline bool efi_reclaimable(const void *map, size_t bytes, size_t stride,
                                   uint64_t base, uint64_t length) {
    if (!map || (uintptr_t)map % _Alignof(struct memory_descriptor) ||
        stride < sizeof(struct memory_descriptor) || stride % _Alignof(struct memory_descriptor) || bytes % stride ||
        !length || length > UINT64_MAX - base) return false;
    uint64_t end = base + length, cursor = base;
    while (cursor < end) {
        const struct memory_descriptor *found = NULL;
        uint64_t next = 0, boundary = end;
        for (size_t at = 0; at < bytes; at += stride) {
            const struct memory_descriptor *d = (const void *)((const uint8_t *)map + at);
            if (d->pages > (UINT64_MAX - d->physical) / 4096) return false;
            if (!d->pages) continue;
            if (d->physical % 4096) return false;
            uint64_t high = d->physical + d->pages * 4096;
            if (d->physical > cursor && d->physical < boundary) boundary = d->physical;
            if (d->physical < end && high > base &&
                ((d->attributes & (1ULL << 63)) ||
                 (d->type != 1 && d->type != 2 && d->type != 3 && d->type != 4 && d->type != 7))) return false;
            if (d->physical <= cursor && high > cursor) {
                if (found) return false;
                found = d; next = high;
            }
        }
        if (!found) return false;
        cursor = next < boundary ? next : boundary;
    }
    return true;
}
struct efi_copy_segment { uint64_t source, target, bytes; };
struct efi_copy_handoff {
    uint64_t info, stack, tables, base, bytes, count, entry, reserved;
    struct efi_copy_segment segments[16];
};
_Static_assert(offsetof(struct efi_copy_handoff, segments) == 64, "handoff assembly layout");
_Static_assert(sizeof(struct efi_copy_segment) == 24, "segment assembly layout");
#endif
