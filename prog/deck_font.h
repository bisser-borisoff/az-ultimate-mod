/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef NS_DECK_FONT_H
#define NS_DECK_FONT_H
#include <stddef.h>
#include "title_index.h"
#include "title_text.h"
/* The four CPU painters have the same baseline and coverage convention.
 * A nonnegative offset is in that painter's immutable Inter table. */
typedef struct { unsigned cp; int off; unsigned short w, h; float dx, dy, adv; } ns_glyph;
#define NS_MASK_SIDE 32
typedef struct { ns_glyph glyph; unsigned char mask[NS_MASK_SIDE * NS_MASK_SIDE]; } ns_bitmap;
static inline float ns_advance(const ns_glyph *g, float tracking)
{
    return g->adv ? g->adv + tracking : 0;
}

/* One cell, a one-pixel outline in the painter's ink at 70% coverage.
 * The ordinary mask path handles clipping, selection and dark text. */
static inline void ns_box_mask(ns_bitmap *out, unsigned cp, int px)
{
    const int side = px < 6 ? 3 : px * 9 / 16;
    const int height = px < 6 ? 4 : px * 11 / 16;
    out->glyph = (ns_glyph){cp, -2, side, height, 2, -height, side + 4};
    for (int y = 0; y < height; y++) {
        unsigned char *p = out->mask + y * side;
        memset(p, y == 0 || y == height-1 ? 180 : 0, side);
        p[0] = p[side-1] = 180;
    }
}
/* Also used by isolated labels and while the list's font hold runs. */
static inline const ns_glyph *ns_standin(unsigned cp, int px)
{
    static __thread ns_bitmap local;
    ns_box_mask(&local, cp, px > NS_MASK_SIDE ? NS_MASK_SIDE : px);
    return &local.glyph;
}

#ifdef NS_DECK_FONT
/* Worker threads only. Result lasts until the next miss in Inter on this
 * thread. The caller consumes each mask before advancing to the next. */
const ns_glyph *deck_glyph(unsigned cp, int px);
#else
/* Standalone painters built without the runtime font provider. */
static inline const ns_glyph *deck_glyph(unsigned cp, int px)
{
    return title_letter(cp) ? NULL : ns_standin(cp, px);
}
#endif
/* The immutable face always wins. The short faces are fixed UI strings
 * and digits. Only the wide faces are used for names and messages. */
static inline const ns_glyph *ns_find(const ns_glyph *table, unsigned n, unsigned cp, int px)
{
    if (cp-32<95 && cp-32<n && table[cp-32].cp==cp) return &table[cp-32];
    static const ns_glyph zero = {0};
    if (title_zero(cp)) return &zero;
    if (cp-0xa0 < 0x530-0xa0) {
        const unsigned i=ns_wide_index[cp-0xa0];
        if (i<n && table[i].cp==cp) return &table[i];
    }
    unsigned a=0, b=n;
    if (n && cp>table[n-1].cp) b=0;
    while (a<b) {
        const unsigned m=(a+b)/2;
        if (table[m].cp==cp) return &table[m];
        if (table[m].cp<cp) a=m+1; else b=m;
    }
    return n>256 ? deck_glyph(cp,px) : NULL;
}
static inline const unsigned char *glyph_bits(const ns_glyph *g, const unsigned char *bits)
{
    return g->off >= 0 ? bits + g->off : ((const ns_bitmap *)g)->mask;
}
#endif
