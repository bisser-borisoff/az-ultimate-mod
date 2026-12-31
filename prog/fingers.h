/* SPDX-License-Identifier: GPL-3.0-only
 * A finger that the mod holds, as the program sees it (shared.h: finger, landed), and the small waves of our cards that listen to one (LINK CUE, press.c: hear()).
 * Plain arithmetic, for the tests too. */
#ifndef NS_FINGERS_H
#define NS_FINGERS_H
#include "../shared.h"
#include "cards.h"
typedef struct { int n, down, x, y; } fg_now; /* n: which landing */
static inline fg_now fg_of(uint64_t w) { return (fg_now){ (int)(w >> 32 & 0xffff), (int)(w >> 31 & 1), (int)(w & 0xfff), (int)(w >> 12 & 0xfff) }; }
static inline fg_now fg_get(const ns_shared *S) { return fg_of(__atomic_load_n(&S->finger, __ATOMIC_ACQUIRE)); }
/* a card's small wave with its vocals and phrases, under the hot cues' letters: x0 and wide as it is drawn (cards.c: map(), map4()), y0 up to y1. A finger 10 px beside its ends counts as
 * the end. On 4 DECK down to the card's edge: 56 px, for the wave itself has only 35 */
typedef struct { int x0, wide, y0, y1; } fg_wave;
#define FG_BESIDE 10
static inline fg_wave fg_wave_of(int four, int at) /* four: the small cards, those of 4 DECK and 2/4 DECK, at: the deck; else at: the side */
{
    return four ? (fg_wave){ NS4_CARD_X[at] + 50, 426, NS4_CARD_Y[at] + 74, NS4_CARD_Y[at] + NS4_CARD_H - 1 } : (fg_wave){ (at ? CD_X1 : CD_X0) + 18, CD_MAPW, CD_Y + 236, CD_Y + 349 };
}
/* INFO's wave over BROWSE (info.c: IB_WAVE_TOP; browse.h: BR_IBX), with its phrases; the letters above it are not */
#define HEAR_LIST 4 /* in the place of a deck: the chosen row of the list */
static const fg_wave FG_INFO = { 740, 508, 503, 636 };
static inline int fg_on_info(int x, int y) { return x >= FG_INFO.x0 - FG_BESIDE && x < FG_INFO.x0 + FG_INFO.wide + FG_BESIDE && y >= FG_INFO.y0 && y < FG_INFO.y1; }
/* whose small wave lies there, by what our picture shows; -1 nobody's */
static inline int fg_hit(const ns_shared *S, int four, int x, int y)
{
    if (y >= NS4_CARD_Y[2] - 5 && __atomic_load_n(&S->sheet, __ATOMIC_ACQUIRE) == 2) return -1; /* GRID ADJUST lies there */
    for (int i = 0; i < (four ? 4 : 2); i++) {
        const fg_wave w = fg_wave_of(four, i);
        const int d = four ? i : __atomic_load_n(&S->shown[i], __ATOMIC_ACQUIRE);
        if (x >= w.x0 - FG_BESIDE && x < w.x0 + w.wide + FG_BESIDE && y >= w.y0 && y < w.y1) return d >= 0 && d < 4 ? d : -1;
    }
    return -1;
}
static inline int fg_deck(const ns_shared *S, int x, int y) { return fg_hit(S, ns_small(__atomic_load_n(&S->decks, __ATOMIC_ACQUIRE)), x, y); }
/* ... and by the picture id (shared.h), also when another layout or side is on its way */
static inline int fg_at(uint64_t id, int x, int y)
{
    const int small = ns_small(ns_decks(id));
    for (int i = 0; i < (small ? 4 : 2); i++) {
        const fg_wave w = fg_wave_of(small, i);
        if (x >= w.x0 - FG_BESIDE && x < w.x0 + w.wide + FG_BESIDE && y >= w.y0 && y < w.y1) return small ? i : ns_side(id, i);
    }
    return -1;
}
/* whose places lie there: a deck's card, or its lane with its key on 4 DECK. 2/4 DECK's pads are the side's */
static inline int fg_whose(uint64_t id, int x, int y)
{
    const int decks = ns_decks(id), side = x >= NS_W / 2;
    const ns_geo *g = &NS_GEO[1 + (decks == 4)];
    if (y < g->y + g->h) {
        int lane = 0;
        while (lane + 1 < g->lanes && y >= g->y + g->ly[lane + 1]) lane++;
        return decks == 4 ? ns_lanes((id >> 4 & 7) == 5)[lane] : ns_side(id, lane);
    }
    return ns_small(decks) && y >= NS4_CARD_Y[0] - 5 ? side + 2 * (y >= NS4_CARD_Y[2] - 5) : ns_side(id, side);
}
/* After the controls have had their turn. Require both the card and the
 * overlying picture to have been clear at landing and still current. */
