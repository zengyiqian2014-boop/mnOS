/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef MNOS_ARM64_FIRMWARE_CLOCK_H
#define MNOS_ARM64_FIRMWARE_CLOCK_H

#include <stdbool.h>
#include <stdint.h>

/* EFI GetTime is only available before ExitBootServices on this path. Pair
 * its UTC value with the system counter at handoff. A late timer interrupt
 * loses scheduler ticks, but must not make an authenticator run slow. */
struct arm_firmware_clock {
    uint64_t utc, counter, frequency;
};

static inline bool arm_firmware_time(const struct arm_firmware_clock *start,
                                     uint64_t counter, uint64_t frequency, uint64_t *utc) {
    const uint64_t last = 253402300799ULL; /* End of year 9999, as in factor_check. */
    if (start->utc < 1577836800ULL || start->utc > last ||
        frequency < 1000 || frequency > UINT32_MAX || frequency != start->frequency ||
        counter < start->counter)
        return false;

    /* Subtract in counter units before division. This also works when the
     * frequency isn't a multiple of 1 kHz, without rounding a tick period. */
    uint64_t elapsed = (counter - start->counter) / frequency;
    if (elapsed > last - start->utc)
        return false;
    *utc = start->utc + elapsed;
    return true;
}
#endif
