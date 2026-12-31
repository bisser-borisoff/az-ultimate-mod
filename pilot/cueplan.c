/* SPDX-License-Identifier: GPL-3.0-only */
#include "cueplan.h"

#include <math.h>
#include <string.h>

#include "tunables.h"
#include "grid.h"

#define EPS 1e-9

int cp_pick_ref(const pa_world *w, int deck)
{
    int r = sp_pick_ref(w, deck);
    if (r >= 0) return r;
    if (deck >= 0 && deck < PJ_DECKS && w->d[deck].playing && !w->d[deck].standing) return deck;
    return r;
}

/* a loop's wall time (E its end, spb the grid s/beat there) */
static double loop_wall(const pa_deck *R, double E, double spb)
{
    return (beat_to_ms(R->td->ms, R->td->nbeats, E) - beat_to_ms(R->td->ms, R->td->nbeats, R->loop_start)) / 1000.0 /
           (R->bpm * spb / 60.0);
}

int cp_event_make(const pa_world *w, int ref, double min_beat, double need_s, cp_event *out)
{
    memset(out, 0, sizeof *out);
    if (ref < 0 || ref >= PJ_DECKS) return CP_REF_NODATA;
    const pa_deck *R = &w->d[ref];
    if (!sp_usable_deck(R)) return CP_REF_NODATA;
    out->ref = ref;
    if (R->looping) {
        if (!(R->loop_len > 0.0) || !isfinite(R->loop_len) || !isfinite(R->loop_start)) return CP_REF_LOOP;
        const double E = R->loop_start + R->loop_len;
        double spb = sp_spb_at(R, E);
        if (!(spb > 0.0) || !isfinite(spb)) return CP_REF_NODATA;
        double wall = sp_wall_to(R, E, spb);
        double one = loop_wall(R, E, spb);
        if (!isfinite(wall) || !(one > 0.0) || !isfinite(one)) return CP_REF_LOOP;
        int turns = 0;
        while (wall < need_s) {
            if (++turns > CP_LOOP_MAX_TURNS) return CP_REF_LOOP;
            wall += one;
        }
        out->kind = CE_LOOP_END;
        out->ref_beat = E;
        out->turns = turns;
        out->wall_s = wall;
        out->ref_spb_s = spb;
        out->count = count_beats(E - R->p + turns * R->loop_len);
        out->ref_at_s = beat_to_ms(R->td->ms, R->td->nbeats, E) / 1000.0;
        return isfinite(out->ref_at_s) ? CP_OK : CP_REF_NODATA;
    }
    for (int j = 0; j < R->nruns; j++) {
        if ((double)R->runs[j].start <= R->p + EPS) continue;
        int cb = sp_first_downbeat(R, j);
        if (!cb) return CP_REF_NOBAR;
        double c = (double)cb, spb = sp_spb_at(R, c);
        if (!(spb > 0.0) || !isfinite(spb)) return CP_REF_NODATA;
        if (c < min_beat) continue;
        double wall = sp_wall_to(R, c, spb);
        if (!isfinite(wall) || wall < need_s) continue;
        out->kind = CE_PHRASE;
        out->ref_beat = c;
        out->wall_s = wall;
        out->ref_spb_s = spb;
        out->count = count_beats(c - R->p);
        out->ref_at_s = beat_to_ms(R->td->ms, R->td->nbeats, c) / 1000.0;
        return CP_OK;
    }
    return CP_LAST;
}

/* Final review A-C: a planned event is followed, not looked for again. cp_event_make(min_beat, 0) skipped a phrase whose run
 * had started (its downbeat still ahead), found the coming wrap of a loop where the plan had the one after, and moved on to
 * the next phrase while a lagging deck's call was still due for this one. */
