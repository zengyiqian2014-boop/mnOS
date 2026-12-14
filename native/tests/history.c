/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "history.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    static struct history h;
    char line[HISTORY_BYTES];
    memset(line, 'X', sizeof line);
    assert(!history_push(&h, line, sizeof line) && h.count == 0);
    assert(history_push(&h, line, sizeof line - 1));
    for (unsigned i = 1; i < HISTORY_ROWS; ++i) {
        int bytes = snprintf(line, sizeof line, "row %u", i);
        assert(history_push(&h, line, (size_t)bytes));
    }
    const char *second = history_line(&h, 1);
    assert(history_push(&h, "新", strlen("新")));
    assert(history_line(&h, 0) == second && !strcmp(second, "row 1"));
    assert(!strcmp(history_line(&h, HISTORY_ROWS - 1), "新"));
    assert(!strcmp(history_line(&h, HISTORY_ROWS), ""));
    for (unsigned i = strlen("新"); i < HISTORY_BYTES; ++i) assert(!h.lines[0][i]);
    uint64_t before = h.written;
    for (unsigned i = 0; i < 90; ++i) assert(history_push(&h, "help", 4));
    history_reveal(&h, before, 16);
    assert(h.scroll == 74);
    for (unsigned i = 0; i < HISTORY_ROWS * 5; ++i) {
        int bytes = snprintf(line, sizeof line, "%u", i);
        assert(history_push(&h, line, (size_t)bytes));
    }
    assert(!h.scroll);
    for (unsigned i = 0; i < HISTORY_ROWS; ++i) {
        snprintf(line, sizeof line, "%u", HISTORY_ROWS * 4 + i);
        assert(!strcmp(history_line(&h, i), line));
    }
    history_reveal(&h, before, 20);
    assert(h.scroll == HISTORY_ROWS - 20);
    history_clear(&h);
    for (size_t i = 0; i < sizeof h; ++i) assert(!((const unsigned char *)&h)[i]);
    puts("HISTORY PASS: constant-time eviction, UTF-8, wrapped manuals and complete erasure");
}
