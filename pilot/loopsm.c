/* SPDX-License-Identifier: GPL-3.0-only
 * loopsm: the loop state machine of one deck. See loopsm.h and design 4.6 / 6.6.
 *
 * The press decides: a loop button or pad starts, changes or ends the loop at once. The playhead
 * confirms and corrects it (first wrap) and catches the loops no press announced (the loop
 * light, the Active Loop crossing, two equal wraps). Beat jumps move the loop. Time is in ms;
 * lengths are in beats and may be fractional.
 */
#include "loopsm.h"

#include <math.h>
#include <string.h>

#include "jump.h"
#include "phrase.h"
#include "tunables.h"
#include "grid.h"

#define LEN_MIN 0.25
#define LEN_MAX 64.0
#define DECK_LEN_MIN (1.0 / 32.0) /* the deck's own range (its loop is read) */
#define DECK_LEN_MAX 512.0
#define JUMP_WINDOW_MS 300  /* a beat jump button or pad moves the loop within this time (+1 beat with quantize) */
#define LED_START_GRACE_MS 400 /* the light follows a press by 36-150 ms: no verdict before this */
#define WRAP_MIN_BEATS 0.24    /* the playhead-only fallback needs a loop of at least 1/4 beat */
#define WRAP_NEEDED 3          /* ... and this many consistent wraps when no light is available */
#define LED_BLOCK_MS 1000   /* after an exit the lagging light is not a new loop */
#define PEND_MS 300         /* a parked halving: any wrap to the start applies it; later, one of the new length */
#define EXIT_AFTER_END_BEATS 0.25
#define EXIT_OUTSIDE_BEATS 1.0
#define MAX_ELAPSED_MS 250.0

static const double PAD_PAGE1[8] = { 0.25, 0.5, 1, 2, 4, 8, 16, 32 };
static const double PAD_PAGE2[8] = { 0.75, 1, 1.5, 3, 5, 6, 7, 9 };

static int grid_ok(const track_data *t) { return t && t->nbeats >= 2; }

static int32_t tdiff(uint32_t a, uint32_t b) { return (int32_t)(a - b); }

static double bp(const track_data *t, double ms) { return grid_pos(t->ms, t->nbeats, ms); }

/* The inverse of beat_pos: the time of the 1-based fractional beat p, extrapolated with the
 * first and last interval outside the grid. */
static double b2ms(const track_data *t, double p)
{
    return beat_to_ms(t->ms, t->nbeats, p); /* 1.0.2 (review F10): one copy, with its NaN guard */
}

static double beat_ms_at(const track_data *t, double ms)
{
    double p = bp(t, ms);
    const double beat = b2ms(t, p + 1.0) - b2ms(t, p);
    return beat > 0 && beat <= UINT32_MAX ? beat : 0;
}

/* The loop start for a press at pos: the nearest grid beat, or pos itself when quantize is off. */
static double quant_pos(const track_data *t, double pos, int quantize)
{
    if (!quantize) return pos;
    return b2ms(t, floor(bp(t, pos) + 0.5));
}

/* beats rounded to the nearest quarter beat when within 0.08 of it */
static double snap_len(double beats)
{
    double r = floor(beats * 4.0 + 0.5) / 4.0;
    return fabs(beats - r) <= 0.08 ? r : beats;
}

static double loop_end(const loop_sm *s, const track_data *t)
{
    if (s->end_fixed) return s->end_ms;
    return b2ms(t, bp(t, s->start_ms) + s->len_beats);
}

static void remember(loop_sm *s)
{
    if (s->slip) return; /* a slip loop is never the RELOOP loop */
    s->mem_ok = 1;
    s->mem_start = s->start_ms;
    s->mem_len = s->len_beats;
    s->mem_end_fixed = s->end_fixed;
    s->mem_end = s->end_ms;
    s->mem_exact = s->exact;
}

static void start_loop(loop_sm *s, double start, double len, int end_fixed, double end, int confirmed, int exact,
                       uint32_t now)
{
    s->active = 1;
    s->exact = exact;
    s->slip = 0;
    s->confirmed = confirmed;
    s->start_ms = start;
    s->len_beats = len;
    s->end_fixed = end_fixed;
    s->end_ms = end;
    s->lit_pad = 0;
    s->w_ok = 0;
    s->w_count = 0;
    s->reloop_wait = 0;
    s->jump_armed = 0;
    s->pend_ok = 0;
    s->led_last = now;
    s->led_block = 0;
    s->cue_jump = 0;
    remember(s);
}

