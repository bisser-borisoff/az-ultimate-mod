/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef NS_PLAYLIST_HOLD_H
#define NS_PLAYLIST_HOLD_H
#include <stdint.h>
typedef struct { int64_t press, until; int stock; } ns_playlist_hold;
/* ms, on the UI thread. The raw mixer word keeps the most recent knob
 * press time even after release. A tap or BACK can fit between ticks. */
static inline int playlist_hold(ns_playlist_hold *h, int64_t now, int browse, int enabled, int match,
                                int64_t press, int down, int64_t back)
{
    /* The core's g_drag_on and drag_target are private. Its strip can
     * lose priority or time out, so give way just before the 500 ms
     * long press, including a possible grab the core ultimately refuses.
     * Release of the original press is NOT the end. On a drop allow the
     * library deadline (2500 ms) and the core's 2 s list catch-up. */
    if (!browse) { *h = (ns_playlist_hold){0}; return 0; }
    if (h->stock && (back > h->press || press > h->press)) {
        /* A drop wins over a simultaneous BACK. That press is swallowed
         * until release, even if it is itself a long press. */
        const int drop = press > h->press;
        h->until = now + (drop ? 4500 : 100);
        if (drop) h->press = press;
        h->stock = 0;
    }
    if (!h->stock && enabled && match && down && press > h->press && press > back && now - press >= 450)
        h->stock = 1, h->press = press;
    return h->stock || now < h->until;
}
#endif
