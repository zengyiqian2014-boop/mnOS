/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef MNOS_EXEC_H
#define MNOS_EXEC_H
#include <stdint.h>
#include <stddef.h>
/* Initial native ABI: one RX code page, one RW/NX data page.
 * Destinations must be disjoint, kernel-owned pages, not aliases of image.
 * Failure leaves destinations and entry unchanged. No dynamic linking. */
int elf_load(const void *image, size_t size, uint16_t machine, uint64_t base,
             void *code, void *data, uint64_t *entry);

/* Static native applications occupy one private 2 MiB page-table window.
 * Pages 2..5 are reserved for the legacy guarded stack. A plan never aliases
 * segment pages, even when two segments request the same permissions. */
#define ELF_SEGMENT_LIMIT 16u
#define ELF_IMAGE_PAGE_LIMIT 127u
#define ELF_USER_WINDOW (2u * 1024u * 1024u)
struct elf_segment {
    uint64_t address, offset, file_size, memory_size;
    uint32_t flags; /* ELF PF_R=4, PF_W=2, PF_X=1 */
};
struct elf_plan {
    uint64_t entry;
    unsigned count, pages;
    struct elf_segment segments[ELF_SEGMENT_LIMIT];
};
/* Fully validate before publishing the plan. On error *plan is unchanged;
 * neither API modifies the input image. ET_DYN/interpreters are unsupported. */
int elf_plan_static(const void *image, size_t size, uint16_t machine,
                    uint64_t base, struct elf_plan *plan);
#endif
