/* SPDX-License-Identifier: GPL-3.0-only
 *
 * pending: see pending.h. Pure functions of (state, press, world); no globals, no core calls.
 */
#include "pending.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "cueplan.h"
#include "hotcue.h"
#include "deckjump.h"
#include "startplan.h"
#include "tunables.h"
#include "grid.h"

static void set_label(pj_label *l, int state, int icon, uint32_t chip, const char *words, const char *suffix, int count)
{
    memset(l, 0, sizeof *l);
    l->state = state;
    l->icon = icon;
    l->chip = chip;
    snprintf(l->words, sizeof l->words, "%s", words);
    snprintf(l->suffix, sizeof l->suffix, "%s", suffix);
    l->count = count;
}

static void say(pa_out *out, int state, const char *words, int hold_ms)
{
    set_label(&out->lab, state, LI_NONE, PHRASE_BAD_RGB, words, "", -1);
    out->label = 1;
    out->hold_ms = hold_ms;
}
static void refuse(pa_out *out, const char *words) { say(out, LB_REFUSED, words, LABEL_HOLD_MS); }

/* 1.1.2: why a deck cannot be planned from. The own deck says it in one text, a reference deck behind "Deck N:". */
enum { OC_NONE, OC_READING, OC_NOTFOUND, OC_NOGRID, OC_NOPHRASE, OC_UNKNOWN, OC_TEMPO, OC_POSITION };
static int own_cause(const pa_deck *d)
{
    if (d->data == PD_WAIT) return OC_READING;
    if (d->data == PD_NOANALYSIS) {
        switch (d->why) {
        case PW_NOFILE: return OC_NOTFOUND;
        case PW_BADGRID: return OC_NOGRID;
        case PW_OTHER: return OC_UNKNOWN;
        default: return OC_NOPHRASE;
        }
    }
    if (d->data != PD_OK) return OC_UNKNOWN;
    if (d->nruns < 1) return OC_NOPHRASE;
    if (!d->td || !d->runs) return OC_UNKNOWN;
    if (d->td->nbeats < 2) return OC_NOGRID;
    if (!isfinite(d->bpm) || !(d->bpm > 0.0)) return OC_TEMPO;
    /* 1.0.1: the stretch before beat 1 is a real position (a deck parked on the first beat can read a hair before it);
       only a position before the track's start (time 0) is not */
    if (!isfinite(d->p) || d->p < grid_pos(d->td->ms, d->td->nbeats, 0.0) - 1e-9 || d->p > d->td->nbeats) return OC_POSITION;
    return OC_NONE;
}
static const char *own_text(int oc)
{
    switch (oc) {
    case OC_READING: return LBT_READING;
    case OC_NOTFOUND: return LBT_NOTFOUND;
    case OC_NOGRID: return LBT_NOGRID;
    case OC_NOPHRASE: return LBT_NOANALYSIS;
    case OC_TEMPO: return LBT_NOTREADY;
    case OC_POSITION: return LBT_PASTGRID;
    default: return LBT_NA;
    }
}
/* The refusal when the reference deck ref cannot give the plan. nobar: the planner found its change without a grid
 * downbeat (SP_REF_NOBAR / CP_REF_NOBAR). When ref is the deck itself, the own-deck texts. Anything the planner gave no
 * reason for says Not available, never a text that blames a track. */
static void ref_refuse(pa_out *out, const pa_world *w, int ref, int deck, int nobar)
{
    int oc = ref >= 0 && ref < PJ_DECKS ? own_cause(&w->d[ref]) : OC_UNKNOWN;
    if (ref == deck) {
        refuse(out, oc != OC_NONE ? own_text(oc) : nobar ? LBT_NOBAR : LBT_NA);
        return;
    }
    const char *f;
    switch (oc) {
    case OC_READING: f = LBT_REF_READING; break;
    case OC_NOTFOUND: f = LBT_REF_NOTFOUND; break;
    case OC_NOGRID: f = LBT_REF_NOGRID; break;
    case OC_NOPHRASE: f = LBT_REF_NOPHRASES; break;
    case OC_TEMPO: case OC_POSITION: f = LBT_REF_NOTREADY; break;
    case OC_NONE: f = nobar ? LBT_REF_NOBAR : NULL; break;
    default: f = NULL; break;
    }
    if (!f) { refuse(out, LBT_NA); return; }
    char words[40];
    snprintf(words, sizeof words, f, ref + 1);
    refuse(out, words);
}

void pa_init(pa_state *s)
{
    memset(s, 0, sizeof *s);
    s->latency_s = START_LATENCY_MS / 1000.0;
    s->hot_latency_s = HC_START_LATENCY_MS / 1000.0;
}

void pa_set_latency(pa_state *s, double latency_s)
{
    if (isfinite(latency_s) && latency_s >= 0.0 && latency_s < 1.0) s->latency_s = latency_s;
}

void pa_set_hot_latency(pa_state *s, double latency_s)
{
    if (isfinite(latency_s) && latency_s >= 0.0 && latency_s < 1.0) s->hot_latency_s = latency_s;
}

static int is_search(int kind) { return kind == PA_REPEAT || kind == PA_SKIP || kind == PA_START; }
/* the slot's request is a deckstart one (cancelled with ds_cancel, answered by pa_start_*) */
static int slot_is_start(const pa_slot *sl) { return sl->kind == PA_START || (sl->kind == PA_CUE && sl->cue_paused); }

/* The slot's pending action is over: ask for its request to be withdrawn, show Cancelled. */
static uint32_t waiting_seq(const pa_slot *sl)
{
    return sl->kind == PA_CUE && sl->park == CUE_PARKING ? sl->park_seq : sl->seq;
}
static int waiting_start(const pa_slot *sl)
{
    return slot_is_start(sl) && !(sl->kind==PA_CUE && sl->park==CUE_PARKING);
}
static void cancel_slot(pa_slot *sl, pa_out *out)
{
    if (waiting_seq(sl) || !out->cancel_seq) { /* loop roll: never drops a withdrawal made earlier in this tick (hold_begin) */
        out->cancel_seq = waiting_seq(sl);
        out->cancel_ds = waiting_start(sl);
    }
    say(out, LB_CANCELLED, LBT_CANCELLED, LABEL_HOLD_MS);
    memset(sl, 0, sizeof *sl);
}

/* Starts the slot's timed request from its at/target and the world's QUANTIZE. 0 = not possible. */
static int build_at(pa_slot *sl, const pa_deck *d, const pa_world *w, pa_out *out)
{
    if (!jump_at_bar(d->td->ms, d->td->nbeats, sl->at, sl->target, w->quantize, &out->r)) return 0;
    out->req = PR_AT;
    sl->q = w->quantize;
    sl->seq = 0;
    return 1;
}

static int run_of(const pa_deck *d)
{ /* the last run with start <= p, -1 before the first */
    int r = -1;
    for (int i = 0; i < d->nruns; i++)
        if (d->runs[i].start <= d->p) r = i;
    return r;
}

static double run_end(const pa_deck *d, int idx)
{ /* the first beat after run idx; the last run ends at end_beat, which is exclusive */
    return idx + 1 < d->nruns ? d->runs[idx + 1].start : d->td->end_beat;
}

/* The landing of a playing jump from the whole beat `at` into run idx: the first beat t >= the run's start with
 * (t - at) % 4 == 0, so the jump moves whole bars. 0 = it is not inside the run or not inside the grid. */
static int land(const pa_deck *d, int idx, double at, double *t)
{
    double t0 = d->runs[idx].start;
    double m = fmod(at - t0, 4.0);
    if (m < 0) m += 4.0;
    double t1 = t0 + m;
    if (d->wave && t1 != t0) return 0; /* a pickup is not a whole-bar jump */
    if (t1 >= run_end(d, idx) || t1 > d->td->nbeats || t1 < 1.0) return 0;
    *t = t1;
    return 1;
}

static void start_slot(pa_slot *sl, int kind, const pa_deck *d, const pa_world *w, double at, double target)
{
    memset(sl, 0, sizeof *sl);
    sl->kind = kind;
    sl->at = at;
    sl->target = target;
    sl->q = w->quantize;
    sl->p_last = d->p;
    sl->t_last = w->now_ms;
    sl->cid = d->cid;
    sl->playing = d->playing;
}

static void ts_label(pa_slot *sl, const pa_deck *d, int idx)
{
    char suffix[16] = "";
    int k = sl->dir0 == PB_TS_NEXT ? 1 + sl->step : 1 - sl->step;
    if (k >= 2) snprintf(suffix, sizeof suffix, "%d phrases", k);
    const phrase_run *r = &d->runs[idx];
    set_label(&sl->lab, LB_WAITS, sl->dir0 == PB_TS_NEXT ? LI_TS_NEXT : LI_TS_PREV, r->rgb, phrase_name(r->fam), suffix,
              count_beats(sl->at - d->p));
}

static int bar_ahead(const pa_deck *d, double *b)
{ /* D23: the first bar start at least BAR_MIN_LEAD_MS after the press position */
    const track_data *t = d->td;
    double p0 = beat_to_ms(t->ms, t->nbeats, d->p);
    if (!isfinite(d->p) || d->p > t->nbeats) return 0;
    int i = (int)floor(fmax(0,d->p)) + 1;
    if (i < 1) i = 1;
    for (; i <= t->nbeats; i++)
        if (t->bar[i - 1] == 1 && beat_to_ms(t->ms, t->nbeats, i) - p0 >= BAR_MIN_LEAD_MS) {
            *b = i;
            return 1;
        }
    return 0;
}

