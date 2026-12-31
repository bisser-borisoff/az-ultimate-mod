/* SPDX-License-Identifier: GPL-3.0-only
 * LINK CUE preview from the stock WAVEFORM screen (EP147, XDJ-AZ fw 2.00, md5 8daa1de5...): where its overview waveforms lie, and what a finger on one does. Read only.
 *
 * How it works there: a finger on a deck's overview (gui::player_info_waveform::NeedleSearchWidget, down 0x1d78f38, drag 0x1d79030, up 0x1d79150) gives its place, 0..1 of
 * the track, to input_devices::DeckInputDevice (0x224f500). That asks 0x22482d8: a deck that stands, or whose platter is held by a hand, is moved there (needle search).
 * One that plays is not: usecase::preview::TouchCuePreviewLoader plays the place in the headphones by a player of its own, from the nearest bar, until the finger lifts.
 * While it does, CueCountdown +0x150 of that deck is 1. The place is the deck's cue of kind 9 in CurrentCues; it comes some 10 to 60 ms after the flag, each finger brings a new one
 * (its count goes up, on the same bar too). After the lift the stock overview goes on showing it in green, and its countdown counts to it, until the deck has come to it, by
 * playing or by a jump: +0x151 says so. (The cue itself stands there further on, and means nothing then.)
 *
 * Seen in the emulator and proven with EP147's own code (tests/heard_ep.c; docs/az-mods-2/link-cue-main). Needs browse_map.h and msg_map.h (ms_get, ms_kids) before it */
#ifndef NS_HEARD_MAP_H
#define NS_HEARD_MAP_H
#include "brmodel.h"
#include "msg_map.h"
#define HM_MGR    0x220      /* WaveformView: {DeckStateInfo*, count*} of decks 1 to 4 */
#define HM_MODE   0x3a8      /* u32 0 = 2 DECK, 1 = 2/4 DECK, 2 = 4 DECK */
#define HM_PLAYERS 0x408     /* the two rows at the bottom */
#define HM_CUES   0x1040     /* DeckStateInfo: CueState*. It begins with CurrentCues*; +0x20 CueCountdown* */
#define HM_TIME   0x10f0     /* TimeState*: +0xe8 s64 the track's length, ms */
#define HM_LEN    0xe8
#define HM_KIND9  (0xc8 + 9 * 0x88) /* CurrentCues: +0 u32 changes with every new one, +0xc s32 kind (0xb none), +0x10 u8 there, +0x30 s64 ms */
#define VT_COUNTDOWN 0x3185358
#define HM_ON     0x150
#define VT_NEEDLE 0x2f15d28  /* the overview's juce::Component; the widget begins 0xa0 before it */
#define NW_COMP   0xa0
#define NW_WIDTH  0x40       /* s32 the wave's own width; +0x48 s32 where it begins in the component */
#define NW_CD     0x58       /* the CueCountdown of its deck: so it is known whose overview this is */
#define HM_UP     6          /* parents from the overview to the view */
typedef struct { int on, alive, there; uint32_t n; /* alive: its green mark is still shown */ int64_t ms, len; } hm_deck;
typedef struct { int x, y, w, h, x0, wave, deck; } hm_box;   /* on the screen; x0, wave: where the wave itself begins and how wide it is; deck -1: none */
typedef struct { ea c, up[HM_UP]; int n, deck; } hm_way;     /* an overview and its parents, the view last */
typedef struct { ea view; hm_way w[4]; int n; } hm_at;

