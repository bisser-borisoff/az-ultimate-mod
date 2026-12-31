/* SPDX-License-Identifier: GPL-3.0-only
 * Presses the stock program's own buttons under our picture: EJECT and KEY SHIFT. A thread of its own looks at the stock screen (read only,
 * stock_map.h) and gives taps to the X server (XTEST), which our window lets through.
 *
 * A wrong press can take a playing track off its deck, so the rules are (press.c, tested in tests/press_storm.c):
 *  1. A press goes out only if at that moment the map finds this very control of this very deck (its class and its name too) in WAVEFORM,
 *     visible, enabled and on top; no popup but the one we asked for; our window up; no finger on the screen; the X server has the deck
 *     program's window at that point; and the deck program itself has followed the pointer there and names the same control.
 *  2. What a press did is read back before the next one. A press that did nothing is never repeated.
 *  3. EJECT is for the track ready when asked (generation and TrackID where available). A pending load cannot supply it later.
 *     The deck must stand still by the program's word, by the core's, and by its place. Check again before OK and while it is down,
 *     with the identity last, just before release. On a change the pointer leaves OK before it lets go, then CANCEL.
 *  4. Each step has a time limit. Anything unexpected: stop, put back what we opened, answer "failed", nothing more.
 *  5. The stock tray and key panels are opened for a request and closed after it, so that the stock screen stays as the DJ left it.
 *  8. A finger on a small wave of ours (LINK CUE, hear() in press.c): the button goes down on the stock overview of that deck, at the same place of the track, follows the finger and is let go
 *     where it is, not beside: beside would be another place of the track. It goes down only when the deck program itself names that overview under the pointer, and it stays down no longer than
 *     the finger, our picture, that overview and the deck's track are there. Eject, key and INFO wait meanwhile: one thread presses all.
 *  6. One request at a time; steps of KEY on the same deck wait in a row of 3.
 *  7. The stock INFO panel under ours (info_map.h): a deck's tab, the X, and a rating: EDIT RATING, the stars, OK. A rating is written by the deck
 *     program to the DJ's stick, so before each of the three presses, and once more while OK is held down, it must be this deck, this very track (by the
 *     id the deck program gives it, its title too) and the stars it had when the DJ chose; after the second the question must have marked
 *     just the stars that were asked for. Anything else: CANCEL, and nothing is written. The question is never left open under our picture.
 *  8. A stock message that shows as our card (msgcard.h) and that a touch closes, as its own record says: it covers the whole stock screen, so it is pressed over a wave, where nothing
 *     takes a finger, and only while this very box with these very words is on top. */
#ifndef NS_PRESS_H
#define NS_PRESS_H
#include <stdint.h>
#include "../shared.h"
#include "brtag.h"
/* Painter: consume only gestures on this exact page. Zero id revokes it. */
void pr_mt_frame(ns_shared *shared, uint64_t id, const br_mytag *p, const mt_master *master, int64_t stamp, mt_screen *out);

#define NS_ASK "/dev/shm/next-screen.ask" /* test days: "look", "eject 1", "key 2 +1", "key 2 0"; read once and removed. Not in a build for others (NS_RELEASE) */

/*  9. A small window over the list of our BROWSE (brwin.h: Select Deck To Load, the menus of TAG LIST and PLAYLIST, their questions): one press on the stock button of the same meaning, only while
 *     that very window is there with the same words, the same chosen row, and, for a deck, the state our button showed when it was touched: one that began to play since is not loaded over.
 *     All of it once more while the button is held down, for the stock buttons act when they are let go. */

/* why not, or what went wrong */
enum pr_why {
    PW_OK, PW_OFF, PW_UNKNOWN, PW_AWAY, PW_LAYOUT, PW_EMPTY, PW_PLAYING, PW_MOVING, PW_COMPUTER, PW_LIMIT, PW_BUSY, PW_FINGER, PW_POPUP, PW_COVERED, PW_DISABLED,
    PW_CHANGED, PW_NOX, PW_SLOW, PW_NOEFFECT, PW_OTHER, PW_DRY, PW_NOLOCK, PW_CANNOT, PW_LOST, PW_N
};
extern const char *const PR_WHY[PW_N];
enum pr_state { PR_IDLE, PR_WORKING, PR_DONE, PR_REFUSED /* nothing was done to the deck, for a reason the DJ can see */, PR_FAILED /* something was not as expected */ };
enum pr_what { PR_NONE, PR_EJECT, PR_KEY, PR_TAB, PR_RATE, PR_SHUT, PR_BOX, PR_TOP, PR_WINDOW, PR_FX, PR_GRID };

