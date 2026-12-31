/* SPDX-License-Identifier: GPL-3.0-only
 * The playhead between the deck's reports: they come in steps, the picture must not. */
#ifndef GP_CLOCKF_H
#define GP_CLOCKF_H
#include <stdint.h>
#include <string.h>
#include <math.h>
typedef struct { double est; int64_t last; int ok; double err; int run; } clockf;
#define CF_SNAP_S 0.080   /* further off than this: a jump, go there at once */
#define CF_GAIN   0.03    /* the share of the error taken out each frame */
#define CF_CLIP_S 0.003   /* one report's error counts for no more than this: a late stamp is not a movement */
#define CF_REAL_S 0.004   /* further off than this, on one side, for CF_RUN frames: a real nudge, followed fast */
#define CF_RUN    6
#define CF_FAST   0.25
#define CF_AHEAD_NS 60000000 /* no report for this long: the deck has stopped, nothing is carried forward */
/* now: the time the picture is for; ahead: how far that lies after the present. Only the present says whether the reports have
 * stopped (counted from the picture's time, a gap of 10 ms threw a deck back by three pixels: b.sr, 2026-12-26). */
static inline double cf_step(clockf *c, int playing, double pos, int64_t pos_ns, double rate, int64_t now, int64_t ahead)
{
    int64_t age = now - pos_ns;
    if (age < 0) age = 0;
    if (!playing || age - ahead > CF_AHEAD_NS) { /* standing: exactly where the deck says */
        c->est = pos, c->ok = 1, c->last = now, c->err = 0, c->run = 0;
        return pos;
    }
    double target = pos + rate * (double)age * 1e-9;
    if (!c->ok) c->est = target;
    else c->est += rate * (double)(now - c->last) * 1e-9;
    c->err = target - c->est;
    double e = c->err;
    if (e > CF_SNAP_S || e < -CF_SNAP_S) c->est = target, c->run = 0;
    else {
        if (e > CF_REAL_S) c->run = c->run > 0 ? c->run + 1 : 1;
        else if (e < -CF_REAL_S) c->run = c->run < 0 ? c->run - 1 : -1;
        else c->run = 0;
        if (c->run >= CF_RUN || c->run <= -CF_RUN) c->est += e * CF_FAST;
        else c->est += (e > CF_CLIP_S ? CF_CLIP_S : e < -CF_CLIP_S ? -CF_CLIP_S : e) * CF_GAIN;
    }
    c->ok = 1, c->last = now;
    return c->est;
}
/* The locked picture: the same number of whole pixels every frame. The deck's reports waver by a millisecond or two, at the
 * nearest zoom half a pixel or more: chasing them made a deck hop (b.sr, 2026-12-26). So the error is watched slowly, and
 * taken out one pixel at a time, at most one in 8 frames; only a real jump is followed at once. */
typedef struct { int x, ok, rest; double slow; int nudges, jumps, part, quick, nod, own; } lockst; /* part: frames towards the next pixel (den > 1); quick: it is being brought back fast;
                                                                                                          * nod: another lane was just put right by a step this way, see lf_nod; own: this one was, by itself */
#define LF_JUMP_S 0.060
#define LF_REAL_S 0.012 /* further off than this is a hand on the jog, never the reports' wavering: followed at once, not in a second and a half */
/* frames: the panel's frames since the last picture (more than 1 after a late one: it must not fall behind) */
/* step / den pixels a frame; part: how many den-ths of a pixel beyond x */
/* there at once, to the nearest part of a pixel */
static inline void lf_put(lockst *l, double p, int den)
{
    const int q = (int)floor(p * den + 0.5);
    l->part = ((q % den) + den) % den, l->x = (q - l->part) / den;
}
static inline int lf_step(lockst *l, int moving, double p, int step, int den, double px_s, int frames)
{
    if (!moving || !l->ok) {
        lf_put(l, p, moving ? den : 1), /* standing: sharp, on a whole pixel */
        l->ok = 1, l->slow = 0, l->rest = 0;
        return l->x;
    }
    l->part += step * frames;
    l->x += l->part / den, l->part %= den;
    double e = p - l->x - (double)l->part / den;
    const double far = LF_JUMP_S * px_s > 2 ? LF_JUMP_S * px_s : 2; /* at the furthest zoom 60 ms is less than a pixel */
    if (e > far || e < -far) {
        lf_put(l, p, den), l->slow = 0, l->jumps++;
        return l->x;
    }
    const double real = LF_REAL_S * px_s > 1.5 ? LF_REAL_S * px_s : 1.5, ae = e < 0 ? -e : e;
    const int quick = ae > real, by = ae > 2 * real && ae > 4 ? 2 : 1;
    l->quick = quick, l->own = 0;
    /* what the panel's clock is off by pulls every lane the same way, a pixel in a minute: put right at different moments, two decks in time stood a pixel apart meanwhile */
    const int up = l->nod > 0 && l->slow > 0, down = l->nod < 0 && l->slow < 0;
    if (l->nod) l->nod += l->nod > 0 ? -1 : 1;
    l->slow += (e - l->slow) * (quick ? 0.3 : 0.04);
    if (quick && l->rest > 1) l->rest = 1;
    if (den > 1 && !quick) { /* far away the picture moves by parts of a pixel, and is put right by them */
        const int by = den > 8 ? den / 8 : 1; /* an eighth of a pixel at most: at the furthest zoom 1/32 took six seconds over 150 ms */
        const double unit = (double)by / den;
        if (l->rest > 0) l->rest--;
        else if (l->slow > unit || l->slow < -unit || up || down) {
            const int on = l->slow > 0;
            l->own = up || down ? 0 : on ? 1 : -1, l->nod = 0;
            l->part += on ? by : -by, l->slow -= on ? unit : -unit, l->rest = 8, l->nudges++;
            if (l->part >= den) l->part -= den, l->x++;
            if (l->part < 0) l->part += den, l->x--;
        }
        return l->x;
    }
    if (l->rest > 0) l->rest--;
    else if (l->slow > 1.0 || (up && !quick)) l->own = !up && !quick, l->nod = 0, l->x += by, l->slow -= by, l->rest = quick ? 1 : 8, l->nudges++;
    else if (l->slow < -1.0 || (down && !quick)) l->own = -(!down && !quick), l->nod = 0, l->x -= by, l->slow += by, l->rest = quick ? 1 : 8, l->nudges++;
    return l->x;
}
static inline void lf_nod(lockst *l, int way) { l->nod = way > 0 ? 10 : -10; } /* for the next pictures: if this lane is off the same way, it takes its step now */
/* The speed the reports themselves show: a hand on the platter (scratch, slip reverse, a brake) moves the track at another speed than
 * its tempo says, and then nothing may be carried forward. The middle one of the last three speeds is taken, so that a single step (a
 * beat jump, a loop going round) is not a hand. Another speed that stays steady for two thirds of a second is no hand either
 * but the deck's tempo, not known otherwise (a track without a grid): base says how many times the expected one. */