typedef struct { ea dsi, cue, time, cc, cd, vt; uint8_t on[2], q[0x38]; int64_t len; } hm_raw;
static int hm_take(ea view, hm_raw r[4])
{
    ea mgr, p[8];
    br_vec v[4 * 7];
    memset(r, 0, 4 * sizeof *r);
    if (!br_u64(view + HM_MGR, &mgr) || mgr < 0x10000 || (mgr & 7) || !br_rd(mgr, p, sizeof p)) return 0;
    int n = 0;
    for (int d = 0; d < 4; d++) { r[d].dsi = p[2 * d]; if (r[d].dsi < 0x10000 || (r[d].dsi & 7)) return 0; v[n++] = (br_vec){ r[d].dsi + HM_CUES, &r[d].cue, 8 }, v[n++] = (br_vec){ r[d].dsi + HM_TIME, &r[d].time, 8 }; }
    if (br_rdv(v, n) != n) return 0;
    n = 0;
    for (int d = 0; d < 4; d++) { if (r[d].cue < 0x10000 || (r[d].cue & 7) || r[d].time < 0x10000 || (r[d].time & 7)) return 0; v[n++] = (br_vec){ r[d].cue, &r[d].cc, 8 }, v[n++] = (br_vec){ r[d].cue + 0x20, &r[d].cd, 8 }; }
    if (br_rdv(v, n) != n) return 0;
    n = 0;
    for (int d = 0; d < 4; d++) {
        if (r[d].cc < 0x10000 || (r[d].cc & 7) || r[d].cd < 0x10000 || (r[d].cd & 7)) return 0;
        v[n++] = (br_vec){ r[d].cd, &r[d].vt, 8 }, v[n++] = (br_vec){ r[d].cd + HM_ON, r[d].on, 2 }, v[n++] = (br_vec){ r[d].cc + HM_KIND9, r[d].q, sizeof r[d].q }, v[n++] = (br_vec){ r[d].time + HM_LEN, &r[d].len, 8 };
    }
    return br_rdv(v, n) == n;
}
/* what the four decks' previews do, seen twice the same: 1; 0: it is changing just now, or not what we know (then nothing of it is believed) */
static int hm_look(ea view, hm_deck o[4])
{
    hm_raw a[4], b[4];
    memset(o, 0, 4 * sizeof *o);
    if (!hm_take(view, a) || !hm_take(view, b) || memcmp(a, b, sizeof a)) return 0;
    for (int d = 0; d < 4; d++) {
        int32_t kind;
        int64_t ms;
        uint32_t n;
        memcpy(&n, a[d].q, 4), memcpy(&kind, a[d].q + 0xc, 4), memcpy(&ms, a[d].q + 0x30, 8);
        if (a[d].vt != VT_COUNTDOWN || a[d].on[0] > 1 || a[d].on[1] > 1 || a[d].q[0x10] > 1 || kind < -1 || kind > 0xb) { memset(o, 0, 4 * sizeof *o); return 0; }
        o[d].on = a[d].on[0], o[d].alive = a[d].on[1];
        if (a[d].len <= 0 || a[d].len > 36000000) continue; /* no track */
        o[d].len = a[d].len, o[d].n = n;
        o[d].there = kind != 0xb && a[d].q[0x10] && ms >= 0 && ms <= a[d].len, o[d].ms = o[d].there ? ms : 0;
    }
    return 1;
}
/* the overviews that are seen, by a walk through the bottom of the screen (some 60 components): when the view is new, or what was found is no more */
static void hm_walk(const ms_comp *c, hm_at *a, ea *path, int depth, const ea cd[4])
{
    ea k[256], w;
    for (int i = 0, n = ms_kids(c, k); i < n && a->n < 4; i++) {
        ms_comp q;
        if (!ms_get(k[i], &q) || !q.vis) continue;
        if (q.vt == VT_NEEDLE && br_u64(q.at - NW_COMP + NW_CD, &w)) {
            for (int d = 0; d < 4; d++) if (cd[d] && w == cd[d]) {
                hm_way *o = &a->w[a->n++];
                o->c = q.at, o->n = depth, o->deck = d;
                for (int j = 0; j < depth; j++) o->up[j] = path[depth - 1 - j];
            }
        } else if (depth < HM_UP && q.n) path[depth] = q.at, hm_walk(&q, a, path, depth + 1, cd);
    }
}
static int hm_find(ea view, hm_at *a)
{
    hm_raw r[4];
    ms_comp p;
    ea players, cd[4], path[HM_UP + 1];
    memset(a, 0, sizeof *a);
    if (!hm_take(view, r) || !br_u64(view + HM_PLAYERS, &players) || !ms_get(players, &p) || p.vt != MV_PLAYERS || !p.vis) return 0;
    for (int d = 0; d < 4; d++) cd[d] = r[d].vt == VT_COUNTDOWN ? r[d].cd : 0;
    a->view = view, path[0] = view, path[1] = players;
    hm_walk(&p, a, path, 2, cd);
    return a->n;
}
/* where overview i lies now: its parents are still those, all of them are seen, and it is still that deck's. 0: it is not (find it anew) */
static int hm_where(const hm_at *a, int i, hm_box *o)
{
    const hm_way *w = &a->w[i];
    ms_comp c;
    ea up = 0, cd = 0, dsi = 0, cue = 0, mine = 0, mgr = 0;
    int32_t in[3];
    o->deck = -1;
    if (i >= a->n || !ms_get(w->c, &c) || c.vt != VT_NEEDLE || !c.vis || !br_u64(w->c + 0x18, &up) || !br_u64(w->c - NW_COMP + NW_CD, &cd) || !br_rd(w->c - NW_COMP + NW_WIDTH, in, sizeof in)) return 0;
    int x = c.x, y = c.y;
    const int W = c.w, H = c.h;
    for (int j = 0; j < w->n; j++) {
        if (up != w->up[j] || !ms_get(up, &c) || !c.vis) return 0;
        if (j < w->n - 1) { x += c.x, y += c.y; if (!br_u64(up + 0x18, &up)) return 0; } /* the view itself lies at 0, 0 */
    }
    if (c.at != a->view || !br_u64(a->view + HM_MGR, &mgr) || !br_u64(mgr + 16u * (unsigned)w->deck, &dsi) || !br_u64(dsi + HM_CUES, &cue) || !br_u64(cue + 0x20, &mine) || mine != cd) return 0;
    *o = (hm_box){ x, y, W, H, x + in[2], in[0], w->deck };
    return 1;
}
#endif
