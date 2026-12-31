/* SPDX-License-Identifier: GPL-3.0-only */
#include "tabwatch.h"

#include <string.h>
#include <time.h>

static void unknown(tw_state *s)
{
    memset(s, 0, sizeof *s);
    s->expanded = -1;
    for (int d = 0; d < 4; d++) s->on_air[d] = s->range[d] = -1;
}

void tw_poll(us_read_fn rd, void *ctx, const ts_found *f, int want_tab, int want_lp, tw_state *out)
{
    unknown(out);
    if (want_tab && f->tab) out->expanded = ts_tab_expanded(rd, ctx, f->tab);
    int lost = 0;
    for (int d = 0; d < 4; d++) {
        int num = 0, den = 0;
        if (want_tab && f->bj[d] && ts_beatjump(rd, ctx, f->bj[d], d, &num, &den)) {
            out->bj_ok[d] = 1;
            out->bj_num[d] = num;
            out->bj_den[d] = den;
        }
        if (want_tab && f->oa[d]) out->on_air[d] = ts_on_air(rd, ctx, f->oa[d], d);
        if (want_tab && (f->te[d] || f->tr[d])) out->range[d] = f->te[d] ? ts_tempo(rd, ctx, f->te[d], d) : ts_range(rd, ctx, f->tr[d], d);
        if (!want_lp || !f->lp[d]) continue;
        const int r = ts_loop(rd, ctx, f->lp[d], d, &out->lp[d]);
        out->lp_ok[d] = r == 1;
        out->lp_obj[d] = r >= 0;
        lost |= r < 0;
        if (r != 1) memset(&out->lp[d], 0, sizeof out->lp[d]);
    }
    if (lost) { /* loop-mem review M3: the array is gone, the others' bytes are what is left of it */
        memset(out->lp_ok, 0, sizeof out->lp_ok);
        memset(out->lp, 0, sizeof out->lp);
    }
}

static int complete(const ts_found *f)
{
    /* next-screen has no use for the deck tab: looking for it cost walks of the whole heap whenever the stock screen changed it */
    for (int d = 0; d < 4; d++)
        if (!f->bj[d]) return 0;
    return 1;
}
static int oa_found(const ts_found *f)
{
    for (int d = 0; d < 4; d++)
        if (!f->oa[d] || !(f->tr[d] || f->te[d])) return 0;
    return 1;
}
static int lp_found(const ts_found *f)
{
    for (int d = 0; d < 4; d++)
        if (!f->lp[d]) return 0;
    return 1;
}
/* every object found reads valid */
static int all_read(const ts_found *f, const tw_state *s)
{
    for (int d = 0; d < 4; d++)
        if (!s->bj_ok[d] || (f->oa[d] && s->on_air[d] < 0) || ((f->tr[d] || f->te[d]) && s->range[d] < 0)) return 0;
    return 1;
}
/* every Loop object found is still the deck's (fields that are not a loop this step are not a lost object: review I1) */
static int loops_read(const tw_state *s)
{
    for (int d = 0; d < 4; d++)
        if (!s->lp_obj[d]) return 0;
    return 1;
}

void tw_watch_init(tw_watch *w, int (*scan)(ts_found *f), long (*clock)(void))
{
    memset(w, 0, sizeof *w);
    pthread_mutex_init(&w->mu, NULL);
    w->scan = scan;
    w->clock = clock;
    unknown(&w->st);
    w->found = -1;
    w->last_scan = -1;
}

void tw_set_want(tw_watch *w, int want)
{
    want = want != 0;
    if (want && !__atomic_load_n(&w->want, __ATOMIC_ACQUIRE)) __atomic_add_fetch(&w->edge, 1, __ATOMIC_ACQ_REL);
    __atomic_store_n(&w->want, want, __ATOMIC_RELEASE);
}

void tw_set_want_loops(tw_watch *w, int want)
{
    want = want != 0;
    if (want && !__atomic_load_n(&w->want_loops, __ATOMIC_ACQUIRE)) __atomic_add_fetch(&w->edge, 1, __ATOMIC_ACQ_REL);
    __atomic_store_n(&w->want_loops, want, __ATOMIC_RELEASE);
}