/* TRACK SEARCH on a playing deck, nothing pending (or the pending action is being replaced). */
static void ts_playing_new(pa_slot *sl, int deck_press, const pa_deck *d, const pa_world *w, pa_out *out)
{
    double b;
    if (!bar_ahead(d, &b)) { refuse(out, LBT_NOBAR); return; }
    int ri = run_of(d), idx;
    if (deck_press == PB_TS_NEXT) {
        /* In the last bar the ordinary file rule can skip the change
         * under the finger. A wave press must never silently pass it. */
        if (d->wave && ri+1 < d->nruns && d->runs[ri+1].start <= b) {
            refuse(out, LBT_NOTREADY);
            return;
        }
        idx = -1;
        for (int i = 0; i < d->nruns; i++)
            if (d->runs[i].start > b) { idx = i; break; }
        if (idx < 0) { refuse(out, LBT_LAST); return; }
    } else {
        idx = ri;
        if (ri >= 0 && d->p < d->runs[ri].start + 4) idx = ri - 1;
        if (idx < 0) { refuse(out, LBT_FIRST); return; }
    }
    double target;
    if (!land(d, idx, b, &target)) { refuse(out, LBT_NOBAR); return; }
    pa_slot n;
    start_slot(&n, PA_TS, d, w, b, target);
    n.dir0 = deck_press;
    n.ix0 = idx;
    if (!build_at(&n, d, w, out)) { refuse(out, LBT_NA); return; }
    ts_label(&n, d, idx);
    out->lab = n.lab;
    out->label = 1;
    out->hold_ms = 0;
    *sl = n;
}

static void ts_step(pa_slot *sl, int deck_press, const pa_deck *d, const pa_world *w, pa_out *out)
{
    int fwd = deck_press == PB_TS_NEXT;
    int step = sl->step + (fwd ? 1 : -1);
    /* the line: ... X-1, X | no jump | X+1, X+2 ...; stepping back to "no jump" cancels */
    if ((sl->dir0 == PB_TS_NEXT && step < 0) || (sl->dir0 == PB_TS_PREV && step > 0)) {
        cancel_slot(sl, out);
        return;
    }
    int idx = sl->ix0 + step;
    if (idx < 0) { refuse(out, LBT_FIRST); return; }
    if (idx >= d->nruns) { refuse(out, LBT_LAST); return; }
    pa_slot n = *sl;
    n.step = step;
    if (!land(d, idx, n.at, &n.target)) { refuse(out, LBT_NOBAR); return; }
    pa_out tmp;
    memset(&tmp, 0, sizeof tmp);
    if (!build_at(&n, d, w, &tmp)) { refuse(out, LBT_NA); return; }
    out->r = tmp.r;
    out->req = PR_AT;
    out->cancel_seq = waiting_seq(sl);
    n.p_last = d->p;
    n.t_last = w->now_ms;
    ts_label(&n, d, idx);
    out->lab = n.lab;
    out->label = 1;
    out->hold_ms = 0;
    *sl = n;
}

static void ts_paused(int deck_press, const pa_deck *d, pa_out *out)
{
    phrase_view v; /* the phrase of the position the display shows (a stopped deck snaps to its beat); the distance is exact */
    phrase_at(d->runs, d->nruns, d->td->end_beat, beat_snap(d->p), &v);
    int next = deck_press == PB_TS_NEXT;
    int ok = next ? jump_next(&v, d->p, &out->r) : jump_prev(&v, d->p, &out->r);
    if (!ok || out->r.n == 0) {
        memset(&out->r, 0, sizeof out->r);
        refuse(out, next ? LBT_LAST : LBT_FIRST);
        return;
    }
    int idx = v.next;
    if (!next) {
        double shown = beat_snap(d->p);
        idx = (shown - v.cur_start < 1.0) ? v.cur - 1 : v.cur;
    }
    out->req = PR_NOW;
    if (idx >= 0 && idx < d->nruns)
        set_label(&out->lab, LB_DONE, next ? LI_TS_NEXT : LI_TS_PREV, d->runs[idx].rgb, phrase_name(d->runs[idx].fam), "", -1);
    else
        set_label(&out->lab, LB_DONE, next ? LI_TS_NEXT : LI_TS_PREV, PHRASE_BAD_RGB, "", "", -1);
    out->label = 1;
    out->hold_ms = LABEL_HOLD_MS;
}

/* Repeat / Skip of the phrase the deck is in (playing, Phrase mode). */
static void search_new(pa_slot *sl, int deck_press, const pa_deck *d, const pa_world *w, pa_out *out)
{
    int P = run_of(d);
    if (P < 0) { refuse(out, LBT_NA); return; } /* before the first phrase: the track is not to blame */
    int repeat = deck_press == PB_S_BACK;
    /* a phrase ends where the next one starts, the last one at end_beat (exclusive) */
    double e = run_end(d, P);
    if (d->p >= e - 1) { /* in the phrase's last beat: the next phrase is the one acted on */
        if (++P >= d->nruns) { refuse(out, LBT_LAST); return; }
        e = run_end(d, P);
    }
    if (e > d->td->nbeats) { refuse(out, LBT_LAST); return; }
    int idx, kind;
    double target;
    char words[40];
    if (repeat) {
        kind = PA_REPEAT;
        idx = P;
        if (!land(d, P, e, &target)) { refuse(out, LBT_NOBAR); return; }
        snprintf(words, sizeof words, "Repeat %s", phrase_name(d->runs[P].fam));
    } else {
        kind = PA_SKIP;
        if (P + 2 >= d->nruns) { refuse(out, LBT_LAST); return; } /* D7 */
        idx = P + 1;
        if (!land(d, P + 2, e, &target)) { refuse(out, LBT_NOBAR); return; }
        snprintf(words, sizeof words, "Skip %s", phrase_name(d->runs[P + 1].fam));
    }
    pa_slot n;
    start_slot(&n, kind, d, w, e, target);
    if (!build_at(&n, d, w, out)) { refuse(out, LBT_NA); return; }
    set_label(&n.lab, LB_WAITS, repeat ? LI_S_BACK : LI_S_FWD, d->runs[idx].rgb, words, "", count_beats(e - d->p));
    out->lab = n.lab;
    out->label = 1;
    out->hold_ms = 0;
    *sl = n;
}

/* Start with the phrase: ▶▶ on a paused deck, nothing pending. The playing deck is picked, the start planned from both
 * decks' grids and phrases (startplan.c), the request goes to deckstart. */
static void start_new(pa_slot *sl, int deck, const pa_state *s, const pa_deck *d, const pa_world *w, pa_out *out)
{
    if (d->start_state == DS_OFF_FAILED) { refuse(out, LBT_NA); return; }
    if (d->start_state == DS_OFF_NOT_CAPTURED) { refuse(out, LBT_NOTREADY); return; }
    sp_plan pl;
    switch (sp_plan_make(w, deck, s->latency_s, &pl)) {
    case SP_OK: break;
    case SP_NO_PLAYING: refuse(out, LBT_NOPLAYING); return;
    case SP_NO_MASTER: refuse(out, LBT_NOMASTER); return;
    case SP_REF_LOOP: refuse(out, LBT_LOOP); return;
    case SP_LAST: /* the playing deck's position past its grid has no change ahead: that is its position, not a last phrase */
        if (own_cause(&w->d[sp_pick_ref(w, deck)]) == OC_POSITION) ref_refuse(out, w, sp_pick_ref(w, deck), deck, 0);
        else refuse(out, LBT_LAST);
        return;
    case SP_REF_NOBAR: ref_refuse(out, w, sp_pick_ref(w, deck), deck, 1); return;
    default: ref_refuse(out, w, sp_pick_ref(w, deck), deck, 0); return;
    }
    if (d->wave && pl.tgt_beat != d->runs[0].start && pl.tgt_beat < run_end(d, 0)) {
        refuse(out, LBT_NOBAR); /* never snap a wave pickup to an unmarked downbeat */
        return;
    }
    ds_req req;
    if (!sp_make_req(w, deck, &pl, &req)) { refuse(out, LBT_NA); return; }
    pa_slot n;
    start_slot(&n, PA_START, d, w, pl.change_beat, pl.tgt_beat);
    if (d->standing) { /* the deck's flag still reads 1 from a stop or a jump: it is a paused deck, and the flag will fall */
        n.playing = 0;
        n.settle = 1;
    }
    n.ref = pl.ref;
    n.ref_cid = w->d[pl.ref].cid;
    n.ref_p_last = w->d[pl.ref].p;
    n.ref_t_last = w->now_ms;
    char words[40];
    snprintf(words, sizeof words, "Start with deck %d", pl.ref + 1);
    set_label(&n.lab, LB_WAITS, LI_PLAY, pl.chip, words, "", pl.count);
    out->req = PR_START;
    out->ds = req;
    out->lab = n.lab;
    out->label = 1;
    out->hold_ms = 0;
    *sl = n;
}

/* 1 when the playing deck of a pending start is no longer where it should be (stopped, jumped, looping, another track,
 * its data gone). Updates the deviation baseline when it is fine. The stop is not trusted within the hold after a call
 * of that deck (D20). */
