/* SPDX-License-Identifier: GPL-3.0-or-later */
/* No real block devices. Model firmware which connects only the USB boot path. */
#include "storage.h"
#include <assert.h>
#include <stdio.h>

struct pci {
    void *unused[6];
    status (*read_config)(void *, uint32_t, uint32_t, size_t, void *);
    uint8_t class_code[3];
};
struct virt {
    uint32_t revision;
    int32_t kind;
};
struct device {
    uint8_t path[80];
    struct media media;
    struct block block;
    struct pci pci;
    struct virt virt;
};
static struct device boot, disk, other, unrelated;
static struct loaded_image image;
static struct block *interface;
static unsigned connects, reads, writes, flushes, released;
static bool missing, ready, swap_on_read, reject_read;
static uint8_t aligned[65536] __attribute__((aligned(4096)));

static status read_sector(void *b, uint32_t id, uint64_t lba, size_t n, void *data) {
    assert(b == &disk.block && id == 7 && lba == 0 && n == 512 && data == aligned);
    reads++;
    if (swap_on_read)
        disk.media.id++;
    return reject_read ? ERROR : 0;
}
static status write_sector(void *b, uint32_t id, uint64_t lba, size_t n, const void *data) {
    assert(b == &disk.block && id == 7 && lba == disk.media.last && n == 512 && data == aligned);
    writes++;
    return 0;
}
static status flush(void *b) {
    assert(b == &disk.block);
    flushes++;
    return 0;
}
static status config(void *p, uint32_t width, uint32_t offset, size_t count, void *data) {
    const struct pci *pci = p;
    assert(width == 0 && offset == 9 && count == 3);
    memcpy(data, pci->class_code, 3);
    return 0;
}
static status protocol(void *h, const struct guid *g, void **out) {
    struct device *d = h;
    if (h == &image) {
        assert(g->a == 0x5b1b31a1);
        *out = &image;
    } else if (!d || (d == &disk && missing))
        return ERROR;
    else if (g->a == 0x09576e91)
        *out = d->path;
    else if (g->a == 0x964e5b21)
        *out = d == &disk ? interface : &d->block;
    else if (g->a == 0x4cf5b200)
        *out = &d->pci;
    else if (g->a == 0xfa920010)
        *out = &d->virt;
    else
        return ERROR;
    return 0;
}
static status locate(uint32_t kind, const struct guid *g, void *key, size_t *n, void ***list) {
    static void *controllers[] = {&other, &unrelated, &disk};
    static void *disks[] = {&boot, &other, &disk};
    assert(kind == 2 && key == NULL);
    if (g->a == 0x964e5b21) {
        *list = disks;
        *n = ready ? 3 : 1;
    } else {
        assert(g->a == 0x4cf5b200 || g->a == 0xfa920010);
        *list = controllers;
        *n = 3;
    }
    return 0;
}
static status connect(void *h, void **drivers, void *path, uint8_t recursive) {
    /* The network, unsupported storage and input controllers remain untouched. */
    assert(h == &disk && !drivers && !path && recursive == 1);
    connects++;
    ready = true;
    return 0;
}
static status release(void *p) {
    assert(p);
    released++;
    return 0;
}
static struct services services = {.fn = {
    [6]=(void *)release, [16]=(void *)protocol, [30]=(void *)connect, [36]=(void *)locate
}};
static const uint8_t end[] = {0x7f, 0xff, 4, 0};
static const uint8_t ide[] = {3, 1, 8, 0, 1, 1, 0, 0};
static const uint8_t mmio[] = {1,4,28,0, 0x9e,0xca,0x7d,0x83,0x74,0xe8,0x82,0x4d,
                               0xb2,0x9a,0x23,0xfe,0x0e,0x23,0xd1,0xe2,0,0x3e,0,0x0a,0,0,0,0};