static void stop_loop(loop_sm *s, uint32_t now)
{
    s->active = 0;
    s->exact = 0;
    s->slip = 0;
    s->lit_pad = 0;
    s->w_ok = 0;
    s->w_count = 0;
    s->reloop_wait = 0;
    s->jump_armed = 0;
    s->pend_ok = 0;
    s->led_block = 1;
    s->led_block_until = now + LED_BLOCK_MS;
}

void loop_reset(loop_sm *s)
{
    int mode = s->mode, page = s->page_cnt;
    memset(s, 0, sizeof *s);
    s->mode = mode;
    s->page_cnt = page;
}

int loop_kind(const loop_sm *s)
{
    return !s->active ? LOOP_NONE : s->slip ? LOOP_SLIP : LOOP_NORMAL;
}

int loop_slip_origin(const loop_sm *s, double *p0_ms, uint32_t *t0_ms)
{
    if (!s->active || !s->slip) return 0;
    if (p0_ms) *p0_ms = s->slip_p0;
    if (t0_ms) *t0_ms = s->slip_t0;
    return 1;
}

int loop_exact(const loop_sm *s) { return s->active && !s->slip && s->exact; }

int loop_get_end(const loop_sm *s, const track_data *t, double *end_ms)
{
    if (!s->active) return 0;
    const double e = loop_end(s, t);
    if (!isfinite(e)) return 0;
    if (end_ms) *end_ms = e;
    return 1;
}

int loop_wrap_exact(loop_sm *s, double from_ms, double to_ms, uint32_t at_ms, const track_data *t)
{
    if (!s->active || s->slip || s->exact || s->pend_ok || !grid_ok(t) || !isfinite(from_ms) || !isfinite(to_ms)) return 0;
    if (tdiff(at_ms, s->led_last) < -(int32_t)LOOP_LEARN_WRAP_MS) return 0; /* an earlier loop's (one learned at a wrap: that one) */
    const double sb = floor(bp(t, to_ms) + 0.5), fb = bp(t, from_ms);
    if (!isfinite(sb) || !isfinite(fb) || sb < 1.0) return 0;
    const double e = sb + floor((fb - sb) * 4.0 + 0.5) / 4.0, s_ms = b2ms(t, sb), e_ms = b2ms(t, e);
    if (e - sb < LEN_MIN - 1e-9 || fabs((e - sb) - s->len_beats) > 0.1) return 0;
    if (!(to_ms - s_ms >= -LOOP_GRID_MS && to_ms - s_ms <= LOOP_VERIFY_MS)) return 0;
    if (!(from_ms - e_ms >= -LOOP_VERIFY_MS && from_ms - e_ms <= LOOP_GRID_MS)) return 0;
    if (fabs(s_ms - s->start_ms) > WRAP_TOL_MS) return 0; /* another loop's wrap */
    s->start_ms = s_ms;
    s->len_beats = e - sb;
    s->end_fixed = 0;
    s->confirmed = 1;
    s->exact = 1;
    remember(s);
    return 1;
}

int loop_pending(const loop_sm *s) { return s->active && s->pend_ok; }
double loop_pending_len(const loop_sm *s) { return loop_pending(s) ? s->pend_len : 0.0; }

double loop_len_after(const loop_sm *s, int ev, int page2)
{
    if (ev == EV_LOOP4 || ev == EV_CALL_MINUS) return s->active ? (s->pend_ok ? s->pend_len : s->len_beats) / 2.0 : NAN;
    if (ev < EV_PAD1 || ev > EV_PAD8 || s->mode != EV_MODE_BEATLOOP) return NAN;
    const int n = ev - EV_PAD1 + 1, page = page2 >= 0 ? page2 : s->page_cnt;
    if (s->active && s->lit_pad == n && s->lit_page == page) return NAN; /* pad_press: the lit pad ends the loop */
    return page ? PAD_PAGE2[n - 1] : PAD_PAGE1[n - 1];
}

int loop_exits(const loop_sm *s, int ev, int page2)
{
    if (!s->active || s->slip) return 0;
    if (ev == EV_RELOOP) return 1;
    if (ev < EV_PAD1 || ev > EV_PAD8 || s->mode != EV_MODE_BEATLOOP) return 0;
    return s->lit_pad == ev - EV_PAD1 + 1 && s->lit_page == (page2 >= 0 ? page2 : s->page_cnt);
}

int loop_get(const loop_sm *s, double *start_ms, double *len_beats)
{
    if (!s->active) return 0;
    if (start_ms) *start_ms = s->start_ms;
    if (len_beats) *len_beats = s->len_beats;
    return 1;
}

static void arm_jump(loop_sm *s, int quantize, double pos, uint32_t now, const track_data *t)
{
    if (!s->active) return;
    uint32_t w = JUMP_WINDOW_MS;
    if (quantize && grid_ok(t)) w += (uint32_t)beat_ms_at(t, pos); /* the deck jumps at the next beat */
    s->jump_armed = 1;
    s->jump_deadline = now + w;
}

