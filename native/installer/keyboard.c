/* SPDX-License-Identifier: GPL-3.0-or-later
 * Optional ARM64 installer input for firmware that exposes a VirtIO MMIO
 * transport but no keyboard driver. No PCI probing or physical MMIO accesses.
 * The installed kernel has its own driver in arch/arm64/virtio.c.
 */
#include "keyboard.h"
#if defined(__aarch64__) || defined(MNOS_TEST_KEYBOARD)
#include "storage.h"

/* Private EDK II protocol ABI (OvmfPkg/Include/Protocol/VirtioDevice.h,
 * edk2-stable202502), restricted to its VirtIO 1.0 MMIO transport.
 * Only the firmware interface is described here. The split queue implementation
 * below uses the OASIS VirtIO input device and event format. */
struct ring_view {
    size_t pages;
    void *base, *descriptors;
    void *available[4], *used[4];
    uint16_t count;
};
struct transport {
    uint32_t revision, id;
    status (*features)(void *, uint64_t *);
    status (*accept)(void *, uint64_t);
    status (*address)(void *, struct ring_view *, uint64_t);
    status (*select)(void *, uint16_t);
    status (*notify)(void *, uint16_t);
    void *legacy_align, *legacy_page;
    status (*limit)(void *, uint16_t *);
    status (*resize)(void *, uint16_t);
    status (*state)(void *, uint8_t *);
    status (*change)(void *, uint8_t);
    status (*write)(void *, size_t, size_t, uint64_t);
    status (*read)(void *, size_t, size_t, size_t, void *);
    status (*allocate)(void *, size_t, void **);
    void (*release)(void *, size_t, void *);
    status (*map)(void *, unsigned, void *, size_t *, uint64_t *, void **);
    status (*unmap)(void *, void *);
};
_Static_assert(offsetof(struct ring_view, count) == 88, "ring ABI");
_Static_assert(offsetof(struct transport, unmap) == 136, "transport ABI");
enum {
    PAGE_BYTES = 4096, PAGES = 5, TOTAL = PAGES * PAGE_BYTES, CAPACITY = 64,
    INPUT = 18, BY_DRIVER = 0x10, COMMON = 2,
    ACK = 1, DRIVER = 2, OK = 4, FEATURES_OK = 8,
    EV_KEY = 1, CAP_BITS = 0x11
};
struct descriptor {
    uint64_t address;
    uint32_t bytes;
    uint16_t flags, next;
};
struct event { uint16_t type, code; uint32_t value; };
struct completion { uint32_t id, bytes; };
_Static_assert(sizeof(struct descriptor) == 16 && sizeof(struct event) == 8 &&
               sizeof(struct completion) == 8, "input wire layout");
_Static_assert(CAPACITY <= 64 && (CAPACITY & (CAPACITY - 1)) == 0 &&
               (sizeof(struct descriptor) + 2) * CAPACITY + 6 <= PAGE_BYTES &&
               sizeof(struct completion) * CAPACITY + 6 <= PAGE_BYTES, "split queue bounds");
struct keyboard {
    struct services *bs;
    void *image, *device, *pages, *mapping;
    struct transport *bus;
    bool claimed, mapped, active, started, caps;
    unsigned shifts;
    uint16_t count, seen, posted;
    unsigned first, pending;
    struct event events[CAPACITY];
};
static struct keyboard keyboard;

static void fence(void) {
#if defined(__aarch64__)
    __asm__ volatile("dmb sy" ::: "memory");
#else
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
#endif
}
static bool reset_bus(struct keyboard *k) {
    struct transport *v = k->bus;
    if (v->change(v, 0)) return false;
    status (*stall)(size_t) = (void *)k->bs->fn[28];
    for (unsigned wait = 0; wait < 100; ++wait) {
        uint8_t state;
        if (v->state(v, &state)) return false;
        if (!state) { fence(); return true; }
        if (!stall || stall(1000)) return false;
    }
    return false;
}
bool installer_keyboard_close(void) {
    struct keyboard *k = &keyboard;
    struct transport *v = k->bus;
    k->active = false;
    /* Never recycle DMA memory or hand it to the kernel before the device
     * confirms reset. If firmware cannot quiesce it, require a reboot. */
    if (k->started) {
        if (!reset_bus(k)) return false;
        k->started = false;
    }
    if (k->mapped) {
        if (v->unmap(v, k->mapping)) return false;
        k->mapped = false;
    }
    if (k->pages) {
        memset(k->pages, 0, TOTAL);
        v->release(v, PAGES, k->pages);
        k->pages = NULL;
    }
    if (k->claimed) {
        status (*close)(void *, const struct guid *, void *, void *) = (void *)k->bs->fn[33];
        if (close(k->device, &virtio_guid, k->image, k->device)) return false;
    }
    memset(k, 0, sizeof *k);
    return true;
}
static bool supported(const struct transport *v) {
    return v && v->revision == 0x01000000 && v->id == INPUT &&
           v->features && v->accept && v->select && v->notify && v->address &&
           v->limit && v->resize && v->state && v->change && v->write && v->read &&
           v->allocate && v->release && v->map && v->unmap;
}
/* Distinguish keyboards from other VirtIO input devices, including mice.
 * Require the physical key codes used by the confirmation prompt. */