static void initialize(struct device *d, const uint8_t *node, size_t n) {
    *d = (struct device){0};
    d->media = (struct media){.id=7, .present=1, .blocksize=512, .last=262143, .align=4096};
    d->block = (struct block){.media=&d->media, .read=read_sector, .write=write_sector, .flush=flush};
    d->pci = (struct pci){.read_config=config, .class_code={0x80,1,1}};
    d->virt.kind = 2;
    memcpy(d->path, node, n);
    memcpy(d->path + n, end, 4);
}
static void exercise(bool arm64) {
    struct storage s = {&services, &image, arm64, 262144};
    struct target t;
    const uint8_t usb[] = {3,5,6,0,0,0};
    size_t n = arm64 ? sizeof mmio : sizeof ide;
    initialize(&boot, usb, sizeof usb);
    initialize(&disk, arm64 ? mmio : ide, n);
    initialize(&other, usb, sizeof usb);
    initialize(&unrelated, usb, sizeof usb);
    other.pci.class_code[1] = 6;       /* AHCI */
    other.virt.kind = 1;               /* network */
    unrelated.pci.class_code[0] = 5;   /* native PCI mode only */
    image.device = &boot;
    interface = &disk.block;
    ready = false;
    connects = reads = writes = flushes = released = 0;
    assert(storage_list(&s, &t, 1) == 1 && t.handle == &disk);
    assert(connects == 1 && released == 2 && t.sectors == 262144);
    assert(t.location == (arm64 ? 0x0a003e00 : 3));
    assert(storage_confirm(&s, &t, aligned) && reads == 1 && !writes);
    assert(!storage_write(&t, 262144, 1, aligned));
    assert(!storage_write(&t, UINT64_MAX, 1, aligned));
    assert(!storage_write(&t, 262143, 2, aligned));
    assert(!storage_write(&t, 0, 0, aligned));
    assert(!storage_write(&t, 0, 129, aligned));
    assert(!writes && storage_write(&t, 262143, 1, aligned) && writes == 1);
    assert(storage_flush(&t) && flushes == 1);
    missing = true;
    assert(!storage_confirm(&s, &t, aligned) && !storage_write(&t, 0, 1, aligned));
    missing = false;
    interface = &other.block;
    assert(!storage_confirm(&s, &t, aligned) && !storage_flush(&t));
    interface = &disk.block;
    /* Change the path but keep the same handle, capacity and MediaId. */
    disk.path[arm64 ? 21 : 4] ^= 1;
    assert(!storage_confirm(&s, &t, aligned));
    disk.path[arm64 ? 21 : 4] ^= 1;
    reject_read = true;
    assert(!storage_confirm(&s, &t, aligned));
    reject_read = false;
    swap_on_read = true;
    assert(!storage_confirm(&s, &t, aligned));
    swap_on_read = false;
    assert(!storage_write(&t, 262143, 1, aligned) && !storage_flush(&t));
    disk.media.id = 7;
    assert(writes == 1 && flushes == 1);
    const struct media saved = disk.media;
#define REFUSE(field, val) do { \
        disk.media.field = val; \
        assert(!storage_confirm(&s, &t, aligned)); \
        assert(!storage_write(&t, 0, 1, aligned)); \
        assert(!storage_list(&s, &t, 1)); \
        disk.media = saved; \
    } while(0)
    REFUSE(present, 0);
    REFUSE(logical, 1);
    REFUSE(readonly, 1);
    REFUSE(last, saved.last - 1);
    REFUSE(last, UINT64_MAX);
    REFUSE(blocksize, 4096);
    REFUSE(align, 3072);
    REFUSE(align, 8192);
#undef REFUSE
    /* A boot partition is a child path of the source disk. */
    memcpy(boot.path, disk.path, n);
    memcpy(boot.path + n, (uint8_t[]){4,1,4,0}, 4);
    memcpy(boot.path + n + 4, end, 4);
    assert(!storage_confirm(&s, &t, aligned));
    assert(!storage_list(&s, &t, 1));
    boot.path[2] = 0;
    assert(!storage_list(&s, &t, 1));
    initialize(&boot, usb, sizeof usb);
    disk.path[n+1] = 1;
    assert(!storage_list(&s, &t, 1));
    disk.path[n+1] = 0xff;
    assert(storage_list(&s, &t, 1) == 1);
    assert(writes == 1);
}
int main(void) {
    exercise(false);
    exercise(true);
    puts("INSTALLER STORAGE PASS IDE and VirtIO MMIO discovery, source exclusion, target identity, media changes and I/O bounds");
}
