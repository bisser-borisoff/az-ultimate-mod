/* SPDX-License-Identifier: GPL-3.0-only
 *
 * loopsm: the loop state machine of one deck (design 4.6 and 6.6). It decides from button events
 * (erp.h), the playhead and the loop light whether the deck is looping, with which start and
 * length. Pure code, no threads: call it from one thread (the UI thread) per deck. One loop_sm
 * per deck; a zeroed struct is a valid initial state (pad mode unknown, which counts as HOT CUE).
 */
#ifndef PHRASE_LOOPSM_H
#define PHRASE_LOOPSM_H

#include <stdint.h>

#include "erp.h"
#include "ptrack.h"

/* loop_kind() */
enum { LOOP_NONE = 0, LOOP_NORMAL = 1, LOOP_SLIP = 2 };

/* The deck's own loop, read from its memory (tabscan's Loop object; docs/phrase-countdown/ring/loop-mem): what its stock
 * loop sign shows. num/den: the length in beats as the deck gives it, num 0 = no musical size (a manual loop with QUANTIZE
 * off: in to out on the grid). in_ms / out_ms: track ms, while active. */
typedef struct {
    int active, slip; /* slip: a SLIP LOOP pad is held */
    int num, den;
    double in_ms, out_ms;
} loop_truth;

typedef struct {
    int active, confirmed, end_fixed;
    int exact, mem_exact, in_exact; /* 1.2.0: start and end are the deck's own to the ms (loop_exact) */
    double start_ms, len_beats, end_ms; /* end_ms only counts while end_fixed (loop from the file) */
    int mem_ok, mem_end_fixed;
    double mem_start, mem_len, mem_end;
    int in_ok;
    double in_ms;
    int mode;               /* last EV_MODE_* (0 = unknown, counts as HOT CUE) */
    int page_cnt;           /* BEAT LOOP page counted from the presses: 0 page 1, 1 page 2 */
    int lit_pad, lit_page;  /* the pad (1..8) and page that made the active loop, 0 = none */
    int have_prev, prev_playing;
    double prev_pos;
    uint32_t prev_now;
    int w_ok;               /* one observed backward jump, waiting for its partner */
    double w_to, w_len;
    int slip, slip_pad;     /* a slip loop (SLIP LOOP pad held) and its pad (1..8) */
    double slip_p0;         /* pos and time at its press */
    uint32_t slip_t0;
    int w_count;            /* consecutive consistent wraps seen (playhead-only fallback) */
    uint32_t w_now;
    double rate;            /* playback speed estimate (pos ms per wall ms), 0 = 1.0 */
    int reloop_wait;        /* RELOOP from outside: the deck re-enters at the next beat */
    uint32_t reloop_deadline;
    int jump_armed;
    uint32_t jump_deadline;
    int pend_ok;            /* a halving the deck may have ignored, parked until a wrap shows it */
    double pend_len;
    uint32_t pend_deadline;
    int pend_old_wraps;     /* old-length wraps seen since it was parked */
    int cue_jump;           /* a hot cue press: its jump (at the next beat with quantize) is not a wrap */
    uint32_t cue_jump_until;
    int led_ever;
    uint32_t led_last;      /* when the active loop started */
    int led_block;
    uint32_t led_block_until;
    int truth;              /* the deck's own loop is fed (loop_truth_feed): it decides, presses and the playhead do not */
    loop_truth tr_last;     /* the last one fed */
    int null_ok;            /* under it: no news since null_since (a read lost, or not a loop): kept TRUTH_GRACE_MS */
    uint32_t null_since;
    int pr_ok;              /* under it: a press ended or resized the loop, and the deck's memory still shows the old one */
    uint32_t pr_until;      /* ... until then (TRUTH_PRESS_MS) */
    int sp_ok, sp_pad;      /* under it: the last SLIP LOOP pad press, the slip loop's origin */
    double sp_p0;
    uint32_t sp_t0;
} loop_sm;

/* Forget the loop, the remembered loop and the observation; the pad mode and BEAT LOOP page
 * stay (they survive a track load on the deck). */
void loop_reset(loop_sm *s);

/* A button event. page2: the LED reading of the BEAT LOOP page (1, 0, or -1 = unknown: use the
 * counted page). quantize: 1 on, 0 off (-1 counts as on). pos_ms: the playhead at the press. */
void loop_event(loop_sm *s, int ev, int page2, int quantize, double pos_ms, uint32_t now_ms,
                const track_data *t);

