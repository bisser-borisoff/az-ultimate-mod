/* SPDX-License-Identifier: GPL-3.0-only
 * Included by main.c. Only the file reader owns this state. No foreign
 * reads under g_mu. No streamed data on the stick donor list. */
#include "stream.h"
static sw_stream g_stream[4];
#ifndef NS_WAVE_PHRASES
#define NS_WAVE_PHRASES 1
#endif
#if NS_WAVE_PHRASES
#include "stream_phrases.h"
#endif
static void stream_log(int i)
{
    sw_stream *w = &g_stream[i];
    if (!w->start || w->logged) return;
    char line[512];
    sw_report(line, sizeof line, w, i, g_order[i].gen, g_order[i].tid);
    say("%s", line);
    w->logged = 1;
}
static void stream_end(int i)
{
#if NS_WAVE_PHRASES
    sw_revoke(i);
    g_analysis[i] = (sw_analysis){ 0 };
    sw_release_aux(&g_stream[i]);
#endif
    stream_log(i);
    sw_release(g_stream[i].track);
    sw_snapshot prior = g_stream[i].last.id.id ? g_stream[i].last : g_stream[i].prior;
    g_stream[i] = (sw_stream){ .prior = prior };
}
static void stream_start(int i, const ns_order *p)
{
    if (!g_stream[i].start && (p->gen & NS_NATIVE) && p->phase == ID_TRACK && p->ready && p->tid.id && p->tid.media)
        g_stream[i].start = p->at ? p->at : p->ready;
}
static int stream_current(int i, const ns_order *p)
{
    ns_order current;
    return !g_quit && !ns_uncertain(S, i) && ns_gate(S, i) == order_gate(p) &&
        ns_confirmed(order_gate(p)) && order_get(i, &current) && current.gen == p->gen &&
        same_id(current.tid, p->tid) && current.oversized == p->oversized && !strcmp(current.file, p->file);
}
static void stream_publish(int i, const ns_order *p, sw_stream *w, int64_t now)
{
    ns_track *file = g_keep[i].track;
    if (file && !file->n) file = NULL;
    if (file && (file->td.extra || file->td.nphr || !w->done || !w->dirty || (!w->track->nruns && !w->file_overlay) ||
                 abs(file->n - w->last.p[SW_BANDS].count) > 150 ||
                 ns_u32(&S->load[i].retry) == p->gen)) return;
    ns_track *lane = file ? sw_timed_lane(file, w->track->nruns ? w->track : file) :
                     w->dirty ? sw_lane(w->track) : NULL;
    cd_track *ct = malloc(sizeof *ct);
    if (!ct || (w->dirty && !lane)) { free(ct); drop_track(lane); return; }
    cd_track_make(file ? lane : w->track, ct);
    /* The published prefix sets the map scale. It is not a duration
     * until EP gives us a length or the provider has settled. */
    ct->duration_pending = !file && !w->last.ms && !w->done;
    ct->service = cd_service(w->last.media);
    if (ct->service) ct->mark = br_deck_mark(ct->service);
    FILM(if (lane) film_columns(i, p->gen, lane));

    pthread_mutex_lock(&g_mu);
    if (stream_current(i, p)) {
        if (lane) {
            w->file_overlay = file && lane->nruns;
            ns_track *stale = g_new[i];
            g_new[i] = lane, lane = stale;
        }
        /* cd_step needs several passes at 66 ms to show a new ground.
         * Coalesce overview revisions independently of the detail. */
        w->card_pending = g_card_gen[i] != p->gen || memcmp(ct, &g_map[i], sizeof *ct);
        if (w->card_pending && (now >= w->card_due || w->done)) {
            cd_track *old = g_card[i];
            g_map[i] = *ct, g_map_n[i]++, g_card[i] = ct, g_card_gen[i] = p->gen;
            ct = old;
            w->card_pending = 0, w->card_due = now + 330*SW_MS;
        }
        if (*w->title && !*g_title[i]) {
            memcpy(g_title[i], w->title, sizeof w->title);
            memcpy(g_artist[i], w->artist, sizeof w->artist);
            g_map_n[i]++;
        }
        atomic_store(&g_bound[i], order_gate(p));
        /* A partial provider count is not a duration for needle search. */
        __atomic_store_n(&S->load[i].retry, w->last.ms || w->done ? 0 : p->gen, __ATOMIC_RELEASE);
        w->dirty = 0;
    }
    pthread_mutex_unlock(&g_mu);
    drop_track(lane), free(ct);
}
/* At most ONE vector transaction for the whole machine per idle turn.
 * Files and confirmations win. No catch-up burst after a slow read. */
static void stream_turn(sw_readv read, int64_t (*clock_ns)(void))
{
    static unsigned next;
    const unsigned modes = nt_settings();
    for (unsigned j = 0; j < 4; j++) {
        const int i = (next + j) & 3;
        sw_stream *w = &g_stream[i];
        if (!w->start) continue;
        const int settled = w->done && w->settings == (modes >> (4*i) & 15);
        if (settled && !NS_WAVE_PHRASES) continue;
        if ((!w->done || settled) && clock_ns() < w->due) continue;
        const ns_order *p = &g_order[i];
        if (!stream_current(i, p)) {
#if NS_WAVE_PHRASES
            sw_release_aux(w);
#endif
            continue;
        }
        next = (i+1) & 3;
        int rc = sw_tick(w, read, i, p->tid, modes, clock_ns);
#if NS_WAVE_PHRASES
        if (rc || !w->done) sw_revoke(i), sw_release_aux(w);
        if (rc == SW_LIMIT) w->due = clock_ns() + 2500*SW_MS;
#endif
        if (!stream_current(i, p)) return;
        if (rc == SW_ID && w->last.id.id) {
            /* The same addresses now name a different load. Have the
             * feeder retire this generation even for a same-ID reload. */
            atomic_store(&g_bound[i], 0);
            __atomic_store_n(&S->load[i].conflict, p->gen, __ATOMIC_RELEASE);
        }
        const int64_t now = clock_ns();
#if NS_WAVE_PHRASES
        if (!rc && !sw_phrases(i, w, p->gen, now)) return;
#endif
        if (!rc && w->progress && (w->dirty || (w->card_pending && (now >= w->card_due || w->done)) ||
            (w->done && !settled && !w->last.ms))) stream_publish(i, p, w, now);
#if NS_WAVE_PHRASES
        if (!rc && w->done && !w->dirty && stream_current(i, p)) sw_offer(i, w, p->gen, now);
#endif
        if (w->done || (!w->progress && now - w->start > 10000*SW_MS)) stream_log(i);
        if (w->logged && !w->progress) w->due = clock_ns() + 500*SW_MS;
        return;
    }
}
