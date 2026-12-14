/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "storage.h"

static const struct guid block_guid = {
    0x964e5b21, 0x6459, 0x11d2, {0x8e, 0x39, 0, 0xa0, 0xc9, 0x69, 0x72, 0x3b}};
static const struct guid path_guid = {
    0x09576e91, 0x6d3f, 0x11d2, {0x8e, 0x39, 0, 0xa0, 0xc9, 0x69, 0x72, 0x3b}};
static const struct guid mmio_guid = {
    0x837dca9e, 0xe874, 0x4d82, {0xb2, 0x9a, 0x23, 0xfe, 0x0e, 0x23, 0xd1, 0xe2}};
typedef status (*handle_fn)(void *, const struct guid *, void **);
typedef status (*locate_fn)(uint32_t, const struct guid *, void *, size_t *, void ***);
typedef status (*release_fn)(void *);
enum { FREE_POOL = 6, HANDLE_PROTOCOL = 16, CONNECT = 30, LOCATE_HANDLES = 36, BY_PROTOCOL = 2 };

struct path {
    const uint8_t *bytes, *last;
    size_t size;
};
/* Device paths are packed. Limit the walk, require a single complete path and
 * exclude the end node when comparing a disk with its boot partition. */
static bool path_of(struct services *bs, void *device, struct path *path) {
    handle_fn handle = (void *)bs->fn[HANDLE_PROTOCOL];
    const uint8_t *p = NULL;
    if (!device || handle(device, &path_guid, (void **)&p) || !p)
        return false;
    path->bytes = p;
    path->size = 0;
    const size_t limit = sizeof(((struct target *)0)->path);
    while (path->size <= limit - 4) {
        size_t len = p[2] | ((size_t)p[3] << 8);
        if (p[0] == 0x7f)
            return p[1] == 0xff && len == 4 && path->size > 0;
        if (len < 4 || len > 1024 || len > limit - path->size - 4)
            return false;
        path->last = p;
        path->size += len;
        p += len;
    }
    return false;
}
static bool virtio_mmio(const struct path *path) {
    const uint8_t *p = path->last;
    size_t n = path->size - (size_t)(p - path->bytes);
    return p[0] == 1 && p[1] == 4 && n >= 20 && !memcmp(p + 4, &mmio_guid, 16);
}

/* UEFI PCI I/O and EDK II VirtioDevice protocol prefixes. Only ask the
 * firmware to bind controllers supported by the installed kernel. */
static const struct guid pci_io_guid = {
    0x4cf5b200, 0x68b8, 0x4ca5, {0x9e, 0xec, 0xb2, 0x3e, 0x3f, 0x50, 0x02, 0x9a}};
static const struct guid virtio_guid = {
    0xfa920010, 0x6785, 0x4941, {0xb6, 0xec, 0x49, 0x8c, 0x57, 0x9f, 0x16, 0x0a}};
struct pci_io {
    void *poll_mem, *poll_io, *mem_read, *mem_write, *io_read, *io_write;
    status (*read_config)(void *, uint32_t, uint32_t, size_t, void *);
};
struct virtio_device {
    uint32_t revision;
    int32_t device_id;
};

/* Some firmware connects only the selected boot device, leaving internal
 * storage without a Block I/O handle when starting from USB. */
static void connect_storage(struct services *bs, bool arm64) {
    locate_fn locate = (void *)bs->fn[LOCATE_HANDLES];
    handle_fn handle = (void *)bs->fn[HANDLE_PROTOCOL];
    status (*connect)(void *, void **, void *, uint8_t) = (void *)bs->fn[CONNECT];
    release_fn release = (void *)bs->fn[FREE_POOL];
    const struct guid *protocol = arm64 ? &virtio_guid : &pci_io_guid;
    void **list = NULL;
    size_t count = 0;
    if (!connect || locate(BY_PROTOCOL, protocol, NULL, &count, &list) || !list)
        return;
    for (size_t i = 0; i < count; i++) {
        void *interface = NULL;
        if (handle(list[i], protocol, &interface) || !interface)
            continue;
        if (arm64) {
            const struct virtio_device *virt = interface;
            struct path path;
            if (virt->device_id != 2 || !path_of(bs, list[i], &path) || !virtio_mmio(&path))
                continue;
        } else {
            struct pci_io *pci = interface;
            /* PCI class 01/01, with at least one compatibility IDE channel. */
            uint8_t id[3];
            if (!pci->read_config || pci->read_config(pci, 0, 9, 3, id) ||
                id[2] != 1 || id[1] != 1 || (id[0] & 5) == 5)
                continue;
        }
        /* An already connected controller or a missing driver is harmless.
         * Eligibility is decided separately from the resulting Block I/O list. */
        connect(list[i], NULL, NULL, 1);
    }
    release(list);
}