/* A stored loop (type 2) of the track: the hot cue loop of a slot (list 1). */
static const cue_entry *hot_loop(const track_data *t, int slot)
{
    for (int i = 0; i < t->ncue; i++) {
        const cue_entry *c = &t->cue[i];
        if (c->list == 1 && c->hot == slot && c->type == 2 && c->end_ms > c->start_ms) return c;
    }
    return NULL;
}

/* The grid length of a stored loop, to quarter beats; start and end ms stay the file's. */
static double cue_len_beats(const track_data *t, const cue_entry *c)
{
    return snap_len(bp(t, c->end_ms) - bp(t, c->start_ms));
}

static void start_from_cue(loop_sm *s, const track_data *t, const cue_entry *c, int confirmed, uint32_t now)
{
    start_loop(s, c->start_ms, cue_len_beats(t, c), 1, c->end_ms, confirmed, 1, now);
}

/* loop roll probe P3: a wrap of len_obs ms to the start from a whole beat line past the parked length's end and before the
 * old end: the parked change's (the deck runs the new length from there) */
static int park_line(const loop_sm *s, const track_data *t, double len_obs)
{
    const double b0 = bp(t, s->start_ms), k = floor(bp(t, s->start_ms + len_obs) - b0 + 0.5);
    return k > s->pend_len + 1e-6 && k < s->len_beats - 1e-6 && fabs(s->start_ms + len_obs - b2ms(t, b0 + k)) <= WRAP_TOL_MS;
}

/* A new length for the running loop, its start kept (½ / x2, and a BEAT LOOP pad inside the loop: loop roll probe P3). With the
 * head behind the new end the deck may ignore the press, wrap at once, or play on to the next whole beat line from the start
 * (at most the old end: P2, P3), wrap to the start and loop at the new length from there (probe-capture.txt 2496952): park it
 * until a wrap shows which */
static void set_len(loop_sm *s, double nl, double pos, uint32_t now, const track_data *t)
{
    if (pos > b2ms(t, bp(t, s->start_ms) + nl)) {
        s->pend_ok = 1;
        s->pend_len = nl;
        s->pend_deadline = now + PEND_MS;
        s->pend_old_wraps = 0;
        return;
    }
    s->len_beats = nl;
    s->end_fixed = 0;
    s->pend_ok = 0;
    remember(s);
}

static void change_len(loop_sm *s, int halve, double pos, uint32_t now, const track_data *t)
{
    /* the deck's own loop is read: from the parked length, as the deck does (a ×2 takes a parked ½ back); without the read a
     * parked press may have been ignored, and a second ½ parks the same length again */
    const double cur = s->truth && s->pend_ok ? s->pend_len : s->len_beats, lo = s->truth ? DECK_LEN_MIN : LEN_MIN, hi = s->truth ? DECK_LEN_MAX : LEN_MAX;
    double nl = halve ? cur / 2.0 : cur * 2.0;
    if (nl < lo) nl = lo;
    if (nl > hi) nl = hi;
    if (nl == cur) return;
    s->lit_pad = 0;
    set_len(s, nl, pos, now, t);
}

static void pad_press(loop_sm *s, int n, int page2, int quantize, int q_read, double pos, uint32_t now,
                      const track_data *t)
{
    switch (s->mode) {
    case EV_MODE_BEATLOOP: {
        int page = page2 >= 0 ? page2 : s->page_cnt;
        if (page2 >= 0) s->page_cnt = page2;
        if (s->active && s->lit_pad == n && s->lit_page == page) {
            stop_loop(s, now);
            return;
        }
        double len = page ? PAD_PAGE2[n - 1] : PAD_PAGE1[n - 1];
        if (s->active && !s->slip) /* loop roll probe P3: a pad in a running loop keeps its start, sets its length */
            set_len(s, len, pos, now, t);
        else
            start_loop(s, quant_pos(t, pos, quantize), len, 0, 0, 0, q_read == 1, now);
        s->lit_pad = n;
        s->lit_page = page;
        return;
    }
    case EV_MODE_BEATJUMP:
        arm_jump(s, quantize, pos, now, t);
        return;
    case EV_MODE_SLIPLOOP:
        /* a slip loop lasts while the pad is held; its pad lengths are unmeasured on the AZ
         * (the emulator gave 1/2 beat for pad 4), so start with 1/2 and take the length from
         * the first wrap */
        {
        loop_sm keep = *s; /* start_loop would overwrite the RELOOP memory */
        start_loop(s, quant_pos(t, pos, quantize), 0.5, 0, 0, 0, 0, now);
        s->mem_ok = keep.mem_ok;
        s->mem_start = keep.mem_start;
        s->mem_len = keep.mem_len;
        s->mem_end_fixed = keep.mem_end_fixed;
        s->mem_end = keep.mem_end;
        s->mem_exact = keep.mem_exact;
        s->slip = 1;
        s->slip_pad = n;
        s->slip_p0 = pos;
        s->slip_t0 = now;
        }
        return;
    default: { /* HOT CUE, or the mode is not known yet */
        const cue_entry *c = hot_loop(t, n);
        if (c && !(s->active && s->end_fixed && s->start_ms == c->start_ms)) {
            start_from_cue(s, t, c, 1, now);
        } else if (!c) {
            /* loop-arm emulator run 2026-12-09: the jump to a hot cue under a still-held loop light was read as a wrap and
             * started a loop that does not exist */
            s->cue_jump = 1;
            s->cue_jump_until = now + JUMP_WINDOW_MS + (quantize ? (uint32_t)beat_ms_at(t, pos) : 0u);
        }
        return;
    }
    }
}

