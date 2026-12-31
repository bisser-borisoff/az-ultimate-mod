/* SPDX-License-Identifier: GPL-3.0-only
 * Eject and key shift on the screen (design E-2b): where they stand, what the shifted key is called and what a tap means.
 * Plain data and pure functions; the drawing (cards.c, scene.c) takes its places from here. Presses nothing. */
#ifndef NS_CTL_H
#define NS_CTL_H
#include <stdio.h>
#include <string.h>
#include "../shared.h"
#include "cards.h"

enum { CTL_EJ_NONE, CTL_EJ_CAN, CTL_EJ_CANNOT, CTL_EJ_ASK };
#define CTL_SHIFT_MAX 12

/* ---- places. 2 DECK: in the card ---- */
/* EJECT is joined to the number's tile (N2, b.sr, 2026-12-28): 62 up to 98. The finger's place begins inside the tile */
#define CTL_EJ_CX 80
#define CTL_EJ_CY 128
#define CTL_EJ_X1 98                                 /* what is seen ends here */
#define CTL_EJ_TOUCH ((cd_rect){ 54, 99, 56, 56 })
#define CTL_TITLE_X 108                              /* title and artist begin here */
#define CTL_KEY_TOUCH ((cd_rect){ 338, 160, 115, 48 }) /* also as seen */
#define CTL_MINUS ((cd_rect){ 218, 156, 66, 52 })    /* also as seen */
#define CTL_MID ((cd_rect){ 289, 156, 93, 52 })
#define CTL_PLUS ((cd_rect){ 387, 156, 66, 52 })
#define CTL_OPEN ((cd_rect){ 218, 156, 235, 52 })    /* the three and the gaps between them */
#define CTL_UNLOAD ((cd_rect){ 218, 156, 115, 52 })
#define CTL_CANCEL ((cd_rect){ 338, 156, 115, 52 })
/* 4 DECK: in the small card */
#define CTL4_EJ_CX 462
#define CTL4_EJ_CY 28
#define CTL4_EJ_TOUCH ((cd_rect){ 436, 2, 53, 52 })
#define CTL4_TITLE_R 437                             /* the name ends here */
#define CTL4_UNLOAD ((cd_rect){ 238, 62, 118, 54 })
#define CTL4_CANCEL ((cd_rect){ 361, 62, 118, 54 })
/* 2/4 DECK: the small card has the key too, at the end of the row under the name; its arrows lie over both rows */
#define CTL24_KEY_R 432                              /* the key ends here */
#define CTL24_KEY ((cd_rect){ 344, 0, 92, 55 })
#define CTL24_MINUS ((cd_rect){ 199, 1, 66, 50 })
#define CTL24_MID ((cd_rect){ 270, 1, 93, 50 })
#define CTL24_PLUS ((cd_rect){ 368, 1, 66, 50 })
#define CTL24_OPEN ((cd_rect){ 199, 0, 235, 52 })
/* 4 DECK: the key in a lane; x on the screen, y from the lane's top */
#define CTL4_KEY ((cd_rect){ 54, 5, 86, 48 })
#define CTL4_MINUS ((cd_rect){ 52, 5, 62, 48 })
#define CTL4_MID ((cd_rect){ 118, 5, 76, 48 })
#define CTL4_PLUS ((cd_rect){ 198, 5, 61, 48 })
#define CTL4_OPEN ((cd_rect){ 48, 1, 215, 56 })      /* the whole little panel */

/* ---- the key's name, shifted ---- */
/* in: "9A" (Camelot) or a classic name ("F#m", "Bb", "Ebmin"); semis: the deck's key shift. 1: out holds the name as it sounds
 * now; 0: the key is not understood and out holds it as it was (the shift's own "+2" then says it). With semis 0: in, as it is. */