static int start_ref_bad(pa_slot *sl, const pa_world *w)
{
    const pa_deck *r = &w->d[sl->ref];
    if (r->data != PD_OK || !r->td || !r->runs || r->nruns < 1) return 1;
    double elapsed = (double)(int32_t)(w->now_ms - sl->ref_t_last) / 1000.0;
    double expect = sl->ref_p_last + elapsed * r->bpm / 60.0;
    int hold = r->has_call && (int32_t)(w->now_ms - r->last_call_ms) < PLAYFLAG_HOLD_MS;
    if (!isfinite(r->p) || !isfinite(expect) || fabs(r->p - expect) > PA_DEV_BEATS || r->looping || (!r->playing && !hold) ||
        r->cid != sl->ref_cid)
        return 1;
    sl->ref_p_last = r->p;
    sl->ref_t_last = w->now_ms;
    return 0;
}

void pa_press(pa_state *s, int deck, int press, const pa_world *w, pa_out *out)
{
    memset(out, 0, sizeof *out);
    if (deck < 0 || deck >= PJ_DECKS) return;
    pa_slot *sl = &s->s[deck];
    const pa_deck *d = &w->d[deck];
    if (sl->kind != PA_NONE && sl->fired) return; /* D22: the self-check is running; nothing starts */
    int ts = press == PB_TS_NEXT || press == PB_TS_PREV;
    int playing = d->playing && !d->standing; /* F1: the press-time choice goes by the motion state, not by the 250 ms flag alone */
    int start = !playing && !ts; /* a SEARCH press on a paused deck is the start's, not a jump's: the jump facade does not matter */
    if (d->data == PD_EMPTY) { refuse(out, LBT_NOTRACK); return; }
    if (!start && d->jump_state == DJ_OFF_FAILED) { refuse(out, LBT_OFF); return; }
    if (!start && d->jump_state == DJ_OFF_NOT_CAPTURED) { refuse(out, LBT_NOTREADY); return; }
    int oc = own_cause(d);
    if (oc != OC_NONE) { refuse(out, own_text(oc)); return; }
    if (d->looping) { refuse(out, LBT_LOOP); return; }

    if (!playing) {
        if (ts) {
            uint32_t old = waiting_seq(sl);
            int old_ds = waiting_start(sl);
            ts_paused(press, d, out);
            if (out->req == PR_NOW && sl->kind != PA_NONE) { /* a stale pending action (or a start): replaced */
                out->cancel_seq = old;
                out->cancel_ds = old_ds;
                memset(sl, 0, sizeof *sl);
            }
        } else if (sl->kind == PA_CUE && press == PB_S_FWD) { /* the cue is replaced by a start (refused: the cue stays) */
            pa_slot old = *sl, n;
            memset(&n, 0, sizeof n);
            start_new(&n, deck, s, d, w, out);
            if (n.kind != PA_NONE) {
                out->cancel_seq = waiting_seq(&old);
                out->cancel_ds = waiting_start(&old);
                *sl = n;
            }
        } else if (sl->kind != PA_NONE) {
            cancel_slot(sl, out); /* a second SEARCH press, either way */
        } else if (press == PB_S_FWD) {
            start_new(sl, deck, s, d, w, out);
        } /* else: D6, nothing */
        return;
    }

    if (sl->kind == PA_NONE) {
        if (ts) ts_playing_new(sl, press, d, w, out);
        else search_new(sl, press, d, w, out);
        return;
    }
    if (ts && sl->kind == PA_TS) { ts_step(sl, press, d, w, out); return; }
    if (!ts && is_search(sl->kind)) { cancel_slot(sl, out); return; }
    /* a press from the other group replaces the pending action */
    pa_slot old = *sl;
    pa_slot n;
    memset(&n, 0, sizeof n);
    pa_out tmp;
    memset(&tmp, 0, sizeof tmp);
    if (ts) ts_playing_new(&n, press, d, w, &tmp);
    else search_new(&n, press, d, w, &tmp);
    if (n.kind == PA_NONE) { /* the new action was refused: the old one stays */
        *out = tmp;
        return;
    }
    *out = tmp;
    out->cancel_seq = waiting_seq(&old);
    out->cancel_ds = waiting_start(&old);
    *sl = n;
}

/* 1 when the deck itself is no longer where its pending action expects it (off its position, looping, flipped between playing and
 * paused, another track). */
static int own_moved(const pa_slot *sl, const pa_deck *d, const pa_world *w)
{
    double elapsed = (double)(int32_t)(w->now_ms - sl->t_last) / 1000.0;
    double expect = sl->p_last + elapsed * d->bpm / 60.0 * (sl->playing ? 1.0 : 0.0);
    int hold = d->has_call && (int32_t)(w->now_ms - d->last_call_ms) < PLAYFLAG_HOLD_MS; /* D20 */
    /* a start made on a standing deck: only the deck truly moving (flag 1 and a playback step) is a flip; the flag falling or
     * staying is not. A false "still" can only hide a start from this rule (the worker drops a start of a moving deck too) */
    int flipped = sl->settle ? d->playing && !d->standing && !hold : d->playing != sl->playing && !hold;
    return !isfinite(d->p) || !isfinite(expect) || fabs(d->p - expect) > PA_DEV_BEATS || d->looping || flipped || d->cid != sl->cid;
}

/* ---- PA_CUE ---- */

/* 1.2.0 (loop-arm) design §1: deck d's loop of len beats on whole beat lines, each end within LOOP_GRID_MS of its line. Loop
 * roll: a loop shorter than a beat ends on a quarter line from its whole-beat start. Without check_end (a halving parked: its
 * end is not the deck's yet) the length itself must be whole or a quarter. 0 = not. */
static int loop_snap_tol(const pa_deck *d, double len, int check_end, double tol_ms, double *ls, double *le)
{
    if (!d->td || !(len > 0.0) || !isfinite(len) || !isfinite(d->loop_start)) return 0;
    const uint32_t *ms = d->td->ms;
    const int nb = d->td->nbeats;
    const double s = floor(d->loop_start + 0.5);
    const double e = len >= 1.0 - 1e-6 ? floor(d->loop_start + len + 0.5) : s + floor(len * 4.0 + 0.5) / 4.0;
    if (s < 1.0 || e > nb || e - s < 0.25 - 1e-9) return 0;
    if (!(fabs(beat_to_ms(ms, nb, d->loop_start) - beat_to_ms(ms, nb, s)) <= tol_ms)) return 0;
    if (check_end) { /* review F2: the loop's own end (a stored loop's from its file), not its start and snapped length */
        if (!(fabs(d->loop_end_ms - beat_to_ms(ms, nb, e)) <= tol_ms)) return 0;
    } else if (fabs((e - s) - len) > 1e-3) {
        return 0;
    }
    *ls = s;
    *le = e;
    return 1;
}
static int loop_snap_len(const pa_deck *d, double len, int check_end, double *ls, double *le)
{
    return loop_snap_tol(d, len, check_end, LOOP_GRID_MS, ls, le);
}
static int loop_snap(const pa_deck *d, double *ls, double *le) { return loop_snap_len(d, d->loop_len, 1, ls, le); }

/* wall ms of the deck from beat a to beat b at its live tempo (NAN when not known) */
static double loop_wall_ms(const pa_deck *d, double a, double b)
{
    double spb = sp_spb_at(d, d->p), rate = d->bpm * spb / 60.0;
    if (!(rate > 0.0) || !isfinite(rate)) return NAN;
    return (beat_to_ms(d->td->ms, d->td->nbeats, b) - beat_to_ms(d->td->ms, d->td->nbeats, a)) / rate;
}

/* NULL when the worker saw deck d wrap from the end of [ls, le) to its start in the last turn, else LBT_WAITLOOP */
static const char *loop_verify(const pa_deck *d, const pa_world *w, double ls, double le)
{
    const double ls_s = beat_to_ms(d->td->ms, d->td->nbeats, ls) / 1000.0, le_s = beat_to_ms(d->td->ms, d->td->nbeats, le) / 1000.0;
    const double turn_ms = loop_wall_ms(d, ls, le), age = (double)(int32_t)(w->now_ms - d->wrap_ms);
    if (!d->has_wrap || !isfinite(turn_ms) || age < 0.0 || age > turn_ms + LOOP_VERIFY_AGE_MS) return LBT_WAITLOOP;
    if (!(d->wrap_from_s >= le_s - LOOP_VERIFY_MS / 1000.0 && d->wrap_from_s <= le_s + LOOP_GRID_MS / 1000.0)) return LBT_WAITLOOP;
    if (!(d->wrap_to_s >= ls_s - LOOP_GRID_MS / 1000.0 && d->wrap_to_s <= ls_s + LOOP_VERIFY_MS / 1000.0)) return LBT_WAITLOOP;
    return NULL;
}