typedef struct { double p, v[3], ap, base, hp[3]; int64_t t, at, ht[3]; int n, far, near, one, steady, hand; } speedf; /* hp, ht: the last three reports */
#define SF_OFF_S 0.020 /* and off by so much within three of them, or five times: two reports 13 ms late looked like a hand, and the wave leapt by ten pixels (tests/flysim.c) */
static inline double sf_mid(const double v[3])
{
    const double lo = v[0] < v[1] ? v[0] : v[1], hi = v[0] < v[1] ? v[1] : v[0];
    return v[2] < lo ? lo : v[2] > hi ? hi : v[2];
}
/* 1 while a hand (or the brake) moves the track; rate: the speed expected of it, base not counted */
static inline int sf_step(speedf *s, int playing, double pos, int64_t ns, double rate)
{
    if (!(s->base > 0)) s->base = 1;
    if (!playing) { const double b = s->base; memset(s, 0, sizeof *s); s->base = b; return 0; }
    if (s->t && ns - s->t < 5000000) return s->hand; /* no new report */
    const double v = s->t ? (pos - s->p) / ((double)(ns - s->t) * 1e-9) : 0;
    const int gap = !s->t || ns - s->t > 100000000;
    s->hp[2] = s->hp[1], s->hp[1] = s->hp[0], s->hp[0] = s->p, s->ht[2] = s->ht[1], s->ht[1] = s->ht[0], s->ht[0] = s->t;
    s->p = pos, s->t = ns;
    if (gap || v > 6 || v < -6) { s->n = s->far = s->near = s->steady = s->hand = 0; return 0; } /* a jump or a gap: not a speed */
    s->v[2] = s->v[1], s->v[1] = s->v[0], s->v[0] = v;
    if (++s->n < 3) return s->hand;
    const double m = sf_mid(s->v) / rate, off = m / s->base - 1;
    s->far = off > .35 || off < -.35 ? s->far + 1 : 0, s->near = off < .2 && off > -.2 ? s->near + 1 : 0;
    const double r = rate * s->base, leeway = SF_OFF_S * (r > 1 ? r : r < .2 ? .2 : r), dev = pos - s->hp[2] - r * (double)(ns - s->ht[2]) * 1e-9;
    if (s->far >= 5 || (s->far >= 2 && (dev > leeway || dev < -leeway))) s->hand = 1;
    if (s->near >= 4) s->hand = 0;
    s->one = m > .9 && m < 1.1 ? s->one + 1 : 0;
    if (s->hand && s->one >= 4 && (s->base < .88 || s->base > 1.12)) s->base = 1, s->hand = 0; /* let go after a slow stretch that had been taken for the deck's tempo: at its own speed again */
    /* steady at another speed */
    const double lp = s->steady ? (pos - s->ap) / ((double)(ns - s->at) * 1e-9) / rate : m;
    if (off < .12 && off > -.12) s->steady = 0;
    else if (!s->steady) s->ap = pos, s->at = ns, s->steady = 1;
    else if (s->steady > 8 && (m > lp + .25 || m < lp - .25)) s->steady = 0;
    else if (++s->steady >= 40) {
        if (lp > .04 && lp < 4) s->base = lp, s->hand = 0;
        s->steady = 0;
    }
    return s->hand;
}
#endif
