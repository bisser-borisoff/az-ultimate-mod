/* SPDX-License-Identifier: GPL-3.0-only
 * Where a deck was at a moment, out of the spots that the mod read in the deck program's memory (ns_place in shared.h). Plain arithmetic: no page, no clock.
 * With the usual Waveform delay a picture is for 29 ms before the present, so there are spots on both sides of its moment, one or two milliseconds apart, and nothing is guessed. Only when
 * the mod's thread was kept off for longer is the last one carried on. */
#ifndef NS_PLACEAT_H
#define NS_PLACEAT_H
#include <math.h>
#include <stdint.h>
#include "../shared.h"
typedef struct {
    double pos, v;       /* s; the speed it really went at there, by the spots themselves */
    float told, tempo;   /* the deck program's words: the speed it goes for (under a hand it is ahead of v by 10 or 20 ms: b.sr's deck), the fader's */
    int how, still;      /* PA_*; still: it stands there, and it stands now */
} pa_at;
enum { PA_NONE, PA_BETWEEN, PA_AHEAD, PA_LEAP };
#define PA_GAP_NS 150000000LL  /* spots further apart have nothing to do with each other (the mod was off) */
#define PA_NEAR_NS 6500000LL
#define PA_HAND_NS 40000000LL  /* a hand's movement is carried on for so long at most, an even one until the picture stops for want of reports altogether, as before */
#define PA_EVEN_NS 300000000LL
static inline double pa_ns(int64_t a, int64_t b) { return (double)a - (double)b; } /* a page that is spoiled must not hurt */
/* the spot `back` before the newest; NULL: there is none (any more) */
static inline const ns_spot *pa_spot(const ns_place *p, uint32_t back) { return back < p->n && back < NS_SPOTS ? &p->at[(p->n - 1 - back) % NS_SPOTS] : 0; }
/* the speed at a spot, from those before it (way 1) or after it (way -1), up to 6 ms: they are whole samples, so the longer the better. A leap among them: what the deck says */
static inline double pa_speed(const ns_place *p, uint32_t back, int way)
{
    const ns_spot *a = pa_spot(p, back), *q = a;
    for (uint32_t i = 1; i < 5; i++) {
        if (way < 0 && back < i) break;
        const ns_spot *b = pa_spot(p, way > 0 ? back + i : back - i);
        if (!b || fabs(pa_ns(a->ns, b->ns)) > PA_NEAR_NS) break;
        if (i == 1 && b->ns != a->ns && fabs((a->pos_s - b->pos_s) / (pa_ns(a->ns, b->ns) * 1e-9) - a->v) < .03) return a->v; /* the last block bears the word out: it is the finer one, and a start lies behind it */
        q = b;
    }
    if (q == a || q->ns == a->ns) return a->v;
    const double v = (a->pos_s - q->pos_s) / (pa_ns(a->ns, q->ns) * 1e-9);
    return fabs(v - a->v) > 2.5 ? a->v : v;
}
static inline double pa_round(double p, double from, double in, double len) /* inside a loop, however often it went round */
{
    if (!(len > 0) || from < in - .001 || from > in + len + .001) return p;
    return p >= in + len ? in + fmod(p - in, len) : p;
}
/* does b follow from a, seconds dt later, by the speeds at both ends? */
static inline int pa_fits(const ns_spot *a, const ns_spot *b, double va, double vb, double dt, double in, double len)
{
    double e = fabs(b->pos_s - pa_round(a->pos_s + (va + vb) / 2 * dt, a->pos_s, in, len));
    if (len > 0 && e > len / 2) e = fabs(len - e);
    return e < .002 + .35 * dt * fabs(va - vb) + .1 * dt;
}
/* in, len: the loop, s; len 0: none */
static inline pa_at pa_place(const ns_place *p, int64_t t, double in, double len)
{
    pa_at o = { 0, 0, 0, 1, PA_NONE, 0 };
    const ns_spot *b = pa_spot(p, 0), *a = 0, *b1 = pa_spot(p, 1);
    if (!b) return o;
    const int stands = fabsf(b->v) < 1e-4f && b1 && b1->pos_s == b->pos_s;
    if (t >= b->ns) {
        const int even = fabs(b->v / (b->tempo > .01f ? b->tempo : 1) - 1) < .01;
        const double v = even ? b->v : pa_speed(p, 0, 1), most = even ? PA_EVEN_NS : PA_HAND_NS, on = pa_ns(t, b->ns);
        o = (pa_at){ pa_round(b->pos_s + v * (on < most ? on : most) * 1e-9, b->pos_s, in, len), v, b->v, b->tempo, PA_AHEAD, stands };
        if (stands) o.pos = b->pos_s, o.v = 0;
        return o;
    }
    uint32_t i = 1;
    for (; (a = pa_spot(p, i)) && a->ns > t; i++) b = a;
    const double vb = pa_speed(p, i - 1, -1);
    if (!a || pa_ns(b->ns, a->ns) > PA_GAP_NS) { /* older than all: it came from where it went on */
        const double back = pa_ns(b->ns, t) * 1e-9;
        o = (pa_at){ pa_round(b->pos_s - vb * (back < .1 ? back : .1), b->pos_s, in, len), vb, b->v, b->tempo, PA_BETWEEN, stands && fabsf(b->v) < 1e-4f };
        if (o.pos < 0 && b->pos_s >= 0) o.pos = 0;
        if (o.pos < -NS_LEAD_S) o.pos = -NS_LEAD_S;
        return o;
    }
    const double va = pa_speed(p, i, 1), dt = pa_ns(b->ns, a->ns) * 1e-9, x = pa_ns(t, a->ns) * 1e-9, u = x / dt;
    const double from = pa_round(a->pos_s + va * x, a->pos_s, in, len), to = pa_round(b->pos_s - vb * (dt - x), b->pos_s, in, len);
    const int first = u < .5;
    o.told = first ? a->v : b->v, o.tempo = first ? a->tempo : b->tempo, o.how = PA_BETWEEN, o.still = stands && fabsf(a->v) < 1e-4f && fabsf(b->v) < 1e-4f;
    if (!pa_fits(a, b, va, vb, dt, in, len)) { o.pos = first ? from : to, o.v = first ? va : vb, o.how = PA_LEAP; return o; } /* it leapt between them; when, they do not say */
    o.v = va + (vb - va) * u;
    if (fabs(from - to) > .004 + .35 * dt * fabs(va - vb)) o.pos = from; /* one of the two is round the loop, the other not yet */
    else if (dt > .006 && fabs(va) < 1e-3 && fabs(vb) > .02) o.pos = (vb > 0) == (to > a->pos_s) ? to : a->pos_s, o.v = o.pos == to ? vb : 0; /* it started in a hole of ours: at once, as decks do */
    else if (dt > .006 && fabs(vb) < 1e-3 && fabs(va) > .02) o.pos = (va > 0) == (from < b->pos_s) ? from : b->pos_s, o.v = o.pos == from ? va : 0; /* it stopped */
    else o.pos = from + (to - from) * u * u * (3 - 2 * u);
    return o;
}
#endif
