/* SPDX-License-Identifier: GPL-3.0-only
 * LINK CUE preview of one deck: what the looks at EP147's memory (heard_map.h) mean for our picture. Plain data, no clock of its own, for the tests.
 *  - the flag comes first and the place 10 to 60 ms later: until then the old place stands there, and is not shown as the new one (should no new one come, after HS_SAME it is it);
 *  - what the finger left behind stays, as on the stock screen, until the deck has come to it;
 *  - a look that fails is no look; the reader of the word lets it go after HS_OLD_NS. */
#ifndef NS_HEARDSM_H
#define NS_HEARDSM_H
#include <stdint.h>
#include "heard_map.h"
#include "msgrun.h"
#define HS_SAME_NS 120000000LL
#define HS_OLD_NS  200000000LL
typedef struct { int was, shows; uint32_t n; int64_t ms, since; } heard_sm;
static inline uint64_t hs_step(heard_sm *s, int64_t now, const hm_deck *d)
{
    if (!d->on) s->was = s->shows = 0;
    else if (!s->was) s->was = 1, s->shows = 0, s->since = now;
    if (d->on && !s->shows && d->there && (d->n != s->n || d->ms != s->ms || now - s->since >= HS_SAME_NS)) s->shows = 1;
    if (!d->on || s->shows) s->n = d->n, s->ms = d->ms;
    if (!d->there || !(s->shows || d->alive)) return 0;
    return HS_MARK | (s->shows ? HS_ON : 0) | (uint64_t)(d->ms & 0x7fffffff) << 31 | (uint64_t)(d->len & 0x7fffffff);
}
/* The old mark can outlive a load, even onto another track of the same
 * length. Wait for release or a fresh cue number on the new track. */
typedef struct { heard_sm sm; uint32_t track, cue; int held; } hs_binding;
static inline uint64_t hs_bound(hs_binding *b, uint32_t track, int64_t now, const hm_deck *d)
{
    if (b->track != track)
        *b = (hs_binding){ .track = track, .held = d->alive || d->on, .cue = d->n };
    if (b->held && (d->alive || d->on) && d->n == b->cue) return 0;
    b->held = 0;
    return hs_step(&b->sm, now, d);
}
#endif
