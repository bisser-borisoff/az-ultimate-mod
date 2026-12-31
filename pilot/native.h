/* SPDX-License-Identifier: GPL-3.0-only */
#include "track.h"
#include "shared.h"
/* Reader only. 0 verified, -1 unresolved, -2 bad grid, -3 no phrases,
 * -4 outside the inline grid (cannot accept a shorter wave fallback). */
int pilot_read(const char *base, const ns_order *p, track_data *td, int *usb, int (*cancel)(void));
