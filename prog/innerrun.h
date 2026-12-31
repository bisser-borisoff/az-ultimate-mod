/* SPDX-License-Identifier: GPL-3.0-only
 * Current view is part of every vector. No br_quick/br_read polling on
 * these pages. A source remount or even a brief gap retires the grant. */
#ifndef NS_INNERRUN_H
#define NS_INNERRUN_H
#include "brshort.h"
#include "brsource.h"
#include "brbefore.h"
#include "innertouch.h"
#include "brgate.h"
#if BR_INNER
typedef struct {
    br_page_cache plan;
    int pid, screen, live;
    uint32_t generation;
} inner_reader;
static inline void inner_drop(inner_reader *r, ns_shared *s)
{
    ns_inner_live(s,0,0);
    r->live=r->screen=0;
    r->plan=(br_page_cache){0};
}
/* A replaced pointer needs a fresh probe, even under the same name.
 * A confirmed wrong type under that name is a foreign page. */
static inline int inner_redirect(inner_reader *r, ns_shared *s, int screen)
{
    const int foreign = r->screen==screen && r->plan.different==BP_WRONG_TYPE;
    inner_drop(r,s);
    return foreign ? BR_STOCK : BR_NOTYET;
}
/* A decoder may reject a value as permanently unrepresentable. That
 * still isn't a reason to expose stock inside a verified page. An
 * overlay, foreign type or failed modal check has no such permission. */
static inline int inner_result(inner_reader *r, ns_shared *s, int rc)
{
    if (rc==BR_GOOD) return rc;
    if (r->screen==BS_SOURCE && r->plan.uncovered==BP_SOURCE_GAP && rc==BR_STOCK) rc=G_SOURCE_GAP;
    else if (r->plan.uncovered) rc=BR_STOCK;
    else if (r->plan.body) rc=BR_NOTYET;
    if (!r->plan.building) inner_drop(r,s);
    return rc;
}
static inline unsigned inner_sleep_us(const inner_reader *r)
{
    return r->plan.building ? 1000 : 8000;
}
static inline int inner_sample(inner_reader *r,br_model *m)
{
    br_page_cache *p=&r->plan;
    p->follow=1;
    memset(m,0,sizeof *m);
#if BR_SHORT
    if (r->screen==BS_SHORT) {
        m->view=BV_SHORT;
        return br_short_read(p,&m->shortcut);
    }
#endif
#if BR_SOURCE
    if (r->screen==BS_SOURCE) {
        m->view=BV_SOURCE;
        return br_source_read(p,&m->source);
    }
    if (r->screen==BS_BROWSE) {
        br_before o;
        int rc=bp_read(p,before_decode,&o,sizeof o);
        if (rc!=BR_GOOD) return rc;
        if (strcmp(o.title,"Please select a source.")) return BR_STOCK;
        m->view=BV_BEFORE;
        m->gen=o.gen;
        return BR_GOOD;
    }
#endif
    return BR_STOCK;
}
static inline int inner_commit(inner_reader *r,ns_shared *s,br_model *m,const br_model *sample,
                               int rc,int64_t stamp)
{
    if (rc!=BR_GOOD) {
        ns_inner_live(s,0,0);
        r->live=0;
        return 0;
    }
    int changed=!r->live || !br_inner_same(m,sample);
    if (changed) {
        if (!++r->generation) r->generation++;
        *m=*sample;
        /* Separate from EP's generation (empty BROWSE). */
        m->inner_id=r->generation;
        r->live=1;
    }
    ns_inner_live(s,r->generation,stamp);
    return changed;
}
#endif
#endif