/* One playhead sample (about 30 per second). led_active: erp_led_loop_active() of this deck. */
void loop_observe(loop_sm *s, double pos_ms, int playing, int led_active, uint32_t now_ms,
                  const track_data *t);

/* The deck's own loop for this tick, before loop_observe; NULL when it could not be read. A read lost, or one that is not a
 * loop on this grid (its size disagrees with its ends: a read across a change), keeps the last loop as it was for
 * TRUTH_GRACE_MS; after that the presses, the light and the playhead decide again, from the state it left. While it is fed:
 *   - it starts, moves, resizes and ends the loop, which is exact (start and end the deck's own) unless it is a slip loop;
 *     a loop with a size whose ends lie within TRUTH_GRID_MS of the beat lines its size gives goes on those lines;
 *   - a shorter length with the same start while the head plays past its new end stays parked (loop_pending) until the head
 *     is back inside it, or a wrap, or a stop (the deck plays on to the next whole beat line, then wraps: loop roll);
 *   - a slip loop keeps the RELOOP memory, and its origin is its pad's press (else the first tick it was seen);
 *   - a press that ends the loop (RELOOP/EXIT, the lit pad) or resizes it (½, ×2, CALL ◀ ▶, a BEAT LOOP pad) counts at once,
 *     as without the read; the deck's loop as it was before the press is not news for TRUTH_PRESS_MS, after that it is
 *     right again (the deck did not take the press). Every other press is the read's to show;
 *   - loop_observe keeps only its record of the playhead. */
void loop_truth_feed(loop_sm *s, const loop_truth *tr, double pos_ms, int playing, uint32_t now_ms, const track_data *t);

/* 1 while a loop is active, with its start (ms) and length (beats, may be fractional). */
int loop_get(const loop_sm *s, double *start_ms, double *len_beats);

/* 1.2.0 (loop-arm): 1 while a loop is active whose start and end are the deck's own to the ms: a stored loop from the file,
 * or a loop made by presses with QUANTIZE read on (quantize 1, not unknown), its halvings, doublings and RELOOPs. A loop
 * learned or corrected from playhead samples, moved by a beat jump, or a slip loop is not. */
int loop_exact(const loop_sm *s);

/* Loop roll (deck test 2026-12-09): the worker's record of the deck's last wrap, from_ms -> to_ms (track ms), made at at_ms
 * (this clock) with QUANTIZE on. A loop that is not exact (learned from the playhead, corrected by its first wrap, a RELOOP of
 * such a loop) becomes exact when a wrap made since it began (or the one it was learned at) leaves a line (a quarter line from its start) at its length for
 * the whole beat line at its start, each within the worker's spread (LOOP_GRID_MS, LOOP_VERIFY_MS): the deck quantized it.
 * Start and length go on those lines. 1 = it did. */
int loop_wrap_exact(loop_sm *s, double from_ms, double to_ms, uint32_t at_ms, const track_data *t);

/* 1.2.0 (loop-arm review F2): 1 while a loop is active, with its end (ms): a stored loop's own end from its file, else its start
 * and length on the grid t. */
int loop_get_end(const loop_sm *s, const track_data *t, double *end_ms);

/* 1 while a length change the deck may have ignored is parked until a wrap shows which (the loop's length is not known). */
int loop_pending(const loop_sm *s);
double loop_pending_len(const loop_sm *s); /* loop roll: the length a parked halving would make (beats); 0 = none */

/* Loop roll (design §3.7): the loop length (beats) the press ev would make, before the deck sees it. EV_LOOP4 while a loop is
 * active (or EV_CALL_MINUS): half its length, or half the parked halving's; a pad in BEAT LOOP mode: its page's length (page2 as loop_event; the
 * lit pad of the active loop ends it: NAN); NAN for any other press. Pure: the state is not changed. */
double loop_len_after(const loop_sm *s, int ev, int page2);

/* 1 when the press ev ends the running loop: RELOOP/EXIT, or the lit pad in BEAT LOOP mode (page2 as loop_event). Pure. */
int loop_exits(const loop_sm *s, int ev, int page2);

/* LOOP_NONE, LOOP_NORMAL, or LOOP_SLIP (a SLIP LOOP pad is held: pos shows the heard loop, the
 * track runs on in the shadow and the head jumps there at the release). */
int loop_kind(const loop_sm *s);

/* 1 while a slip loop is active: the playhead and time at its press (the shadow position is
 * p0 + (now - t0) at speed 1). */
int loop_slip_origin(const loop_sm *s, double *p0_ms, uint32_t *t0_ms);

#endif
