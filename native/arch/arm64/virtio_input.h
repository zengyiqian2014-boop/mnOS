/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef MNOS_ARM_VIRTIO_INPUT_H
#define MNOS_ARM_VIRTIO_INPUT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Only the input device preposts buffers. A movement with both axes and
 * SYN_REPORT already consumes three of the eight slots used for block I/O. */
enum { ARM_IO_SLOTS = 8, ARM_INPUT_MAX = 64 };

struct arm_input_event {
    uint16_t type, code;
    int32_t value;
};

struct arm_input_slot {
    struct arm_input_event event;
    uint8_t padding[64 - sizeof(struct arm_input_event)];
};

/* EVENT_IDX is not negotiated. The first N entries of each contiguous ring
 * are shared, where N is the power of two programmed in QueueNum. */
struct arm_avail {
    uint16_t flags, index, ring[ARM_INPUT_MAX];
};
struct arm_used {
    uint16_t flags, index;
    struct {
        uint32_t id, length;
    } ring[ARM_INPUT_MAX];
};

static inline unsigned arm_input_capacity(uint32_t maximum) {
    unsigned n = ARM_INPUT_MAX;
    while (n > maximum)
        n >>= 1;
    return n >= ARM_IO_SLOTS ? n : 0;
}

/* Snapshot at most one ring per poll. Each available ID may occur only once
 * until we return it. Never use a completion as an address or publish a
 * partial batch. The caller synchronizes the used ring before this call. */
static inline int arm_input_read(const volatile struct arm_used *used,
                                 struct arm_avail *avail, unsigned size, uint16_t seen,
                                 const struct arm_input_slot *slots, struct arm_input_event *out,
                                 void (*sync)(uintptr_t, size_t)) {
    if (size < ARM_IO_SLOTS || size > ARM_INPUT_MAX || (size & (size - 1)))
        return -1;
    uint16_t count = (uint16_t)(used->index - seen);
    if (count > size)
        return -1;
    if (!count)
        return 0;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    uint64_t completed = 0;
    uint16_t ids[ARM_INPUT_MAX];
    for (unsigned i = 0; i < count; ++i) {
        unsigned at = (seen + i) & (size - 1);
        uint32_t id = used->ring[at].id;
        if (id >= size || used->ring[at].length != sizeof *out || (completed & (1ULL << id)))
            return -1;
        completed |= 1ULL << id;
        ids[i] = (uint16_t)id;
    }
    for (unsigned i = 0; i < count; ++i) {
        const struct arm_input_event *event = &slots[ids[i]].event;
        sync((uintptr_t)event, sizeof *event);
        out[i] = *event;
        avail->ring[(avail->index + i) & (size - 1)] = ids[i];
    }
    return count;
}

static inline int arm_pointer_axis(int position, int32_t sample, bool absolute, uint32_t extent) {
    if (extent < 2)
        return 0;
    int64_t last = extent - 1;
    int64_t next = absolute ? (int64_t)sample * last / 32767 : (int64_t)position + sample;
    return next <= 0 ? 0 : next >= last ? (int)last : (int)next;
}
#endif
