/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef PILOT_LIVE_H
#define PILOT_LIVE_H
#include "direct.h"
#include "grid.h"
/* Same object and sample/ms consistency check as prog/stage_map.h.
 * Confirm the LoadState owner both before and after the observation. */
static inline int grid_live(us_read_fn rd, void *ctx, uintptr_t ls, uintptr_t *object, int *out)
{
    uint32_t state;
    if (!ls || !dm_is(rd, ctx, ls, 0x318ec68) || !dm_u32(rd, ctx, ls+0xe8, &state) || state != 4) return 0;
    uintptr_t bg = dm_ptr(rd,ctx,ls+0x180);
    int32_t at[3];
    if (!bg || !dm_is(rd,ctx,bg,0x2a9cfa8) || rd(ctx,bg+0x30,at,sizeof at) ||
        dm_ptr(rd,ctx,ls+0x180) != bg || !dm_u32(rd,ctx,ls+0xe8,&state) || state != 4) return 0;
    if ((at[0] == -1 && at[2] == -1) || at[2] < -PILOT_GRID_LIMIT || at[2] > PILOT_GRID_LIMIT ||
        fabs(at[0]/44.1-at[2]) > 1.5) return 0;
    *object = bg;
    *out = at[2];
    return 1;
}
#endif