/* A press while the deck's own loop is fed: what ends or resizes the running loop counts at once (the read shows it up to
 * 80 ms later: an armed cue would still be called after an EXIT), and what loop_len_after and a slip loop's origin need */
static void truth_event(loop_sm *s, int ev, int page2, double pos_ms, uint32_t now_ms, const track_data *t)
{
    const int run = s->active && !s->slip && grid_ok(t);
    if (loop_exits(s, ev, page2)) {
        if (ev != EV_RELOOP && page2 >= 0) s->page_cnt = page2;
        stop_loop(s, now_ms);
        s->pr_ok = 1;
        s->pr_until = now_ms + TRUTH_PRESS_MS;
        return;
    }
    if (ev == EV_LOOP4 || ev == EV_LOOP8 || ev == EV_CALL_MINUS || ev == EV_CALL_PLUS) {
        if (run) {
            change_len(s, ev == EV_LOOP4 || ev == EV_CALL_MINUS, pos_ms, now_ms, t);
            s->pr_ok = 1;
            s->pr_until = now_ms + TRUTH_PRESS_MS;
        }
        if (s->active) s->lit_pad = 0;
        return;
    }
    if (ev < EV_PAD1 || ev > EV_PAD8) return;
    const int n = ev - EV_PAD1 + 1;
    if (s->mode == EV_MODE_BEATLOOP) {
        const int page = page2 >= 0 ? page2 : s->page_cnt;
        if (page2 >= 0) s->page_cnt = page2;
        if (run) { /* a pad in a running loop keeps its start, sets its length (probe P3) */
            set_len(s, page ? PAD_PAGE2[n - 1] : PAD_PAGE1[n - 1], pos_ms, now_ms, t);
            s->pr_ok = 1;
            s->pr_until = now_ms + TRUTH_PRESS_MS;
        }
        s->lit_pad = n;
        s->lit_page = page;
    } else if (s->mode == EV_MODE_SLIPLOOP) {
        s->sp_ok = 1;
        s->sp_pad = n;
        s->sp_p0 = pos_ms;
        s->sp_t0 = now_ms;
    }
}

