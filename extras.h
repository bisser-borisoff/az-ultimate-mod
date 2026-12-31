/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef NS_EXTRAS_H
#define NS_EXTRAS_H
#include <stdint.h>
#include "azmod-mod.h"
enum {
    NS_FPS_WAVE = 1u << 0, NS_FPS_UI = 1u << 1, NS_PLAYLIST_EDIT = 1u << 2,
    NS_THEMES = 1u << 3, NS_OVERLAYS = 1u << 4, NS_PHASE_METER = 1u << 5, NS_COMPACT_INFO = 1u << 6
};
typedef struct { int handle[7]; int64_t next; unsigned on; } ns_extras;
/* UI thread. Share one zero-initialized cache, first call from init.
 * Missing SDK services or keys supply no bits. Time is monotonic ns. */
static inline unsigned ns_extras_on(ns_extras *e, const az_core_v1 *core, int64_t now)
{
    static const char *const keys[] = { "fps60-waveforms", "fps60-ui", "playlist-editing",
        "themes", "overlays", "phase-meter", "compact-track-info" };
    if (now < e->next) return e->on;
    if (!AZ_HAS(core, row_lookup) || !AZ_HAS(core, row_value)) return 0;
    e->on = 0;
    for (unsigned i = 0; i < sizeof keys / sizeof keys[0]; i++) {
        if (!e->next) e->handle[i] = core->row_lookup(keys[i]);
        if (e->handle[i] >= 0 && core->row_value(e->handle[i]) == 1) e->on |= 1u << i;
    }
    e->next = now + 1000000000LL;
    return e->on;
}
#endif