static bool has_keys(struct transport *v) {
    uint8_t n, bits[4];
    if (v->write(v, 0, 1, CAP_BITS) || v->write(v, 1, 1, EV_KEY) ||
        v->read(v, 2, 1, 1, &n) || n < 4 || n > 128)
        return false;
    for (unsigned i = 0; i < 4; i++)
        if (v->read(v, 8+i, 1, 1, &bits[i])) return false;
    static const uint8_t keys[] = {1,14,18,19,28,30,31};
    for (unsigned i = 0; i < sizeof keys; ++i)
        if (!(bits[keys[i] / 8] & (1u << (keys[i] & 7)))) return false;
    return true;
}
static bool configure_queue(struct keyboard *k, uint16_t index) {
    struct transport *v = k->bus;
    uint16_t limit, count = CAPACITY;
    if (v->select(v, index) || v->limit(v, &limit) || !limit) return false;
    while (count > limit) count >>= 1;
    if ((!index && count < 8) || v->resize(v, count)) return false;
    uint8_t *base = (uint8_t *)k->pages + 2 * PAGE_BYTES * index;
    struct descriptor *desc = (void *)base;
    uint16_t *avail = (void *)(desc + count);
    uint16_t *used = (void *)(base + PAGE_BYTES);
    struct ring_view view = {
        2, base, desc,
        {avail, avail+1, avail+2, avail+2+count},
        {used, used+1, used+2, used+2+4*count}, count
    };
    avail[0] = 1; /* poll, no interrupts */
    if (!index) {
        struct event *events = (void *)(base + 4 * PAGE_BYTES);
        k->count = k->posted = count;
        for (unsigned i = 0; i < count; ++i) {
            desc[i] = (struct descriptor){(uintptr_t)&events[i], sizeof *events, 2, 0};
            avail[2+i] = i;
        }
        avail[1] = count;
    }
    fence();
    return !v->address(v, &view, 0);
}
static bool start(struct keyboard *k) {
    struct transport *v = k->bus;
    uint8_t state;
    uint64_t features;
    /* Do not reset or reconfigure any device in use by a firmware driver. */
    if (!supported(v) || v->state(v, &state) || state) return false;
    bool keys = has_keys(v);
    /* Leave the device-specific config selector in the unset state even
     * when this handle turns out to be a pointer or tablet. */
    if (v->write(v, 0, 1, 0) || !keys) return false;
    k->started = true;
    if (!reset_bus(k) || v->change(v, ACK) || v->change(v, ACK | DRIVER) ||
        v->features(v, &features) || !(features & (1ULL << 32))) return false;
    /* VERSION_1 and, if offered, ACCESS_PLATFORM. Require a coherent,
     * identity-mapped common buffer from this firmware transport. */
    if (v->accept(v, features & (3ULL << 32)) || v->change(v, ACK | DRIVER | FEATURES_OK) ||
        v->state(v, &state) || state != (ACK | DRIVER | FEATURES_OK)) return false;
    void *pages = NULL;
    if (v->allocate(v, PAGES, &pages) || !pages) return false;
    k->pages = pages;
    if ((uintptr_t)pages & (PAGE_BYTES-1)) return false;
    size_t size = TOTAL;
    uint64_t addr;
    if (v->map(v, COMMON, pages, &size, &addr, &k->mapping)) return false;
    k->mapped = true;
    if (addr != (uintptr_t)pages || size != TOTAL) return false;
    memset(pages, 0, TOTAL);
    if (!configure_queue(k, 0) || !configure_queue(k, 1) ||
        v->change(v, ACK | DRIVER | FEATURES_OK | OK) || v->state(v, &state) ||
        state != (ACK | DRIVER | FEATURES_OK | OK) || v->notify(v, 0)) return false;
    k->active = true;
    return true;
}
bool installer_keyboard_open(struct services *bs, void *image) {
    if (!bs || !image || keyboard.claimed) return false;
    status (*locate)(unsigned, const struct guid *, void *, size_t *, void ***) = (void *)bs->fn[36];
    status (*open)(void *, const struct guid *, void **, void *, void *, unsigned) = (void *)bs->fn[32];
    status (*free_pool)(void *) = (void *)bs->fn[6];
    status (*handle)(void *, const struct guid *, void **) = (void *)bs->fn[16];
    if (!locate || !open || !free_pool || !handle || !bs->fn[33]) return false;
    size_t count = 0;
    void **devices = NULL;
    if (locate(2, &virtio_guid, NULL, &count, &devices) || !devices) return false;
    for (size_t i = 0; i < count; i++) {
        void *device = devices[i], *proto = NULL;
        if (!efi_virtio_mmio(bs, device) || handle(device, &virtio_guid, &proto) ||
            !supported(proto)) continue;
        /* BY_DRIVER without EXCLUSIVE leaves bound firmware devices alone. */
        if (open(device, &virtio_guid, &proto, image, device, BY_DRIVER)) continue;
        keyboard = (struct keyboard){
            .bs=bs, .device=device, .image=image, .bus=proto, .claimed=true
        };
        if (start(&keyboard) || !installer_keyboard_close()) break;
    }
    free_pool(devices);
    return keyboard.active;
}