static bool source_path(const struct storage *s, struct path *src) {
    handle_fn handle = (void *)s->bs->fn[HANDLE_PROTOCOL];
    struct loaded_image *image = NULL;
    return !handle(s->image, &loaded_guid, (void **)&image) && image &&
           path_of(s->bs, image->device, src);
}
static bool eligible(const struct block *b) {
    if (!b || !b->read || !b->write || !b->flush || !b->media)
        return false;
    const struct media *m = b->media;
    return m->present && !m->readonly && !m->logical && m->blocksize == 512 &&
           m->align <= 4096 && !(m->align & (m->align - 1)) && m->last < UINT64_MAX / 512;
}
/* Discovery and the final pre-write check have identical eligibility rules. */
static struct block *inspect(const struct storage *s, void *device, const struct path *src,
                             struct path *path, uint64_t *location) {
    handle_fn handle = (void *)s->bs->fn[HANDLE_PROTOCOL];
    struct block *b = NULL;
    if (handle(device, &block_guid, (void **)&b) || !eligible(b) ||
        b->media->last + 1 < s->minimum || !path_of(s->bs, device, path) ||
        (src->size >= path->size && !memcmp(src->bytes, path->bytes, path->size)))
        return NULL;
    const uint8_t *p = path->last;
    size_t n = path->size - (size_t)(p - path->bytes);
    *location = 0;
    if (s->arm64) {
        if (!virtio_mmio(path))
            return NULL;
        if (n >= 28)
            memcpy(location, p + 20, sizeof *location);
    } else {
        /* ATAPI device path. The native driver has two legacy channels,
         * master and slave, and no support for SATA, NVMe or USB targets. */
        if (p[0] != 3 || p[1] != 1 || n != 8 || p[4] > 1 || p[5] > 1 || p[6] || p[7])
            return NULL;
        *location = 2u * p[4] + p[5];
    }
    return b;
}

size_t storage_list(const struct storage *s, struct target *targets, size_t capacity) {
    locate_fn locate = (void *)s->bs->fn[LOCATE_HANDLES];
    release_fn release = (void *)s->bs->fn[FREE_POOL];
    struct path src, path;
    void **list = NULL;
    size_t n = 0, count = 0;
    connect_storage(s->bs, s->arm64);
    if (!source_path(s, &src) ||
        locate(BY_PROTOCOL, &block_guid, NULL, &n, &list) || !list)
        return 0;
    for (size_t i = 0; i < n && count < capacity; i++) {
        uint64_t location;
        struct block *b = inspect(s, list[i], &src, &path, &location);
        if (!b)
            continue;
        struct target *t = &targets[count++];
        t->bs = s->bs;
        t->handle = list[i];
        t->block = b;
        t->media_id = b->media->id;
        t->sectors = b->media->last + 1;
        t->location = location;
        t->path_size = path.size;
        memcpy(t->path, path.bytes, path.size);
    }
    release(list);
    return count;
}
static bool current(const struct target *t) {
    handle_fn handle = (void *)t->bs->fn[HANDLE_PROTOCOL];
    struct block *b = NULL;
    return !handle(t->handle, &block_guid, (void **)&b) && b == t->block &&
           eligible(b) && b->media->id == t->media_id && b->media->last + 1 == t->sectors;
}
static bool range(const struct target *t, uint64_t lba, unsigned n) {
    return n && n <= 128 && lba < t->sectors && n <= t->sectors - lba && current(t);
}
bool storage_read(const struct target *t, uint64_t lba, unsigned n, void *data) {
    return range(t, lba, n) && !t->block->read(t->block, t->media_id, lba, n * 512, data);
}
bool storage_write(const struct target *t, uint64_t lba, unsigned n, const void *data) {
    return range(t, lba, n) && !t->block->write(t->block, t->media_id, lba, n * 512, data);
}
bool storage_flush(const struct target *t) {
    return current(t) && !t->block->flush(t->block);
}
bool storage_confirm(const struct storage *s, const struct target *t, void *aligned_sector) {
    struct path src, path;
    uint64_t location;
    if (!source_path(s, &src))
        return false;
    struct block *b = inspect(s, t->handle, &src, &path, &location);
    /* A read with the ORIGINAL MediaId lets firmware report a change before
     * any write. Never adopt a replacement ID on retry or mid-install. */
    return b && b == t->block && path.size == t->path_size &&
           !memcmp(t->path, path.bytes, path.size) &&
           storage_read(t, 0, 1, aligned_sector) && current(t);
}
