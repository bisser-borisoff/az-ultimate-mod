/* SPDX-License-Identifier: GPL-3.0-only
 * Which word on the BEAT FX tab: what the program reads in EP147's memory (fx_map.h), or what the mod's filter on the mixer's frames told (shared.h: fx, fx_n).
 *
 * The core switches a filter off until the deck restarts when it was slow eight times in all; then the mod's word stands still for ever and does not say so
 * (b.sr's deck, 2026-12-27: after 50 minutes the tab no longer followed). So:
 *   the memory's word goes first, while it was read less than FXS_OLD ago;
 *   the filter's goes when the memory's is not known, and only while its frames come. Neither: nothing is shown, never an old value;
 *   they differ although frames keep coming (the core kept something from EP147, or our map is wrong): the filter's, as it always was, as long as they come. A filter
 *   that was switched off is told from that by its count: what moved the memory was a frame, and a filter that lives has counted it. */
#ifndef NS_FX_SRC_H
#define NS_FX_SRC_H
#include <stdint.h>
#define FXS_OLD   2000000000LL
#define FXS_APART 100000000LL
#define FXS_NEWER 4            /* frames that came while they differed */
/* what the label is made from; the rest of 0x54 only the frame has */
#define FXS_SHOWN (~0x7full & ~(0xfull << 8))
typedef struct { uint32_t n, apart_n; int64_t moved, apart; int doubt; } fxs;
enum { FXS_NOTHING, FXS_MEMORY, FXS_FILTER, FXS_DOUBT };
/* mem: 0 not known, read_ns: when it was last read; filt, n: the mod's. An older mod does not count its frames (n 0): its word is all there is without the memory */
static inline uint64_t fxs_pick(fxs *s, int64_t now, uint64_t mem, int64_t read_ns, uint64_t filt, uint32_t n, int *from)
{
    if (n != s->n) s->n = n, s->moved = now;
    const int f = filt && (!n || now - s->moved < FXS_OLD), m = mem && now - read_ns < FXS_OLD;
    if (!m || !f || !n || !((mem ^ filt) & FXS_SHOWN)) {
        s->apart = 0, s->doubt = 0;
        *from = m ? FXS_MEMORY : f ? FXS_FILTER : FXS_NOTHING;
        return m ? mem : f ? filt : 0;
    }
    if (!s->apart) s->apart = now, s->apart_n = n;
    if (now - s->apart >= FXS_APART && n - s->apart_n >= FXS_NEWER) s->doubt = 1;
    *from = s->doubt ? FXS_DOUBT : FXS_MEMORY;
    return s->doubt ? filt : mem;
}
#endif