typedef struct {
    int8_t known;      /* the rest is read, half a second old at most; 0: show nothing, offer nothing */
    int8_t here;       /* the stock layout has this deck's buttons now (2/4 DECK: only the two decks shown) */
    int8_t loaded, playing, locked; /* locked: LOAD/EJECT LOCK is on in the deck's settings */
    int8_t can_eject;  /* now; else why_eject */
    int8_t why_eject;
    int8_t can_key;    /* key steps make sense; up, down: one more is possible that way */
    int8_t up, down;
    int8_t semi;       /* the shift in semitones; 0 too while !known */
} pr_deck;
typedef struct {
    uint32_t n;        /* which request this is about: up with every request, refused ones too */
    int8_t what, deck, step; /* pr_what; 0..3; KEY: the step at work or the last one; RATE: the stars */
    int8_t state, why; /* pr_state, pr_why */
    int8_t waiting;    /* KEY steps still in the row */
    int8_t done;       /* KEY steps done */
    int8_t popup;      /* the stock program shows a popup under our picture: the DJ does not see it */
} pr_req;

typedef struct {       /* the way to the screen; the tests have their own. NULL in pr_host: the X server */
    int64_t (*now)(void);
    void (*nap)(int us);
    int (*open)(void);                 /* 1 = ready */
    int (*move)(int x, int y);         /* 1 = sent, as the next */
    int (*button)(int down);
    int (*where)(int *x, int *y, int *down); /* the pointer, and whether its button is down; -1 no answer, 0 another window than the deck program's is under it, 1 the deck program's */
    int (*panel)(void);                /* asked of the touch panel itself: 1 a finger is on it, 0 none, -1 it does not say. NULL: as -1 */
} pr_io;
typedef struct {
    ns_shared *S;
    void (*say)(const char *fmt, ...);
    volatile int *quit;
    const pr_io *io;
} pr_host;

/* Set around the call which asks, on that calling thread alone. Zero is
 * reserved for housekeeping and requests without a finger (the test port). */
extern _Thread_local uint64_t pr_from;
int pr_start(const pr_host *h); /* 0 = the thread runs */
void pr_stop(void);             /* before the program ends or starts another in its place: waits until no button is held down; after 0.6 s it is let go from here */
extern int pr_lock_only; /* 1: EJECT only while LOAD/EJECT LOCK is on. Then the deck program itself refuses a deck that starts in the last moment, after our
                          * last look; without it such a deck would be unloaded (41 of 9140 in a storm of hangs, 2026-12-27) */
void pr_opt(int off, int dry);  /* off: nothing is read or pressed. dry: all but the button itself; every request ends as PW_DRY at its first press */
/* From any thread, at once. The request's number, or 0: not taken (one is at work, or all is switched off) */
uint32_t pr_eject(int deck);
uint32_t pr_key(int deck, int step); /* -1, +1; 0 = back to the track's own key */
/* the stock INFO panel, while it is open under our picture */
typedef struct { int deck, from, to; uint64_t media; uint32_t id; } pr_stars; /* to: 0..5; from: what it has; the track as the deck program names it (im_info) */
uint32_t pr_rate(const pr_stars *q);
uint32_t pr_tab(int deck);
uint32_t pr_shut(void);
/* the stock header's own buttons under our strip (top.h), by TK_*: a layout (nothing is pressed when it is on already), Smart Cue, Auto Hot Cue, Auto Cue, Continue: each is
 * switched once, and it is done when the button says the other thing; TK_REC: done when another screen is there */
uint32_t pr_top(int k);
/* the stock BEAT FX panel's handle, ZOOM and GRID. Done when the panel is as asked, GRID ADJUST open or shut; nothing is pressed when it is so already */
enum { PF_SHUT, PF_OPEN, PF_ZOOM, PF_GRID, PF_N };
uint32_t pr_fx(int what);
/* a button of GRID ADJUST (SG_*, stage_map.h), while the menu is about deck: it moves the grid of a track, so no other deck may have been chosen meanwhile */
uint32_t pr_grid(int deck, int button);
uint32_t pr_box(uint64_t box); /* a finger was on our card of the stock message in that box: close it */
typedef struct { uint64_t at; uint32_t which, row; uint8_t button, deck; uint32_t plays; } pr_win_ask; /* plays: that deck's touch.play[] at the landing (shared.h); the window (br_win.at, bw_which()), the chosen row's id, BT_*, and for a deck what our button said of it (BD_*) */
uint32_t pr_window(const pr_win_ask *q);
void pr_rate_opt(int off, int dry); /* off (so it starts): no rating is taken. dry: EDIT RATING and the stars are pressed, then CANCEL in the place of OK (PW_DRY) */
/* a finger landed on deck's small wave: landing n (fingers.h). The engine follows it from here on, by itself */
void pr_hear(int deck, int n);
void pr_heard(uint32_t *presses, int *us); /* for the log and the tests: how many so far, and how long the last took from the landing to the button */
void pr_anew(void);             /* the screen shows another layout or another deck: the idle look comes now, not within half a second */
int pr_owes(void);              /* a stock question of ours may still be open: it is being put away */
void pr_get(pr_deck d[4], pr_req *r); /* either may be NULL */
int pr_try(pr_deck d[4], pr_req *r);  /* the same for the drawing thread: 0 and nothing written when it would have to wait */
#endif