void loop_event(loop_sm *s, int ev, int page2, int quantize, double pos_ms, uint32_t now_ms,
                const track_data *t)
{
    switch (ev) {
    case EV_MODE_HOTCUE:
    case EV_MODE_BEATLOOP:
    case EV_MODE_SLIPLOOP:
    case EV_MODE_BEATJUMP:
        if (ev == EV_MODE_BEATLOOP) {
            if (s->mode == EV_MODE_BEATLOOP) s->page_cnt ^= 1;
            else s->page_cnt = 0;
        }
        s->mode = ev;
        return;
    default:
        break;
    }
    if (s->truth) {
        truth_event(s, ev, page2, pos_ms, now_ms, t);
        return;
    }
    if (!grid_ok(t)) return;
    int q = quantize != 0; /* -1 (unknown) counts as on, the default */
    switch (ev) {
    case EV_JUMP_PLUS:
    case EV_JUMP_MINUS:
        arm_jump(s, q, pos_ms, now_ms, t);
        break;
    case EV_LOOP4:
    case EV_LOOP8:
        if (s->active) change_len(s, ev == EV_LOOP4, pos_ms, now_ms, t);
        else start_loop(s, quant_pos(t, pos_ms, q), ev == EV_LOOP4 ? 4.0 : 8.0, 0, 0, 0, quantize == 1, now_ms);
        break;
    case EV_CALL_MINUS: /* in a loop as ½ and ×2; without one a memory cue's call, which the playhead shows */
    case EV_CALL_PLUS:
        if (s->active) change_len(s, ev == EV_CALL_MINUS, pos_ms, now_ms, t);
        break;
    case EV_IN:
        s->in_ok = 1;
        s->in_ms = quant_pos(t, pos_ms, q);
        s->in_exact = quantize == 1;
        break;
    case EV_OUT:
        if (s->in_ok) {
            double e = quant_pos(t, pos_ms, q);
            if (e > s->in_ms + 1.0) {
                double len = bp(t, e) - bp(t, s->in_ms);
                if (len >= LEN_MIN) start_loop(s, s->in_ms, len, 0, 0, 0, s->in_exact && quantize == 1, now_ms);
            }
        }
        break;
    case EV_RELOOP:
        if (s->active) stop_loop(s, now_ms);
        else if (s->mem_ok) {
            start_loop(s, s->mem_start, s->mem_len, s->mem_end_fixed, s->mem_end, 1, s->mem_exact, now_ms);
            /* the deck jumps back to the start at once, or with quantize at the next beat */
            s->reloop_wait = 1;
            s->reloop_deadline = now_ms + JUMP_WINDOW_MS + (q ? (uint32_t)beat_ms_at(t, pos_ms) : 0u);
        }
        break;
    case EV_PAD_UP1: case EV_PAD_UP2: case EV_PAD_UP3: case EV_PAD_UP4:
    case EV_PAD_UP5: case EV_PAD_UP6: case EV_PAD_UP7: case EV_PAD_UP8:
        if (s->active && s->slip && s->slip_pad == ev - EV_PAD_UP1 + 1) stop_loop(s, now_ms);
        break;
    default:
        if (ev >= EV_PAD1 && ev <= EV_PAD8) pad_press(s, ev - EV_PAD1 + 1, page2, q, quantize, pos_ms, now_ms, t);
        break;
    }
}

/* A stored loop that contains pos (a loop the presses did not announce). */
static const cue_entry *stored_around(const track_data *t, double pos)
{
    for (int i = 0; i < t->ncue; i++) {
        const cue_entry *c = &t->cue[i];
        if (c->type == 2 && c->end_ms > c->start_ms && pos >= c->start_ms - WRAP_TOL_MS &&
            pos <= c->end_ms + WRAP_TOL_MS)
            return c;
    }
    return NULL;
}

/* The loop moved by delta (a beat jump during the window): start and the file end shift with it. */
static void shift_loop(loop_sm *s, double delta)
{
    s->start_ms += delta;
    if (s->end_fixed) s->end_ms += delta;
    s->exact = 0; /* a measured amount */
    s->jump_armed = 0;
    s->w_ok = 0;
    remember(s);
}

