/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef MNOS_HISTORY_H
#define MNOS_HISTORY_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define HISTORY_ROWS 512u
#define HISTORY_BYTES 240u
struct history {
    char lines[HISTORY_ROWS][HISTORY_BYTES];
    unsigned oldest, count, scroll;
    uint64_t written;
};

bool history_push(struct history *, const char *, size_t);
const char *history_line(const struct history *, unsigned);
void history_reveal(struct history *, uint64_t, unsigned);
void history_clear(struct history *);
#endif
