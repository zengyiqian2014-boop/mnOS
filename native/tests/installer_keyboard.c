/* SPDX-License-Identifier: GPL-3.0-or-later */
/* In-process transport and firmware fixtures. No device access. */
#include <assert.h>
#include <stdio.h>
#define MNOS_TEST_KEYBOARD 1
#include "../installer/keyboard.c"

static struct services bs;
static uint8_t image, device, map_cookie;
static void *handles[] = {&device};
static _Alignas(PAGE_BYTES) uint8_t pages[TOTAL];
static uint8_t state, selector;
static uint16_t selected, queue_limit = CAPACITY;
static unsigned claims, resets, mapped, allocated, releases, notifications;
static bool bound, mouse, map_shift, fail_reset, fail_notify;

static status features(void *v, uint64_t *out) {
    (void)v; *out = UINT64_MAX; return 0;
}
static status accept(void *v, uint64_t bits) {
    (void)v; assert(bits == (3ULL << 32)); return 0;
}
static status select_queue(void *v, uint16_t q) {
    (void)v; assert(q < 2); selected = q; return 0;
}
static status limit(void *v, uint16_t *n) {
    (void)v; *n = queue_limit; return 0;
}
static status resize(void *v, uint16_t n) {
    (void)v; assert(n && !(n & (n-1)) && n <= queue_limit); return 0;
}
static status address(void *v, struct ring_view *view, uint64_t offset) {
    (void)v;
    uint8_t *base = pages + selected * 2 * PAGE_BYTES;
    assert(mapped && !offset && view->base == base && view->descriptors == base);
    assert(view->used[0] == base + PAGE_BYTES);
    assert(view->available[0] == base + view->count * sizeof(struct descriptor));
    if (!selected) {
        struct descriptor *d = view->descriptors;
        for (unsigned i = 0; i < view->count; i++) {
            assert(d[i].address == (uintptr_t)pages + 4 * PAGE_BYTES + i * sizeof(struct event));
            assert(d[i].bytes == sizeof(struct event) && d[i].flags == 2);
        }
    }
    return 0;
}
static status notify(void *v, uint16_t q) {
    (void)v; assert(q == 0 && mapped && state == 15);
    notifications++; return fail_notify;
}
static status get_state(void *v, uint8_t *s) {
    (void)v; *s = state; return 0;
}
static status change(void *v, uint8_t s) {
    (void)v; assert(claims == 1);
    if (!s) {
        resets++;
        if (fail_reset) return ERROR;
    }
    state = s; return 0;
}
static status config_write(void *v, size_t off, size_t n, uint64_t value) {
    (void)v; assert(n == 1 && off <= 1);
    if (off == 0) selector = value;
    else assert(value == EV_KEY);
    return 0;
}
static status config_read(void *v, size_t off, size_t n, size_t len, void *out) {
    (void)v; assert(selector == CAP_BITS && n == 1 && len == 1);
    assert(off == 2 || (off >= 8 && off < 12));
    *(uint8_t *)out = off == 2 ? 64 : mouse ? 0 : 255;
    return 0;
}
static status allocate(void *v, size_t n, void **p) {
    (void)v; assert(n == PAGES && !allocated); allocated++;
    *p = pages; return 0;
}
static void release(void *v, size_t n, void *p) {
    (void)v; assert(allocated && !state && !mapped && n == PAGES && p == pages);
    for (unsigned i = 0; i < TOTAL; ++i) assert(pages[i] == 0);
    releases++; allocated--;
}
static status map(void *v, unsigned op, void *p, size_t *n, uint64_t *addr, void **cookie) {
    (void)v; assert(allocated && !mapped && p == pages && *n == TOTAL && op == COMMON);
    *cookie = &map_cookie; *addr = (uintptr_t)pages + (map_shift ? PAGE_BYTES : 0);
    mapped++; return 0;
}
static status unmap(void *v, void *cookie) {
    (void)v; assert(mapped && !state && cookie == &map_cookie); mapped--; return 0;
}
static struct transport bus = {
    0x01000000, INPUT, features, accept, address, select_queue, notify, NULL, NULL,
    limit, resize, get_state, change, config_write, config_read, allocate, release, map, unmap
};
bool efi_virtio_mmio(struct services *services, void *d) {
    return services == &bs && d == &device;
}
static status handle(void *d, const struct guid *id, void **out) {
    assert(d == &device && id == &virtio_guid); *out = &bus; return 0;
}
static status open_device(void *d, const struct guid *id, void **out, void *app, void *ctrl, unsigned mode) {
    assert(app == &image && ctrl == d && mode == BY_DRIVER && !claims);
    if (bound) return ERROR;
    claims++; return handle(d, id, out);
}
static status close_device(void *d, const struct guid *id, void *app, void *ctrl) {
    assert(!allocated && id == &virtio_guid && app == &image && ctrl == d && claims);
    claims--; return 0;
}
static status locate(unsigned by, const struct guid *id, void *r, size_t *n, void ***list) {
    assert(by == 2 && !r && id == &virtio_guid);
    *n = 1; *list = handles; return 0;
}
static status free_pool(void *p) { assert(p == handles); return 0; }
static uint16_t *used_index(void) { return (void *)(pages + PAGE_BYTES + 2); }
static void post(unsigned id, uint16_t type, uint16_t code, uint32_t value, uint32_t length) {
    assert(mapped && state == 15);
    struct completion *done = (void *)(pages + PAGE_BYTES + 4);
    struct event *dma = (void *)(pages + 4 * PAGE_BYTES);
    if (id < keyboard.count) dma[id] = (struct event){type,code,value};
    unsigned slot = (*used_index())++ & (keyboard.count-1);
    done[slot] = (struct completion){id, length};
}
static void press(unsigned code) {
    unsigned id = *used_index() & (keyboard.count-1);
    post(id, EV_KEY, code, 1, sizeof(struct event));
}
static void expect(uint16_t scan, uint16_t unicode) {
    struct key key = {0};
    assert(installer_keyboard_read(&key) && key.scan == scan && key.unicode == unicode);
}
static void idle(void) { struct key key; assert(!installer_keyboard_read(&key)); }
static void clean(void) {
    assert(!keyboard.active && !claims && !allocated && !mapped && !state && !selector);
}
int main(void) {
    bs.fn[6] = free_pool; bs.fn[16] = handle; bs.fn[32] = open_device;
    bs.fn[33] = close_device; bs.fn[36] = locate;
    bound = true; assert(!installer_keyboard_open(&bs, &image)); clean();
    bound = false; state = OK; assert(!installer_keyboard_open(&bs, &image) && state == OK);
    state = 0; mouse = true; assert(!installer_keyboard_open(&bs, &image)); clean();
    mouse = false; assert(!resets && !notifications);
    map_shift = true; assert(!installer_keyboard_open(&bs, &image)); clean();
    map_shift = false; queue_limit = 7; assert(!installer_keyboard_open(&bs, &image)); clean();
    queue_limit = 31; assert(installer_keyboard_open(&bs, &image) && keyboard.count == 16);
    idle(); assert(!installer_keyboard_open(&bs, &image));
    press(42); press(18); press(19); press(30); press(31); press(18); press(28);
    for (const char *p = "ERASE\r"; *p; p++) expect(0, *p);
    idle();
    post(7, EV_KEY, 42, 0, 8); press(38); press(58); press(38); press(14); press(1);
    expect(0, 'l'); expect(0, 'L'); expect(0, '\b'); expect(23, 0);
    post(13, EV_KEY, 28, 2, 8); idle();
    press(103); press(108); press(2); post(1, 0, 3, 0, 8);
    expect(1, 0); expect(2, 0); expect(0, 0xfffd); expect(0, 0xfffd);
    // Exercise all split-ring and 16-bit index wrap boundaries.
    for (unsigned i = 0; i < 65540; ++i) {
        press(18); expect(0, 'e');
    }
    assert((uint16_t)(keyboard.posted - keyboard.seen) == keyboard.count);
    unsigned before = releases;
    fail_reset = true;
    assert(!installer_keyboard_close() && mapped && allocated && claims && releases == before);
    idle(); fail_reset = false; assert(installer_keyboard_close()); clean();
    queue_limit = CAPACITY;
    for (unsigned fault = 0; fault < 5; ++fault) {
        assert(installer_keyboard_open(&bs, &image));
        press(28);
        if (fault == 0) post(0, EV_KEY, 0, 0, 8);
        if (fault == 1) post(UINT32_MAX, EV_KEY, 0, 0, 8);
        if (fault == 2) post(1, EV_KEY, 0, 0, 7);
        if (fault == 3) *used_index() = CAPACITY + 1;
        if (fault == 4) fail_notify = true;
        // Do not expose even the first Enter from a rejected batch.
        expect(0, 0xfffd); clean(); idle();
    }
    puts("INSTALLER KEYBOARD PASS device ownership, reset, mapping, input, wrap, bad completions");
    return 0;
}