/* Why a playing deck cannot arm a cue at cue_s in its loop (a label text), or NULL; then *dl is d with its loop snapped. */
static const char *loop_refusal(const pa_deck *d, const pa_world *w, double cue_s, pa_deck *dl)
{
    if (d->loop_slip || !d->td || !(d->loop_len > 0.0) || !isfinite(d->loop_len) || !isfinite(d->loop_start)) return LBT_LOOP;
    if (!w->quantize_known || !w->quantize) return LBT_QLOOP;
    if (d->loop_pend) return LBT_WAITLOOP; /* a length change the deck may have ignored: its loop is not known yet */
    if (d->loop_len < 1.0 - 1e-6 && /* loop roll: ½ (¼) beat with a turn the call can meet */
        !loop_len_allowed(floor(d->loop_len * 4.0 + 0.5) / 4.0, loop_wall_ms(d, d->loop_start, d->loop_start + d->loop_len)))
        return LBT_SHORTLOOP;
    double ls, le;
    if (!d->loop_exact || !loop_snap(d, &ls, &le)) return LBT_LOOPGRID;
    const char *why = loop_verify(d, w, ls, le); /* verified by the deck */
    if (why) return why;
    if (fabs(cue_s - beat_to_ms(d->td->ms, d->td->nbeats, ls) / 1000.0) < LOOP_SAME_MS / 1000.0) return LBT_SAMELOOP;
    *dl = *d;
    dl->loop_start = ls;
    dl->loop_len = le - ls;
    return NULL;
}

/* 1 when the worker has seen the wrap that began the deck's turn: its record is younger than the turn. A request made before
 * that would meet the wrap in the worker's next look and be dropped. */
static int loop_worker_seen(const pa_slot *sl, const pa_deck *d, const pa_world *w)
{
    const double in_turn = loop_wall_ms(d, sl->loop_ls, d->p);
    return d->has_wrap && isfinite(in_turn) && (double)(int32_t)(w->now_ms - d->wrap_ms) <= in_turn + LOOP_SEEN_SLACK_MS;
}

/* design §4: 1 when a cue waiting in a loop has to go: the loop exited or changed, QUANTIZE off, another track, play flipped, the
 * deck off its place in the loop, or a newer jump back that is not a wrap of this loop. Moves the baselines on when fine. */
static int loop_moved(pa_slot *sl, const pa_deck *d, const pa_world *w)
{
    double ls, le;
    if (!d->looping || d->loop_slip || !d->loop_exact || d->loop_pend || !loop_snap(d, &ls, &le)) return 1;
    if (ls != sl->loop_ls || le - ls != sl->loop_len || !w->quantize_known || !w->quantize) return 1;
    const int hold = d->has_call && (int32_t)(w->now_ms - d->last_call_ms) < PLAYFLAG_HOLD_MS; /* D20 */
    if (d->cid != sl->cid || (d->playing != sl->playing && !hold) || !isfinite(d->p)) return 1;
    if (d->p < ls - CP_LOOP_EDGE_BEATS || d->p > le + CP_LOOP_EDGE_BEATS) return 1;
    const double L = sl->loop_len;
    const double elapsed = (double)(int32_t)(w->now_ms - sl->t_last) / 1000.0;
    double e = fmod(sl->p_last + elapsed * d->bpm / 60.0 * (sl->playing ? 1.0 : 0.0) - ls, L);
    if (!isfinite(e)) return 1;
    if (e < 0.0) e += L;
    double off = fabs(d->p - ls - e);
    off = fmin(off, L - off); /* a wrap is not a move */
    if (off > fmin(PA_DEV_BEATS, 0.25 * L)) return 1;
    if (d->has_wrap && d->wrap_gen != sl->wrap_gen) {
        if (sl->seq) return 1; /* review F1: the turn of the queued call ended without it: never carried into the next */
        const uint32_t *ms = d->td->ms;
        const int nb = d->td->nbeats;
        if (fabs(d->wrap_from_s * 1000.0 - beat_to_ms(ms, nb, le)) > LOOP_WRAP_OFF_MS ||
            fabs(d->wrap_to_s * 1000.0 - beat_to_ms(ms, nb, ls)) > LOOP_WRAP_OFF_MS) return 1;
        sl->wrap_gen = d->wrap_gen;
    }
    sl->p_last = d->p;
    sl->t_last = w->now_ms;
    return 0;
}

/* The pad call for line c->at in the deck's own loop, for this turn (review F1: the request carries the turn's wrap record; the
 * worker drops it once the deck wrapped). 0 = not possible. */
static int loop_req(const pa_deck *d, const cp_call *c, double cue_s, int pad, jump_req *r)
{
    const int ok = c->end ? jump_hot_loop_end(d->td->ms, d->td->nbeats, c->at, cue_s, pad + 1, r)
                          : jump_hot_at(d->td->ms, d->td->nbeats, c->at, cue_s, 1, pad + 1, r);
    if (!ok) return 0;
    const double turn = loop_wall_ms(d, d->loop_start, d->loop_start + d->loop_len); /* loop roll: the worker's gap limit */
    if (!(turn >= 1.0) || !(turn < 4.0e9)) return 0;
    r->loop = 1;
    r->loop_gen = d->wrap_gen;
    r->loop_turn_ms = (uint32_t)lround(turn);
    const double len_s = (beat_to_ms(d->td->ms, d->td->nbeats, d->loop_start + d->loop_len) -
                          beat_to_ms(d->td->ms, d->td->nbeats, d->loop_start)) / 1000.0;
    r->loop_len_s = isfinite(len_s) && len_s > 0.0 ? len_s : 0.0;
    return 1;
}

/* loop roll: when the deck reaches c's line, on the now_ms clock (never 0, which is "none") */
static uint32_t line_ms(const pa_world *w, const cp_call *c)
{
    const uint32_t t = w->now_ms + (uint32_t)(int32_t)lround(fmax(-1e9,fmin(1e9,c->wall_s * 1000.0)));
    return t ? t : 1u;
}

/* design §3: a cue waiting in a loop for the event ev. The call for its line goes out only in the turn of that line (k 0), once
 * the worker has seen that turn's wrap; a call queued for an older plan is withdrawn. force: the event changed. 0 = not possible. */
static int cue_loop_apply(pa_slot *sl, const pa_deck *d, const pa_world *w, const cp_event *ev, int force, pa_out *out)
{
    pa_deck dl = *d;
    dl.loop_start = sl->loop_ls;
    dl.loop_len = sl->loop_len;
    cp_call c;
    const double prev_wall = force || !sl->line_ms ? NAN : (double)(int32_t)(sl->line_ms - w->now_ms) / 1000.0;
    if (!cp_own_call(&dl, ev->wall_s, force ? 0.0 : sl->at, prev_wall, &c)) return 0;
    sl->ev_kind = ev->kind;
    sl->ev_beat = ev->ref_beat;
    if (c.k < 0) return sl->seq != 0 && !force; /* the line is behind: a queued call is the worker's to make or call late */
    if (c.k > 0 || (!sl->seq && !loop_worker_seen(sl, d, w))) {
        if (sl->seq) {
            out->cancel_seq = waiting_seq(sl);
            out->cancel_ds = 0;
            sl->seq = 0;
        }
        sl->at = c.at;
        sl->k = c.k;
        sl->line_ms = line_ms(w, &c);
        return 1;
    }
    sl->k = 0;
    sl->line_ms = line_ms(w, &c);
    if (!force && sl->seq && c.at == sl->at) return 1; /* queued for this line already */
    if (!loop_req(&dl, &c, sl->cue_s, sl->pad, &out->r)) return 0; /* review F3: the cancel withdraws the queued call (sl->seq) */
    if (sl->seq) {
        out->cancel_seq = waiting_seq(sl);
        out->cancel_ds = 0;
    }
    sl->at = c.at;
    sl->seq = 0;
    sl->wrap_gen = d->wrap_gen;
    out->req = PR_AT;
    return 1;
}
static double cue_need_s(const pa_state *s, const pa_slot *sl, const pa_deck *d)
{
    if (sl->cue_paused) { /* the pad start (design §3.11) */
        /* review I1: deckstart times the call from the cue itself, (target - cue) / rate earlier than from the beat */
        double lead = 0.0;
        if (d->td && isfinite(sl->target) && isfinite(sl->cue_s)) {
            double spb = sp_spb_at(d, sl->target);
            double rate = d->bpm * spb / 60.0;
            double tgt_s = beat_to_ms(d->td->ms, d->td->nbeats, sl->target) / 1000.0;
            if (rate > 0.0 && isfinite(rate) && isfinite(tgt_s)) lead = fmax(0.0, (tgt_s - sl->cue_s) / rate);
        }
        return s->hot_latency_s + START_MARGIN_MS / 1000.0 + lead;
    }
    double spb = sp_spb_at(d, d->p);
    return BAR_MIN_LEAD_MS / 1000.0 + 0.5 * (isfinite(spb) && spb > 0.0 ? spb : 0.5);
}

static void cue_words(char *w, size_t n, int pad, int ref, int deck)
{
    if (ref == deck) snprintf(w, n, "Cue %c", 'A' + pad);
    else snprintf(w, n, "Cue %c with deck %d", 'A' + pad, ref + 1);
}

static int cp_refusal(int rc, const pa_world *w, int ref, int deck, pa_out *out)
{
    switch (rc) {
    case CP_OK: return 0;
    case CP_REF_LOOP: refuse(out, LBT_LOOP); break;
    case CP_LAST:
        if (own_cause(&w->d[ref]) == OC_POSITION) ref_refuse(out, w, ref, deck, 0); /* past its grid: its position, not a last phrase */
        else refuse(out, LBT_LAST);
        break;
    case CP_REF_NOBAR: ref_refuse(out, w, ref, deck, 1); break;
    default: ref_refuse(out, w, ref, deck, 0); break;
    }
    return 1;
}

/* A playing deck's timed pad call for the event ev: its own beat at the event, then the call (design §3.11: also when that
 * beat is the cue's own, as it starts a stored loop). force: the event changed, so the old own beat is not a reference for
 * the hysteresis. 0 = not possible. */