static void observe_active(loop_sm *s, double pos, int playing, uint32_t now, double d, double expect,
                           int bwd, int fwd, int moving, const track_data *t)
{
    double end = loop_end(s, t);
    double l_ms = end - s->start_ms;

    if (s->reloop_wait) {
        /* RELOOP from outside: nothing to judge until the head is back in the loop or the wait ends */
        if (tdiff(now, s->reloop_deadline) > 0 || (pos >= s->start_ms - WRAP_TOL_MS && pos <= end + WRAP_TOL_MS))
            s->reloop_wait = 0;
        else
            return;
    }

    if (s->slip) {
        /* the head jumps forward to the shadow when the pad is released */
        if (moving && fwd) {
            stop_loop(s, now);
            return;
        }
        if (!s->confirmed) { /* the length is not known yet: the first wrap gives it */
            if (bwd && moving && pos >= s->start_ms - WRAP_TOL_MS && pos <= s->start_ms + WRAP_TOL_MS + MAX_ELAPSED_MS) {
                double len_obs = expect - d;
                double len = snap_len(bp(t, pos + len_obs) - bp(t, pos));
                if (len >= LEN_MIN) s->len_beats = len;
                s->end_fixed = 0;
                s->confirmed = 1;
                s->exact = 0;
                remember(s);
            }
            return;
        }
    }

    /* a beat jump moves the loop: shift it, never exit through the region rule */
    if (s->jump_armed && (bwd || fwd)) {
        int is_wrap = bwd && fabs((expect - d) - l_ms) <= WRAP_TOL_MS && fabs(pos - s->start_ms) <= WRAP_TOL_MS * 2;
        if (!is_wrap) {
            shift_loop(s, d - expect);
            return;
        }
    }

    if (bwd && moving) {
        double len_obs = expect - d; /* from - to: the loop length if this is a wrap */
        double from = pos + len_obs;
        int near_start = pos >= s->start_ms - WRAP_TOL_MS && pos <= s->start_ms + WRAP_TOL_MS + MAX_ELAPSED_MS;
        int consistent = fabs(len_obs - l_ms) <= WRAP_TOL_MS;
        if (near_start || !s->confirmed) {
            if (s->pend_ok && near_start && !consistent &&
                (tdiff(now, s->pend_deadline) <= 0 ||
                 fabs(len_obs - (b2ms(t, bp(t, s->start_ms) + s->pend_len) - s->start_ms)) <= WRAP_TOL_MS ||
                 park_line(s, t, len_obs))) {
                s->len_beats = s->pend_len; /* the deck did halve it */
                s->end_fixed = 0;
                s->pend_ok = 0;
                s->confirmed = 1;
                remember(s);
                return;
            }
            if (near_start && consistent) {
                s->confirmed = 1;
                /* a parked halving survives one wrap at the old length (the deck's wrap at the old
                 * end); a second one proves the deck ignored the press */
                if (s->pend_ok && ++s->pend_old_wraps >= 2) s->pend_ok = 0;
                return;
            }
            int near_end = from >= end - WRAP_TOL_MS && from <= end + WRAP_TOL_MS + MAX_ELAPSED_MS;
            if (!s->confirmed && near_end) {
                /* the first wrap corrects start and length: it left from the end, so it is the
                 * deck's own loop, not a jump */
                s->start_ms = pos;
                s->len_beats = snap_len(bp(t, pos + len_obs) - bp(t, pos));
                s->end_fixed = 0;
                s->confirmed = 1;
                s->exact = 0;
                remember(s);
                return;
            }
        }
    }

    if (playing) { /* the exit fallback (the press was missed) */
        double beat = beat_ms_at(t, s->start_ms);
        if (pos > end + EXIT_AFTER_END_BEATS * beat || pos < s->start_ms - EXIT_OUTSIDE_BEATS * beat ||
            pos > end + EXIT_OUTSIDE_BEATS * beat)
            stop_loop(s, now);
    }
}

static void observe_idle(loop_sm *s, double pos, int led_active, uint32_t now, double d, double expect,
                         int bwd, int fwd, int moving, const track_data *t)
{
    if (moving && !bwd && !fwd) {
        /* an Active Loop starts when the head plays across its start */
        for (int i = 0; i < t->ncue; i++) {
            const cue_entry *c = &t->cue[i];
            if (c->list == 0 && c->type == 2 && c->status == 4 && c->end_ms > c->start_ms &&
                s->prev_pos < c->start_ms && c->start_ms <= pos) {
                start_from_cue(s, t, c, 1, now);
                return;
            }
        }
    }
    if (moving && (bwd || fwd) && s->cue_jump) { /* the hot cue's jump: the light that is still held is not a new loop */
        s->cue_jump = 0;
        s->w_ok = 0;
        s->led_block = 1;
        s->led_block_until = now + LED_BLOCK_MS;
        return;
    }
    if (moving && bwd) {
        double len_obs = expect - d;
        int led_ok = led_active && !(s->led_block && tdiff(now, s->led_block_until) < 0);
        double r = s->rate > 0 ? s->rate : 1.0;
        int pair = s->w_ok && fabs(pos - s->w_to) <= WRAP_TOL_MS && fabs(len_obs - s->w_len) <= WRAP_TOL_MS &&
                   fabs((double)tdiff(now, s->w_now) * r - len_obs) <= WRAP_TOL_MS;
        s->w_count = pair ? s->w_count + 1 : 1;
        s->w_ok = 1;
        s->w_to = pos;
        s->w_len = len_obs;
        s->w_now = now;
        /* with a working loop light only the light decides; without one, several equal wraps */
        int enough = s->led_ever ? led_ok : s->w_count >= WRAP_NEEDED;
        if (enough && bp(t, pos + len_obs) - bp(t, pos) >= WRAP_MIN_BEATS) {
            double len = snap_len(bp(t, pos + len_obs) - bp(t, pos));
            start_loop(s, pos, len, 0, 0, 1, 0, now);
        }
        return;
    }
    if (fwd || bwd) s->w_ok = 0;
}

#define SLIP_PRESS_MS 1000u /* a SLIP LOOP pad press this recent is the slip loop's origin */

static int truth_same(const loop_truth *a, const loop_truth *b)
{
    return a->active == b->active && a->slip == b->slip && a->num == b->num && a->den == b->den && a->in_ms == b->in_ms &&
           a->out_ms == b->out_ms;
}

/* review I3: the ends a loop with a size takes: on the beat lines (a whole line, and its size on from it) when the deck's lie
 * within TRUTH_GRID_MS of them, else the deck's own */
