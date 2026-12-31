/* SPDX-License-Identifier: GPL-3.0-only
 * How the INFO panel moves, and what a rating goes through on our side. No threads, no pictures: the tests go through every way. */
#ifndef NS_INSM_H
#define NS_INSM_H
#include <stdint.h>
#include <string.h>
#include "info.h"
#include "press.h"

/* ---- the slide: by the pictures' own time, so that a late picture shows the panel where it should be by then ---- */
#define IN_IN_NS 220000000LL
#define IN_OUT_NS 160000000LL
enum { IN_SHUT, IN_COMES, IN_THERE, IN_GOES };
typedef struct { int ph, dx; int64_t t0; } in_slide; /* dx: how far right of its place, 0..IN_W; t0: when this movement began */
static inline double in_cbrt(double v) { double x = v > 0 ? 1 : 0; for (int i = 0; i < 40 && x > 0; i++) x -= (x * x * x - v) / (3 * x * x); return x; }
static inline double in_sqrt(double v) { double x = v > 0 ? 1 : 0; for (int i = 0; i < 40 && x > 0; i++) x = (x + v / x) / 2; return x; }
/* now: the picture's time, step: how long one picture lasts (the first one of a movement has moved already). The way in slows down to its end (no
 * further than its place), the way out gathers speed. Turned round half way it goes on from where it is */
static inline int in_slide_step(in_slide *s, int want, int64_t now, int64_t step)
{
    if (want && (s->ph == IN_SHUT || s->ph == IN_GOES)) {
        s->t0 = now - step - (int64_t)((1 - in_cbrt((double)s->dx / IN_W)) * (double)IN_IN_NS);
        if (s->ph == IN_SHUT) s->t0 = now - step;
        s->ph = IN_COMES;
    } else if (!want && (s->ph == IN_COMES || s->ph == IN_THERE)) s->t0 = now - step - (int64_t)(in_sqrt((double)s->dx / IN_W) * (double)IN_OUT_NS), s->ph = IN_GOES;
    if (s->ph == IN_COMES) {
        double p = (double)(now - s->t0) / (double)IN_IN_NS;
        p = p < 0 ? 0 : p;
        if (p >= 1) s->ph = IN_THERE, s->dx = 0;
        else s->dx = (int)(IN_W * (1 - p) * (1 - p) * (1 - p) + .5);
    } else if (s->ph == IN_GOES) {
        double p = (double)(now - s->t0) / (double)IN_OUT_NS;
        p = p < 0 ? 0 : p;
        if (p >= 1) s->ph = IN_SHUT, s->dx = IN_W;
        else s->dx = (int)(IN_W * p * p + .5);
    }
    if (s->ph == IN_SHUT) s->dx = IN_W;
    return s->dx;
}
static inline int in_slide_moves(const in_slide *s) { return s->ph == IN_COMES || s->ph == IN_GOES; }

/* ---- a rating: a star only marks. Save asks the engine (press.h), X or 4 s without a finger leave all as it was ---- */
#define IN_PICK_NS 4000000000LL
#define IN_SAY_NS 3000000000LL
typedef struct { int able; pr_stars q; } in_now; /* able: the deck program itself says, now, that the track of this panel can be rated; q: which one, and its stars (from) */
typedef struct {
    int pick, say;           /* as in in_model */
    int64_t at;              /* the last finger on it; the word's first moment */
    uint32_t asked;          /* the request at work, 0 none */
    pr_stars q;              /* the track that was marked; q.media 0: not told yet */
    int deck; uint32_t n;    /* its deck, and the number of what is on it (in_deck.n) */
} in_rate;
static inline void in_rate_clear(in_rate *r) { memset(r, 0, sizeof *r), r->pick = -1; }
static inline int in_rate_same(const pr_stars *a, const pr_stars *b) { return a->deck == b->deck && a->media == b->media && a->id == b->id && a->from == b->from; }
static inline void in_rate_star(in_rate *r, const in_model *m, int star, const in_now *w, uint32_t n, int64_t now)
{
    if (r->asked) return;
    const int to = in_mark(m, star);
    if (r->pick < 0 || !w->able || r->deck != m->deck || r->n != n) in_rate_clear(r);
    r->say = IN_SAY_NOTHING, r->at = now, r->deck = m->deck, r->n = n;
    if (r->pick < 0 && w->able) r->q = w->q;
    r->pick = to == m->stars ? -1 : to; /* what it has: nothing to save */
}
/* 1: the engine has it. ask: pr_rate */
static inline int in_rate_save(in_rate *r, const in_now *w, int64_t now, uint32_t (*ask)(const pr_stars *))
{
    if (r->pick < 0 || r->asked) return 0;
    const int same = w->able && r->q.media && in_rate_same(&w->q, &r->q) && r->pick != r->q.from;
    r->q.to = r->pick, r->at = now;
    if (same) r->asked = ask(&r->q);
    if (r->asked) { r->say = IN_SAY_SAVING; return 1; }
    r->pick = -1, r->say = IN_SAY_NOT_SAVED;
    return 0;
}
static inline void in_rate_x(in_rate *r) { if (!r->asked) in_rate_clear(r); }
/* each turn. open: the panel is there with deck's tab and its content n; q: the engine's last request */
static inline void in_rate_step(in_rate *r, int open, int deck, uint32_t n, const in_now *w, const pr_req *q, int64_t now)
{
    if (r->asked) {
        if (q->n == r->asked && q->state == PR_WORKING) return;
        const int done = q->n == r->asked && q->state == PR_DONE, dry = q->n == r->asked && q->why == PW_DRY;
        in_rate_clear(r);
        if (!done) r->say = dry ? IN_SAY_DRY : IN_SAY_NOT_SAVED, r->at = now;
        r->deck = deck, r->n = n;
        return;
    }
    if (!open || deck != r->deck || n != r->n) { if (r->pick >= 0 || r->say) in_rate_clear(r); return; }
    if (r->say && now - r->at > IN_SAY_NS) in_rate_clear(r);
    if (r->pick < 0) return;
    if (now - r->at > IN_PICK_NS) { in_rate_clear(r); return; }
    if (!w->able) return;
    if (!r->q.media) r->q = w->q; /* the panel had only just come: now the deck program says which track it is */
    else if (!in_rate_same(&w->q, &r->q)) in_rate_clear(r);
}
#endif