static int cue_playing_apply(pa_slot *sl, const pa_deck *d, const pa_world *w, const cp_event *ev, int force, pa_out *out)
{
    double at = cp_own_beat(d, ev->wall_s, force ? 0.0 : sl->at);
    if (!(at >= 1.0)) return 0;
    sl->ev_kind = ev->kind;
    sl->ev_beat = ev->ref_beat;
    if (!force && at == sl->at && w->quantize == sl->q) return 1;
    if (sl->seq) {
        out->cancel_seq = waiting_seq(sl);
        out->cancel_ds = 0;
    }
    sl->at = at;
    sl->q = w->quantize;
    if (!jump_hot_at(d->td->ms, d->td->nbeats, at, sl->cue_s, w->quantize, sl->pad + 1, &out->r)) return 0;
    out->req = PR_AT;
    sl->seq = 0;
    return 1;
}

/* 1 when the reference deck of a pending cue is no longer where it should be. A call of its own (a cue swap partner's jump) and a
 * loop wrap are not deviations. *hold: the ref has a call within the hold. Updates the baseline when fine. */
static int cue_ref_bad(pa_slot *sl, const pa_world *w, int *hold)
{
    const pa_deck *r = &w->d[sl->ref];
    *hold = r->has_call && (int32_t)(w->now_ms - r->last_call_ms) < PLAYFLAG_HOLD_MS;
    if (r->data != PD_OK || !r->td || !r->runs || r->nruns < 1 || r->cid != sl->ref_cid || (!r->playing && !*hold)) return 1;
    double elapsed = (double)(int32_t)(w->now_ms - sl->ref_t_last) / 1000.0;
    double expect = sl->ref_p_last + elapsed * r->bpm / 60.0;
    if (!isfinite(r->p) || !isfinite(expect)) return 1;
    int wrap = r->looping && r->p >= r->loop_start - PA_DEV_BEATS && r->p <= r->loop_start + r->loop_len + PA_DEV_BEATS;
    if (fabs(r->p - expect) > PA_DEV_BEATS && !*hold && !wrap) return 1;
    sl->ref_p_last = r->p;
    sl->ref_t_last = w->now_ms;
    return 0;
}

static void cue_cancel(pa_slot *sl, pa_out *out)
{
    memset(&out->r, 0, sizeof out->r);
    memset(&out->ds, 0, sizeof out->ds);
    out->req = PR_NONE;
    cancel_slot(sl, out);
}

/* loop roll: cancelled with the words that say why (an arm refusal's), or Cancelled */
static void cue_cancel_words(pa_slot *sl, pa_out *out, const char *words)
{
    cue_cancel(sl, out);
    if (words && strcmp(words, LBT_CANCELLED) != 0) say(out, LB_CANCELLED, words, LABEL_HOLD_MS);
}

static void cue_due(pa_slot *sl, const pa_world *w, const cp_event *ev)
{
    double ms = ev->wall_s * 1000.0;
    ms = ms > 1e9 ? 1e9 : ms < -1e9 ? -1e9 : ms;
    sl->ev_due_ms = w->now_ms + (uint32_t)(int32_t)lround(ms);
}

static void cue_set_count(pa_slot *sl, int count, pa_out *out)
{
    if (count == sl->lab.count) return;
    sl->lab.count = count;
    out->lab = sl->lab;
    out->label = 1;
    out->hold_ms = 0;
}

/* ---- loop roll (loop-roll/design.md §3): a loop change while a cue waits ---- */

/* the length deck d's loop is taking: a parked halving's (loopsm pend) or its own */
static double loop_len_now(const pa_deck *d) { return d->loop_pend ? d->loop_pend_len : d->loop_len; }

/* §3.2: why the deck's new loop cannot be waited in (the arm refusal's words), or NULL with it snapped to [*ls, *le) */
static const char *loop_change_refusal(const pa_deck *d, const pa_world *w, double cue_s, double *ls, double *le)
{
    const double len = loop_len_now(d);
    if (d->loop_slip || !d->td || !(len > 0.0) || !isfinite(len) || !isfinite(d->loop_start)) return LBT_LOOP;
    if (!w->quantize_known || !w->quantize) return LBT_QLOOP;
    if (len < 1.0 - 1e-6 && !loop_len_allowed(floor(len * 4.0 + 0.5) / 4.0, loop_wall_ms(d, d->loop_start, d->loop_start + len)))
        return LBT_SHORTLOOP;
    /* deck test 2026-12-09: a learned loop near its lines is held on them; the deck's wrap shows whether it is (held_check) */
    if (!loop_snap_tol(d, len, !d->loop_pend, d->loop_exact ? LOOP_GRID_MS : LOOP_LEARN_TOL_MS, ls, le)) return LBT_LOOPGRID;
    if (fabs(cue_s - beat_to_ms(d->td->ms, d->td->nbeats, *ls) / 1000.0) < LOOP_SAME_MS / 1000.0) return LBT_SAMELOOP;
    return NULL;
}

/* how far the deck is from where its tempo takes it since the last tick, a wrap of the old, the new or loopsm's loop allowed */
static double held_off(const pa_slot *sl, const pa_deck *d, const pa_world *w, double new_len)
{
    const double elapsed = (double)(int32_t)(w->now_ms - sl->t_last) / 1000.0;
    const double diff = fabs(d->p - (sl->p_last + elapsed * d->bpm / 60.0 * (sl->playing ? 1.0 : 0.0)));
    if (!isfinite(diff)) return INFINITY;
    const double L[3] = { sl->loop_len, new_len, d->loop_len };
    double off = diff;
    for (int i = 0; i < 3; i++) {
        if (!(L[i] > 0.0) || !isfinite(L[i])) continue;
        const double x = fmod(diff, L[i]);
        off = fmin(off, fmin(x, L[i] - x));
    }
    if (sl->held && sl->held_park_hi > 0.0) { /* P3: the parked change's wrap jumps back from a whole beat line */
        const double k = floor(diff + 0.5);
        if (k >= sl->held_park_lo - sl->held_ls - 1e-6 && k <= sl->held_park_hi - sl->held_ls + 1e-6) off = fmin(off, fabs(diff - k));
    } else if (!sl->held && sl->loop_len > 0.0 && new_len < sl->loop_len - 1e-6 && d->p < sl->p_last) {
        /* review 1.2.0 F3: the ½ and its wrap in one tick: back to the loop's start from a whole beat line past the new end */
        const double k = floor(diff + 0.5), in = d->p - sl->loop_ls;
        if (k >= floor(new_len + 1e-6) + 1.0 && k <= sl->loop_len + 1e-6 && in >= -CP_LOOP_EDGE_BEATS &&
            in <= elapsed * d->bpm / 60.0 + CP_LOOP_EDGE_BEATS)
            off = fmin(off, fabs(diff - k));
    }
    return off;
}
static double held_tol(const pa_slot *sl, double new_len)
{
    return fmin(PA_DEV_BEATS, 0.25 * (sl->loop_len > 0.0 ? fmin(sl->loop_len, new_len) : new_len));
}

/* §3.1-3.3: a loop change. NULL = held (a queued call withdrawn), else the words the cue is cancelled with */
static const char *hold_begin(pa_slot *sl, const pa_deck *d, const pa_world *w, pa_out *out)
{
    double ls, le;
    const char *why = loop_change_refusal(d, w, sl->cue_s, &ls, &le);
    if (why) return why;
    const int hold = d->has_call && (int32_t)(w->now_ms - d->last_call_ms) < PLAYFLAG_HOLD_MS; /* D20 */
    if (!isfinite(d->p) || (d->playing != sl->playing && !hold)) return LBT_CANCELLED;
    if (held_off(sl, d, w, le - ls) > held_tol(sl, le - ls)) return LBT_CANCELLED; /* the deck jumped: not a step of its own */
    const double old_le = d->loop_start + d->loop_len;
    double first; /* wall ms until the new loop's first wrap */
    double park_lo = 0.0, park_hi = 0.0;
    if (d->loop_pend && d->p > le + CP_LOOP_EDGE_BEATS) { /* parked: on to the next whole beat line, at most the old end (P3) */
        first = loop_wall_ms(d, d->p, fmin(old_le, ls + ceil(d->p - ls))) + loop_wall_ms(d, ls, le);
        park_lo = fmin(old_le, ls + floor(le - ls + 1e-6) + 1.0); /* a ½ press far from the old end is not probed: any line */
        if (!isfinite(old_le) || !isfinite(park_lo) || park_lo < 1 || park_lo > d->td->nbeats)
            return LBT_CANCELLED;
        park_hi = fmin(old_le, d->td->nbeats);
    } else if (d->p >= ls - (d->loop_pend ? CP_LOOP_EDGE_BEATS : LOOP_AHEAD_BEATS) && d->p <= le + CP_LOOP_EDGE_BEATS)
        first = loop_wall_ms(d, fmin(d->p, le), le); /* §2: a loop started ahead of the head is played into */
    else
        return LBT_CANCELLED; /* the deck is not in its new loop: not a change the cue follows */
    const double old_turn = sl->loop_len > 0.0 ? loop_wall_ms(d, sl->loop_ls, sl->loop_ls + sl->loop_len)
                            : d->loop_pend   ? loop_wall_ms(d, d->loop_start, old_le)
                                             : 0.0;
    const double new_turn = loop_wall_ms(d, ls, le);
    if (!isfinite(first) || first < 0.0 || !isfinite(old_turn) || !isfinite(new_turn) ||
        old_turn < 0 || new_turn < 0 || first + old_turn + new_turn > 1e9) return LBT_CANCELLED;
    if (sl->seq) { /* §3.1: never a call made for the old loop */
        out->cancel_seq = waiting_seq(sl);
        out->cancel_ds = 0;
        sl->seq = 0;
    }
    sl->held = 1;
    sl->held_ls = ls;
    sl->held_len = le - ls;
    sl->held_park_lo = park_lo;
    sl->held_park_hi = park_hi;
    sl->held_confirm_ms = w->now_ms + (uint32_t)lround(first + LOOP_SEEN_SLACK_MS);
    /* final review M1: a loop started ahead is first played into: its lead counts as the old turn */
    sl->held_until_ms = w->now_ms + (uint32_t)lround(fmax(old_turn, first - new_turn) + new_turn + LOOP_VERIFY_AGE_MS);
    sl->wrap_gen = d->wrap_gen;
    sl->line_ms = 0;
    sl->p_last = d->p;
    sl->t_last = w->now_ms;
    return NULL;
}