/* Copy one bounded batch out of the shared ring before recycling its slots.
 * Use the descriptor index only. No pointer supplied by a device is followed. */
static bool collect(struct keyboard *k) {
    uint8_t *base = k->pages;
    volatile uint16_t *used = (void *)(base + PAGE_BYTES);
    volatile struct completion *done = (void *)(base + PAGE_BYTES + 4);
    volatile struct event *dma = (void *)(base + 4 * PAGE_BYTES);
    uint16_t end = used[1];
    unsigned n = (uint16_t)(end - k->seen);
    if (!n) return true;
    fence();
    if (n > k->count) return false;
    uint16_t ids[CAPACITY];
    uint64_t consumed = 0;
    for (unsigned i = 0; i < n; ++i) {
        unsigned slot = (k->seen + i) & (k->count - 1);
        uint32_t id = done[slot].id;
        if (id >= k->count || done[slot].bytes != sizeof *dma || (consumed & (1ULL << id)))
            return false;
        consumed |= 1ULL << id;
        ids[i] = (uint16_t)id;
        k->events[i] = dma[id];
    }
    volatile uint16_t *avail = (void *)(base + sizeof(struct descriptor) * k->count);
    for (unsigned i = 0; i < n; ++i)
        avail[2 + (k->posted++ & (k->count - 1))] = ids[i];
    fence();
    avail[1] = k->posted;
    fence();
    k->seen = end;
    k->first = 0;
    k->pending = n;
    return !k->bus->notify(k->bus, 0);
}

static bool translate(struct keyboard *k, struct event e, struct key *out) {
    /* Unrecognized presses and dropped events must invalidate a pending
     * confirmation rather than silently dropping an extra character. */
    *out = (struct key){0, 0xfffd};
    if (e.type == 0 && e.code == 3) { /* SYN_DROPPED */
        k->shifts = 0;
        k->caps = false;
        return true;
    }
    if (e.type != EV_KEY) return false;
    if (e.value > 2) return true;
    if (e.code == 42 || e.code == 54) {
        unsigned bit = e.code == 42 ? 1u : 2u;
        if (e.value) k->shifts |= bit;
        else k->shifts &= ~bit;
        return false;
    }
    if (e.value != 1) return false; /* releases and auto-repeat */
    if (e.code == 58) {
        k->caps = !k->caps;
        return false;
    }
    switch (e.code) {
    case 1: *out = (struct key){23, 0}; break;
    case 103: *out = (struct key){1, 0}; break;
    case 108: *out = (struct key){2, 0}; break;
    case 14: out->unicode = '\b'; break;
    case 28: case 96: out->unicode = '\r'; break;
    default: {
        char c;
        if (e.code >= 16 && e.code <= 25) c = "qwertyuiop"[e.code - 16];
        else if (e.code >= 30 && e.code <= 38) c = "asdfghjkl"[e.code - 30];
        else if (e.code >= 44 && e.code <= 50) c = "zxcvbnm"[e.code - 44];
        else break;
        out->unicode = ((k->shifts != 0) != k->caps) ? c - 'a' + 'A' : c;
        break;
    }
    }
    return true;
}
bool installer_keyboard_read(struct key *out) {
    struct keyboard *k = &keyboard;
    if (!out || !k->active) return false;
    if (!k->pending && !collect(k)) {
        installer_keyboard_close();
        *out = (struct key){0, 0xfffd};
        return true;
    }
    while (k->pending) {
        struct event e = k->events[k->first];
        k->events[k->first++] = (struct event){0};
        k->pending--;
        if (translate(k, e, out)) return true;
    }
    return false;
}
#endif