static void truth_ends(const loop_truth *tr, double len, const track_data *t, double *in, double *out)
{
    *in = tr->in_ms;
    *out = tr->out_ms;
    if (tr->num <= 0) return;
    const double b = floor(bp(t, tr->in_ms) + 0.5), li = b2ms(t, b), lo = b2ms(t, b + len);
    if (isfinite(li) && isfinite(lo) && fabs(li - tr->in_ms) <= TRUTH_GRID_MS && fabs(lo - tr->out_ms) <= TRUTH_GRID_MS) {
        *in = li;
        *out = lo;
    }
}

/* start, length and end from the deck's loop; normal loops are remembered for RELOOP */
static void truth_take(loop_sm *s, const loop_truth *tr, double len, const track_data *t)
{
    double in, out;
    truth_ends(tr, len, t, &in, &out);
    s->start_ms = in;
    s->len_beats = len;
    s->end_fixed = 1;
    s->end_ms = out;
    s->confirmed = 1;
    s->exact = !tr->slip;
    s->pend_ok = 0;
    remember(s);
}

/* No news this tick (review M2): under the deck's loop, the last one stays for TRUTH_GRACE_MS; then the guess decides */
static void truth_none(loop_sm *s, uint32_t now_ms)
{
    if (!s->truth) return;
    if (!s->null_ok) {
        s->null_ok = 1;
        s->null_since = now_ms;
    }
    if (tdiff(now_ms, s->null_since) >= 0 && (uint32_t)tdiff(now_ms, s->null_since) < TRUTH_GRACE_MS) return;
    s->truth = 0;
    s->null_ok = 0;
}

void loop_truth_feed(loop_sm *s, const loop_truth *tr, double pos_ms, int playing, uint32_t now_ms, const track_data *t)
{
    if (!grid_ok(t)) {
        s->truth = 0;
        s->null_ok = 0;
        return;
    }
    if (!isfinite(pos_ms) || !tr || (tr->active && tr->num > 0 && tr->den <= 0)) {
        truth_none(s, now_ms);
        return;
    }
    double len = 0.0;
    if (tr->active) {
        const double span = bp(t, tr->out_ms) - bp(t, tr->in_ms);
        len = tr->num > 0 && tr->den > 0 ? (double)tr->num / (double)tr->den : span;
        /* not a loop on this grid, or (review M1) its size and its ends from two different loops: no news */
        if (!(len > 0.0) || !isfinite(len) || !isfinite(span) || !(tr->out_ms > tr->in_ms) ||
            (tr->num > 0 && fabs(span - len) > TRUTH_LEN_TOL_BEATS)) {
            truth_none(s, now_ms);
            return;
        }
    }
    const int first = !s->truth;
    s->truth = 1;
    s->null_ok = 0;
    if (s->pr_ok) {
        const int old = !first && tr->active && s->tr_last.active && truth_same(tr, &s->tr_last);
        if (old && tdiff(now_ms, s->pr_until) < 0) return; /* the loop from before the press */
        s->pr_ok = 0;
        if (old && s->active) { /* the deck did not take the press, or had this length already */
            if (s->pend_ok && fabs(s->pend_len - len) < 1e-9 && playing && pos_ms > tr->out_ms) return; /* parked still */
            truth_take(s, tr, len, t);
            return;
        }
    }
    if (!tr->active) {
        if (s->active) stop_loop(s, now_ms);
        s->tr_last = *tr;
        return;
    }
    const int same = !first && s->active && truth_same(tr, &s->tr_last);
    if (same) {
        /* a parked shorter length: taken once the head is back inside it or wraps (the deck's wrap), or stopped */
        const int wrapped = s->have_prev && s->prev_playing && pos_ms < s->prev_pos - (double)JUMP_MS;
        if (s->pend_ok && s->active &&
            (!playing || wrapped || (pos_ms >= tr->in_ms - WRAP_TOL_MS && pos_ms <= tr->out_ms)))
            truth_take(s, tr, len, t);
        return;
    }
    const loop_truth prev = s->tr_last;
    s->tr_last = *tr;
    if (first || !s->active || !prev.active || prev.slip != tr->slip) { /* a new loop */
        const int lp = s->lit_pad, lpg = s->lit_page;
        const loop_sm keep = *s;
        double in, out;
        truth_ends(tr, len, t, &in, &out);
        start_loop(s, in, len, 1, out, 1, !tr->slip, now_ms);
        if (s->mode == EV_MODE_BEATLOOP) {
            s->lit_pad = lp;
            s->lit_page = lpg;
        }
        if (tr->slip) {
            s->mem_ok = keep.mem_ok; /* a slip loop is never the RELOOP loop */
            s->mem_start = keep.mem_start;
            s->mem_len = keep.mem_len;
            s->mem_end_fixed = keep.mem_end_fixed;
            s->mem_end = keep.mem_end;
            s->mem_exact = keep.mem_exact;
            s->slip = 1;
            s->exact = 0;
            const int pressed = s->sp_ok && tdiff(now_ms, s->sp_t0) >= 0 && (uint32_t)tdiff(now_ms, s->sp_t0) <= SLIP_PRESS_MS;
            s->slip_pad = pressed ? s->sp_pad : 0;
            s->slip_p0 = pressed ? s->sp_p0 : pos_ms;
            s->slip_t0 = pressed ? s->sp_t0 : now_ms;
        }
        s->sp_ok = 0;
        return;
    }
    /* the running loop changed: a shorter one with the same start while the head plays past its new end is parked (review
     * I2: by the deck's own end, no tolerance: a head read past it has not wrapped there) */
    /* the length the head still runs: the parked change's old one, else the read's before this one (a press may have run ahead) */
    const double was = s->pend_ok ? s->len_beats : prev.num > 0 && prev.den > 0 ? (double)prev.num / (double)prev.den : bp(t, prev.out_ms) - bp(t, prev.in_ms);
    if (tr->in_ms == prev.in_ms && len < was && playing && pos_ms > tr->out_ms + LOOP_GRID_MS) {
        if (!s->pend_ok) truth_take(s, &prev, was, t); /* the old length until the wrap, also when the press ran ahead */
        s->pend_ok = 1;
        s->pend_len = len;
        s->pend_deadline = now_ms + PEND_MS;
        s->pend_old_wraps = 0;
        return;
    }
    truth_take(s, tr, len, t);
}

