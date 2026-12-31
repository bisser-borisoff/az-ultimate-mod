/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef PILOT_BINDING_H
#define PILOT_BINDING_H
#include "direct.h"
#include "deckjump.h"
#include "deckstart.h"
#include "hotcue.h"

typedef struct { uintptr_t unit, jump, play, cue; } pilot_binding;

/* 0 while EP147 is still constructing the players. -1 is a disagreement:
 * never replace any one of the twelve pointers on the fly. No global
 * search. The old validator gets the player address, no deck number. */
static int pilot_bind(us_read_fn rd, void *ctx, const uintptr_t units[4], pilot_binding b[4])
{
    for (int d = 0; d < 4; d++) {
        uintptr_t u = units[d], set = dm_ptr(rd, ctx, u + FW_UNIT_SET);
        if (!set || !dm_is(rd, ctx, u, FW_UNIT_VT)) return 0;
        b[d] = (pilot_binding){ u, dm_ptr(rd, ctx, set + FW_SET_FACADE),
            dm_ptr(rd, ctx, set + FW_SET_PLAYPAUSE), dm_ptr(rd, ctx, set + FW_SET_CUECTL) };
        if (!b[d].jump || !b[d].play || !b[d].cue) return 0;
        uintptr_t j = 0, p = 0, c = 0;
        if (us_check_unit(rd, ctx, u, &j, &p, 1, &c, 1) != d ||
            j != b[d].jump || p != b[d].play || c != b[d].cue) return -1;
        for (int i = 0; i < d; i++)
            if (j == b[i].jump || p == b[i].play || c == b[i].cue) return -1;
    }
    return 1;
}
#endif