/* §3.6, §3.8: a held cue's tick. -1 = cancel with *why, 0 = still held, 1 = the deck confirmed the new loop */
static int held_check(pa_slot *sl, const pa_deck *d, const pa_world *w, pa_out *out, const char **why)
{
    *why = LBT_CANCELLED;
    const int hold = d->has_call && (int32_t)(w->now_ms - d->last_call_ms) < PLAYFLAG_HOLD_MS; /* D20 */
    if (!d->looping || d->cid != sl->cid || (d->playing != sl->playing && !hold) || !isfinite(d->p)) return -1;
    if (!w->quantize_known || !w->quantize) return -1;
    if (fabs(loop_len_now(d) - sl->held_len) >= CP_LOOP_EDGE_BEATS) { /* another change before this one was confirmed */
        *why = hold_begin(sl, d, w, out);
        return *why ? -1 : 0;
    }
    if (fabs(d->loop_start - sl->held_ls) >= CP_LOOP_EDGE_BEATS) return -1; /* moved (BEAT JUMP): the DJ takes over */
    if (held_off(sl, d, w, sl->held_len) > held_tol(sl, sl->held_len)) return -1;
    double lo = sl->held_ls, hi = sl->held_ls + sl->held_len;
    if (sl->loop_len > 0.0) { lo = fmin(lo, sl->loop_ls); hi = fmax(hi, sl->loop_ls + sl->loop_len); }
    if (d->loop_pend) hi = fmax(hi, d->loop_start + d->loop_len);
    if (sl->held_park_hi > 0.0) hi = fmax(hi, sl->held_park_hi);
    if (d->p < lo - PA_DEV_BEATS || d->p > hi + PA_DEV_BEATS) return -1; /* off both loops */
    sl->p_last = d->p;
    sl->t_last = w->now_ms;
    if (d->has_wrap && d->wrap_gen != sl->wrap_gen) {
        if (!loop_verify(d, w, sl->held_ls, sl->held_ls + sl->held_len)) { /* a wrap of the new loop */
            if (d->loop_pend) return 0; /* loopsm has not taken it yet: judged again next tick */
            double ls, le;
            if (!d->loop_exact || !loop_snap(d, &ls, &le) || ls != sl->held_ls || le - ls != sl->held_len) return -1;
            return 1;
        }
        const uint32_t *ms = d->td->ms;
        const int nb = d->td->nbeats;
        if (sl->held_park_hi > 0.0 && fabs(d->wrap_to_s * 1000.0 - beat_to_ms(ms, nb, sl->held_ls)) <= LOOP_WRAP_OFF_MS) {
            for (double x = sl->held_park_lo; x <= sl->held_park_hi + 1e-6; x += 1.0) /* §3.5, P3: the parked change's wrap */
                if (fabs(d->wrap_from_s * 1000.0 - beat_to_ms(ms, nb, x)) <= LOOP_WRAP_OFF_MS) {
                    sl->wrap_gen = d->wrap_gen;
                    sl->held_park_lo = sl->held_park_hi = 0.0;
                    return 0;
                }
        }
        return -1; /* a wrap the change does not explain */
    }
    if ((int32_t)(w->now_ms - sl->held_until_ms) > 0) return -1; /* no confirmation in time */
    return 0;
}

/* §3.4: 1 when the call for an event wall_s ahead would open before the deck's confirming wrap can be seen */
static int held_too_late(const pa_slot *sl, const pa_deck *d, const pa_world *w, double wall_s)
{
    pa_deck dl = *d;
    dl.looping = 1;
    dl.loop_start = sl->held_ls;
    dl.loop_len = sl->held_len;
    const double le = sl->held_ls + sl->held_len;
    double shift = 0.0;
    if (d->p > le + CP_LOOP_EDGE_BEATS || d->p < sl->held_ls) { /* parked: on to the next line (P3); §2: a loop ahead */
        const double park = fmin(d->loop_start + d->loop_len, sl->held_ls + ceil(d->p - sl->held_ls));
        shift = loop_wall_ms(d, d->p, d->p < sl->held_ls ? sl->held_ls : park) / 1000.0;
        if (!(shift >= 0.0)) return 1;
        dl.p = sl->held_ls; /* then the new loop from its start */
    }
    cp_call c;
    if (!cp_own_call(&dl, wall_s - shift, 0.0, NAN, &c) || c.k < 0) return 1;
    const double line = (shift + c.wall_s) * 1000.0 - (double)(int32_t)(sl->held_confirm_ms - w->now_ms);
    return !(line >= HC_QON_LOOP_EARLY_MS);
}

/* pa_change_late at one moment: the change as loopsm takes it (parked until a wrap shows it), held as hold_begin would */
static int change_late_at(const pa_slot *sl0, const pa_deck *d0, const pa_world *w, double new_len)
{
    pa_slot sl = *sl0;
    pa_deck d = *d0;
    d.loop_pend = 1;
    d.loop_pend_len = new_len;
    pa_out tmp;
    memset(&tmp, 0, sizeof tmp);
    if (hold_begin(&sl, &d, w, &tmp)) return 0; /* refused for its own reason: not this block's (the change cancels with it) */
    return held_too_late(&sl, &d, w, (double)(int32_t)(sl0->ev_due_ms - w->now_ms) / 1000.0);
}

int pa_change_late(const pa_state *s, int deck, const pa_world *w, double new_len)
{
    if (deck < 0 || deck >= PJ_DECKS || !(new_len > 0.0) || !isfinite(new_len)) return 0;
    const pa_slot *sl = &s->s[deck];
    const pa_deck *d = &w->d[deck];
    if (sl->kind != PA_CUE || sl->fired || sl->cue_paused || !d->looping || d->data != PD_OK || !d->td) return 0;
    if (change_late_at(sl, d, w, new_len)) return 1;
    pa_world wl = *w; /* the press up to a tick later: the deck on by that much (a wrap of its loop included) */
    pa_deck *dl = &wl.d[deck];
    wl.now_ms += LR_LATE_LOOK_MS;
    if (d->playing && isfinite(d->p) && d->bpm > 0.0) {
        dl->p += LR_LATE_LOOK_MS / 1000.0 * d->bpm / 60.0;
        if (dl->loop_len > 0.0 && dl->p >= dl->loop_start + dl->loop_len) dl->p -= dl->loop_len;
    }
    return change_late_at(sl, dl, &wl, new_len);
}

