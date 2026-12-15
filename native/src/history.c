/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "history.h"
#include "auth.h"
#include <string.h>

/* The renderer wraps UTF-8 before insertion. Never split a code point here. */
bool history_push(struct history *h, const char *text, size_t bytes) {
    if (bytes >= HISTORY_BYTES) return false;
    unsigned index = (h->oldest + h->count) % HISTORY_ROWS;
    if (h->count == HISTORY_ROWS) {
        /* Overwrite only the oldest row, including the previous string tail. */
        auth_wipe(h->lines[index], HISTORY_BYTES);
        h->oldest = (h->oldest + 1) % HISTORY_ROWS;
    } else {
        ++h->count;
    }
    memcpy(h->lines[index], text, bytes);
    h->lines[index][bytes] = 0;
    ++h->written;
    h->scroll = 0;
    return true;
}

const char *history_line(const struct history *h, unsigned index) {
    if (index >= h->count) return "";
    return h->lines[(h->oldest + index) % HISTORY_ROWS];
}

void history_reveal(struct history *h, uint64_t before, unsigned rows) {
    /* count saturates, so use the append counter to find the current manual. */
    uint64_t added = h->written - before;
    unsigned visible = added > h->count ? h->count : (unsigned)added;
    h->scroll = visible > rows ? visible - rows : 0;
}

void history_clear(struct history *h) {
    auth_wipe(h, sizeof *h);
}