void tw_retry_loops(tw_watch *w)
{
    int have = __atomic_load_n(&w->lp_scans, __ATOMIC_ACQUIRE);
    const int want = TW_FAST_SCANS - TW_RETRY_SCANS;
    while (have > want && !__atomic_compare_exchange_n(&w->lp_scans, &have, want, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {}
}

int tw_watch_step(tw_watch *w, us_read_fn rd, void *ctx, long now_ms)
{
    (void)now_ms;
    tw_state s;
    const int want_tab = __atomic_load_n(&w->want, __ATOMIC_ACQUIRE);
    const int want_lp = __atomic_load_n(&w->want_loops, __ATOMIC_ACQUIRE);
    if (!want_tab && !want_lp) {
        unknown(&s);
        pthread_mutex_lock(&w->mu);
        w->st = s;
        pthread_mutex_unlock(&w->mu);
        w->bad_n = 0;
        return -1;
    }
    const unsigned e = __atomic_load_n(&w->edge, __ATOMIC_ACQUIRE);
    if (e != w->w_edge) { /* the gate came back: this step's read decides whether a scan is needed */
        w->w_edge = e;
        w->bad_n = 0;
        __atomic_store_n(&w->ask, 0, __ATOMIC_RELEASE);
    }
    ts_found f;
    pthread_mutex_lock(&w->mu);
    f = w->f;
    pthread_mutex_unlock(&w->mu);
    tw_poll(rd, ctx, &f, want_tab, want_lp, &s);
    pthread_mutex_lock(&w->mu);
    w->st = s;
    pthread_mutex_unlock(&w->mu);
    const int tab_ask = want_tab && (!complete(&f) || (!oa_found(&f) && __atomic_load_n(&w->nscans, __ATOMIC_ACQUIRE) < TW_FAST_SCANS));
    const int lp_ask = want_lp && !lp_found(&f) && __atomic_load_n(&w->lp_scans, __ATOMIC_ACQUIRE) < TW_FAST_SCANS;
    /* a found set of loops that reads bad asks for scans too, but only TW_FAST_SCANS of them: each walks the whole heap */
    const int lp_bad = want_lp && lp_found(&f) && !loops_read(&s) &&
                       __atomic_load_n(&w->lp_scans, __ATOMIC_ACQUIRE) < TW_FAST_SCANS;
    if (lp_ask || lp_bad) __atomic_store_n(&w->ask_lp, 1, __ATOMIC_RELEASE); /* counted against the loops' scans */
    if (tab_ask || lp_ask) {
        __atomic_store_n(&w->ask, 1, __ATOMIC_RELEASE);
    } else if ((!want_tab || all_read(&f, &s)) && !lp_bad) {
        w->bad_n = 0;
    } else if (++w->bad_n >= TW_BAD_STEPS) {
        w->bad_n = 0;
        __atomic_store_n(&w->ask, 1, __ATOMIC_RELEASE);
    }
    return s.expanded;
}

int tw_scan_step(tw_watch *w, long now_ms)
{
    const int want_tab = __atomic_load_n(&w->want, __ATOMIC_ACQUIRE);
    const int want_lp = __atomic_load_n(&w->want_loops, __ATOMIC_ACQUIRE);
    if ((!want_tab && !want_lp) || !w->scan) return 0;
    const unsigned e = __atomic_load_n(&w->edge, __ATOMIC_ACQUIRE);
    if (e != w->s_edge) { /* the gate came back: the back-off starts over */
        w->s_edge = e;
        w->fast_n = 0;
        w->last_scan = -1;
    }
    if (!__atomic_load_n(&w->ask, __ATOMIC_ACQUIRE)) return 0;
    const long every = w->fast_n < TW_FAST_SCANS ? TW_RESCAN_MS : TW_SLOW_MS;
    if (w->last_scan >= 0 && now_ms - w->last_scan < every) return 0;
    __atomic_store_n(&w->ask, 0, __ATOMIC_RELEASE);
    const int for_lp = __atomic_exchange_n(&w->ask_lp, 0, __ATOMIC_ACQ_REL);
    ts_found nf;
    memset(&nf, 0, sizeof nf);
    const int r = w->scan(&nf);
    if (r < 0) { /* ended early (a track load): asked again, and not counted */
        if (for_lp) __atomic_store_n(&w->ask_lp, 1, __ATOMIC_RELEASE);
        __atomic_store_n(&w->ask, 1, __ATOMIC_RELEASE);
        return 0;
    }
    w->last_scan = w->clock ? w->clock() : now_ms; /* review 1.2.0 F2: the rest is counted from its end: a walk takes seconds */
    pthread_mutex_lock(&w->mu);
    /* an address the scan did not find again is kept: a scan that met the animation does not drop a good one (each
     * read re-validates it, and a bad one asks for scans again) */
    if (nf.tab) w->f.tab = nf.tab;
    for (int d = 0; d < 4; d++) {
        if (nf.bj[d]) w->f.bj[d] = nf.bj[d];
        if (nf.oa[d]) w->f.oa[d] = nf.oa[d];
        if (nf.tr[d]) w->f.tr[d] = nf.tr[d], w->f.te[d] = 0;
    }
    /* the four as one set; a set other than the one held (or the first) is new (review I1: the same four found again
     * do not start the loops' scans over) */
    const int lp_new = lp_found(&nf) && memcmp(w->f.lp, nf.lp, sizeof nf.lp) != 0;
    if (lp_found(&nf)) memcpy(w->f.lp, nf.lp, sizeof nf.lp);
    w->f.seen_tab = nf.seen_tab;
    memcpy(w->f.seen_bj, nf.seen_bj, sizeof nf.seen_bj);
    memcpy(w->f.seen_oa, nf.seen_oa, sizeof nf.seen_oa);
    memcpy(w->f.seen_lp, nf.seen_lp, sizeof nf.seen_lp);
    const ts_found f = w->f;
    pthread_mutex_unlock(&w->mu);
    int mask = f.tab ? 1 : 0;
    for (int d = 0; d < 4; d++) {
        if (f.bj[d]) mask |= 2 << d;
        if (f.oa[d]) mask |= 32 << d;
        if (f.lp[d]) mask |= 512 << d;
    }
    /* the loops' own count: the scans they asked for; a new set starts it over */
    if (lp_new) __atomic_store_n(&w->lp_scans, 0, __ATOMIC_RELEASE);
    else if (for_lp) __atomic_add_fetch(&w->lp_scans, 1, __ATOMIC_ACQ_REL);
    /* the back-off: loops given up (review M4) do not slow the tab's rescans */
    const int lp_done = !want_lp || lp_found(&f) || __atomic_load_n(&w->lp_scans, __ATOMIC_ACQUIRE) >= TW_FAST_SCANS;
    w->fast_n = (!want_tab || complete(&f)) && lp_done ? 0 : w->fast_n + 1;
    __atomic_store_n(&w->found, mask, __ATOMIC_RELEASE);
    __atomic_add_fetch(&w->nscans, 1, __ATOMIC_ACQ_REL);
    return 1;
}

void tw_put(tw_watch *w, const ts_found *f)
{
    pthread_mutex_lock(&w->mu);
    w->f = *f;
    pthread_mutex_unlock(&w->mu);
    w->bad_n = 0;
    __atomic_store_n(&w->ask, 0, __ATOMIC_RELEASE), __atomic_store_n(&w->ask_lp, 0, __ATOMIC_RELEASE), __atomic_store_n(&w->lp_scans, 0, __ATOMIC_RELEASE);
}
int tw_asks(tw_watch *w) { return __atomic_load_n(&w->ask, __ATOMIC_ACQUIRE); }

void tw_get(tw_watch *w, tw_state *out)
{
    pthread_mutex_lock(&w->mu);
    *out = w->st;
    pthread_mutex_unlock(&w->mu);
}

int tw_found(tw_watch *w, int *nscans)
{
    if (nscans) *nscans = __atomic_load_n(&w->nscans, __ATOMIC_ACQUIRE);
    return __atomic_load_n(&w->found, __ATOMIC_ACQUIRE);
}
