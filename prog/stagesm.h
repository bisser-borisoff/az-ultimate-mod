/* SPDX-License-Identifier: GPL-3.0-only
 * What a finger on the BEAT FX panel and on GRID ADJUST goes through on our side, and how the panel moves. No threads, no pictures: tests/test_stage.c goes through every way.
 *
 * Whether the panel is open is the deck program's alone. A finger only asks for a press on its own handle; our panel moves at once, for the DJ must not wait for that press, and moves back when it
 * did not work. */
#ifndef NS_STAGESM_H
#define NS_STAGESM_H
#include <stdint.h>
#include <string.h>
#include "press.h"
#include "insm.h"
#define SD_NS 1500000000LL     /* so long a finger's wish is worth something */
#define SD_AFTER_NS 400000000LL /* after a press that was done, until the deck program's panel is seen to move */
typedef struct { int to, was; int64_t at, done; uint32_t n; } sg_door; /* to: the wish, -1 none; was: the last settled word of the deck program; n: the request at work; done: when it was over */
static inline void sd_clear(sg_door *d) { d->to = -1, d->n = 0, d->done = 0; }
/* what our panel has to be. open: as in sg_now (1, 0, 2 it slides, -1 not known) */
static inline int sd_want(const sg_door *d, int open) { return d->to >= 0 ? d->to : open == 2 ? !d->was : open == 1 || (open < 0 && d->was); }
static inline void sd_tap(sg_door *d, int open, int64_t now) { const int w = sd_want(d, open); d->to = !w, d->at = now; }
/* each turn. q: the engine's last request; busy: another one of ours is at work. ask: pr_fx */
static inline void sd_step(sg_door *d, int open, const pr_req *q, int busy, int64_t now, uint32_t (*ask)(int))
{
    if (open == 0 || open == 1) d->was = open;
    if (d->n) {
        if (q->n == d->n && q->state == PR_WORKING) return;
        const int ok = q->n == d->n && q->state == PR_DONE;
        d->n = 0, d->done = now;
        if (!ok) { d->to = -1; return; } /* it did not work: as it is */
    }
    if (d->to < 0) return;
    if (open == d->to) { d->to = -1; return; }
    if (now - d->at > SD_NS || open < 0) { d->to = -1; return; }
    if (open == 2 || busy || (d->done && now - d->done < SD_AFTER_NS)) return; /* it moves, or is just about to */
    d->n = ask(d->to);
}
/* the other buttons: a row, one press for each finger, in order; what has waited too long is let be */
#define SK_MOST 8
enum { SK_GRID = 32, SK_ZOOM = 64 }; /* else SG_* of the sheet, and in the bits from 8 on whose grid it was about */
typedef struct { struct { int what, deck; int64_t at; uint64_t id; } k[SK_MOST]; int nk; uint32_t n; int now; } sg_keys; /* now: the one at work, -1 none */
static inline void sk_clear(sg_keys *s) { s->nk = 0; }
static inline void sk_put(sg_keys *s, int what, int deck, int64_t at) { if (s->nk < SK_MOST) s->k[s->nk].what = what, s->k[s->nk].deck = deck, s->k[s->nk++].at = at; }
static inline int sk_first(const sg_keys *s) { return s->n ? s->now : s->nk ? s->k[0].what : -1; }
static inline void sk_step(sg_keys *s, const pr_req *q, int busy, int64_t now, uint32_t (*ask)(int, int))
{
    if (s->n) {
        if (q->n == s->n && q->state == PR_WORKING) return;
        const int ok = q->n == s->n && q->state == PR_DONE;
        s->n = 0, s->now = -1;
        if (!ok) sk_clear(s); /* the ones behind it were meant for what it would have made */
    }
    while (s->nk && now - s->k[0].at > SD_NS) s->nk--, memmove(s->k, s->k + 1, sizeof s->k[0] * (size_t)s->nk);
    if (!s->nk || busy) return;
    if (!(s->n = ask(s->k[0].what, s->k[0].deck))) return; /* another press is under way: in a moment */
    s->now = s->k[0].what, s->nk--, memmove(s->k, s->k + 1, sizeof s->k[0] * (size_t)s->nk);
}
/* the slide, as INFO's (insm.h): by the pictures' own time; w: how far */
typedef struct { int ph, dx; int64_t t0; } sg_slide;
static inline int ss_step(sg_slide *s, int want, int w, int64_t now, int64_t step)
{
    if (want && (s->ph == IN_SHUT || s->ph == IN_GOES)) s->t0 = now - step - (s->ph == IN_SHUT ? 0 : (int64_t)((1 - in_cbrt((double)s->dx / w)) * (double)IN_IN_NS)), s->ph = IN_COMES;
    else if (!want && (s->ph == IN_COMES || s->ph == IN_THERE)) s->t0 = now - step - (int64_t)(in_sqrt((double)s->dx / w) * (double)IN_OUT_NS), s->ph = IN_GOES;
    if (s->ph == IN_COMES) {
        double p = (double)(now - s->t0) / (double)IN_IN_NS;
        p = p < 0 ? 0 : p;
        if (p >= 1) s->ph = IN_THERE, s->dx = 0;
        else s->dx = (int)(w * (1 - p) * (1 - p) * (1 - p) + .5);
    } else if (s->ph == IN_GOES) {
        double p = (double)(now - s->t0) / (double)IN_OUT_NS;
        p = p < 0 ? 0 : p;
        if (p >= 1) s->ph = IN_SHUT, s->dx = w;
        else s->dx = (int)(w * p * p + .5);
    }
    if (s->ph == IN_SHUT) s->dx = w;
    return s->dx;
}
#endif