int cp_event_keep(const pa_world *w, int ref, int kind, double beat, double due_s, cp_event *out)
{
    memset(out, 0, sizeof *out);
    if (ref < 0 || ref >= PJ_DECKS) return CP_REF_NODATA;
    const pa_deck *R = &w->d[ref];
    if (!sp_usable_deck(R) || !isfinite(beat) || !isfinite(due_s)) return CP_REF_NODATA;
    out->ref = ref;
    if ((kind == CE_LOOP_END) != (R->looping != 0)) return CP_MOVED;
    double spb = sp_spb_at(R, beat);
    if (!(spb > 0.0) || !isfinite(spb)) return CP_REF_NODATA;
    double wall = sp_wall_to(R, beat, spb), left = beat - R->p;
    if (!isfinite(wall)) return CP_REF_NODATA;
    if (kind == CE_LOOP_END) {
        if (!(R->loop_len > 0.0) || !isfinite(R->loop_len) || !isfinite(R->loop_start)) return CP_REF_LOOP;
        if (fabs(R->loop_start + R->loop_len - beat) > 1e-6) return CP_MOVED;
        double one = loop_wall(R, beat, spb);
        if (!(one > 0.0) || !isfinite(one)) return CP_REF_LOOP;
        double k = floor((due_s - wall) / one + 0.5); /* the wrap nearest the plan; wall is the coming one's */
        if (!isfinite(k) || k < -CP_LOOP_MAX_TURNS || k > CP_LOOP_MAX_TURNS) return CP_REF_LOOP;
        out->turns = (int)k;
        wall += k * one;
        left += k * R->loop_len;
    }
    if (wall < 0.0 && due_s > PA_DEV_BEATS * 60.0 / R->bpm) return CP_MOVED;
    out->kind = kind;
    out->ref_beat = beat;
    out->wall_s = wall;
    out->ref_spb_s = spb;
    out->count = count_beats(left);
    out->ref_at_s = beat_to_ms(R->td->ms, R->td->nbeats, beat) / 1000.0;
    return isfinite(out->ref_at_s) ? CP_OK : CP_REF_NODATA;
}

double cp_cue_beat(const track_data *td, double cue_ms)
{
    if (!td || td->nbeats < 2 || !isfinite(cue_ms)) return 0.0;
    double b = floor(grid_pos(td->ms, td->nbeats, cue_ms) + 0.5);
    if (!isfinite(b)) return 0.0;
    return b < 1.0 ? 1.0 : b > td->nbeats ? (double)td->nbeats : b;
}

double cp_own_beat(const pa_deck *d, double wall_s, double prev)
{
    if (!sp_usable_deck(d) || !isfinite(wall_s)) return 0.0;
    double spb = sp_spb_at(d, d->p);
    if (!(spb > 0.0) || !isfinite(spb)) return 0.0;
    double rate = d->bpm * spb / 60.0;
    double T = beat_to_ms(d->td->ms, d->td->nbeats, d->p);
    double x = grid_pos(d->td->ms, d->td->nbeats, T + wall_s * rate * 1000.0);
    if (!isfinite(x)) return 0.0;
    double b = (prev > 0.0 && fabs(x - prev) < CP_KEEP_BEATS) ? prev : floor(x + 0.5);
    return b >= 1.0 && b <= d->td->nbeats ? b : 0.0;
}

static int whole(double x) { return isfinite(x) && fabs(x - floor(x + 0.5)) < 1e-6; }

int loop_len_allowed(double len_beats, double turn_ms)
{
    if (!isfinite(len_beats) || len_beats < 0.25 - 1e-6) return 0;
    if (len_beats >= 1.0 - 1e-6) return whole(len_beats);
    const double q = floor(len_beats * 4.0 + 0.5) / 4.0;
    if (fabs(len_beats - q) > 1e-6 || (q != 0.5 && q != 0.25)) return 0;
    return q >= LOOP_SUB_MIN_BEATS - 1e-9 && isfinite(turn_ms) && turn_ms >= LOOP_MIN_TURN_MS;
}

