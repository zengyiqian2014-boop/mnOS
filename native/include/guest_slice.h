/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef MNOS_GUEST_SLICE_H
#define MNOS_GUEST_SLICE_H
#include <stdint.h>

/* One desktop tick is 10 ms. Slow interpreters keep the original 100k
 * instruction allowance with a 32 ms guard. If the host finishes early,
 * use up to half a tick total, leaving time for native tasks and input.
 * An instruction limit is still needed when a clock stalls. The timer
 * is sampled between batches, never partway through a device request. */
static inline unsigned guest_slice_batch(unsigned used, uint64_t elapsed_ms) {
    unsigned limit = used < 100000u ? 100000u : 500000u;
    if (used >= limit || elapsed_ms >= (used < 100000u ? 32u : 5u))
        return 0;
    unsigned left = limit - used;
    return left < 1024u ? left : 1024u;
}
#endif