static inline int fg_bpm_tap(ns_shared *s, ns_contact c)
{
    const int d = ns_kind(c.id) - NS_WAVE;
    if ((unsigned)d >= 4 || !ns_tap_pic(c.word) || !ns_has(c.id, NS_BPM_READY) || ns_has(c.id, NS_CTL)) return 0;
    const int small = ns_small(ns_decks(c.id));
    const cd_rect r = small ? CD4_BPM_BOX : CD_BPM_BOX;
    const int x = ns_tap_x(c.word) - (small ? NS4_CARD_X[d] : (d & 1) ? CD_X1 : CD_X0);
    const int y = ns_tap_y(c.word) - (small ? NS4_CARD_Y[d] : CD_Y);
    if (x < r.x || x >= r.x + r.w || y < r.y || y >= r.y + r.h) return 0;
    const uint64_t gl = ns_face(s, NS_GL);
    if (ns_has(gl, NS_CTL | NS_INFO | NS_BOX | NS_SLIDE) ||
        __atomic_load_n(&s->info_open, __ATOMIC_ACQUIRE) || __atomic_load_n(&s->sheet, __ATOMIC_ACQUIRE) ||
        !ns_seen(s, gl, c.at) || !ns_seen(s, c.id, c.at)) return 0;
    __atomic_fetch_add(&s->bpm_taps, 1, __ATOMIC_RELEASE);
    return 1;
}
/* The landing owns the decision. Bits 24..26: deck + 1, zero for all
 * other fingers (including an older mod); HEAR_LIST + 1: INFO's wave over BROWSE. Bit 27: the small cards (4 DECK and 2/4 DECK) were what it hit. */
static inline uint64_t fg_land_info(unsigned n, int x, int y) { return ns_finger(n, 1, x, y) | (uint64_t)(HEAR_LIST + 1) << 24; }
static inline uint64_t fg_land(const ns_shared *s, unsigned n, int x, int y)
{
    const int four = ns_small(__atomic_load_n(&s->decks, __ATOMIC_ACQUIRE));
    const int d = __atomic_load_n(&s->whole, __ATOMIC_ACQUIRE) == 1 ? fg_hit(s, four, x, y) : -1;
    return ns_finger(n, 1, x, y) | (d < 0 || !ns_overview(s, d) ? 0 : (uint64_t)(d + 1 + 8 * four) << 24);
}
/* the place in the track, 0..1, that x means on deck d's small wave; -1: our picture does not show it */
static inline double fg_place(const ns_shared *S, int d, int x)
{
    if (d == HEAR_LIST) { const double q = (double)(x - FG_INFO.x0) / FG_INFO.wide; return q < 0 ? 0 : q > 1 ? 1 : q; }
    const int four = ns_small(__atomic_load_n(&S->decks, __ATOMIC_ACQUIRE));
    if (!four && __atomic_load_n(&S->shown[d & 1], __ATOMIC_ACQUIRE) != d) return -1;
    const fg_wave w = fg_wave_of(four, four ? d : d & 1);
    const double p = (double)(x - w.x0) / w.wide;
    return p < 0 ? 0 : p > 1 ? 1 : p;
}
#endif
