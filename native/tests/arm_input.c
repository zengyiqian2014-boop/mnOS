/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "../arch/arm64/virtio_input.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static struct arm_input_slot slots[ARM_INPUT_MAX];
static struct arm_input_event out[ARM_INPUT_MAX];
static struct arm_avail avail;
static struct arm_used used;
static unsigned copies;

static void sync_event(uintptr_t address, size_t bytes) {
    assert(bytes == sizeof(struct arm_input_event));
    assert(address >= (uintptr_t)slots && address < (uintptr_t)(slots + ARM_INPUT_MAX));
    assert((address - (uintptr_t)slots) % sizeof *slots == 0);
    ++copies;
}

static void drain(unsigned size, uint16_t seen, unsigned count) {
    memset(&used, 0, sizeof used);
    memset(&avail, 0, sizeof avail);
    avail.index = (uint16_t)(seen + size);
    used.index = (uint16_t)(seen + count);
    for (unsigned i = 0; i < count; ++i) {
        unsigned id = (size - 1 - i) ^ (size / 2);
        unsigned at = (seen + i) % size;
        used.ring[at].id = id;
        used.ring[at].length = sizeof *out;
        slots[id].event = (struct arm_input_event){2, 1, -(int32_t)(i + 1)};
    }
    copies = 0;
    int n = arm_input_read(&used, &avail, size, seen, slots, out, sync_event);
    assert(n == (int)count && copies == count);
    /* No descriptor is published until the whole report has been copied. */
    assert(avail.index == (uint16_t)(seen + size));
    for (unsigned i = 0; i < count; ++i) {
        unsigned at = (seen + i) % size;
        assert(avail.ring[at] == used.ring[at].id);
        slots[avail.ring[at]].event.value = 0;
        assert(out[i].type == 2 && out[i].code == 1 && out[i].value == -(int32_t)(i + 1));
    }
}

static void rejected(void) {
    struct arm_avail before = avail;
    copies = 0;
    assert(arm_input_read(&used, &avail, 64, 0, slots, out, sync_event) == -1);
    assert(!copies && !memcmp(&avail, &before, sizeof avail));
}

int main(void) {
    for (unsigned maximum = 0; maximum <= 256; ++maximum) {
        unsigned expected = maximum < 8 ? 0 : maximum < 16 ? 8 :
                            maximum < 32 ? 16 : maximum < 64 ? 32 : 64;
        assert(arm_input_capacity(maximum) == expected);
    }
    assert(arm_input_capacity(UINT32_MAX) == 64);
    const unsigned invalid[] = {0, 4, 7, 9, 63, 65, 128, UINT32_MAX};
    for (size_t i = 0; i < sizeof invalid / sizeof *invalid; ++i)
        assert(arm_input_read(&used, &avail, invalid[i], 0, slots, out, sync_event) == -1);
    for (unsigned n = 8; n <= 64; n *= 2) {
        for (unsigned length = 0; length <= n; ++length) {
            drain(n, 0, length);
            drain(n, (uint16_t)(65536 - n / 2), length);
            drain(n, UINT16_MAX, length);
        }
    }
    /* The 64-slot ring must retain a full pointer burst and both button edges. */
    memset(&avail, 0, sizeof avail);
    for (unsigned i = 0; i < 36; ++i) {
        used.ring[i].id = i;
        used.ring[i].length = sizeof *out;
        slots[i].event = (i & 1) ? (struct arm_input_event){0, 0, 0} :
                         i < 32 ? (struct arm_input_event){2, 1, -40} :
                                  (struct arm_input_event){1, 272, i == 32};
    }
    used.index = 36;
    assert(arm_input_read(&used, &avail, 64, 0, slots, out, sync_event) == 36);
    int y = 658;
    for (unsigned i = 0; i < 32; i += 2)
        y = arm_pointer_axis(y, out[i].value, false, 768);
    assert(y == 18 && out[32].value == 1 && !out[34].value);
    assert(arm_pointer_axis(1, INT32_MAX, false, 1024) == 1023);
    assert(arm_pointer_axis(900, INT32_MIN, false, 1024) == 0);
    assert(arm_pointer_axis(0, 32767, true, 1024) == 1023);
    assert(arm_pointer_axis(0, 16384, true, 1024) == 511);
    assert(arm_pointer_axis(0, -1, true, 1024) == 0);
    assert(arm_pointer_axis(900, 42, true, 0) == 0);

    used.index = 65;
    rejected();
    used.index = 2;
    used.ring[1].id = 0;
    rejected();
    used.ring[1].id = 64;
    rejected();
    used.ring[1].id = 1;
    used.ring[1].length = sizeof *out - 1;
    rejected();
    puts("ARM INPUT PASS: queue limits, counter wrap, ordered bursts, bounds and incomplete reports");
    return 0;
}
