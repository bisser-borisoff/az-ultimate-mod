/* SPDX-License-Identifier: GPL-3.0-only
 * Eject and key shift: what is open on our cards, and what a tap asks the engine for (press.h). Only the drawing thread's; no press is decided here:
 * the engine looks at the deck itself before each. One thing is open at a time on the whole screen (the arrows of a key or the question). It
 * closes after 4 s without a tap, by a tap elsewhere (which does nothing else), by another track, another layout or another deck in its place, when our screen goes
 * away or the engine no longer knows; the question also when its deck cannot be ejected any more: it plays. */
#ifndef NS_CTLRUN_H
#define NS_CTLRUN_H
#include "ctl.h"
#include "press.h"
#define CTL_IDLE_NS 4000000000LL
enum { CTL_O_NONE, CTL_O_KEY, CTL_O_ASK };
typedef struct {
    int open, deck;              /* CTL_O_*, whose */
    int64_t at;                  /* the last tap on it */
    uint32_t gen;                /* its deck's track when it was opened */
    ctl_state s;                 /* as it is drawn, and as a tap is read */
    int busy[4];
} ctl_ui;

static inline void ctl_close(ctl_ui *u) { u->open = CTL_O_NONE; }
static inline void ctl_state_of(ctl_ui *u, const pr_deck d[4], const pr_req *r)
{
    const int at_work = r->state == PR_WORKING ? r->deck : -1;
    for (int k = 0; k < 4; k++) {
        const int on = d[k].known && (d[k].here || u->s.mid) && d[k].loaded, away = on && !d[k].here;
        u->s.d[k].away = away;
        u->s.d[k].eject = !on ? CTL_EJ_NONE : d[k].can_eject && !away && !(at_work == k && r->what == PR_EJECT) ? CTL_EJ_CAN : CTL_EJ_CANNOT;
        u->s.d[k].shift_known = on && (d[k].can_key || away), u->s.d[k].shift = u->s.d[k].shift_known ? d[k].semi : 0;
        u->s.d[k].key_open = 0, u->busy[k] = on && at_work == k;
    }
    if (u->open == CTL_O_KEY) { if (u->s.d[u->deck].shift_known) u->s.d[u->deck].key_open = 1; else ctl_close(u); }
    if (u->open == CTL_O_ASK) { if (u->s.d[u->deck].eject == CTL_EJ_CAN) u->s.d[u->deck].eject = CTL_EJ_ASK; else ctl_close(u); }
}
/* each frame. up: our whole picture shows; form: 0 2 DECK, 1 4 DECK, CTL_MID24 2/4 DECK; gen: a count for each deck that goes up with its track */
#define CTL_MID24 2
static inline void ctl_step(ctl_ui *u, int64_t now, int up, int form, int panel, const int shown[2], const uint32_t gen[4], const pr_deck d[4], const pr_req *r)
{
    const int k = u->deck, was = u->s.mid ? CTL_MID24 : u->s.four, four = form == 1;
    u->s.panel = panel;
    if (u->open && (!up || was != form || now - u->at > CTL_IDLE_NS || gen[k] != u->gen || (!four && shown[0] != k && shown[1] != k) || (four && !panel && u->open == CTL_O_KEY))) ctl_close(u);
    u->s.four = four, u->s.mid = form == CTL_MID24, u->s.shown[0] = shown[0], u->s.shown[1] = shown[1];
    if (up) ctl_state_of(u, d, r);
    else memset(u->s.d, 0, sizeof u->s.d), memset(u->busy, 0, sizeof u->busy);
}
/* a tap at x, y of the screen: 1 = it was for the controls. ask: pr_eject, pr_key */
static inline int ctl_touch(ctl_ui *u, int x, int y, int64_t now, const uint32_t gen[4], uint32_t (*eject)(int), uint32_t (*key)(int, int))
{
    const ctl_hit h = ctl_tap(&u->s, x, y);
    const int k = h.deck, open = u->open;
    if (h.what == CTL_NONE) return open != CTL_O_NONE; /* a gap in what is open */
    if (h.what == CTL_KEY || h.what == CTL_EJECT) {
        const int same = open == CTL_O_KEY && u->deck == k && h.what == CTL_KEY;
        u->open = same ? CTL_O_NONE : h.what == CTL_KEY ? CTL_O_KEY : CTL_O_ASK, u->deck = k, u->gen = gen[k];
    } else if (h.what == CTL_MINUS_1) key(k, -1);
    else if (h.what == CTL_PLUS_1) key(k, 1);
    else if (h.what == CTL_RESET) key(k, 0);
    else if (h.what == CTL_DO_UNLOAD) { if (eject(k)) ctl_close(u); } /* not taken, something else is at work: it stays for another tap */
    else ctl_close(u);
    u->at = now;
    /* the next tap may come before the next frame */
    for (int i = 0; i < 4; i++) { u->s.d[i].key_open = 0; if (u->s.d[i].eject == CTL_EJ_ASK) u->s.d[i].eject = CTL_EJ_CAN; }
    if (u->open == CTL_O_KEY) u->s.d[u->deck].key_open = 1; else if (u->open == CTL_O_ASK) u->s.d[u->deck].eject = CTL_EJ_ASK;
    return 1;
}
/* a deck's part in one word, for the cards' thread; 0: nothing of them shows */
static inline uint32_t ctl_pack(const ctl_ui *u, int k)
{
    if (!u->s.d[k].eject) return 0;
    return (uint32_t)u->s.d[k].eject | (uint32_t)u->s.d[k].key_open << 2 | (uint32_t)u->s.d[k].shift_known << 3 | (uint32_t)(u->busy[k] != 0) << 4 | (uint32_t)(u->s.d[k].shift + 64) << 8;
}
static inline void ctl_unpack(uint32_t w, int *eject, int *key_open, int *shift, int *known, int *busy)
{
    *eject = (int)(w & 3), *key_open = (int)(w >> 2 & 1), *known = (int)(w >> 3 & 1), *busy = (int)(w >> 4 & 1), *shift = w ? (int)(w >> 8 & 255) - 64 : 0;
}
#endif