int cp_own_call(const pa_deck *d, double wall_s, double prev, double prev_wall_s, cp_call *out)
{
    memset(out, 0, sizeof *out);
    if (!sp_usable_deck(d) || !isfinite(wall_s)) return 0;
    double spb = sp_spb_at(d, d->p);
    if (!(spb > 0.0) || !isfinite(spb)) return 0;
    const double rate = d->bpm * spb / 60.0; /* track ms per wall ms */
    const uint32_t *ms = d->td->ms;
    const int nb = d->td->nbeats;
    const double T = beat_to_ms(ms, nb, d->p);
    if (!(rate > 0.0) || !isfinite(rate) || !isfinite(T)) return 0;
    if (!d->looping) {
        out->at = cp_own_beat(d, wall_s, prev);
        if (!(out->at >= 1.0)) return 0;
        out->wall_s = (beat_to_ms(ms, nb, out->at) - T) / rate / 1000.0;
        return isfinite(out->wall_s);
    }
    const double Ls = d->loop_start, L = d->loop_len, Le = Ls + L;
    if (!isfinite(L) || !(L > 0.0) || !whole(Ls) || Ls < 1.0 || Le > nb) return 0;
    if (d->p < Ls - CP_LOOP_EDGE_BEATS || d->p > Le + CP_LOOP_EDGE_BEATS) return 0;
    const double p = fmin(fmax(d->p, Ls), Le); /* review F4: just outside is at the edge */
    const double Ts = beat_to_ms(ms, nb, Ls), turn = beat_to_ms(ms, nb, Le) - Ts;
    if (!isfinite(Ts) || !(turn > 0.0) || !isfinite(turn)) return 0;
    if (!loop_len_allowed(L, turn / rate)) return 0; /* loop roll: whole, or ½ / ¼ with a turn the call can meet */
    /* the deck's position at the event, unfolded: x_u beats from this turn's start on, as if the loop repeated end to end */
    const double Tp = beat_to_ms(ms, nb, p);
    const double u = (Tp - Ts) + wall_s * rate * 1000.0;
    const double c = floor(u / turn);
    const double x_u = grid_pos(ms, nb, Ts + (u - c * turn)) + c * L;
    if (!isfinite(x_u)) return 0;
    if (L < 1.0) {
        /* loop roll (½, ¼): the call is at the loop's end, on the wrap nearest the event. The frame starts at this turn's wrap,
         * which may be half a beat off the music, so the wrap is not a whole beat of the frame: with the decks in sync the
         * event falls on a wrap, every 2nd (4th) one. The wrap chosen before is where the deck is prev_wall_s from now; it is
         * kept while the event is within CP_KEEP_BEATS of a turn from it. */
        double m = floor((x_u - Ls) / L + 0.5);
        if (isfinite(prev_wall_s)) {
            const double u0 = (Tp - Ts) + prev_wall_s * rate * 1000.0;
            const double m0 = floor(u0 / turn + 0.5);
            if (isfinite(m0) && fabs(Ls + m0 * L - x_u) < CP_KEEP_BEATS * L) m = m0;
        }
        if (m < 0.5) { /* the wrap that began this turn: the deck has passed it */
            out->k = -1;
            out->at = Ls;
            return 1;
        }
        out->at = Le;
        out->end = 1;
        if (!isfinite(m) || m > INT_MAX) return 0;
        out->k = (int)m - 1;
        out->wall_s = (Ts + m * turn - Tp) / rate / 1000.0;
        return isfinite(out->wall_s);
    }
    double y = floor(x_u + 0.5);
    if (prev > 0.0 && isfinite(prev)) { /* the old line, or the same line a whole number of turns on */
        double pm = fmod(prev - Ls, L);
        if (pm < 0.0) pm += L;
        double cand = Ls + pm + floor((x_u - Ls - pm) / L + 0.5) * L;
        if (fabs(cand - x_u) < CP_KEEP_BEATS) y = cand;
    }
    const double v = y - Ls; /* whole beats from this turn's start */
    if (v < 0.5) { /* this turn's start or before: the wrap the deck has passed */
        out->k = -1;
        out->at = Ls;
        return 1;
    }
    const double turns = floor(v / L + 1e-9), rem = v - turns * L;
    if (!isfinite(turns) || turns > INT_MAX) return 0;
    if (rem < 0.5) { /* on a wrap: the end of the turn before */
        out->at = Le;
        out->end = 1;
        out->k = (int)turns - 1;
    } else {
        out->at = Ls + rem;
        out->k = (int)turns;
    }
    const double reach = Ts + out->k * turn + (beat_to_ms(ms, nb, out->at) - Ts); /* unfolded track ms of the line */
    out->wall_s = (reach - Tp) / rate / 1000.0;
    if (out->k == 0 && out->at < p) out->k = -1; /* the line of this turn is behind the deck */
    return isfinite(out->wall_s);
}

int cp_make_ds(const pa_world *w, int deck, const cp_event *ev, double tgt_beat, ds_req *out)
{
    memset(out, 0, sizeof *out);
    if (deck < 0 || deck >= PJ_DECKS || ev->ref < 0 || ev->ref >= PJ_DECKS) return 0;
    const pa_deck *D = &w->d[deck];
    if (!sp_usable_deck(D) || !isfinite(tgt_beat)) return 0;
    out->ref = ev->ref;
    out->ref_at_s = ev->ref_at_s;
    out->ref_spb_s = ev->ref_spb_s;
    out->tgt_at_s = beat_to_ms(D->td->ms, D->td->nbeats, tgt_beat) / 1000.0;
    out->tgt_spb_s = sp_spb_at(D, tgt_beat);
    return isfinite(out->ref_at_s) && out->ref_spb_s > 0.0 && isfinite(out->ref_spb_s) && isfinite(out->tgt_at_s) &&
           out->tgt_spb_s > 0.0 && isfinite(out->tgt_spb_s);
}