static void cue_tick(pa_state *s, int deck, pa_slot *sl, const pa_deck *d, const pa_world *w, pa_out *out)
{
    if (d->data != PD_OK || !d->td || !d->runs || d->nruns < 1 || d->cid != sl->cid) { cue_cancel(sl, out); return; }
    const int hold_own = d->has_call && (int32_t)(w->now_ms - d->last_call_ms) < PLAYFLAG_HOLD_MS; /* D20 */
    int replan = 0; /* loop roll: the held cue's new loop is confirmed in this tick */
    if (sl->cue_paused) {
        double off = fabs(d->p - sl->target);
        if (!isfinite(d->p) || (d->playing && !d->standing && !hold_own)) { cue_cancel(sl, out); return; } /* a start by hand */
        /* final review D: parked only by the park's verdict (pa_park_verdict), never by the position the UI reads: the UI can
         * see the deck on its target before the worker's motion tracker has, and deckstart drops a start queued before then */
        if (sl->park == CUE_PARKED && off > CUE_PARK_TOL_BEATS) { cue_cancel(sl, out); return; }
    } else if (sl->held) {
        const char *why;
        const int r = held_check(sl, d, w, out, &why);
        if (r < 0) { cue_cancel_words(sl, out, why); return; }
        if (r > 0) { /* §3.8: planned again as a loop slot on the new loop */
            sl->held = 0;
            sl->in_loop = 1;
            sl->loop_ls = sl->held_ls;
            sl->loop_len = sl->held_len;
            sl->wrap_gen = d->wrap_gen;
            sl->line_ms = 0;
            replan = 1;
        }
    } else if (sl->in_loop) {
        if (d->looping && (d->loop_pend || fabs(loop_len_now(d) - sl->loop_len) >= CP_LOOP_EDGE_BEATS)) { /* loop roll: a change */
            const char *why = hold_begin(sl, d, w, out);
            if (why) { cue_cancel_words(sl, out, why); return; }
        } else {
            if (loop_moved(sl, d, w)) { cue_cancel(sl, out); return; }
            if (!loop_len_allowed(sl->loop_len, loop_wall_ms(d, sl->loop_ls, sl->loop_ls + sl->loop_len))) { /* RF4 */
                cue_cancel_words(sl, out, LBT_SHORTLOOP);
                return;
            }
        }
    } else if (d->looping) { /* loop roll §2: a loop started while the cue waits is a change like any other */
        const char *why = hold_begin(sl, d, w, out);
        if (why) { cue_cancel_words(sl, out, why); return; }
    } else {
        if (own_moved(sl, d, w)) { cue_cancel(sl, out); return; }
        sl->p_last = d->p;
        sl->t_last = w->now_ms;
    }
    int hold = 0;
    const double ref_prev = sl->ref_p_last; /* the ref where the last tick saw it (cue_ref_bad moves it on) */
    if (sl->ref != deck && cue_ref_bad(sl, w, &hold)) { cue_cancel(sl, out); return; }
    if (sl->cue_paused && sl->park != CUE_PARKED) return; /* still parking: nothing to plan yet */

    const int queued = sl->cue_paused ? sl->seq != 0 : 1; /* a playing cue always has its call */
    const double due = (double)(int32_t)(sl->ev_due_ms - w->now_ms) / 1000.0;
    cp_event ev;
    if (hold) { /* a call of the ref's own: only the count follows (ev_due_ms stays: the first look after judges the jump) */
        if (cp_event_keep(w, sl->ref, sl->ev_kind, sl->ev_beat, due, &ev) == CP_OK) cue_set_count(sl, ev.count, out);
        return;
    }
    const double need = cue_need_s(s, sl, d);
    /* Gemini F4: after a loop end the next phrase change may lie inside the old loop (the ref left it early): look from the
     * ref itself, not from the old loop end */
    const double from_beat = sl->ev_kind == CE_LOOP_END ? 0.0 : sl->ev_beat;
    int changed = 0; /* the event is new: the request has to be made (again) */
    if (queued) { /* final review A-C: the planned event is followed (cp_event_keep), not looked for again. Once it has passed
                   * (wall_s < 0) it stays: a paused deck's start waits for its verdict, and a playing deck behind the ref's phase
                   * keeps its own beat at it (cp_own_beat looks back by the negative wall), which it reaches after the event */
        int rc = cp_event_keep(w, sl->ref, sl->ev_kind, sl->ev_beat, due, &ev);
        if (rc == CP_MOVED) { /* the event moved: withdraw, plan again */
            if (sl->seq) { /* final review C1: a hold begun in this tick already withdrew its call: never undo that */
                out->cancel_seq = waiting_seq(sl);
                out->cancel_ds = sl->cue_paused;
            }
            changed = 1;
            if (cp_event_make(w, sl->ref, from_beat, need, &ev) != CP_OK) { cue_cancel(sl, out); return; }
        } else if (rc != CP_OK) {
            cue_cancel(sl, out);
            return;
        }
    } else { /* a paused slot's first start (a phrase event armed before the park) or a loop's wrap still to come */
        changed = 1;
        int kept = sl->ev_kind == CE_PHRASE && cp_event_keep(w, sl->ref, CE_PHRASE, sl->ev_beat, due, &ev) == CP_OK &&
                   ev.wall_s >= need;
        if (!kept && cp_event_make(w, sl->ref, from_beat, need, &ev) != CP_OK) { cue_cancel(sl, out); return; }
    }
    if (sl->cue_paused) {
        if (changed) {
            sl->ev_kind = ev.kind;
            sl->ev_beat = ev.ref_beat;
            /* deckstart drops a queued start on a ref jump over a beat, and a wrap is one: none for a wrap still to come, nor in
             * the tick that first sees a wrap while the next tick still has the lead (CUE_WRAP_WAIT_MS, final review G) */
            const int wrapped = ev.kind == CE_LOOP_END && w->d[sl->ref].p < ref_prev &&
                                ev.wall_s - CUE_WRAP_WAIT_MS / 1000.0 >= need;
            if (!(ev.kind == CE_LOOP_END && ev.turns > 0) && !wrapped) {
                if (!cp_make_ds(w, deck, &ev, sl->target, &out->ds)) { cue_cancel(sl, out); return; }
                out->ds.hot = sl->pad + 1; /* the pad call, timed from the cue itself (design §3.11) */
                out->ds.from_s = sl->cue_s;
                out->req = PR_START;
            }
            sl->seq = 0;
        }
    } else if (sl->held) {
        if (held_too_late(sl, d, w, ev.wall_s)) { cue_cancel(sl, out); return; }
    } else if (!(sl->in_loop ? cue_loop_apply(sl, d, w, &ev, changed || replan, out)
                             : cue_playing_apply(sl, d, w, &ev, changed, out))) {
        cue_cancel(sl, out);
        return;
    }
    cue_due(sl, w, &ev);
    cue_set_count(sl, ev.count, out);
}

void pa_tick(pa_state *s, int deck, const pa_world *w, pa_out *out)
{
    memset(out, 0, sizeof *out);
    if (deck < 0 || deck >= PJ_DECKS) return;
    pa_slot *sl = &s->s[deck];
    const pa_deck *d = &w->d[deck];
    if (sl->kind == PA_NONE || sl->fired) return;
    if (d->data != PD_OK || !d->td || !d->runs || d->nruns < 1) { /* the data went away (a re-analysis, a load) */
        cancel_slot(sl, out);
        return;
    }
    if (sl->kind == PA_CUE) {
        cue_tick(s, deck, sl, d, w, out);
        return;
    }
    if (own_moved(sl, d, w) || (sl->kind == PA_START && start_ref_bad(sl, w))) {
        cancel_slot(sl, out);
        return;
    }
    sl->p_last = d->p;
    sl->t_last = w->now_ms;
    if (sl->kind != PA_START && w->quantize != sl->q) { /* re-time the call for the new QUANTIZE mode */
        uint32_t old = waiting_seq(sl);
        if (!build_at(sl, d, w, out)) {
            memset(&out->r, 0, sizeof out->r);
            out->req = PR_NONE;
            cancel_slot(sl, out);
            return;
        }
        out->cancel_seq = old;
    }
    int c;
    if (sl->kind == PA_START) {
        sp_plan pl = { sl->ref, sl->target, 0.0, sl->at, 0, 0, 0 };
        c = sp_count(w, deck, &pl, s->latency_s);
    } else {
        c = count_beats(sl->at - d->p);
    }
    if (c != sl->lab.count) {
        sl->lab.count = c;
        out->lab = sl->lab;
        out->label = 1;
        out->hold_ms = 0;
    }
}

void pa_sent(pa_state *s, int deck, uint32_t seq)
{
    if (deck < 0 || deck >= PJ_DECKS) return;
    pa_slot *sl = &s->s[deck];
    if (sl->kind == PA_NONE) return;
    if (seq == 0) memset(sl, 0, sizeof *sl); /* refused: nothing is waiting */
    else sl->seq = seq;
}

static void cue_done_words(pa_slot *sl)
{
    if (sl->kind == PA_CUE) snprintf(sl->lab.words, sizeof sl->lab.words, "Cue %c", 'A' + sl->pad);
}

void pa_fired(pa_state *s, int deck, uint32_t seq, uint32_t now_ms, pa_out *out)
{
    memset(out, 0, sizeof *out);
    if (deck < 0 || deck >= PJ_DECKS) return;
    pa_slot *sl = &s->s[deck];
    if (sl->kind == PA_NONE || slot_is_start(sl) || seq == 0 || sl->seq != seq) return;
    sl->fired = 1;
    sl->fired_ms = now_ms;
    cue_done_words(sl);
    sl->lab.state = LB_DONE;
    sl->lab.count = -1;
    out->lab = sl->lab;
    out->label = 1;
    out->hold_ms = LABEL_HOLD_MS;
}

void pa_verdict(pa_state *s, int deck, uint32_t seq, int ev, int called, pa_out *out)
{
    memset(out, 0, sizeof *out);
    if (deck < 0 || deck >= PJ_DECKS) return;
    pa_slot *sl = &s->s[deck];
    if (sl->kind == PA_NONE || slot_is_start(sl) || seq == 0 || sl->seq != seq) return;
    memset(sl, 0, sizeof *sl);
    switch (ev) {
    case DJ_EV_MISS: refuse(out, LBT_MISSED); break;
    case DJ_EV_FAIL: refuse(out, LBT_OFF); break;
    case DJ_EV_LATE: say(out, LB_CANCELLED, LBT_CANCELLED, LABEL_HOLD_MS); break;
    case DJ_EV_DROP:
        if (!called) say(out, LB_CANCELLED, LBT_CANCELLED, LABEL_HOLD_MS); /* the call, not the slot's mark (F11) */
        break;
    default: break; /* PASS */
    }
}

void pa_start_fired(pa_state *s, int deck, uint32_t seq, uint32_t now_ms, pa_out *out)
{
    memset(out, 0, sizeof *out);
    if (deck < 0 || deck >= PJ_DECKS) return;
    pa_slot *sl = &s->s[deck];
    if (!slot_is_start(sl) || seq == 0 || sl->seq != seq) return;
    sl->fired = 1;
    sl->fired_ms = now_ms;
    cue_done_words(sl);
    sl->lab.state = LB_DONE;
    sl->lab.count = -1;
    out->lab = sl->lab;
    out->label = 1;
    out->hold_ms = LABEL_HOLD_MS;
}