void loop_observe(loop_sm *s, double pos_ms, int playing, int led_active, uint32_t now_ms,
                  const track_data *t)
{
    if (!isfinite(pos_ms)) { loop_reset(s); return; }
    if (led_active) s->led_ever = 1;
    if (s->jump_armed && tdiff(now_ms, s->jump_deadline) > 0) s->jump_armed = 0;
    if (s->cue_jump && tdiff(now_ms, s->cue_jump_until) > 0) s->cue_jump = 0;

    if (grid_ok(t) && s->have_prev) {
        double elapsed = tdiff(now_ms, s->prev_now);
        if (elapsed < 0) elapsed = 0;
        if (elapsed > MAX_ELAPSED_MS) elapsed = MAX_ELAPSED_MS;
        int moving = playing && s->prev_playing;
        double expect = moving ? elapsed : 0.0;
        double d = pos_ms - s->prev_pos;
        int bwd = d < -(double)JUMP_MS;
        int fwd = (d - expect) > (double)JUMP_MS;
        if (moving && !bwd && !fwd && elapsed > 0) {
            double r = d / elapsed;
            if (r < 0) r = 0;
            if (r > 3) r = 3;
            s->rate = 0.9 * (s->rate > 0 ? s->rate : 1.0) + 0.1 * r;
        }
        if (s->truth) {
            /* the deck's own loop decides (loop_truth_feed): only the record of the playhead */
        } else if (s->active) {
            observe_active(s, pos_ms, playing, now_ms, d, expect, bwd, fwd, moving, t);
        } else {
            observe_idle(s, pos_ms, led_active, now_ms, d, expect, bwd, fwd, moving, t);
        }
    }

    if (grid_ok(t) && !s->truth) {
        if (s->active) {
            /* led_active is already held 600 ms by the reader: when it drops (and the light had
             * time to follow the press) the loop ended without us seeing the press */
            if (s->led_ever && !led_active && tdiff(now_ms, s->led_last) > LED_START_GRACE_MS)
                stop_loop(s, now_ms);
        } else if (led_active && !(s->led_block && tdiff(now_ms, s->led_block_until) < 0)) {
            /* the light says a loop runs but no press was seen: a stored or remembered loop */
            const cue_entry *c = stored_around(t, pos_ms);
            if (c) {
                start_from_cue(s, t, c, 1, now_ms);
            } else if (s->mem_ok) {
                double e = s->mem_end_fixed ? s->mem_end : b2ms(t, bp(t, s->mem_start) + s->mem_len);
                if (pos_ms >= s->mem_start - WRAP_TOL_MS && pos_ms <= e + WRAP_TOL_MS)
                    start_loop(s, s->mem_start, s->mem_len, s->mem_end_fixed, s->mem_end, 0, s->mem_exact, now_ms);
            }
        }
    }

    s->prev_pos = pos_ms;
    s->prev_now = now_ms;
    s->prev_playing = playing;
    s->have_prev = 1;
}