static inline int ns_key_shift(const char *in, int semis, char *out, size_t n)
{
    snprintf(out, n, "%s", in);
    if (!semis) return 1;
    const char *p = in;
    int num = 0;
    while (*p >= '0' && *p <= '9' && num < 100) num = num * 10 + *p++ - '0';
    if (p != in) { /* Camelot: a semitone is seven steps round the wheel, the letter stays */
        if (num < 1 || num > 12 || (*p != 'A' && *p != 'B') || p[1]) return 0;
        snprintf(out, n, "%d%c", ((num - 1 + 7 * (semis % 12)) % 12 + 12) % 12 + 1, *p);
        return 1;
    }
    static const char NOTE[] = "C D EF G A B";
    static const char *const MAJ[12] = { "C", "Db", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
    static const char *const MIN[12] = { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "G#", "A", "Bb", "B" };
    const char *at = *p >= 'A' && *p <= 'G' ? strchr(NOTE, *p) : NULL;
    if (!at) return 0;
    int pc = (int)(at - NOTE);
    p++;
    if (*p == '#') pc++, p++;
    else if (*p == 'b') pc--, p++;
    const int minor = !strcmp(p, "m") || !strcmp(p, "min");
    if (!minor && *p && strcmp(p, "maj")) return 0;
    pc = ((pc + semis % 12) % 12 + 12) % 12;
    snprintf(out, n, "%s%s", minor ? MIN[pc] : MAJ[pc], p);
    return 1;
}
/* Stock labels have already followed KEY SYNC, the shift and the fader.
 * Keep our Camelot spelling and keep the manual shift for the controls. */
static inline void ns_sounding_key(const char *file, int shift, int tone, char *out, size_t n)
{
    if (tone >= 1 && tone <= 24) snprintf(out, n, "%d%c", (tone + 1) / 2, tone & 1 ? 'A' : 'B');
    else ns_key_shift(file, shift, out, n);
}
/* "+2", "-12" (the drawing makes a true minus of the '-'), "0" */
static inline void ns_shift_text(int shift, char *out, size_t n) { snprintf(out, n, shift > 0 ? "+%d" : "%d", shift); }

/* ---- what a tap means ---- */
enum { CTL_NONE, CTL_KEY, CTL_MINUS_1, CTL_PLUS_1, CTL_RESET, CTL_EJECT, CTL_DO_UNLOAD, CTL_DO_CANCEL, CTL_CLOSE, CTL_N };
typedef struct {
    int four, panel;          /* 4 DECK; its left panel is open (the key lives there) */
    int mid;                  /* 2/4 DECK */
    int shown[2];             /* 2 DECK, 2/4 DECK: the deck on each side */
    struct { int eject, key_open, shift, shift_known, away; } d[4]; /* away: 2/4 DECK, a deck that its side does not show: the stock screen has no EJECT and KEY for it, so both only show;
                               * by deck, as given to the drawing; all 0 for one not loaded */
    int straight;
} ctl_state;
typedef struct { int what, deck; } ctl_hit; /* deck 0..3; -1 with CTL_NONE */

/* the touch place of a thing of deck k on the screen; w 0: it is not there now */
static inline cd_rect ctl_place(const ctl_state *s, int what, int k)
{
    const cd_rect no = { 0, 0, 0, 0 };
    const int asks = s->d[k].eject == CTL_EJ_ASK, open = !asks && s->d[k].key_open && (!s->four || s->panel);
    int X, Y;
    cd_rect r;
    const int key = what == CTL_KEY || what == CTL_MINUS_1 || what == CTL_PLUS_1 || what == CTL_RESET;
    if (s->d[k].away && what != CTL_EJECT) return no;
    if (what == CTL_KEY ? open || asks || !s->d[k].shift_known || (s->four && !s->panel) : key ? !open : what == CTL_EJECT ? s->d[k].eject != CTL_EJ_CAN && s->d[k].eject != CTL_EJ_CANNOT : what == CTL_DO_UNLOAD || what == CTL_DO_CANCEL ? !asks : 1) return no;
    if (s->four && key) {
        int lane = 0;
        while (lane < 3 && ns_lanes(s->straight)[lane] != k) lane++;
        X = 0, Y = NS_GEO[2].wy + NS_GEO[2].ly[lane];
        r = what == CTL_KEY ? CTL4_KEY : what == CTL_MINUS_1 ? CTL4_MINUS : what == CTL_PLUS_1 ? CTL4_PLUS : CTL4_MID;
    } else if (s->four || s->mid) {
        X = NS4_CARD_X[k], Y = NS4_CARD_Y[k];
        r = key ? what == CTL_KEY ? CTL24_KEY : what == CTL_MINUS_1 ? CTL24_MINUS : what == CTL_PLUS_1 ? CTL24_PLUS : CTL24_MID : what == CTL_EJECT ? CTL4_EJ_TOUCH : what == CTL_DO_UNLOAD ? CTL4_UNLOAD : CTL4_CANCEL;
    } else {
        const int side = s->shown[0] == k ? 0 : s->shown[1] == k ? 1 : -1;
        if (side < 0) return no;
        X = side ? CD_X1 : CD_X0, Y = CD_Y;
        r = what == CTL_EJECT ? CTL_EJ_TOUCH : what == CTL_DO_UNLOAD ? CTL_UNLOAD : what == CTL_DO_CANCEL ? CTL_CANCEL : what == CTL_KEY ? CTL_KEY_TOUCH : what == CTL_MINUS_1 ? CTL_MINUS : what == CTL_PLUS_1 ? CTL_PLUS : CTL_MID;
    }
    r.x = (short)(r.x + X), r.y = (short)(r.y + Y);
    return r;
}
static inline int ctl_in(cd_rect r, int x, int y) { return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h; }
/* x, y on the screen. While something is open (the arrows or the question, one at a time), a tap outside it is CTL_CLOSE and nothing
 * else; a gap inside it, or an arrow at its last semitone, is CTL_NONE. The open arrows' middle: CTL_RESET with a shift, CTL_KEY (close
 * them again) without one. */
static inline ctl_hit ctl_tap(const ctl_state *s, int x, int y)
{
    const ctl_hit none = { CTL_NONE, -1 };
    int open = -1, asks = 0;
    for (int k = 0; k < 4; k++) {
        if (s->d[k].eject == CTL_EJ_ASK) open = k, asks = 1;
        else if (!asks && open < 0 && s->d[k].key_open && (!s->four || s->panel)) open = k;
    }
    if (open >= 0 && !s->four && s->shown[0] != open && s->shown[1] != open) open = -1; /* its card is not there */
    if (open >= 0) {
        static const int ASK[] = { CTL_DO_UNLOAD, CTL_DO_CANCEL }, KEYS[] = { CTL_MINUS_1, CTL_PLUS_1, CTL_RESET };
        for (int i = 0; i < (asks ? 2 : 3); i++) {
            const int what = asks ? ASK[i] : KEYS[i];
            if (!ctl_in(ctl_place(s, what, open), x, y)) continue;
            if ((what == CTL_MINUS_1 && s->d[open].shift <= -CTL_SHIFT_MAX) || (what == CTL_PLUS_1 && s->d[open].shift >= CTL_SHIFT_MAX)) return none;
            return (ctl_hit){ what == CTL_RESET && !s->d[open].shift ? CTL_KEY : what, open };
        }
        if (!asks) { /* between the arrows */
            cd_rect r = s->four ? CTL4_OPEN : s->mid ? CTL24_OPEN : CTL_OPEN;
            const cd_rect m = ctl_place(s, CTL_MINUS_1, open), in = s->four ? CTL4_MINUS : s->mid ? CTL24_MINUS : CTL_MINUS;
            r.x = (short)(r.x + m.x - in.x), r.y = (short)(r.y + m.y - in.y);
            if (ctl_in(r, x, y)) return none;
        }
        return (ctl_hit){ CTL_CLOSE, open };
    }
    for (int k = 0; k < 4; k++) {
        if (ctl_in(ctl_place(s, CTL_KEY, k), x, y)) return (ctl_hit){ CTL_KEY, k };
        if (s->d[k].eject == CTL_EJ_CAN && ctl_in(ctl_place(s, CTL_EJECT, k), x, y)) return (ctl_hit){ CTL_EJECT, k };
    }
    return none;
}
#endif
