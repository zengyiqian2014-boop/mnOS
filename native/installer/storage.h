/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef MNOS_INSTALLER_STORAGE_H
#define MNOS_INSTALLER_STORAGE_H
#include "efi.h"

struct media {
    uint32_t id;
    uint8_t removable, present, logical, readonly, caching;
    uint32_t blocksize, align;
    uint64_t last;
};
struct block {
    uint64_t revision;
    struct media *media;
    void *reset;
    status (*read)(void *, uint32_t, uint64_t, size_t, void *);
    status (*write)(void *, uint32_t, uint64_t, size_t, const void *);
    status (*flush)(void *);
};
struct storage {
    struct services *bs;
    void *image;
    bool arm64;
    uint64_t minimum;
};
/* The display and confirmation use this snapshot, never live media fields.
 * Keep the full path. A short location label alone cannot identify a disk. */
struct target {
    struct services *bs;
    struct block *block;
    void *handle;
    uint64_t sectors, location;
    uint32_t media_id;
    size_t path_size;
    uint8_t path[4096];
};
size_t storage_list(const struct storage *, struct target *, size_t capacity);
bool efi_virtio_mmio(struct services *, void *);
bool storage_confirm(const struct storage *, const struct target *, void *aligned_sector);
bool storage_read(const struct target *, uint64_t, unsigned, void *);
bool storage_write(const struct target *, uint64_t, unsigned, const void *);
bool storage_flush(const struct target *);
#endif
