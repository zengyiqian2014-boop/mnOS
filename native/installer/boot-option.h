/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef MNOS_BOOT_OPTION_H
#define MNOS_BOOT_OPTION_H
#include "disk_layout.h"
#include "storage.h"
/* Only after the requested disk installation has passed all readback checks. */
bool boot_option_first(void *runtime, const struct target *, const struct disk_boot_plan *,
                       const uint8_t esp_guid[16], bool arm64);
#endif