void pa_start_verdict(pa_state *s, int deck, uint32_t seq, int ev, int called, pa_out *out)
{
    memset(out, 0, sizeof *out);
    if (deck < 0 || deck >= PJ_DECKS) return;
    pa_slot *sl = &s->s[deck];
    if (!slot_is_start(sl) || seq == 0 || sl->seq != seq) return;
    memset(sl, 0, sizeof *sl);
    switch (ev) {
    case DS_EV_MISS: refuse(out, LBT_STARTMISSED); break;
    case DS_EV_WRONG: refuse(out, LBT_NA); break; /* the banner and the switch-off are the worker's and the glue's */
    case DS_EV_LATE: say(out, LB_CANCELLED, LBT_CANCELLED, LABEL_HOLD_MS); break;
    case DS_EV_DROP:
        if (!called) say(out, LB_CANCELLED, LBT_CANCELLED, LABEL_HOLD_MS); /* the call, not the slot's mark (F11) */
        break;
    default: break; /* PASS: the label was DONE at the fire */
    }
}

void pa_immediate_verdict(int ev, pa_out *out)
{
    memset(out, 0, sizeof *out);
    if (ev == DJ_EV_MISS) refuse(out, LBT_MISSED);
    else if (ev == DJ_EV_FAIL) refuse(out, LBT_OFF);
}

void pa_park_sent(pa_state *s, int deck, uint32_t seq)
{
    if (deck < 0 || deck >= PJ_DECKS) return;
    pa_slot *sl = &s->s[deck];
    if (sl->kind != PA_CUE || !sl->cue_paused) return;
    if (seq == 0) memset(sl, 0, sizeof *sl); /* refused: nothing is waiting */
    else sl->park_seq = seq;
}

void pa_park_verdict(pa_state *s, int deck, uint32_t seq, int ev, int called, pa_out *out)
{
    memset(out, 0, sizeof *out);
    if (deck < 0 || deck >= PJ_DECKS) return;
    pa_slot *sl = &s->s[deck];
    if (sl->kind != PA_CUE || !sl->cue_paused || seq == 0 || sl->park_seq != seq) return;
    switch (ev) {
    case DJ_EV_PASS: sl->park = CUE_PARKED; return;
    case DJ_EV_DROP:
        if (called) { sl->park = CUE_PARKED; return; } /* the next tick judges it by position */
        say(out, LB_CANCELLED, LBT_CANCELLED, LABEL_HOLD_MS);
        break;
    case DJ_EV_MISS: refuse(out, LBT_MISSED); break;
    case DJ_EV_FAIL: refuse(out, LBT_OFF); break;
    case DJ_EV_LATE: say(out, LB_CANCELLED, LBT_CANCELLED, LABEL_HOLD_MS); break;
    default: return; /* NONE */
    }
    memset(sl, 0, sizeof *sl);
}

void pa_arm(pa_state *s, int deck, int pad, int cue_known, double cue_ms, uint32_t chip, const pa_world *w, pa_out *out)
{
    memset(out, 0, sizeof *out);
    if (deck < 0 || deck >= PJ_DECKS || pad < 0 || pad > 7) return;
    pa_slot *sl = &s->s[deck];
    const pa_deck *d = &w->d[deck];
    if (sl->kind != PA_NONE && sl->fired) return; /* D22: the call is made; the blinking pad pressed again is nothing */
    if (sl->kind == PA_CUE && sl->pad == pad) { cancel_slot(sl, out); return; }
    if (d->data == PD_EMPTY) { refuse(out, LBT_NOTRACK); return; }
    int oc = own_cause(d);
    if (oc != OC_NONE && oc != OC_NOPHRASE) { refuse(out, own_text(oc)); return; }
    double target = 0.0;
    if (cue_known && d->td) target = cp_cue_beat(d->td, cue_ms);
    if (!cue_known || (d->td && target == 0.0)) { refuse(out, LBT_CUEUNKNOWN); return; }
    if (oc == OC_NOPHRASE) { refuse(out, LBT_NOANALYSIS); return; }
    const int playing = d->playing && !d->standing;
    pa_deck dl; /* 1.2.0: the deck with its loop snapped to its beat lines, for a cue armed in its loop */
    int hold_arm = 0; /* deck test 2026-12-09: a loop not shown yet is held until the deck's wrap shows it */
    if (d->jump_state == DJ_OFF_FAILED) { refuse(out, LBT_OFF); return; }
    /* design §3.11: the pad call needs the cue facade; a paused deck also its beat-jump one (the park), not the play/pause one */
    if (playing) {
        if (d->hot_state != HC_OFF_NONE) { refuse(out, LBT_NOTREADY); return; }
        if (d->looping) { /* 1.2.0 (loop-arm) */
            const char *why = loop_refusal(d, w, cue_ms / 1000.0, &dl);
            if (why && (!strcmp(why, LBT_WAITLOOP) || !strcmp(why, LBT_LOOPGRID))) hold_arm = 1;
            else if (why) { refuse(out, why); return; }
        }
    } else {
        if (d->start_state == DS_OFF_FAILED) { refuse(out, LBT_NA); return; }
        if (d->jump_state == DJ_OFF_NOT_CAPTURED || d->hot_state != HC_OFF_NONE) { refuse(out, LBT_NOTREADY); return; }
    }
    int ref = cp_pick_ref(w, deck);
    if (ref < 0) { refuse(out, ref == -CP_NO_PLAYING ? LBT_NOPLAYING : LBT_NOMASTER); return; }
    cp_event ev;
    pa_slot n;
    start_slot(&n, PA_CUE, d, w, target, target);
    n.pad = pad;
    n.cue_paused = !playing;
    n.cue_s = cue_ms / 1000.0;
    if (cp_refusal(cp_event_make(w, ref, w->d[ref].p + 1.0, cue_need_s(s, &n, d), &ev), w, ref, deck, out)) return;
    pa_out tmp;
    memset(&tmp, 0, sizeof tmp);
    n.playing = playing;
    n.ref = ref;
    n.ref_cid = w->d[ref].cid;
    n.ref_p_last = w->d[ref].p;
    n.ref_t_last = w->now_ms;
    n.ev_kind = ev.kind;
    n.ev_beat = ev.ref_beat;
    cue_due(&n, w, &ev);
    if (!playing) {
        if (fabs(d->p - target) < CUE_PARK_TOL_BEATS) {
            n.park = CUE_PARKED;
        } else {
            if (!jump_paused_to(d->p, target, &tmp.r)) { refuse(out, LBT_NA); return; }
            tmp.req = PR_PARK;
            n.park = CUE_PARKING;
        }
    } else if (d->looping && hold_arm) { /* as a cue armed before the loop: the loop's first wrap seen confirms it (§3.6) */
        const char *why = hold_begin(&n, d, w, &tmp);
        if (why) { refuse(out, !strcmp(why, LBT_CANCELLED) ? LBT_NA : why); return; }
        if (held_too_late(&n, d, w, ev.wall_s)) { refuse(out, LBT_WAITLOOP); return; } /* the change comes before that wrap */
    } else if (d->looping) { /* 1.2.0 (loop-arm) design §2, §3 */
        cp_call c;
        if (!cp_own_call(&dl, ev.wall_s, 0.0, NAN, &c) || c.k < 0) { refuse(out, LBT_NA); return; }
        n.in_loop = 1;
        n.loop_ls = dl.loop_start;
        n.loop_len = dl.loop_len;
        n.wrap_gen = d->wrap_gen;
        n.at = c.at;
        n.k = c.k;
        n.line_ms = line_ms(w, &c);
        if (c.k == 0 && loop_worker_seen(&n, d, w)) {
            if (!loop_req(&dl, &c, n.cue_s, pad, &tmp.r)) { refuse(out, LBT_NA); return; }
            tmp.req = PR_AT;
        }
    } else {
        n.at = cp_own_beat(d, ev.wall_s, 0.0);
        if (!(n.at >= 1.0)) { refuse(out, LBT_NA); return; }
        if (!jump_hot_at(d->td->ms, d->td->nbeats, n.at, n.cue_s, w->quantize, pad + 1, &tmp.r)) {
            refuse(out, LBT_NA);
            return;
        }
        tmp.req = PR_AT;
    }
    char words[40];
    cue_words(words, sizeof words, pad, ref, deck);
    set_label(&n.lab, LB_WAITS, LI_PLAY, chip, words, "", ev.count);
    *out = tmp;
    out->lab = n.lab;
    out->label = 1;
    out->hold_ms = 0;
    if (sl->kind != PA_NONE) { /* another pending action (or another pad) is replaced */
        out->cancel_seq = waiting_seq(sl);
        out->cancel_ds = waiting_start(sl);
    }
    *sl = n;
}

void pa_cancel(pa_state *s, int deck, pa_out *out)
{
    memset(out, 0, sizeof *out);
    if (deck < 0 || deck >= PJ_DECKS) return;
    pa_slot *sl = &s->s[deck];
    if (sl->kind == PA_NONE) return;
    if (sl->fired) { /* the call is made; the self-check goes on without a label */
        memset(sl, 0, sizeof *sl);
        return;
    }
    cancel_slot(sl, out);
}
