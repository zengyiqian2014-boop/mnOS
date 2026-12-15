/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef MNOS_ENTROPY_H
#define MNOS_ENTROPY_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Reject two obvious device failure patterns. Passing this sanity check
 * cannot establish the quality or trustworthiness of the entropy source. */
static inline bool entropy_sample_valid(const uint8_t *p, size_t n) {
    if (n < 8) return false;
    unsigned varied = 0, different_words = 0;
    for (size_t i = 1; i < n; ++i) {
        varied |= p[i] ^ p[0];
        different_words |= p[i] ^ p[i % 8];
    }
    return varied && (n < 16 || different_words);
}
#endif
