/* SPDX-License-Identifier: GPL-3.0-only
 *
 * tabwatch: whether the left deck tab is expanded, and each deck's BEAT JUMP size, read every TW_WATCH_MS on the mod's
 * watcher thread (the SDK keeps /proc/self/mem reads off the UI thread), only while tick wants them (tw_set_want). Each
 * deck's loop (tabscan's Loop objects) is read the same way while tick wants the loops (tw_set_want_loops: the loop logic
 * uses them whether or not the ring shows); they are looked for in at most TW_FAST_SCANS scans as well. The
 * objects are found by tabscan's heap walk, which only the mod's scan thread may run (the walker's buffers are shared
 * with the unit scan): the watcher asks, and the scan thread runs it in tw_scan_step with a back-off (tab-panel's
 * guards). The decks' ON AIR states are read with them when a scan found them; they are looked for in at most
 * TW_FAST_SCANS scans (a firmware without them must not walk the heap every TW_SLOW_MS). Read-only throughout; firmware
 * 2.00/2.01 only (the caller gates on the tag).
 */
#ifndef PJ_TABWATCH_H
#define PJ_TABWATCH_H

#include <pthread.h>

#include "tabscan.h"

#define TW_WATCH_MS   50    /* the watcher reads this often */
#define TW_BAD_STEPS  20    /* a bad read asks for a scan only after this many steps in a row (~1 s): the expand and
                               collapse animation reads bad for 1-2 (tab-panel's TAB_BAD_TICKS) */
#define TW_RESCAN_MS  3000  /* the rest from one scan's end to the next while the set is incomplete or a read stays bad ... */
#define TW_RETRY_SCANS 3    /* a track load: the loops, still not found, get this many more scans */
#define TW_FAST_SCANS 8     /* ... until this many in a row, then ... */
#define TW_SLOW_MS    10000 /* ... this often; fast again when the set is found and when the gate comes back */

typedef struct {
    int expanded;                            /* 1 expanded, 0 collapsed, -1 unknown */
    int bj_ok[4], bj_num[4], bj_den[4];      /* per deck id 0..3: the BEAT JUMP size num/den beats */
    int on_air[4];                           /* per deck id: 1 the stock ON AIR plate shows, 0 not, -1 unknown */
    int lp_ok[4];                            /* per deck id: lp[] is the deck's own loop, read this step */
    int lp_obj[4];                           /* per deck id: its Loop object is valid (its fields may not be a loop) */
    ts_loop_state lp[4];
    int range[4];                            /* per deck id: the tempo fader's range in %, -1 unknown */
} tw_state;

/* One round of reads through rd over what a scan found; a group that is not wanted is not read (unknown). The decks' loops are one
 * array of the deck program: one that is lost there makes all four unknown. */
void tw_poll(us_read_fn rd, void *ctx, const ts_found *f, int want_tab, int want_lp, tw_state *out);

typedef struct {
    pthread_mutex_t mu;
    ts_found f;                              /* under mu: the addresses known (a scan keeps those it did not find again) */
    tw_state st;                             /* under mu: the last answer */
    int (*scan)(ts_found *f);                /* the scan thread's scan; -1 = it was ended early and does not count */
    long (*clock)(void);                     /* the scan thread's clock, read again after a scan (NULL: a scan takes no time) */
    int want;                                /* atomic, tick: the ring's gate without the tab (2 DECK, row on, ...) */
    int want_loops;                          /* atomic, tick: the decks' loops are read (the mod on a known firmware) */
    int lp_scans;                            /* atomic: scans the loops asked for since a new set was found (or a retry) */
    int ask_lp;                              /* atomic, watcher -> scan thread: the loops asked for the next scan */
    unsigned edge;                           /* atomic, tick: counts the gate's turns on */
    int ask;                                 /* atomic, watcher -> scan thread: a scan is wanted */
    int found, nscans;                       /* atomic, scan thread: the found mask (-1 before a scan), the scans run */
    int bad_n;                               /* watcher only: bad steps in a row */
    unsigned w_edge;                         /* watcher only */
    long last_scan;                          /* scan thread only (-1 none since the gate came on) */
    int fast_n;                              /* scan thread only: scans since the set was last complete */
    unsigned s_edge;                         /* scan thread only */
} tw_watch;

void tw_watch_init(tw_watch *w, int (*scan)(ts_found *f), long (*clock)(void));
/* Tick, every tick: whether the ring could show but for the tab. Off: nothing is read, asked or scanned for it. */
void tw_set_want(tw_watch *w, int want);
/* Tick, every tick: whether the decks' loops are read (and looked for). */
void tw_set_want_loops(tw_watch *w, int want);
/* Any thread: the loops, when not found, get TW_RETRY_SCANS more scans (a track load: the deck program may make them late) */
void tw_retry_loops(tw_watch *w);
/* The watcher's turn: reads and publishes (unknown while not wanted), asks for a scan when the set is incomplete or a
 * read has stayed bad for TW_BAD_STEPS steps. Returns st.expanded. */
int  tw_watch_step(tw_watch *w, us_read_fn rd, void *ctx, long now_ms);
/* The scan thread's turn: runs the scan when one is asked and the back-off allows. 1 = ran. */
int  tw_scan_step(tw_watch *w, long now_ms);
/* The watcher: the objects, found another way than by a scan (direct.h); nothing is asked for any more until they read bad. */
void tw_put(tw_watch *w, const ts_found *f);
/* Any thread: 1 while objects are asked for. */
int  tw_asks(tw_watch *w);
/* Any thread: the last answer. */
void tw_get(tw_watch *w, tw_state *out);
/* Any thread: what the scans have found, bit 0 the tab, bits 1-4 the BEAT JUMP blocks of decks 0-3, bits 5-8 their ON
 * AIR states, bits 9-12 their loops; -1 before the first scan. *nscans: the scans run. */
int  tw_found(tw_watch *w, int *nscans);

#endif
