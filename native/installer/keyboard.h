/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef MNOS_INSTALLER_KEYBOARD_H
#define MNOS_INSTALLER_KEYBOARD_H
#include "efi.h"
#if defined(__aarch64__) || defined(MNOS_TEST_KEYBOARD)
bool installer_keyboard_open(struct services *, void *image);
bool installer_keyboard_read(struct key *);
bool installer_keyboard_close(void);
#else
static inline bool installer_keyboard_open(struct services *bs, void *image) {
    (void)bs; (void)image; return false;
}
static inline bool installer_keyboard_read(struct key *key) { (void)key; return false; }
static inline bool installer_keyboard_close(void) { return true; }
#endif
#endif
