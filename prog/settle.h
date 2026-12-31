/* SPDX-License-Identifier: GPL-3.0-only
 * The core's word on what a deck holds slips now and then for a moment (b.sr's deck, 2026-12-26): no name, the other deck's name,
 * while the track plays on. Taken as said, the waveform went black, or was the other deck's for a second. The title comes another way:
 * a load changes both. */
#ifndef NS_SETTLE_H
#define NS_SETTLE_H
#include <string.h>
#include "../shared.h"
#define ST_GONE_NS  300000000LL  /* no track for this long: there is none */
#define ST_NEW_NS   150000000LL  /* a load: another file and another title, both for this long */
#define ST_ONE_NS   90000000LL  /* on an empty deck: seen twice, the old name lies on for a moment */
#define ST_NAME_NS 4000000000LL /* another file under the same title for this long while the deck plays on: believed after all (the slips last a second or two) */
#define ST_LOAD_NS 5000000000LL  /* after the deck was empty: another name is a load, believed when seen twice */
typedef struct { char cand[256], title[128]; int64_t since, gone, mark, tsince; } ns_settle; /* title: the held track's */
/* the name is the held one: is the title too (or not known yet)? */
static inline int settle_same(ns_settle *s, const ns_deck *d)
{
    if (!s->title[0]) memcpy(s->title, d->title, sizeof s->title);
    return !strcmp(s->title, d->title);
}
static inline int settle_take(ns_settle *s, const ns_deck *d) { s->since = s->mark = s->tsince = 0, memcpy(s->title, d->title, sizeof s->title); return 1; }
/* 1: the deck now holds what d says (d->file, or nothing when d->file is empty); have: what it was taken to hold; elsewhere: another deck holds
 * d->file. The slips say nothing or another deck's name: a name that no deck holds is a load, whatever the title (two mixes of one
 * tune, files without tags). */
static inline int settle_name(ns_settle *s, const char *have, ns_deck *d, int elsewhere, int64_t now)
{
    const int none = !ns_position(d);
    if (!none) s->gone = 0;
    else if (!s->gone) s->gone = now;
    if (none) {
        if (now - s->gone < ST_GONE_NS) return 0;
        s->mark = now, d->file[0] = 0;
        return have[0] != 0;
    }
    if (!strcmp(d->file, have)) { s->cand[0] = 0, s->since = s->tsince = 0; return 0; }
    if (!s->since || strcmp(s->cand, d->file)) memcpy(s->cand, d->file, sizeof s->cand), s->since = now;
    /* the title in the place of the file's name (after listening to a track in BROWSE, and it stays so: b.sr's deck, 2026-12-26): not another track */
    if (!strcmp(d->file, d->title) && have[0] && s->title[0] && !strcmp(d->title, s->title)) return 0;
    if (d->file[0] && now - s->since >= ST_ONE_NS && (!have[0] || (s->mark && now - s->mark < ST_LOAD_NS))) return settle_take(s, d);
    if (!d->title[0] || !s->title[0] || !strcmp(d->title, s->title)) s->tsince = 0;
    else if (!s->tsince) s->tsince = now;
    const int other = s->tsince && now - s->tsince >= ST_NEW_NS;
    return now - s->since >= (d->file[0] && (other || !elsewhere) ? ST_NEW_NS : ST_NAME_NS) ? settle_take(s, d) : 0;
}
/* the same for the picture: a report without a track is bridged for a moment by the last one, carried on */
typedef struct { ns_deck last; int64_t at, t0; double p0, v; } ns_hold; /* v: how fast the reports went, over 40 ms or more */
static inline void settle_deck(ns_hold *h, ns_deck *d, int64_t now)
{
    if (ns_position(d)) {
        if (d->pos_ns - h->t0 > 500000000 || d->playing != h->last.playing) h->v = 1, h->p0 = d->pos_s, h->t0 = d->pos_ns; /* it stood */
        else if (d->pos_ns - h->t0 >= 40000000) {
            const double v = (d->pos_s - h->p0) / ((double)(d->pos_ns - h->t0) * 1e-9);
            h->v = v > .3 && v < 2.5 ? v : v > -.3 && v <= .3 ? 0 : 1, h->p0 = d->pos_s, h->t0 = d->pos_ns;
        }
        h->last = *d, h->at = now;
        return;
    }
    if (h->at && now - h->at < ST_GONE_NS) {
        const double on = h->last.playing == 1 && h->at - h->last.pos_ns < 60000000 ? (double)(now - h->at) * 1e-9 * h->v : 0;
        const int64_t ns = h->last.pos_ns + (now - h->at);
        *d = h->last, d->pos_s += on, d->pos_ns = ns; /* close enough for a third of a second */
    } else h->at = 0;
}
#endif
