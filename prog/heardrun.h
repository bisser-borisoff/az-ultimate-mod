/* SPDX-License-Identifier: GPL-3.0-only
 * The looks at the stock overview waveforms (heard_map.h), in the thread of msgrun.c, 60 a second while WAVEFORM is on the screen: what a finger listens to
 * there; for way A (HR_THROUGH) also where it may go through our window (shared.h: box). EP147's memory is only read. */
#ifndef NS_HEARDRUN_H
#define NS_HEARDRUN_H
#include "heardsm.h"
#include "msgrun.h"
#include <stdatomic.h>
#include <string.h>
#include "cards.h"
static _Atomic uint64_t g_hr_word[4];
static _Atomic uint32_t g_hr_track[4];
static _Atomic(ns_shared *) g_hr_page;
static _Atomic int64_t g_hr_at;      /* when they were last read */
static _Atomic int g_hr_mode;
void hr_opt(int mode) { atomic_store_explicit(&g_hr_mode, mode, memory_order_relaxed); }
int hr_mode(void) { return atomic_load_explicit(&g_hr_mode, memory_order_relaxed); }
/* the part of the card in which a finger is given on: the small wave with its vocals and phrases */
#define HR_X0 6
#define HR_X1 (CD_W - 6)
#define HR_Y0 236
#define HR_Y1 (CD_H - 1)
#define HR_OFF 12 /* so far the stock wave may lie beside ours: 5 on the left, 4 on the right */
static uint64_t hr_box(const hm_box *b, unsigned how)
{
    const int side = b->x >= 640, X = side ? CD_X1 : CD_X0, off = b->x0 - (X + 18);
    /* the stock wave must be ours in size and place, or the finger would mean another place than the one it is on: 2/4 DECK has small ones there */
    if (b->deck < 0 || (b->deck & 1) != side || b->wave != CD_MAPW || off < -HR_OFF || off > HR_OFF) return 0;
    const int x0 = b->x > X + HR_X0 ? b->x : X + HR_X0, y0 = b->y > CD_Y + HR_Y0 ? b->y : CD_Y + HR_Y0;
    const int x1 = b->x + b->w < X + HR_X1 ? b->x + b->w : X + HR_X1, y1 = b->y + b->h < CD_Y + HR_Y1 ? b->y + b->h : CD_Y + HR_Y1;
    return x1 - x0 < 100 || y1 - y0 < 20 ? 0 : ns_box(b->deck, x0, y0, x1, y1, how);
}
/* view: the WaveformView; 0: none can be read just now (a load): no finger passes, and what was known holds for HS_OLD_NS; away: another view is there: all of it is over.
 * clear: no message of the stock program lies over it */
static void hr_look(ns_shared *S, ea view, int away, int clear, void (*say)(const char *f, ...))
{
    static hm_at at;
    static hs_binding sm[4];
    static int64_t sought;
    static int lines;
    static uint64_t told[2];
    uint64_t box[2] = { 0, 0 };
    if (away) {
        for (int i = 0; i < 4; i++) sm[i].sm = (heard_sm){ 0 };
        atomic_store_explicit(&g_hr_at, 0, memory_order_release);
    }
    if (!view || away) { told[0] = told[1] = 0; __atomic_store_n(&S->box_at, 0, __ATOMIC_RELEASE); return; }
    hm_deck d[4];
    uint32_t track[4];
    for (int i = 0; i < 4; i++) track[i] = __atomic_load_n(&S->load[i].wave, __ATOMIC_ACQUIRE);
    int ok = 0;
    for (int k = 0; k < 3 && !ok; k++) ok = hm_look(view, d); /* it is written while we look: again */
    const int64_t t = fxr_ns();
    if (ok) {
        atomic_store(&g_hr_page, S);
        for (int i = 0; i < 4; i++) {
            if (!ns_overview(S, i) || track[i] != __atomic_load_n(&S->load[i].wave, __ATOMIC_ACQUIRE)) continue;
            atomic_store(&g_hr_word[i], hs_bound(&sm[i], track[i], t, &d[i]));
            atomic_store(&g_hr_track[i], track[i]);
        }
        atomic_store_explicit(&g_hr_at, t, memory_order_release);
    }
    static int64_t placed;
    const int may = hr_mode() & HR_THROUGH && ok && clear && S->whole == 1 && __atomic_load_n(&S->decks, __ATOMIC_RELAXED) == 2;
    if (may && told[0] | told[1] && t - placed < 25000000LL) return; /* where they lie is looked at in every other turn */
    placed = t;
    if (may) {
        hm_box b;
        for (int turn = 0; turn < 2; turn++) {
            int n = 0;
            if (at.view == view) for (int i = 0; i < at.n; i++) if (hm_where(&at, i, &b)) { const uint64_t w = hr_box(&b, hr_mode() & HR_PLAYS ? NS_BOX_PLAYS : 0); n++; if (w) box[b.x >= 640] = w; }
            if ((n >= 2 && n == at.n) || turn || t - sought < 100000000LL) break;
            sought = t, box[0] = box[1] = 0, hm_find(view, &at); /* a new screen: 2 DECK's two rows or 4 DECK's four are others */
        }
    }
    for (int s = 0; s < 2; s++) __atomic_store_n(&S->box[s], box[s], __ATOMIC_RELEASE);
    __atomic_store_n(&S->box_at, box[0] | box[1] ? t : 0, __ATOMIC_RELEASE);
    if ((!box[0] != !told[0] || !box[1] != !told[1]) && lines++ < 60)
        say("link cue: a finger goes through on %s", box[0] && box[1] ? "both small waves" : box[0] ? "the left small wave only" : box[1] ? "the right small wave only" : "none");
    memcpy(told, box, sizeof told);
}
/* for the drawing: deck k's word, 0 when none was read for HS_OLD_NS: then the picture is what it is without it */
uint64_t hr_word(int k)
{
    const int64_t age = fxr_ns() - atomic_load_explicit(&g_hr_at, memory_order_acquire);
    ns_shared *s = atomic_load(&g_hr_page);
    if (!s || k < 0 || k > 3 || !atomic_load(&g_hr_at) || age < 0 || age > HS_OLD_NS) return 0;
    const uint32_t tag = atomic_load(&g_hr_track[k]);
    const uint64_t word = atomic_load(&g_hr_word[k]);
    return ns_overview(s, k) && tag == __atomic_load_n(&s->load[k].wave, __ATOMIC_ACQUIRE) ? word : 0;
}
#endif
