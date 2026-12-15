/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef MNOS_LINUX_GUEST_H
#define MNOS_LINUX_GUEST_H
#include <stdbool.h>
#include <stdint.h>
struct mnfs;
bool linux_guest_command(const char *, void (*)(const char *));
bool linux_guest_open(const char *app, void (*)(const char *));
/* Presence of the linked kernel, device tree and filesystem only. The
 * guest stays off until a signed-in user explicitly consents. */
bool linux_guest_available(void);
bool linux_guest_enabled(void);
bool linux_guest_prompting(void);
bool linux_guest_shutdown_pending(void);
/* Read-only guard for a normalized volume-local path. Includes ancestors of
 * the active data image; paused/shutting-down guests still own their disk. */
bool linux_guest_storage_busy(const struct mnfs *,const char *local_path);
const char *linux_guest_requested_app(void);
bool linux_guest_confirm(bool enable, void (*)(const char *));
void linux_guest_tick(void);
void linux_guest_key(unsigned char);
void linux_guest_clear(void);
const char *linux_guest_status(void);
const char *linux_guest_line(unsigned);
unsigned linux_guest_lines(void);
uint64_t linux_guest_instructions(void);
bool linux_guest_graphical(void);
bool linux_guest_pixels(unsigned row,uint32_t *pixels,unsigned width);
void linux_guest_pointer(unsigned x,unsigned y,bool pressed);
#endif
