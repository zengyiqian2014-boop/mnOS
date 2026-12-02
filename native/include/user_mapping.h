/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef MNOS_USER_MAPPING_H
#define MNOS_USER_MAPPING_H
#include "kernel.h"
/* One private leaf table; callers own all mapped pages. Validate everything
 * before allocating tables or granting any user permissions. */
static inline bool user_mappings_valid(const struct user_mapping *m, unsigned n) {
    if (!m || !n || n > 128) return false;
    for (unsigned i = 0; i < n; ++i) {
        if (!m[i].physical || (m[i].physical & (PAGE - 1)) ||
            (m[i].address & (PAGE - 1)) || m[i].address < USER_BASE ||
            m[i].address - USER_BASE >= 2 * 1024 * 1024 ||
            (m[i].flags != 4 && m[i].flags != 5 && m[i].flags != 6)) return false;
        for (unsigned j = 0; j < i; ++j)
            if (m[i].address == m[j].address || m[i].physical == m[j].physical) return false;
    }
    return true;
}
#endif
