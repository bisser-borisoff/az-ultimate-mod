/* SPDX-License-Identifier: GPL-3.0-only
 *
 * nextscreen: draws the new WAVEFORM screen in a window of its own over the deck's, on the graphics chip. Started by the
 * mod (../next-screen.c), outside EP147: if it ends, the stock screen is there.
 *
 * It writes only to /dev/shm (RAM): its own copy (so the stick can be ejected while it runs), the shared page, a status
 * file. It reads the sticks' analysis files and closes them at once. It ends when the mod's heartbeat stops.
 */
#define _GNU_SOURCE
#include "film.h"
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include "utf8.h"
#include "title_text.h"
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/file.h>
#include <limits.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "../shared.h"
#include "window_x.h"
#include "gles.h"
#include "brrun.h"
#include "cards.h"
#include "ctlrun.h"
#include "erp.h"
#include "fine.h"
#include "msgrun.h"
#include "toprun.h"
#include "topjoin.h"
#include "inrun.h"
#include "flight.h"
#include "insm.h"
#include "stagerun.h"
#include "stagesm.h"
#include "stutter.h"
#include "stutter_irq.h"
#include "press.h"
#include "identity.h"
#include "settle.h"
#include "shaders.h"
#include "vblank.h"
#include "view.h"

#define MEDIA "/media/usb"
#define NICE (-10)          /* never real-time */

static ns_shared *S;
_Static_assert(ATOMIC_INT_LOCK_FREE == 2, "the signal handler must never take a lock");
static _Atomic int g_quit;
static void on_sig(int s) { (void)s; g_quit = 1; }
static int64_t now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000LL + t.tv_nsec; }
static int64_t draw_cpu_ns(void)
{
    struct timespec t;
    return clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t) ? -1 : t.tv_sec * 1000000000LL + t.tv_nsec;
}
static void sleep_until(int64_t due)
{
    const struct timespec ts = { due / 1000000000LL, due % 1000000000LL };
    while (!g_quit && clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) == EINTR) {}
}
static double cpu_s(void) { struct timespec t; clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t); return (double)t.tv_sec + t.tv_nsec * 1e-9; }
#define DEFAULT_OPT (31 | 512)
static _Atomic int g_opt = DEFAULT_OPT; /* parts to draw (test days, /dev/shm/next-screen.opt): 1 under, 2 waves, 4 over, 16 top (8 was the handles' glass); 32: br_trust; 64: no presses on stock buttons, 128: dry ones (press.h);
 * 256: no steering (steer.h), 4096: the flight recorder (flight.h), 512: rating in the INFO panel, off without it, 1024: a dry one, up to its OK and then CANCEL, 2048: no INFO panel of ours (inrun.h);
 * 8192: no vertex array objects, every GL call each time (for a driver that draws wrong with them), 16384: the new steering, at home on core 5 (steer.h),
 * 32768: LINK CUE on a playing deck only, 65536: way A for it (msgrun.h), 131072: the decks' places by the core, as before 0.12.5 (place_get), 262144: a picture is handed to X right at the panel's stamp, as before 0.12.8 (pace.h); 524288: show the chosen row before TrackID,
 * 536870912: use the legacy wave phrases on the next load (stream_phrases.h), otherwise Astra;
 * 1073741824: the healing of a stutter that keeps itself up (stutter.h). Off until ten minutes of it on b.sr's deck have lost no picture more than ten without (b.sr, 2026-12-28) */
#define HEAL_OPT (1u << 30)
static int healing(void) { return (atomic_load_explicit(&g_opt, memory_order_relaxed) & HEAL_OPT) != 0; }
static int predict_row(void) { return SHOW_CHOSEN_ROW || (atomic_load(&g_opt) & 524288); }
#include "../nightlog.h"
static int fail(const char *fmt, ...)
{
    char b[sizeof S->err];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    say("FAILED: %s", b);
    if (S) {
        memcpy(S->err, b, sizeof b);
        __atomic_store_n(&S->state, NS_ST_FAILED, __ATOMIC_RELEASE);
    }
    return 3;
}

/* a deck's place straight from the deck program's memory (deckplace.h); spots: with them, else only where it is now. 0: the core's word is the one */
static int place_get(int i, ns_place *o, int spots)
{
    o->way = 0, o->n = 0;
    if (atomic_load_explicit(&g_opt, memory_order_relaxed) >> 17 & 1) return 0;
    for (int k = 0; k < 1000; k++) {
        const uint32_t a = __atomic_load_n(&S->place[i].seq, __ATOMIC_ACQUIRE);
        if (a & 1) continue;
        memcpy(o, &S->place[i], spots ? sizeof *o : offsetof(ns_place, at));
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (__atomic_load_n(&S->place[i].seq, __ATOMIC_RELAXED) == a) return o->way == 1 && o->n > 0;
    }
    o->way = 0, o->n = 0;
    return 0;
}
/* One per deck, private to each picture thread. Never cache an identity
 * or count a repaired reading as fresh. Direct position still wins. */
typedef struct {
    uint64_t gate;
    int64_t at, tempo_at, loop_at, jump_at, air_at, range_at;
    double bpm;
    ns_deck transport; /* only the prefix before file is copied */
} ns_reading;
/* The independent tab poll can miss just one field during a write.
 * A known off/exit is immediate. Never move a deadline on a miss. */
static int bridge_field(int ok, int64_t *at, int64_t now)
{
    if (ok) { *at=now; return 0; }
    return *at && now>=*at && now-*at<=40000000;
}
static uint32_t deck_read(int i, ns_deck *o, ns_reading *h, int64_t now, float *rate)
{
    const uint64_t before = (h || rate) ? ns_gate(S, i) : 0;
    int ok = 0;
    uint32_t sdk = 0;
    for (int k = 0; k < 1000 && !ok; k++) {
        uint32_t a = __atomic_load_n(&S->deck[i].seq, __ATOMIC_ACQUIRE);
        if (a & 1) continue;
        memcpy(o, &S->deck[i], sizeof *o);
        sdk = __atomic_load_n(&S->load[i].sdk, __ATOMIC_RELAXED);
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        ok = __atomic_load_n(&S->deck[i].seq, __ATOMIC_RELAXED) == a;
    }
    if (!ok) memset(o, 0, sizeof *o), o->pos_s = -1; /* the mod stopped halfway through writing: nothing is known */
    const uint64_t gate = ns_gate(S, i);
    if (h) {
        if (h->gate != gate || before != gate || !ns_confirmed(gate)) {
            h->gate = gate, h->at = h->tempo_at = 0;
            h->loop_at=h->jump_at=h->air_at=h->range_at=0;
        }
        if (before == gate && ns_confirmed(gate) && !ns_uncertain(S, i)) {
            const int valid = ok && o->loaded == 1 && o->pos_s >= 0 && o->pos_s < 36000;
            const double bpm = o->bpm;
            if (valid) {
                const ns_deck *p=&h->transport;
                if (bridge_field(o->lp_ok,&h->loop_at,now)) {
                    o->lp_ok=p->lp_ok, o->lp_active=p->lp_active, o->lp_slip=p->lp_slip;
                    o->lp_num=p->lp_num, o->lp_den=p->lp_den;
                    o->lp_in_ms=p->lp_in_ms, o->lp_out_ms=p->lp_out_ms;
                }
                if (bridge_field(o->bj_ok,&h->jump_at,now))
                    o->bj_ok=p->bj_ok, o->bj_num=p->bj_num, o->bj_den=p->bj_den;
                if (bridge_field(o->on_air>=0,&h->air_at,now)) o->on_air=p->on_air;
                if (bridge_field(o->range>0,&h->range_at,now)) o->range=p->range;
                memcpy(&h->transport,o,offsetof(ns_deck,file));
                h->at=now;
            }
            else if (h->at && now - h->at < ST_GONE_NS) {
                const int mode = o->pad_mode; /* PadState is independent of the SDK transport. */
                memcpy(o, &h->transport, offsetof(ns_deck,file));
                o->pad_mode = mode;
                /* The transport grace must not extend these shorter holds. */
                if (!bridge_field(0,&h->loop_at,now)) o->lp_ok=0;
                if (!bridge_field(0,&h->jump_at,now)) o->bj_ok=0;
                if (!bridge_field(0,&h->air_at,now)) o->on_air=-1;
                if (!bridge_field(0,&h->range_at,now)) o->range=0;
            }
            /* A native tempo can be available before the SDK says loaded. */
            if (bpm > 1 && bpm < 1000) h->bpm = bpm, h->tempo_at = now;
            o->bpm = h->tempo_at && now - h->tempo_at < ST_GONE_NS ? h->bpm : 0;
        }
    }
    if (gate) {
        if (!o->loaded || !(o->pos_s >= 0 && o->pos_s < 36000)) o->pos_s = 0, o->pos_ns = 0;
        o->loaded = (gate & NS_SOUND) != 0;
        if (!o->loaded) o->playing = o->lp_ok = 0, o->pos_s = -1, o->bpm = 0;
    }
    ns_place p;
    o->lead = 0;
    if (rate) *rate = 0;
    if ((ok || gate) && o->loaded == 1 && place_get(i, &p, rate != NULL) &&
        p.pos_s >= -NS_LEAD_S && p.pos_s < 36000) {
        o->pos_s = p.pos_s, o->pos_ns = p.pos_ns, o->lead = p.pos_s < 0;
        if (rate && !ns_uncertain(S, i) && gate == before && (!gate || ns_confirmed(gate)) &&
            now >= p.pos_ns && now - p.pos_ns <= PA_GAP_NS) *rate = pa_spot(&p, 0)->tempo;
    } /* everything that shows a place shows this one */
    o->file[sizeof o->file - 1] = 0;
    utf8_finish(o->title, sizeof o->title), utf8_finish(o->artist, sizeof o->artist);
    return ok ? sdk : 0;
}
static uint32_t deck_get(int i, ns_deck *o) { return deck_read(i, o, NULL, 0, NULL); }

/* ---- the reader thread: finds and loads the decks' tracks ---- */
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static ns_track *g_new[4]; /* loaded, for the drawing thread to take */
static ns_track *g_dead;    /* under g_mu: the drawing thread's old ones, for this thread to free */
static uint32_t g_gen[4];   /* up with every change of a deck's track (under g_mu; the drawing thread looks without it) */
static char g_have[4][256];
static char g_filename[4][256]; /* display copy only, g_have is an identity */
static char sdk_title[4][128], sdk_artist[4][128]; /* reader's last raw strings */
static void remember_file(int i, const char *file)
{
    snprintf(g_have[i], sizeof g_have[i], "%.255s", file);
    utf8_copy(g_filename[i], sizeof g_filename[i], g_have[i]);
    title_compose(g_filename[i]);
}
static cd_track *g_card[4];                 /* for the cards' thread to take */
static uint32_t g_card_gen[4];              /* under g_mu: the change g_card is the track of, 0 none yet */
static _Atomic int64_t g_t0[4];             /* when deck k's track changed: the one clock of a load (loadrun.h) */
static _Atomic int g_file[4];               /* it holds a file (not ejected) */
static struct { pdb_info t; char root[300], key[12]; int usb, done; } g_lib[4]; /* under g_mu, of g_map_n's track: its place in the stick's library, for the INFO panel */
static int g_shifted[4];
static cd_track g_map[4]; static uint32_t g_map_n[4]; /* under g_mu: the same for the Browse screen's strips, and how often it changed */
static char g_title[4][128], g_artist[4][128]; /* under g_mu: as last told for the track in g_have */
static ns_settle g_st[4]; /* compatibility with pages without a native LoadState */
static ns_order g_order[4]; /* reader only */
static nt_media g_media[4];
enum { FRESH = 1, RETRY };
static int g_want[4], g_tries[4]; /* reader only */
static uint32_t g_serial[4];
static struct stat g_failed[4];
static int64_t g_retry_at[4];
static void retry_read(int i, const ns_order *p, const struct stat *file)
{
    /* Three attempts on the same failure, at most five even if changing.
     * A new path or confirmation starts its own budget. Leave the veto
     * on an unverified source even when the reader has stopped. */
    const int n = ++g_tries[i];
    const int stop = n >= 5 || (n >= 3 && nt_same_file(&g_failed[i], file));
    g_failed[i] = *file;
    g_retry_at[i] = stop ? 0 : now_ns() + (250000000LL << (n - 1));
    __atomic_store_n(&S->load[i].retry, p->gen, __ATOMIC_RELEASE);
}
static int next_job(void)
{
    for (int kind = FRESH; kind <= RETRY; kind++)
        for (int i = 0; i < 4; i++) if (g_want[i] == kind) return i;
    return -1;
}
static int64_t g_watched;
static uint32_t generation(int k)
{
    const uint32_t g = ns_generation(S, k);
    return g ? g : __atomic_load_n(&g_gen[k], __ATOMIC_ACQUIRE);
}
static int order_get(int i, ns_order *p)
{
    if (!ns_u32(&S->load[i].seq)) { *p = (ns_order){0}; return 1; }
    return !!ns_order_get(&S->load[i], p);
}
/* Only the reader acquires/releases references. A deck gets a private
 * header (the moved grid and list link can change), the big buffers are
 * immutable. Pin the possible donors at the ID gap, even if they eject
 * while we wait for the copy's number. */
typedef struct { ns_tid id; ns_track *track; } donor;
static donor g_keep[4], g_copy[4][4];
static _Atomic uint64_t g_bound[4]; /* exact gate verified against the mounted export */
static int confirmed_source(int i, uint64_t gate)
{
    return ns_confirmed(gate) && atomic_load(&g_bound[i]) == gate;
}
static void drop_track(ns_track *t)
{
    if (!t) return;
    if (t->owner) {
        ns_track *owner = t->owner;
        if (t->td.extra) nt_grid_release(t);
        free(t);
        t = owner;
    }
    if (!t->refs || !--t->refs) nt_free(t), free(t);
}
static void donors(int i, int take)
{
    for (int j = 0; j < 4; j++) {
        donor *w = &g_copy[i][j];
        drop_track(w->track);
        *w = (donor){ 0 };
        const uint64_t gate = order_gate(&g_order[j]);
        if (take && i != j && g_keep[j].track && g_keep[j].track->n &&
            ns_gate(S, j) == gate && confirmed_source(j, gate)) {
            const nt_root *old = nt_source(&g_media[j], &g_order[j]);
            for (int k = 0; old && k < g_media[i].n; k++) {
                const nt_root *r = &g_media[i].root[k];
                if (old->mount != r->mount || old->dev != r->dev || old->ino != r->ino || strcmp(old->dir, r->dir)) continue;
                *w = g_keep[j];
                w->track->refs++;
                break;
            }
        }
    }
}
static ns_track *copied(int i)
{
    ns_track *t = NULL;
    for (int j = 0; j < 4; j++) {
        donor w = g_copy[i][j];
        if (!w.track || !same_id(w.id, g_order[i].tid)) continue;
        if (t && (strcmp(t->root, w.track->root) || strcmp(t->td.ppth, w.track->td.ppth))) return NULL;
        t = w.track;
    }
    /* A reference keeps the pixels alive through donor eject. Only
     * the original, still mounted source can authorise showing them. */
    if (!t || !nt_bound(&g_media[i], &g_order[i], t)) return NULL;
    t->refs++;
    return t;
}
#include "stream_run.h"
/* Retire the public metadata and the shelf's input as one transaction.
 * The drawing thread already sees the feeder's generation, even if this
 * thread was asleep in a read. No stick access under g_mu. */
static void retire(int i, const ns_order *p)
{
    const int active = id_active(p->phase);
    stream_end(i);
    drop_track(g_keep[i].track);
    g_keep[i] = (donor){ 0 };
    pthread_mutex_lock(&g_mu);
    ns_track *stale = g_new[i];
    cd_track *old = g_card[i];
    g_new[i] = NULL, g_card[i] = NULL, g_card_gen[i] = g_shifted[i] = 0;
    memset(&g_map[i], 0, sizeof g_map[i]), memset(&g_lib[i], 0, sizeof g_lib[i]), g_map_n[i]++;
    g_title[i][0] = g_artist[i][0] = sdk_title[i][0] = sdk_artist[i][0] = 0;
    remember_file(i, p->phase == ID_NAME ? p->file : "");
    atomic_store(&g_t0[i], p->at), atomic_store(&g_file[i], active);
    __atomic_store_n(&g_gen[i], p->gen, __ATOMIC_RELEASE);
    if (!(p->gen & NS_NATIVE)) __atomic_fetch_add(&S->touch.tracks[i], 1, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&g_mu);
    drop_track(stale), free(old);
    if ((p->gen & NS_NATIVE) && active && p->at != g_order[i].at) nt_mounts(&g_media[i], MEDIA);
    donors(i, p->copy);
}
static int sdk_order(int i, ns_order *p, ns_deck *d)
{
    int elsewhere = 0;
    for (int j = 0; j < 4; j++) elsewhere |= j != i && d->file[0] && !strcmp(g_have[j], d->file);
    if (!settle_name(&g_st[i], g_have[i], d, elsewhere, g_watched)) return 0;
    *p = (ns_order){ .gen = g_order[i].gen + 1, .phase = *d->file ? ID_NAME : ID_EMPTY,
                     .at = g_watched, .ready = g_watched };
    strcpy(p->file, d->file);
    return 1;
}
static void watch(void)
{
    g_watched = now_ns();
    pthread_mutex_lock(&g_mu);
    ns_track *dead = g_dead;
    g_dead = NULL;
    pthread_mutex_unlock(&g_mu);
    while (dead) { ns_track *n = dead->next; drop_track(dead); dead = n; }
    for (int i = 0; i < 4; i++) {
        ns_order p;
        ns_deck d;
        g_serial[i] = __atomic_load_n(&S->load[i].seq, __ATOMIC_ACQUIRE);
        if (!order_get(i, &p)) continue;
        const uint32_t sdk = deck_get(i, &d);
        if (!p.gen && !sdk_order(i, &p, &d)) p = g_order[i];
        const int change = p.gen != g_order[i].gen;
        if (change) retire(i, &p);
        else if (g_order[i].copy && !p.copy) donors(i, 0);
        const int path = p.phase == ID_TRACK && (p.oversized != g_order[i].oversized || strcmp(p.file, g_order[i].file));
        if (change || path || p.phase != g_order[i].phase || p.ready != g_order[i].ready || (p.phase == ID_NAME && strcmp(p.file, g_order[i].file))) {
            /* Confirmation of the same prediction keeps the upload.
             * An unbound row gets one more chance with TrackID's path. */
            g_retry_at[i] = g_tries[i] = 0;
            g_want[i] = p.tid.id ? FRESH : 0;
            if (path && g_keep[i].track) __atomic_store_n(&S->load[i].retry, p.gen, __ATOMIC_RELEASE);
            if (!change && p.phase == ID_NAME) {
                pthread_mutex_lock(&g_mu);
                remember_file(i, p.file);
                g_map_n[i]++;
                pthread_mutex_unlock(&g_mu);
            }
        }
        g_order[i] = p;
        if (g_retry_at[i] && g_watched >= g_retry_at[i]) {
            g_retry_at[i] = 0;
            g_want[i] = RETRY;
        }
        if (!id_active(p.phase) || ns_uncertain(S, i)) continue;
        if ((p.phase == ID_TRACK && p.tid.id == sdk) ||
            (p.phase == ID_NAME && *p.file && !strcmp(p.file, d.file))) {
            if (*d.title && (strcmp(d.title, sdk_title[i]) || strcmp(d.artist, sdk_artist[i]))) {
                strcpy(sdk_title[i], d.title), strcpy(sdk_artist[i], d.artist);
                title_compose(d.title), title_compose(d.artist);
                pthread_mutex_lock(&g_mu);
                strcpy(g_title[i], d.title), strcpy(g_artist[i], d.artist), g_map_n[i]++;
                pthread_mutex_unlock(&g_mu);
            } else if (!*d.title && *d.file && g_watched - p.at >= NO_ID_NS) {
                pthread_mutex_lock(&g_mu);
                if (!*g_title[i] && !*g_have[i]) remember_file(i, d.file);
                pthread_mutex_unlock(&g_mu);
            }
        }
    }
}
static int reading, background;
static uint32_t reading_gen;
static int cancelled(void)
{
    if (g_quit || generation(reading) != reading_gen) return 1;
    /* Check four sequence words between pieces. watch() will pick up
     * even a new path on an unchanged generation before the next job. */
    if (background) for (int i = 0; i < 4; i++) {
        if (__atomic_load_n(&S->load[i].seq, __ATOMIC_ACQUIRE) != g_serial[i]) {
            g_want[reading] = RETRY; /* interruption spent no attempt */
            return 1;
        }
    }
    return 0;
}
static void pace(int unused)
{
    (void)unused;
    usleep(500);
    if (!background && now_ns() - g_watched > 12000000LL) watch();
}
static void read_track(int i)
{
    const ns_order p = g_order[i];
    background = g_want[i] == RETRY;
    reading = i, reading_gen = p.gen, g_want[i] = 0;
    const int64_t t0 = now_ns();
    nt_io io = { .pace = pace, .cancel = cancelled, .spare = g_tries[i] >= 2 }; /* missed twice, the .2EX is not there: the third time the .EXT alone will do */
    if (cancelled()) return;
    if (p.phase == ID_TRACK && sw_remote((p.tid.media >> 32) & 31) && !nt_source(&g_media[i], &p)) {
        donors(i, 0);
        stream_start(i, &p);
        return;
    }
    if (g_keep[i].track) {
        /* Confirm a prediction or check a late path without reloading. */
        const int verified = nt_verify(&g_media[i], &p, g_keep[i].track);
        if (verified < 0) retry_read(i, &p, &io.file);
        else if (verified) {
            atomic_store(&g_bound[i], order_gate(&p));
            __atomic_store_n(&S->load[i].retry, 0, __ATOMIC_RELEASE);
            if (NS_WAVE_PHRASES && !g_keep[i].track->td.nphr && !g_keep[i].track->td.extra) stream_start(i, &p);
        } else {
            atomic_store(&g_bound[i], 0);
            __atomic_store_n(&S->load[i].conflict, p.gen, __ATOMIC_RELEASE);
        }
        return;
    }
    ns_track *t = copied(i);
    donors(i, 0);
    int rc = 0;
    if (!t) {
        t = calloc(1, sizeof *t);
        if (!t) { retry_read(i, &p, &io.file); return; }
        /* An empty look pinned nothing. Never replace a nonempty snapshot. */
        if (!g_media[i].n) nt_mounts(&g_media[i], MEDIA);
        const nt_media source = g_media[i]; /* pace can see another load */
        rc = nt_read(&source, &p, t, &io);
    }
    if (!t->refs) t->refs = 1;
    /* pace() may already have scheduled a better read of this same
     * generation. Do not publish the old result over it. */
    if (cancelled() || p.oversized != g_order[i].oversized || strcmp(p.file, g_order[i].file)) { drop_track(t); return; }

    if (rc < 0 || (rc && p.phase == ID_ROW)) {
        if (p.phase == ID_TRACK) {
            retry_read(i, &p, &io.file);
            if (!g_retry_at[i]) stream_start(i, &p); /* including a missing export or unanalysed file */
        }
        drop_track(t); /* never publish a failed verification as a finished track */
        return;
    }
    if (rc == 1) stream_start(i, &p); /* verified export without analysis */
    else {
        say("deck %d load %u: %016llx:%u phase=%u -> %d, %d columns in %lld ms (file: 3B=%d RGB=%d Blue=%d OV3=%d OV1200=%d beats=%d)", i + 1, p.gen,
            (unsigned long long)p.tid.media, p.tid.id, p.phase, rc, t->n, (long long)((now_ns() - t0) / 1000000), t->rgb ? t->n : 0,
            t->pwv5 ? t->n : 0, t->pwv3 ? t->n : 0, t->nov, t->ncolor, t->td.nbeats);
    }
    if (g_stream[i].track && rc == 1) { drop_track(t); return; }
    ns_track *lane = malloc(sizeof *lane);
    cd_track *ct = malloc(sizeof *ct);
    if (!lane || !ct) { free(lane), free(ct), drop_track(t); retry_read(i, &p, &io.file); return; }
    *lane = *t, lane->owner = t, t->refs++;
    if (lane->td.extra) lane->td.extra->refs++;
    cd_track_make(t, ct);
    if (!rc && g_stream[i].start) stream_end(i);
    if (!rc && NS_WAVE_PHRASES && !t->td.nphr && !t->td.extra) stream_start(i, &p);
    FILM(film_columns(i, p.gen, t));
    pthread_mutex_lock(&g_mu);
    if (!cancelled()) {
        __atomic_store_n(&S->load[i].retry, 0, __ATOMIC_RELEASE);
        g_retry_at[i] = 0;
        g_keep[i] = (donor){ p.tid, t };
        if (p.ready) atomic_store(&g_bound[i], order_gate(&p));
        g_lib[i].t = t->info, g_lib[i].usb = t->usb, g_lib[i].done = 1;
        memcpy(g_lib[i].root, t->root, sizeof t->root), memcpy(g_lib[i].key, t->key, sizeof t->key);
        if (!*g_title[i] && t->info.have) {
            utf8_copy(g_title[i], sizeof g_title[i], t->info.title);
            utf8_copy(g_artist[i], sizeof g_artist[i], t->info.artist);
        }
        ns_track *stale = g_new[i];
        cd_track *old = g_card[i];
        g_map[i] = *ct, g_map_n[i]++, g_card[i] = ct, g_card_gen[i] = p.gen;
        g_new[i] = lane; /* keep any confirmation queued during the read */
        ct = old, lane = stale, t = NULL;
    }
    pthread_mutex_unlock(&g_mu);
    drop_track(t), drop_track(lane), free(ct);
}
#include "blink.h"
static void *reader(void *a)
{
    (void)a;
    setpriority(PRIO_PROCESS, 0, 10); /* this thread only (Linux) */
    while (!g_quit) {
        watch();
        bl_log(g_watched);
        const int i = next_job();
        if (i < 0) { if (healing()) irq_sample_stat(now_ns()); stream_turn(br_rdv, now_ns); usleep(12000); }
        else read_track(i);
    }
    for (int i = 0; i < 4; i++) stream_end(i);
    return NULL;
}

/* ---- X ---- */
static struct { Display *d; Window w, gl, kid[2]; /* gl: where the chip draws: w itself, or the live part inside it (kid: 2 and 4 DECK's) */ Window head; /* over the stock header while INFO is open */ int h; void (*shape)(Display *, Window, int, int, int, XRectangle *, int, int, int); Visual *v; int depth; } W;
static unsigned wave_errors;
static int x_error(Display *d, XErrorEvent *e) { if (br_x_error(d)) return 0; if (d==W.d) wave_errors++; say("X error %d, request %d.%d", e->error_code, e->request_code, e->minor_code); return 0; }
#include "stem_window.h"
static ov_map overlays;
/* The optional upper-only host starts two rows above its original EGL
 * area. The clip stays exactly the original size outside the full page. */
static int wave_offset;
static ov_mirror mirrors[2];
static int wave_bounds = -1; /* what shows of our window: -1 nothing (hole()) */
static void overlay_check(Window id)
{
    XWindowAttributes a;
    if (XGetWindowAttributes(W.d, id, &a) && ov_candidate(&a))
        ov_place(&overlays, id, a.x, a.y, a.width, a.height);
    else ov_place(&overlays, id, 0,0,0,0);
}
static void overlay_start(void)
{
    Window root = DefaultRootWindow(W.d), parent, *children = NULL;
    unsigned n;
    XSelectInput(W.d, root, SubstructureNotifyMask);
    if (XQueryTree(W.d, root, &root, &parent, &children, &n))
        for (unsigned i = 0; i < n; i++) overlay_check(children[i]);
    if (children) XFree(children);
}
/* No periodic tree walks. Ignore restacks: only a new place, a map or
 * an unmap can change our bounding shape. */
static void overlay_event(const XEvent *e)
{
    if (e->type == MapNotify && e->xmap.override_redirect) overlay_check(e->xmap.window);
    else if (e->type == UnmapNotify) ov_place(&overlays, e->xunmap.window, 0,0,0,0);
    else if (e->type == DestroyNotify) {
        const Window id = e->xdestroywindow.window;
        for (int i=0;i<2;i++) if (mirrors[i].parent == id) mirrors[i].child=None; /* sibling still backs the hole */
        ov_place(&overlays, id, 0,0,0,0);
    }
    else if (e->type == ConfigureNotify && e->xconfigure.override_redirect) {
        const XConfigureEvent *c = &e->xconfigure;
        for (int i = 0; i < OV_MAX; i++) if (overlays.slot[i].id == c->window) {
            ov_place(&overlays, c->window, c->x, c->y, c->width, c->height);
            return;
        }
        if (ov_small(c->x, c->y, c->width, c->height)) overlay_check(c->window);
    }
}
static void wave_shape(XRectangle base)
{
    XRectangle rect[OV_PARTS];
    const int n = S->whole ? ov_card_shape(overlays,mirrors,GE->wy,base,rect)
                           : ov_shape(&overlays,GE->wy,base,rect);
    W.shape(W.d, W.w, 0, 0, wave_offset, rect, n, 0, 0);
}
static int open_window(int h)
{
    W.d = XOpenDisplay(getenv("DISPLAY") ? NULL : ":0");
    if (!W.d) return fail("no X display");
    XSetErrorHandler(x_error);
    wave_bounds = -1;
    overlay_start();
    int sc = DefaultScreen(W.d);
    W.v = DefaultVisual(W.d, sc), W.depth = DefaultDepth(W.d, sc), W.h = h;
    XSetWindowAttributes a;
    memset(&a, 0, sizeof a);
    a.override_redirect = True;
    a.background_pixmap = None;
    a.event_mask = PropertyChangeMask | StructureNotifyMask | VisibilityChangeMask;
    /* PREPARE swaps before the SDK raises us. The AZ DRI2 scheduler
     * dereferences a NULL CRTC for a wholly off-panel drawable. Hide
     * below stock instead, including both EGL children, before mapping. */
    wave_offset = !S->whole && S->welcome_room ? GE->wy-NS_BWY : 0;
    W.w = XCreateWindow(W.d, RootWindow(W.d, sc), 0, GE->wy-wave_offset, NS_W, wave_offset ? 800-NS_BWY : (unsigned)h, 0, CopyFromParent, InputOutput, CopyFromParent,
                        CWOverrideRedirect | CWBackPixmap | CWEventMask, &a);
    XLowerWindow(W.d, W.w);
    long pid = getpid();
    XChangeProperty(W.d, W.w, XInternAtom(W.d, "_NET_WM_PID", False), XA_CARDINAL, 32, PropModeReplace, (unsigned char *)&pid, 1);
    ns_window_name(S, W.d, W.w, NS_TITLE);
    /* the mod takes the touches from the deck itself: none stop here (an empty input shape) */
    void *xe = dlopen("libXext.so.6", RTLD_NOW);
    if (xe) *(void **)&W.shape = dlsym(xe, "XShapeCombineRectangles");
    if (!W.shape) return fail("no XShape: touches would stop at the window");
    W.shape(W.d, W.w, 2 /* ShapeInput */, 0, 0, NULL, 0, 0 /* ShapeSet */, 0);
    /* Empty ShapeBounding before either map. This clips the background
     * and both children even if the last covering window goes away. */
    W.shape(W.d, W.w, 0, 0, 0, NULL, 0, 0, 0);
    W.gl = W.w;
    a.event_mask = 0; /* only the parent reports stacking changes */
    if (wave_offset) {
        W.gl = XCreateWindow(W.d,W.w,0,wave_offset,NS_W,h,0,CopyFromParent,InputOutput,CopyFromParent,CWBackPixmap|CWEventMask,&a);
        W.shape(W.d,W.gl,2,0,0,NULL,0,0,0);
        XMapWindow(W.d,W.gl);
    } else if (S->whole) {
        /* the cards under the waveforms are the window's own background, a picture X keeps (cards_run) */
        a.background_pixmap = None;
        for (int k = 0; k < 2; k++) { /* one for each layout, so that a change between them costs no new surface */
            const ns_geo *g = &NS_GEO[1 + k];
            W.kid[k] = XCreateWindow(W.d, W.w, 0, g->y - g->wy, NS_W, (unsigned)g->h, 0, CopyFromParent, InputOutput, CopyFromParent, CWBackPixmap | CWEventMask, &a);
            W.shape(W.d, W.kid[k], 2, 0, 0, NULL, 0, 0, 0);
        }
        W.gl = W.kid[GE->lanes == 4];
        XMapWindow(W.d, W.gl);
    }
    XMapWindow(W.d, W.w);
    if (S->whole) { /* the two places of the stock header (in_head): a still picture that X keeps; the mod has the core place it */
        static uint32_t px[IN_HEAD_W * IN_HEAD_H];
        in_head(px);
        W.head = XCreateWindow(W.d, RootWindow(W.d, sc), -NS_W - 16, 0, IN_HEAD_W, IN_HEAD_H, 0, CopyFromParent, InputOutput, CopyFromParent, CWOverrideRedirect | CWBackPixmap | CWEventMask, &a);
        XChangeProperty(W.d, W.head, XInternAtom(W.d, "_NET_WM_PID", False), XA_CARDINAL, 32, PropModeReplace, (unsigned char *)&pid, 1);
        ns_window_name(S, W.d, W.head, NS_ITITLE);
        W.shape(W.d, W.head, 2, 0, 0, NULL, 0, 0, 0);
        XRectangle two[2] = { { 0, 0, IN_HEAD_W0, IN_HEAD_H }, { IN_HEAD_X1, 0, IN_HEAD_W - IN_HEAD_X1, IN_HEAD_H } };
        W.shape(W.d, W.head, 0, 0, 0, two, 2, 0, 0);
        const Pixmap m = XCreatePixmap(W.d, W.head, IN_HEAD_W, IN_HEAD_H, (unsigned)W.depth);
        const GC g = XCreateGC(W.d, m, 0, NULL);
        if (!g) return fail("no memory for a picture");
        XImage *im = XCreateImage(W.d, W.v, (unsigned)W.depth, ZPixmap, 0, (char *)px, IN_HEAD_W, IN_HEAD_H, 32, IN_HEAD_W * 4);
        if (im) XPutImage(W.d, m, g, im, 0, 0, 0, 0, IN_HEAD_W, IN_HEAD_H), im->data = NULL, XFree(im);
        XSetWindowBackgroundPixmap(W.d, W.head, m), XFreePixmap(W.d, m), XFreeGC(W.d, g);
        XMapWindow(W.d, W.head);
    }
    XSync(W.d, False);
    return 0;
}
/* the stock BEAT FX panel shows through at the right: our window ends before it */
static void hole(int show, int on)
{
    if (!show || !__atomic_load_n(&S->visible,__ATOMIC_ACQUIRE)) {
        if (wave_bounds!=-1) {
            W.shape(W.d,W.w,0,0,0,NULL,0,0,0);
            XFlush(W.d);
            wave_bounds=-1;
        }
        return;
    }
    if (__atomic_load_n(&br_shows, __ATOMIC_ACQUIRE)) { wave_bounds = -1; return; }
    /* and a warning of the stock program lies over all 70 rows of its header, 20 of them under our top */
    const int top = __atomic_load_n(&S->msg, __ATOMIC_ACQUIRE) == 1 && GE->wy < NS_BWY ? NS_BWY - GE->wy : 0;
    static unsigned seen, cut;
    unsigned epoch=__atomic_load_n(&br_wave_cut,__ATOMIC_ACQUIRE);
    if ((on | top << 1) == wave_bounds && seen == overlays.change && cut==epoch) return;
    cut=epoch;
    seen = overlays.change;
    wave_bounds = on | top << 1;
    XRectangle r = { 0, (short)top, (unsigned short)(on ? NS_FX_HOLE : NS_W), (unsigned short)(GE->wh - top) };
    wave_shape(r);
    XFlush(W.d);
}

#ifdef NS_FILM
static hi_page *film_inputs;
static film_frame film_pending;
static int film_hand;
static unsigned film_panels[4];
#endif
/* ---- the graphics chip ---- */
#include "atlas_bits.h"
static struct { void *d, *s, *c, *surf[2]; GLuint wave, far, shape, pic, color, color_far, stem[2], peaks[4], vao_stem[2][4], rg[4], quad, vb[3], fb[4], vao_quad, vao_far[4], vao_color[4], vao_shape[3], prog, tex[4][2], atlas; int front[4], color_y[4], vao; const ns_geo *lay; int64_t done; } G; /* tex: front/back PWV7. rg: the current PWV5, rows [0,color_y) */
static GLuint shader(GLenum k, const char *src)
{
    GLuint s = glCreateShader(k);
    GLint ok = 0;
    glShaderSource(s, 1, &src, NULL);
    glCompileShader(s);
    glGetShaderiv(s, 0x8B81, &ok);
    if (!ok) {
        char b[512] = "";
        glGetShaderInfoLog(s, sizeof b, NULL, b);
        say("shader: %s", b);
        return 0;
    }
    return s;
}
static GLuint program(const char *vs, const char *fs)
{
    GLuint v = shader(0x8B31, vs), f = shader(0x8B30, fs), p = glCreateProgram();
    GLint ok = 0;
    if (!v || !f) return 0;
    glAttachShader(p, v), glAttachShader(p, f);
    glLinkProgram(p);
    glGetProgramiv(p, 0x8B82, &ok);
    return ok ? p : 0;
}
/* the driver looks a name up by its letters every time: asked once, kept by the literal's address */
static GLint U(GLuint p, const char *n)
{
    static struct { GLuint p; const char *n; GLint at; } T[256];
    unsigned h = (unsigned)((uintptr_t)n * 31u + p * 97u) & 255;
    for (int k = 0; k < 256; k++, h = (h + 1) & 255) {
        if (T[h].n == n && T[h].p == p) return T[h].at;
        if (!T[h].n) return T[h].p = p, T[h].n = n, T[h].at = glGetUniformLocation(p, n);
    }
    return glGetUniformLocation(p, n);
}
static void texture(GLuint t)
{
    glBindTexture(0x0DE1, t), glTexParameteri(0x0DE1, 0x2801, 0x2600), glTexParameteri(0x0DE1, 0x2800, 0x2600);
}
/* INFO and message pictures use BGRX. FS_PIC must see opaque alpha
 * even when X is zero. Only the blended FX textures carry coverage. */
static void opaque_texture(GLuint t)
{
    texture(t);
    glTexParameteri(0x0DE1, 0x8E45 /* GL_TEXTURE_SWIZZLE_A */, 1 /* GL_ONE */);
}
/* Each kind of draw keeps its way to its buffers in a vertex array object, and what does not change from frame to frame is told once. .opt's bit 8192: none of
 * this, every call each time as before (G.vao 0) */
static void use_prog(GLuint p) { if (!G.vao || G.prog != p) G.prog = p, glUseProgram(p); }
static void attr_quad(void) { glBindBuffer(0x8892, G.quad), glEnableVertexAttribArray(0), glVertexAttribPointer(0, 2, 0x1406, 0, 0, NULL), glVertexAttribDivisor(0, 0); }
static void attr_far(int d)
{
    glBindBuffer(0x8892, G.fb[d]);
    for (GLuint i = 1; i < 3; i++) glEnableVertexAttribArray(i), glVertexAttribPointer(i, 4, 0x1401, 1, 8, (void *)(size_t)(4 * (i - 1))), glVertexAttribDivisor(i, 1);
}
/* Four overlapping windows on one copy of each track pixel. */
static void attr_color(int d)
{
    glBindBuffer(0x8892, G.fb[d]);
    for (GLuint i = 1; i <= 4; i++) glEnableVertexAttribArray(i), glVertexAttribPointer(i, 4, 0x1401, 1, 4, (void *)(size_t)(4 * (i - 1))), glVertexAttribDivisor(i, 1);
}
static void attr_shape(GLuint buf, int from)
{
    static const struct { GLint n; GLenum t; GLboolean nm; size_t at; } A[6] = {
        { 4, 0x1406, 0, offsetof(shape, at) }, { 4, 0x1406, 0, offsetof(shape, c) }, { 2, 0x1406, 0, offsetof(shape, r) },
        { 4, 0x1401, 1, offsetof(shape, c0) }, { 4, 0x1401, 1, offsetof(shape, c1) }, { 4, 0x1406, 0, offsetof(shape, e) } };
    glBindBuffer(0x8892, buf);
    for (GLuint i = 0; i < 6; i++) glEnableVertexAttribArray(i), glVertexAttribPointer(i, A[i].n, A[i].t, A[i].nm, sizeof(shape), (void *)(sizeof(shape) * (size_t)from + A[i].at)), glVertexAttribDivisor(i, 1);
}
static void attr_stems(int d, int rgb)
{
    if (rgb) attr_color(d); else attr_far(d);
    glBindBuffer(0x8892,G.peaks[d]);
    const unsigned taps=rgb ? 4 : 2;
    for (unsigned j=0;j<taps;j++) {
        GLuint i=1+taps+j;
        glEnableVertexAttribArray(i);
        glVertexAttribPointer(i,4,0x1401,0,4,(void *)(size_t)(4*j));
        glVertexAttribDivisor(i,1);
    }
}
static void vao_make(void)
{
    glGenVertexArrays(1, &G.vao_quad), glGenVertexArrays(4, G.vao_far), glGenVertexArrays(3, G.vao_shape);
    glBindVertexArray(G.vao_quad), attr_quad();
    for (int d = 0; d < 4; d++) glBindVertexArray(G.vao_far[d]), attr_quad(), attr_far(d);
    for (int k = 0; k < 3; k++) glBindVertexArray(G.vao_shape[k]), attr_shape(G.vb[k], 0);
    glGenVertexArrays(4, G.vao_color);
    for (int d = 0; d < 4; d++) glBindVertexArray(G.vao_color[d]), attr_quad(), attr_color(d);
    for (int rgb=0;rgb<2;rgb++) {
        glGenVertexArrays(4,G.vao_stem[rgb]);
        for (int d=0;d<4;d++) {
            glBindVertexArray(G.vao_stem[rgb][d]);
            attr_quad(), attr_stems(d,rgb);
        }
    }
    glBindVertexArray(0);
    G.vao = 1;
}
static void frame_state(void)
{
    glViewport(0, 0, NS_W, GE->h);
    glClearColor((SC_BG >> 16) / 255.f, (SC_BG >> 8 & 255) / 255.f, (SC_BG & 255) / 255.f, 1);
    glEnable(0x0BE2), glBlendFunc(0x0302, 0x0303);
    glActiveTexture(0x84C0);
}
/* a layout's state and constants: once, and anew at another layout */
static void color_tone(GLuint p)
{
    const nt_far_tone t = nt_tones[nt_tone & 3];
    glUniform1f(U(p, "dim"), t.dim);
    if (p == G.color) glUniform2f(U(p, "full"), t.wide, t.light);
}
static void color_state(GLuint p)
{
    use_prog(p);
    glUniform2f(U(p, "s"), NS_W, (float)GE->h), glUniform1i(U(p, "head"), HEAD);
    glUniform1f(U(p, "gain"), LGAIN * (127.f / 31.f)), glUniform1f(U(p, "deep"), LDEEP);
    if (p == G.color) glUniform1i(U(p, "t"), 0);
    color_tone(p);
}
static void stem_state(void)
{
    if (!G.stem[0]) return;
    const GLuint p=G.stem[0];
    use_prog(p);
    glUniform2f(U(p,"s"),NS_W,(float)GE->h), glUniform1i(U(p,"head"),HEAD);
    glUniform1f(U(p,"gain"),LGAIN), glUniform1f(U(p,"deep"),LDEEP);
    color_state(G.stem[1]);
}
static void layout_state(void)
{
    frame_state();
    use_prog(G.wave), glUniform2f(U(G.wave, "s"), NS_W, (float)GE->h), glUniform1i(U(G.wave, "t"), 0), glUniform1i(U(G.wave, "head"), HEAD), glUniform1f(U(G.wave, "gain"), LGAIN), glUniform1f(U(G.wave, "deep"), LDEEP);
    use_prog(G.far), glUniform2f(U(G.far, "s"), NS_W, (float)GE->h), glUniform1i(U(G.far, "head"), HEAD), glUniform1f(U(G.far, "gain"), LGAIN), glUniform1f(U(G.far, "deep"), LDEEP);
    use_prog(G.shape), glUniform2f(U(G.shape, "s"), NS_W, (float)GE->h), glUniform1i(U(G.shape, "t"), 0);
    use_prog(G.pic), glUniform2f(U(G.pic, "s"), NS_W, (float)GE->h), glUniform1i(U(G.pic, "t"), 0);
    color_state(G.color), color_state(G.color_far);
    stem_state();
    G.lay = GE;
}
/* ---- the INFO panel (inrun.h makes its pictures): a texture for each deck, ready before anybody opens it, and one more that a large change is put
 * into in pieces, one a frame, and that then takes the other's place. While the panel moves only the place of the picture changes ---- */
static struct { GLuint tex[5]; unsigned version[4]; int at[4], spare, four[4] /* the layout it is made for, -1 none */, y, shown; int64_t since; in_slide s; } N = { .spare = 4, .four = { -1, -1, -1, -1 }, .s = { IN_SHUT, IN_W, 0 } };
#define PANEL_ROWS 19                /* 48 KB, as much as of a waveform */
#define PANEL_AT_ONCE (IN_W * 60)    /* pixels: the stars and their buttons go in one frame, straight into the picture that shows */
#define PANEL_WAIT_NS 300000000LL    /* a newer picture on its way is waited for, so long */
#define PANEL_LATE_NS 900000000LL    /* no picture at all by then: the stock panel has to show */
static void panel_init(void)
{
    static const uint8_t row[IN_W * 4];
    if (!S->whole) return;
    glGenTextures(5, N.tex);
    for (int i = 0; i < 5; i++) {
        opaque_texture(N.tex[i]), glTexImage2D(0x0DE1, 0, 0x8058 /* RGBA8 */, IN_W, IN_H, 0, 0x1908, 0x1401, NULL);
        glTexSubImage2D(0x0DE1, 0, 0, 0, IN_W, 1, 0x1908, 0x1401, row); /* the memory is taken here, not at the first picture */
    }
    for (int i = 0; i < 4; i++) N.at[i] = i;
}
static int g_upload; /* drawing thread: texture work outside take_tracks */
static void panel_rows(GLuint t, const in_job *j, int x0, int x1, int y, int h)
{
    static uint32_t b[PANEL_AT_ONCE]; /* Only small rectangles need packing. Full rows go straight to GL. */
    g_upload = 1;
    glBindTexture(0x0DE1, t);
    if (x0 == 0 && x1 == IN_W) { glTexSubImage2D(0x0DE1, 0, 0, y, IN_W, h, 0x1908, 0x1401, j->px[y]); return; }
    for (int i = 0; i < h; i++) memcpy(b + i * (x1 - x0), j->px[y + i] + x0, (size_t)(x1 - x0) * 4);
    glTexSubImage2D(0x0DE1, 0, x0, y, x1 - x0, h, 0x1908, 0x1401, b);
}
/* one piece of what is new. waves: a waveform is on its way, it goes first */
static void panel_take(int waves, int hurry)
{
    const in_job *j = in_take();
    if (!j || !S->whole) return;
    const int all = j->four ? IN_H4 : IN_H;
    if (N.four[j->deck] == j->four && (j->x1 - j->x0) * (j->y1 - j->y0) <= PANEL_AT_ONCE) {
        panel_rows(N.tex[N.at[j->deck]], j, j->x0, j->x1, j->y0, j->y1 - j->y0);
        FILM(film_panels[j->deck] = j->film_id);
        N.version[j->deck] = j->version, N.y = 0, in_done();
        return;
    }
    if (waves && !hurry) return;
    for (int k = hurry ? 4 : 1; k > 0 && N.y < all; k--) {
        const int h = all - N.y < PANEL_ROWS ? all - N.y : PANEL_ROWS;
        panel_rows(N.tex[N.spare], j, 0, IN_W, N.y, h), N.y += h;
    }
    if (N.y < all) return;
    const int was = N.at[j->deck];
    N.at[j->deck] = N.spare, N.spare = was, N.four[j->deck] = j->four, N.y = 0;
    FILM(film_panels[j->deck] = j->film_id);
    N.version[j->deck] = j->version;
    in_done();
}
/* where the panel is in the picture of time t. How far right of its place; IN_W: it is not there */
static int panel_step(int64_t t, int64_t period, int waves)
{
    int deck = 0;
    const int four = GE->lanes == 4, want = S->whole && in_wants(four, &deck), have = want && N.four[deck] == four;
    if (!want) N.since = 0;
    else if (!N.since) N.since = t;
    int go = want && (N.s.ph == IN_COMES || N.s.ph == IN_THERE);
    if (want && !go) {
        go = have && (!in_owes(deck) || t - N.since > PANEL_WAIT_NS);
        if (!go && t - N.since > PANEL_LATE_NS) in_fail();
    }
    if (have) N.shown = deck;
    const int dx = in_slide_step(&N.s, go, t, period), moves = in_slide_moves(&N.s);
    in_moves(moves);
    if (!moves) panel_take(waves, want && !go);
    return dx;
}
/* ---- the open BEAT FX panel (stagerun.c makes its pictures): one of two textures shows, the other takes what is new, so that no half of a change is seen. While it slides, only its place changes ---- */
static struct { GLuint tex[2]; int ticket; unsigned buttons; int four[2], y, shown, warm; sg_slide s; } F = { .four = { -1, -1 }, .shown = -1, .y = -1, .warm = 8, .s = { IN_SHUT, SG_AWAY, 0 } };
#define FX_ROWS 40        /* closed: 21,120 bytes */
#define FX_ROWS_OPEN 93   /* 49,104 bytes at most, below a wave piece. No FX upload on a wave upload frame. */
static void fx_init(void)
{
    static const uint8_t row[SG_PW * 4];
    if (!S->whole) return;
    glGenTextures(2, F.tex);
    for (int i = 0; i < 2; i++) texture(F.tex[i]), glTexImage2D(0x0DE1, 0, 0x8058 /* RGBA8 */, SG_PW, SG_PH, 0, 0x1908, 0x1401, NULL), glTexSubImage2D(0x0DE1, 0, 0, 0, SG_PW, 1, 0x1908, 0x1401, row);
}
/* how far right of its place the panel is at the picture of time t; SG_AWAY: it is not there. waves: a waveform is on its way to the chip, it goes first */
static int fx_step(int64_t t, int64_t period, int waves)
{
    if (!S->whole) return SG_AWAY;
    const int want = sg_want();
    const sg_job *j = F.s.ph == IN_COMES || F.s.ph == IN_GOES ? NULL : sg_take();
    if (j && !waves) {
        const int end = j->y1, most = want ? FX_ROWS_OPEN : FX_ROWS;
        if (F.y < 0) F.y = j->y0;
        const int h = end - F.y < most ? end - F.y : most;
        if (h > 0) g_upload = 1, glBindTexture(0x0DE1, F.tex[j->tex]), glTexSubImage2D(0x0DE1, 0, 0, F.y, SG_PW, h, 0x1908, 0x1401, j->px[F.y]), F.y += h;
        if (F.y >= end) {
            F.shown = j->tex, F.four[j->tex] = j->four, F.y = -1;
            F.ticket = j->ticket, F.buttons = j->buttons;
            sg_done();
        }
    }
    /* An open panel keeps its last complete picture until the swap above.
     * A fresh opening still waits for the right height. */
    if (F.shown < 0 || (F.four[F.shown] != (GE->lanes == 4) && !(want && F.s.ph == IN_THERE))) {
        F.s = (sg_slide){ IN_SHUT, SG_AWAY, 0 };
        sg_moves(0);
        return SG_AWAY;
    }
    const int ready = F.ticket == want;
    const int dx = ss_step(&F.s, want && (ready || F.s.ph == IN_THERE || F.s.ph == IN_COMES), SG_AWAY, t, period);
    sg_moves(F.s.ph == IN_COMES || F.s.ph == IN_GOES);
    return dx;
}
static void rect(GLuint p, float x, float y, float w, float h);
static void fx_draw(int dx)
{
    const GLuint p = G.pic;
    if (!S->whole || F.shown < 0) return;
    const float x = (float)(SG_X + dx), H = (float)sg_ink_h(F.four[F.shown] || GE->lanes == 4);
    if (dx >= SG_AWAY && !F.warm) return;
    use_prog(p), glBindTexture(0x0DE1, F.tex[F.shown]);
    glUniform1i(U(p, "t"), 0), glUniform2f(U(p, "at"), x, 0);
    if (dx >= SG_AWAY) F.warm--, glUniform2f(U(p, "at"), 1 - SG_PW, 0), rect(p, 0, 0, 1, 1); /* warm the shader with the transparent outer corner */
    else rect(p, x, 0, SG_PW, H); /* only words: they lie over the panel ground (scene.c) */
}
#include "cardgl.h" /* the stock program's message as a card of ours */
static int gl_init(void)
{
    void *e = dlopen("libEGL.so.1", RTLD_NOW | RTLD_GLOBAL), *g = dlopen("libGLESv2.so.2", RTLD_NOW | RTLD_GLOBAL);
    if (!e || !g) return fail("no graphics driver");
#define X(r, n, a) if (!(*(void **)&n = dlsym(e, #n))) return fail("the driver has no " #n);
    EGL_FUNCS(X)
#undef X
#define X(r, n, a) if (!(*(void **)&n = dlsym(g, #n))) return fail("the driver has no " #n);
    GL_FUNCS(X)
#undef X
    int ma = 0, mi = 0, n = 0;
    if (!(G.d = eglGetDisplay(W.d)) || !eglInitialize(G.d, &ma, &mi)) return fail("eglInitialize 0x%x", eglGetError());
    say("EGL %d.%d %s", ma, mi, eglQueryString(G.d, 0x3053));
    eglBindAPI(0x30A0);
    const int want[] = { 0x3033, 4, 0x3040, 0x40, 0x3024, 8, 0x3023, 8, 0x3022, 8, 0x3038 }; /* window, ES3, RGB 888 */
    void *cf[64], *pick = NULL;
    if (!eglChooseConfig(G.d, want, cf, 64, &n) || n < 1) return fail("no EGL config 0x%x", eglGetError());
    for (int i = 0; i < n && !pick; i++) { /* the window's own visual, else the swap cannot work */
        int vis = 0, al = 0;
        eglGetConfigAttrib(G.d, cf[i], 0x302E, &vis), eglGetConfigAttrib(G.d, cf[i], 0x3021, &al);
        if ((unsigned long)vis == XVisualIDFromVisual(W.v)) pick = cf[i];
    }
    if (!pick) return fail("none of %d EGL configs has the screen's visual", n);
    const int ca[] = { 0x3098, 3, 0x3038 };
    if (!(G.c = eglCreateContext(G.d, pick, NULL, ca))) return fail("eglCreateContext 0x%x", eglGetError());
    if (!(G.s = eglCreateWindowSurface(G.d, pick, W.gl, NULL))) return fail("eglCreateWindowSurface 0x%x", eglGetError());
    if (W.kid[0]) { /* the other layout's */
        const int four = W.gl == W.kid[1];
        G.surf[four] = G.s;
        if (!(G.surf[!four] = eglCreateWindowSurface(G.d, pick, W.kid[!four], NULL))) return fail("eglCreateWindowSurface 0x%x (4 DECK)", eglGetError());
    }
    if (!eglMakeCurrent(G.d, G.s, G.s, G.c)) return fail("eglMakeCurrent 0x%x", eglGetError());
    say("GL %s, %s", (const char *)glGetString(0x1F01), (const char *)glGetString(0x1F02));
    eglSwapInterval(G.d, 0); /* the loop waits for the panel itself */
    G.wave = program(VS_RECT, FS_WAVE), G.far = program(VS_FAR, FS_FAR), G.shape = program(VS_SHAPE, FS_SHAPE), G.pic = program(VS_RECT, FS_PIC);
    G.color = program(VS_RECT, FS_RGB), G.color_far = program(VS_RGB_FAR, FS_RGB_FAR);
    G.stem[0] = program(VS_STEM,FS_STEM), G.stem[1] = program(VS_STEM_RGB,FS_STEM_RGB);
    if (!G.wave || !G.far || !G.shape || !G.pic || !G.color || !G.color_far) return fail("a shader does not compile (see the log)");
    if (!G.stem[0] || !G.stem[1]) {
        G.stem[0]=G.stem[1]=0;
        say("stem shaders unavailable, keeping the original waves");
    }
    const float q[] = { 0, 0, 1, 0, 0, 1, 1, 1 };
    glGenBuffers(1, &G.quad), glBindBuffer(0x8892, G.quad), glBufferData(0x8892, sizeof q, q, 0x88E4);
    glGenBuffers(3, G.vb), glGenBuffers(4, G.fb);
    glGenBuffers(4,G.peaks);
    vao_make();
    glGenTextures(8, &G.tex[0][0]), glGenTextures(1, &G.atlas);
    glPixelStorei(0x0CF5, 1);
    /* the waveforms' textures, all at their largest, once: a load only fills rows (the shaders go by the track's length). One row is
     * written now, so that the driver takes the memory here and not at a load. */
    static const uint8_t zero[GT_TEX_W * 3];
    for (int d = 0; d < 4; d++)
        for (int k = 0; k < 2; k++) {
            texture(G.tex[d][k]), glTexImage2D(0x0DE1, 0, 0x8D7D /* RGB8UI */, GT_TEX_W, GT_TEXTURE_COLS / GT_TEX_W, 0, 0x8D98, 0x1401, NULL);
            glTexSubImage2D(0x0DE1, 0, 0, 0, GT_TEX_W, 1, 0x8D98, 0x1401, zero);
        }
    texture(G.atlas), glTexImage2D(0x0DE1, 0, 0x8229 /* R8 */, ATLAS_W, ATLAS_H, 0, 0x1903 /* RED */, 0x1401, ATLAS_BITS);
    panel_init(), fx_init(), card_init();
    glGenTextures(4, G.rg);
    for (int d = 0; d < 4; d++) {
        texture(G.rg[d]), glTexImage2D(0x0DE1, 0, 0x8238 /* RG8UI */, GT_TEX_W, GT_TEXTURE_COLS / GT_TEX_W, 0, 0x8228, 0x1401, NULL);
        glTexSubImage2D(0x0DE1, 0, 0, 0, GT_TEX_W, 1, 0x8228 /* RG_INTEGER */, 0x1401, zero);
    }
    glDisable(0x0B71), glDisable(0x0BD0);
    if (glGetError()) return fail("a GL error in the setup");
    return 0;
}
static void rect(GLuint p, float x, float y, float w, float h)
{
    if (G.vao) glBindVertexArray(G.vao_quad);
    else {
        attr_quad();
        for (GLuint i = 1; i < 6; i++) glDisableVertexAttribArray(i);
        glUniform2f(U(p, "s"), NS_W, (float)GE->h);
    }
    glUniform4f(U(p, "r"), x, y, w, h);
    glDrawArrays(5, 0, 4);
}
#include "stem_trace.h"
static ns_lane L[4];
static stem_strip g_peaks[4];
static stem_frame g_stem[4];
static const ns_shared *stem_page;
static int64_t stem_clock;
static stem_event stem_events[STEM_EVENTS];
static unsigned stem_pending;
static void stem_edge(int d, const char *why)
{
    const int64_t at=__atomic_load_n(&stem_page->stems[d].checked,__ATOMIC_ACQUIRE);
    if (!why) why=!at ? "off-revoked" : stem_clock-at>STEM_WAVE_NS ? "off-stale" :
                  at>stem_clock ? "off-future" : "off-invalid";
    stem_events[stem_pending++%STEM_EVENTS]=(stem_event){stem_clock,at,d,why};
}
static void stem_flush(void)
{
    static unsigned slot;
    for (unsigned i=stem_pending>STEM_EVENTS ? stem_pending-STEM_EVENTS : 0;i<stem_pending;i++)
        stem_write(NS_STEM_TRACE "draw",&slot,stem_events[i%STEM_EVENTS]);
    stem_pending=0;
}
/* After view_build, using the same presentation clock that moves the
 * lanes. A jump or a newly visible deck starts at the actual pad state. */
static void stem_lanes(scene *sc, const ns_shared *s, const uint32_t seen[4], int64_t now, int64_t vt, int64_t period)
{
    static stem_motion move[4];
    static double at[4];
    static unsigned visible;
    unsigned next=0;
    stem_page=s;
    stem_clock=now;
    for (int i=0;i<GE->lanes;i++) {
        sc_lane *l=&sc->l[i];
        int d=l->deck;
        const ns_track *t=L[d].t;
        stem_view v={0};
        const int eligible=G.stem[0] && l->on && !l->wait && t && !t->stream_ms;
        if (eligible)
            v=stem_wave_get(s,d,seen[d],now);
        int jump=!(visible>>d&1) || (l->heard&1) || L[d].why==FW_SNAP || L[d].why==FW_FAR ||
                 L[d].why==FW_HEARD || fabs(L[d].at-at[d])>.12;
        const int was=g_stem[d].active;
        g_stem[d]=stem_move(&move[d],v,vt,period,jump);
        if (was!=g_stem[d].active)
            stem_edge(d,!eligible ? "off-lane" : !seen[d] ? "off-load" :
                         !v.mix ? NULL : was ? "off-centre" : "on-mix");
        at[d]=L[d].at;
        if (v.mix) next|=1u<<d;
        l->vocal_dim=v.mix ? .72f*(1.f-fminf(1.f,g_stem[d].gain[0]/256.f)) : 0;
    }
    visible=next;
}
/* The far zooms' columns, kept for each deck beside its own buffer: a picture mostly shows the last one's pixels, a few further on, and between two steps the
 * very same ones. A column depends on the track, the scale and its pixel alone; what is not one of those three is in the track's place in it (x, m). */
static struct { const ns_track *t; int x, m, kind; float k; union { uint8_t h[NS_W][8]; nt_color color[NS_W+3]; }; } g_far[4];
static void strip(const ns_track *t, nt_wave wave, int x, float k, int m, void *out)
{
    if (wave.kind == NT_BANDS) nt_band_strip(t, x, k, m, out, wave.resident);
    else nt_color_far(wave, x, k, m, out);
}
static void far_wave(const sc_lane *l, const ns_track *t, nt_wave wave, int y, int left)
{
    const int rgb = wave.kind != NT_BANDS, d = l->deck;
    wave.resident = !rgb && !l->fine && t->n<=GT_TEXTURE_COLS && !t->stream_ms;
    const int kind = wave.kind | wave.resident<<2 | (int)(nt_tone & 3) << 4;
    const stem_frame *f=&g_stem[d];
    int stems=f->active;
    const int x = l->x0 + left - HEAD - rgb, width = LX + LW - left, m = width + 3*rgb;
    if (stems) {
        const int changed=stem_roll(g_peaks+d,stem_page->stems+d,f->view,wave,x,m+!rgb,l->k);
        if (!stem_current(stem_page,d,&f->view)) {
            g_peaks[d].seq=0;
            stem_edge(d,"off-recheck");
            g_stem[d].active=0;
            stems=0;
        } else if (changed) {
            glBindBuffer(0x8892,G.peaks[d]);
            glBufferData(0x8892,(m+!rgb)*4,g_peaks[d].p,0x88E0);
        }
    }
    const GLuint p=stems ? G.stem[rgb] : rgb ? G.color_far : G.far;
    const int same = g_far[d].t == t && g_far[d].kind == kind && g_far[d].k == l->k && g_far[d].m == m, dx = same ? x - g_far[d].x : m;
    const size_t step = rgb ? sizeof(nt_color) : 8;
    uint8_t *h = rgb ? (uint8_t *)g_far[d].color : (uint8_t *)g_far[d].h;
    if (dx > 0 && dx < m) memmove(h, h + (size_t)dx*step, (size_t)(m-dx)*step), strip(t, wave, x+m-dx, l->k, dx, h + (size_t)(m-dx)*step);
    else if (dx < 0 && dx > -m) memmove(h + (size_t)-dx*step, h, (size_t)(m+dx)*step), strip(t, wave, x, l->k, -dx, h);
    else if (dx) strip(t, wave, x, l->k, m, h);
    g_far[d].kind = kind, g_far[d].t = t, g_far[d].x = x, g_far[d].m = m, g_far[d].k = l->k;
    use_prog(p);
    if (G.vao) glBindVertexArray(stems ? G.vao_stem[rgb][d] : rgb ? G.vao_color[d] : G.vao_far[d]);
    if (dx) glBindBuffer(0x8892, G.fb[d]), glBufferData(0x8892, (ptrdiff_t)(step*(size_t)m), h, 0x88E0);
    if (!G.vao) {
        if (stems) attr_stems(d,rgb); else if (rgb) attr_color(d); else attr_far(d);
        for (GLuint i = stems ? (rgb ? 9 : 5) : rgb ? 5 : 3; i < 6; i++) glDisableVertexAttribArray(i);
        attr_quad();
        if (rgb) color_state(p);
        else glUniform2f(U(p, "s"), NS_W, (float)GE->h), glUniform1f(U(p, "gain"), LGAIN), glUniform1i(U(p, "head"), HEAD), glUniform1f(U(p, "deep"), LDEEP);
    }
    glUniform4f(U(p, "r"), (float)left, (float)(y + LTOP), 1, LBOT - LTOP);
    glUniform1f(U(p, "cy"), (float)(y + LMID));
    if (stems) glUniform4f(U(p,"weights"),f->gain[0],f->gain[1],f->gain[2],f->gain[3]);
    if (!rgb) glUniform1f(U(p, "w"), stems && wave.resident ? -1.f : l->sub);
    else if (!l->fine) glUniform4f(U(p, "w"), 0, 1, 0, 0); /* near while uploading */
    else {
        /* Blend B's quadratic with linear reconstruction. Same four
         * fixed pixels, unit sum and centre f, including at the wrap. */
        const float f = l->sub, a = .25f*(1-f)*(1-f), b = .25f*f*f;
        const float linear = wave.kind == NT_RGB ? nt_tones[nt_tone & 3].line * nt_strength(l->k) : 0;
        glUniform4f(U(p, "w"), (1-linear)*a, (1-linear)*(.5f-b)+linear*(1-f),
                    (1-linear)*(.5f-a)+linear*f, (1-linear)*b);
    }
    glDrawArraysInstanced(5, 0, 4, width);
    if (!G.vao && stems && rgb) for (GLuint i=6;i<=8;i++) glDisableVertexAttribArray(i);
}
static inline void far(const sc_lane *l, const ns_track *t, int y, int left)
{
    far_wave(l, t, nt_columns(t, NT_BANDS), y, left);
}
/* At most 48 KiB, only once per row of a shown RGB track, behind any
 * normal upload. Until complete even zoom 1 uses the strip, at phase 0.
 * A switch therefore never waits for a texture or resets the lane clock. */
static int color_upload(unsigned modes)
{
    for (int i = 0; i < 4; i++) {
        if (L[i].t && L[i].t->stream_ms) continue;
        const nt_wave w = nt_columns(L[i].t, nt_mode(modes, i, 0));
        if (w.kind != NT_RGB || !w.cols || w.n > GT_TEXTURE_COLS) continue;
        const int y = G.color_y[i], rows = (w.n + GT_TEX_W - 1) / GT_TEX_W;
        if (y >= rows) continue;
        const int h = rows - y > 12 ? 12 : rows - y;
        glBindTexture(0x0DE1, G.rg[i]);
        glTexSubImage2D(0x0DE1, 0, 0, y, GT_TEX_W, h, 0x8228, 0x1401, w.cols + (size_t)y * GT_TEX_W * 2);
        G.color_y[i] += h;
        return 1;
    }
    return 0;
}
/* The reader may already be filling the next column. Send whole rows
 * directly and pad a partial last row locally. Never access even one
 * byte past the snapshot. Same one-piece frame budget as file tracks. */
static int stream_upload(void)
{
    static unsigned next;
    static uint8_t pad[GT_TEX_W*3];
    for (unsigned j = 0; j < 4; j++) {
        const int i = (next+j) & 3;
        const ns_track *t = L[i].t;
        if (!t || !t->stream_ms || t->pwv3 || t->n > GT_TEXTURE_COLS) continue;
        const int y = G.color_y[i], left = t->n - y*GT_TEX_W;
        if (left <= 0) continue;
        const int rgb = t->pwv5 != NULL, width = rgb ? 2 : 3;
        const uint8_t *src = (rgb ? t->pwv5 : t->rgb) + y*GT_TEX_W*width;
        int h = left/GT_TEX_W;
        if (!h) {
            memcpy(pad, src, left*width);
            memset(pad + left*width, 0, (GT_TEX_W-left)*width);
            h = 1, src = pad;
        }
        if (h > UP_ROWS) h = UP_ROWS;
        glBindTexture(0x0DE1, rgb ? G.rg[i] : G.tex[i][G.front[i]]);
        glTexSubImage2D(0x0DE1, 0, 0, y, GT_TEX_W, h, rgb ? 0x8228 : 0x8D98, 0x1401, src);
        G.color_y[i] += h;
        next = (i+1) & 3;
        return 1;
    }
    return 0;
}
/* Make the driver see both programs on a real primitive before the
 * panel clock starts. No fence or wait on the first change of colour. */
static void color_warm(void)
{
    static const nt_color zero[4];
    frame_state();
    color_state(G.color);
    glBindTexture(0x0DE1, G.rg[0]);
    glUniform1i(U(G.color, "n"), 1), glUniform1i(U(G.color, "x0"), HEAD);
    glUniform1f(U(G.color, "k"), 1), glUniform1f(U(G.color, "cy"), 0);
    rect(G.color, 0, 0, 1, 1);
    color_state(G.color_far);
    glBindVertexArray(G.vao_color[0]), glBindBuffer(0x8892, G.fb[0]), glBufferData(0x8892, sizeof zero, zero, 0x88E0);
    glUniform4f(U(G.color_far, "r"), 0, 0, 1, 1), glUniform4f(U(G.color_far, "w"), 0, 1, 0, 0);
    glUniform1f(U(G.color_far, "cy"), 0);
    glDrawArraysInstanced(5, 0, 4, 1);
    if (!G.stem[0]) return;
    stem_state();
    glBindBuffer(0x8892,G.peaks[0]), glBufferData(0x8892,sizeof zero,zero,0x88E0);
    for (int rgb=0;rgb<2;rgb++) {
        const GLuint p=G.stem[rgb];
        use_prog(p);
        glBindVertexArray(G.vao_stem[rgb][0]);
        glUniform4f(U(p,"r"),0,0,1,1);
        glUniform4f(U(p,"weights"),0,256,256,256);
        if (rgb) glUniform4f(U(p,"w"),0,1,0,0);
        glDrawArraysInstanced(5,0,4,1);
    }
}
static void shapes(const batch *b, int slot, int from)
{
    if (!b->n) return;
    use_prog(G.shape);
    if (!G.vao) glUniform2f(U(G.shape, "s"), NS_W, (float)GE->h), glUniform1i(U(G.shape, "t"), 0);
    glBindTexture(0x0DE1, G.atlas);
    if (G.vao) glBindVertexArray(G.vao_shape[slot]), glBindBuffer(0x8892, G.vb[slot]), glBufferData(0x8892, (ptrdiff_t)sizeof(shape) * b->n, b->q, 0x88E0);
    else attr_shape(G.vb[0], from);
    glDrawArraysInstanced(5, 0, 4, b->n);
}
static void panel_draw(int dx)
{
    static int warm = 8;
    const GLuint p = G.pic;
    if (N.four[N.shown] != (GE->lanes == 4)) return;
    if (dx >= IN_W) { /* its first pictures, one pixel of the ground's own colour: a driver makes a shader ready at its first use, and that took three
                       * frames out of the first slide (Mesa, 2026-12-26) */
        if (warm > 0) warm--, glDisable(0x0BE2), use_prog(p), glBindTexture(0x0DE1, N.tex[N.at[N.shown]]), glUniform1i(U(p, "t"), 0), glUniform2f(U(p, "at"), 0, 0), rect(p, 0, 0, 1, 1), glEnable(0x0BE2);
        return;
    }
    glDisable(0x0BE2);
    use_prog(p), glBindTexture(0x0DE1, N.tex[N.at[N.shown]]);
    glUniform1i(U(p, "t"), 0), glUniform2f(U(p, "at"), (float)(IN_X + dx), 0);
    rect(p, (float)(IN_X + dx), 0, (float)(IN_W - dx), (float)(GE->lanes == 4 ? IN_H4 : IN_H));
    glEnable(0x0BE2);
}
static int64_t g_clear_ns;
static void gl_draw(const scene *s)
{
    static picture P;
    const float left = (float)sc_left(s->panel);
    const int opt = atomic_load_explicit(&g_opt, memory_order_relaxed);
    scene_draw(s, &P);
    const int vao = !(opt & 8192);
    if (vao != G.vao) G.vao = vao, G.lay = NULL, G.prog = 0, glBindVertexArray(0);
    static unsigned tone;
    if (tone != nt_tone) tone = nt_tone, G.lay = NULL; /* the shaders have it from layout_state() */
    if (!vao) frame_state();
    else if (G.lay != GE) layout_state();
#ifdef NS_FLIGHT_H /* tests/rgb_pics.py also extracts this function without the clock */
    const int64_t clear = now_ns();
#endif
    glClear(0x4000); /* the whole picture anew: nothing is loaded back from memory */
#ifdef NS_FLIGHT_H
    g_clear_ns = now_ns() - clear;
#endif
    if (!vao) { /* all the shapes in one buffer, once a frame */
        static shape all[3 * SC_MAXQ];
        memcpy(all, P.under.q, sizeof(shape) * (size_t)P.under.n), memcpy(all + P.under.n, P.over.q, sizeof(shape) * (size_t)P.over.n);
        memcpy(all + P.under.n + P.over.n, P.top.q, sizeof(shape) * (size_t)P.top.n);
        glBindBuffer(0x8892, G.vb[0]), glBufferData(0x8892, (ptrdiff_t)sizeof(shape) * (P.under.n + P.over.n + P.top.n), all, 0x88E0);
    }
    const unsigned modes = nt_settings();
#ifdef NS_FILM
    film_pending.modes = modes, film_pending.opt = opt;
#endif
    if (opt & 1) shapes(&P.under, 0, 0);
    for (int i = 0; i < GE->lanes; i++) {
        const sc_lane *l = &s->l[i];
        if (!l->on || !(opt & 2)) continue;
        const int d = l->deck;
        const ns_track *t = L[d].t;
        const nt_wave wave = nt_columns(t, nt_mode(modes, d, 0));
        /* The rolling strip addresses CPU columns directly at every zoom.
         * Long sets never enlarge the twelve resident textures. */
        if (g_stem[d].active || (wave.kind && (wave.n > GT_TEXTURE_COLS || l->fine || l->k > 1 || wave.kind == NT_BLUE || G.color_y[d] * GT_TEX_W < wave.n))) {
            far_wave(l, t, wave, LY[i], (int)left);
            continue;
        }
        if (t && (t->n > GT_TEXTURE_COLS || l->fine || (t->stream_ms && !wave.kind && G.color_y[d]*GT_TEX_W < wave.n))) {
            far(l, t, LY[i], (int)left);
            continue;
        }
        const GLuint p = wave.kind ? G.color : G.wave;
        use_prog(p), glBindTexture(0x0DE1, wave.kind ? G.rg[d] : G.tex[d][G.front[d]]);
        if (!vao && wave.kind) color_state(p);
        else if (!vao) glUniform1i(U(p, "t"), 0), glUniform1i(U(p, "head"), HEAD), glUniform1f(U(p, "gain"), LGAIN), glUniform1f(U(p, "deep"), LDEEP);
        glUniform1i(U(p, "n"), l->n), glUniform1i(U(p, "x0"), l->x0);
        glUniform1f(U(p, "k"), l->k), glUniform1f(U(p, "cy"), (float)(LY[i] + LMID));
        rect(p, left, (float)(LY[i] + LTOP), LX + LW - left, LBOT - LTOP);
    }
    if (opt & 4) shapes(&P.over, 1, P.under.n);
    if (opt & 16) shapes(&P.top, 2, P.under.n + P.over.n);
}
/* A picture is handed over one of the panel's frames after it was begun, by the panel's clock. The swap itself does not wait for
 * the chip (bent lines, 2026-12-26), and the driver's word that it is done cannot be waited for: the chip takes 4.5 ms every
 * time (its own log), but the word comes through a kernel worker that the deck program's real-time threads keep off the
 * processor for up to 12 ms, now and then 200. By the next frame the picture has been whole for 10 ms. */
#define CHIP_NS 5600000LL
static ns_pace g_pace = { .period = FRAME_NS * 1e-9 };
static int64_t g_egl_ns;
#ifdef NS_STUTTER_TEST
/* Only in out/stutter-test. Each rising edge requests one trial.
 * The artificial draw waits are outside the measured glClear call. */
static int trial_swap, trial_draw;
#endif
static Window g_remap;
static void remap_wave(void);
/* Both paths through load_present end here. Timestamp only: no second
 * hand-over window after the fence, a replacement or the shelf copies. */
static int swap_buffers(void)
{
#ifdef NS_STUTTER_TEST
    if (trial_swap) trial_swap = 0, sleep_until(now_ns() + 14000000);
#endif
    if (g_remap) remap_wave();
    g_egl_ns = now_ns();
    return eglSwapBuffers(G.d, G.s);
}
static struct { void *f; int64_t t; } Q; /* the picture on its way */
static void gl_send(void)
{
    if (Q.f) glDeleteSync(Q.f);
    Q.f = glFenceSync(0x9117, 0), Q.t = now_ns();
    if (!Q.f) { fail("no GL fence"); g_quit = 1; return; }
    glFlush();
}
static int g_late_word;
static int load_present(int swap);
static void presented(int64_t now);
static int late_load(void);
/* Whose picture is on the screen (shared.h, NS_WAVE ..): g_goal[k] is what deck k's places are to be from now on, 0 nothing. The cards' thread says when its part shows (touch.cards), the drawing
 * thread when the frame does, and that is when the X server says so: a word of ours goes to it behind the swap and comes back as an event, looked for once a frame. Never waited for: a round trip
 * right after a swap stands behind all that the X server has to do, and the next picture would pay */
static _Atomic uint64_t g_goal[4];
static void revoke_wave(int k) { ns_publish(S, NS_WAVE + k, 0), atomic_store(&g_goal[k], 0); }
static uint64_t g_gl_job;
static uint32_t g_over_job; /* a message card lies in the picture on its way */
#define ACKS 8
static struct { struct { uint64_t gl, wave[4]; uint32_t over; int hand; } at[ACKS]; unsigned sent, back; Atom a; } A;
static void picture_sent(int hand)
{
    int due = hand || (g_gl_job && ns_face(S, NS_GL) != g_gl_job) || S->touch.over != g_over_job;
    for (int k = 0; k < 4; k++) { const uint64_t g = atomic_load(&g_goal[k]); due |= g && !ns_same(ns_face(S, NS_WAVE + k), g); }
    if (!due || g_quit) return;
    if (A.sent - A.back >= ACKS) { if (hand) br_given(); return; } /* the X server says nothing: no finger is for us */
    if (!hand && A.sent != A.back) { /* the word for just this is on its way */
        const unsigned l = (A.sent - 1) % ACKS;
        int is = A.at[l].gl == g_gl_job && A.at[l].over == g_over_job;
        for (int k = 0; k < 4; k++) is &= ns_same(A.at[l].wave[k], atomic_load(&g_goal[k])) || !atomic_load(&g_goal[k]);
        if (is) return;
    }
    const unsigned i = A.sent++ % ACKS;
    A.at[i].gl = g_gl_job, A.at[i].over = g_over_job, A.at[i].hand = hand;
    for (int k = 0; k < 4; k++) A.at[i].wave[k] = atomic_load(&g_goal[k]);
    if (!A.a) A.a = XInternAtom(W.d, "NEXT_SCREEN_SHOWN", False);
    XChangeProperty(W.d, W.w, A.a, A.a, 32, PropModeReplace, (const unsigned char *)&A.sent, 1), XFlush(W.d);
}
static void picture_shown(void)
{
    const unsigned i = A.back++ % ACKS;
    const int64_t at = now_ns();
    if (A.at[i].hand) br_given();
    if (S->touch.over && !A.at[i].over && !g_over_job) __atomic_store_n(&S->touch.uncovered, at, __ATOMIC_RELEASE), __atomic_store_n(&S->touch.over, 0, __ATOMIC_RELEASE);
    if (A.at[i].gl && A.at[i].gl == g_gl_job && ns_face(S, NS_GL) != g_gl_job) ns_grant(S, g_gl_job, at);
    for (int k = 0; k < 4; k++) { const uint64_t g = atomic_load(&g_goal[k]); if (g && ns_same(A.at[i].wave[k], g) && !ns_same(ns_face(S, NS_WAVE + k), g)) ns_grant(S, g, at); }
}
static void events(int64_t now)
{
    while (XPending(W.d)) {
        XEvent e;
        XNextEvent(W.d, &e);
        if (e.type == PropertyNotify && A.a && e.xproperty.atom == A.a && A.back != A.sent) picture_shown();
        else if (e.xany.window == W.w) bl_window(&e, now);
        else if (e.xany.window == DefaultRootWindow(W.d)) overlay_event(&e);
    }
}
static scene SC;
static uint32_t g_seen[4];
static int g_decks = 2; /* the layout that the drawing thread shows (relayout) */
static unsigned cards_applied; /* relayout has installed this X-synced background before we drew */
static void gl_swap(void)
{
    g_egl_ns = 0;
    if (!Q.f) return;
    if (late_load()) gl_send(); /* the original fence predates the replacement */
    if (!Q.f) return;
    if (glClientWaitSync(Q.f, 0, 0) == 0x911B) {
        g_late_word++;
        while (now_ns() - Q.t < CHIP_NS) usleep(300); /* begun late: its time all the same */
    }
    glDeleteSync(Q.f), Q.f = NULL;
    const int g = GE->y - BR_Y, hand = br_take();
    if (hand) { /* Browse hands over to us. X keeps no picture of what is covered: uncovered, our cards are there at once and the waves only with the next picture.
                 * So first their place alone is uncovered, where what was there stays to be seen; then the waves come; then the rest goes: all on one way to the X server */
        XRectangle all = { 0, 0, NS_W, (unsigned short)GE->wh }, r[2] = { { 0, 0, BR_W, (unsigned short)(g > 0 ? g : 0) }, { 0, (short)(g + GE->h), BR_W, (unsigned short)(BR_H - g - GE->h) } };
        if (__atomic_load_n(&S->visible,__ATOMIC_ACQUIRE)) wave_bounds=-2, wave_shape(all);
        W.shape(W.d, br_window, 0, 0, 0, r, 2, 0, 0);
    }
    if (ns_face(S, NS_GL) != g_gl_job) ns_publish(S, NS_GL, 0);
    if (g_over_job) __atomic_store_n(&S->touch.over, 1, __ATOMIC_RELEASE);
    if (!load_present(1)) {
        fail("eglSwapBuffers 0x%x", eglGetError());
        g_quit = 1;
        return;
    }
    if (hand) {
        XRectangle none = { 0, 0, 1, 1 };
        W.shape(W.d, br_window, 0, -8, -8, &none, 1, 0, 0);
    }
    FILM(film_hand = hand);
    picture_sent(hand);
    __atomic_fetch_add(&S->frames, 1, __ATOMIC_RELAXED);
    G.done = now_ns();
    presented(G.done);
    bl_frame(&SC, g_seen, g_decks, G.done);
}

/* ---- the cards: a thread, an X connection and a picture of their own. Only what changed is drawn, and never more than one part
 * of each card at a time: the panel turns every changed area by itself, and the waveforms go first ---- */

static ctl_ui UI;                /* eject and the key: the drawing thread's */
static _Atomic uint32_t g_ctl[4]; /* what of it shows for each deck (ctl_pack) */
/* the layout the cards' picture was last made for: a count, and in its low three bits the layout (shared.h: decks); 0 none yet */
static _Atomic unsigned g_cards;
#include "area.h"
#include "fingers.h"
#include "loadrun.h"
/* Cards publish after XSync. Zero retires a layout. Use the same pixmap
 * as W.w, but never attempt to mirror a GL lane (4 DECK dots). */
static _Atomic unsigned stem_picture[2];
static void stem_windows(int show, int fx)
{
    const int live = show && S->whole && __atomic_load_n(&S->visible,__ATOMIC_ACQUIRE) &&
                     !__atomic_load_n(&br_shows,__ATOMIC_ACQUIRE) && !__atomic_load_n(&S->sheet,__ATOMIC_ACQUIRE);
    const ov_mirror old[2]={mirrors[0],mirrors[1]};
    int dirty=0;
    for (int i=0;i<2;i++) {
        const unsigned p = live && cards_applied && g_decks!=4 ? atomic_load(&stem_picture[i]) : 0;
        if (!p && !mirrors[i].parent) continue;
        dirty |= ov_mirror_sync(mirrors+i,W.d,W.shape,&overlays,i,p,p ? g_pix : None,
                                GE->wy,fx ? NS_FX_HOLE : NS_W);
        if (old[i].under!=mirrors[i].under) overlays.change++;
    }
    hole(show,fx);
    for (int i=0;i<2;i++) ov_retire(W.d,old[i],mirrors+i);
    if (dirty) XFlush(W.d);
}
static void led_get(uint8_t f[128], int *len)
{
    *len = 0;
    for (int k = 0; k < 100; k++) {
        const uint32_t a = __atomic_load_n(&S->led_seq, __ATOMIC_ACQUIRE);
        if (a & 1) continue;
        memcpy(f, S->led, 128), *len = S->led_len > 0 && S->led_len <= 128 ? S->led_len : 0;
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (__atomic_load_n(&S->led_seq, __ATOMIC_RELAXED) == a) return;
    }
    *len = 0;
}
/* the kinds of cards: 2 DECK's large one, the small one of 4 DECK and 2/4 DECK, 2/4 DECK's strip of pads */
enum { FORM_LARGE, FORM_SMALL, FORM_PADS };
static const cd_rect PADS_PART[1] = { { 0, 0, CD_W, CDP_H } };
static const struct { int w, h, parts, map; const cd_rect *part; } FORM[3] = { { CD_W, CD_H, CP_N, CP_MAP, CD_PART }, { NS4_CARD_W, NS4_CARD_H, C4_ALL, C4_MAP, CD4_PART }, { CD_W, CDP_H, 1, -1, PADS_PART } };
/* the parts of a card that changed, from its picture into the window's background at X, Y; show: on the screen too */
static int card_put(Display *d, Pixmap m, GC g, XImage *im, const cd_card *c, unsigned p, int form, int X, int Y, int show, int hold) /* hold: all but the map */
{
    int n = 0;
    ar_rect show_[CP_N + CD_NGAP + 1];
    const int whole = p >> CP_N & 1 && !c->gaps, parts = FORM[form].parts, mp = FORM[form].map;
    for (int t = 0; t <= CP_N + CD_NGAP; t++) {
        cd_rect a;
        if (hold && t == mp && !whole) continue;
        if (hold && whole && t == CP_N) { /* around the map */
            const cd_rect r = FORM[form].part[mp];
            const int W0 = FORM[form].w, H0 = FORM[form].h;
            const cd_rect o[4] = { { 0, 0, (short)W0, r.y }, { 0, r.y, r.x, (short)(H0 - r.y) }, { (short)(r.x + r.w), r.y, (short)(W0 - r.x - r.w), (short)(H0 - r.y) }, { r.x, (short)(r.y + r.h), r.w, (short)(H0 - r.y - r.h) } };
            for (int i = 0; i < 4; i++) {
                if (o[i].w <= 0 || o[i].h <= 0) continue;
                XPutImage(d, m, g, im, o[i].x, o[i].y, X + o[i].x, Y + o[i].y, (unsigned)o[i].w, (unsigned)o[i].h);
                show_[n++] = (ar_rect){ o[i].x, o[i].y, o[i].w, o[i].h };
            }
            continue;
        }
        if (whole) { if (t != CP_N) continue; a = (cd_rect){ 0, 0, (short)FORM[form].w, (short)FORM[form].h }; }
        else if (t < CP_N) { if (t >= parts || !(p >> t & 1)) continue; a = FORM[form].part[t]; }
        else { if (t == CP_N + CD_NGAP || !(c->gaps & CD_GAP[t - CP_N].half)) continue; a = CD_GAP[t - CP_N].r; }
        XPutImage(d, m, g, im, a.x, a.y, X + a.x, Y + a.y, (unsigned)a.w, (unsigned)a.h);
        show_[n++] = (ar_rect){ a.x, a.y, a.w, a.h };
    }
    const int k = show ? ar_plan(show_, n, FORM[form].w, FORM[form].h) : 0; /* the card's thin edges are no work for the processor (area.h) */
    for (int i = 0; i < k; i++) XClearArea(d, W.w, X + show_[i].x, Y + show_[i].y, (unsigned)show_[i].w, (unsigned)show_[i].h, False);
    return n > 0;
}
/* Under g_mu. Strict mode withholds the predicted title too. */
static int named_track(int k)
{
    return generation(k) == g_gen[k] && (predict_row() || (ns_gate(S, k) & 255) != ID_ROW);
}
/* do two decks' keys go together, as they sound now: by the rule of the deck's own BROWSE */
static int key_heard(int k, const cd_track *t)
{
    int eject, open, shift, known, busy;
    char now[16];
    const int live = ms_key(k, NULL, NULL);
    if (live) return live;
    if (!t || !t->key[0]) return 0;
    ctl_unpack(atomic_load_explicit(&g_ctl[k], memory_order_relaxed), &eject, &open, &shift, &known, &busy);
    ns_key_shift(t->key, known ? shift : 0, now, sizeof now);
    return br_key_of(now);
}
static int keys_go(int a, const cd_track *ta, int b, const cd_track *tb) { return a != b && br_key_goes(key_heard(a, ta), key_heard(b, tb)) != 0; }
/* Return the generation checked against this particular live reading.
 * A later load must not inherit the previous track's rounding history. */
static uint32_t card_in(int k, cd_in *in, ns_deck *q, cd_track **trk, uint32_t *gens, int64_t now)
{
    memset(in, 0, sizeof *in);
    /* The independent position reader may already be on the next track.
     * Keep only transport fields, per deck even through side changes. */
    static unsigned char last[4][offsetof(ns_deck, file)];
    static uint32_t last_gen[4];
    static ns_reading readings[4];
    const uint32_t before = generation(k);
    deck_read(k, q, &readings[k], now, &in->rate);
    const int mode = q->pad_mode; /* belongs to this deck even while its track changes */
    if (before != generation(k)) memset(q, 0, sizeof *q);
    else if (ns_uncertain(S, k)) {
        if (last_gen[k] == before) memcpy(q, last[k], sizeof last[k]);
        else memset(q, 0, sizeof *q);
    } else memcpy(last[k], q, sizeof last[k]), last_gen[k] = before;
    cd_track *old[4] = { 0 };
    pthread_mutex_lock(&g_mu);
    for (int j = 0; j < 4; j++) if (g_card[j]) {
        if (g_card_gen[j] != generation(j)) continue;
        old[j] = trk[j];
        trk[j] = g_card[j];
        gens[j] = g_card_gen[j];
        g_card[j] = NULL;
    }
    if (g_shifted[k] && trk[k] && gens[k] == g_card_gen[k]) *trk[k] = g_map[k], g_shifted[k] = 0;
    const uint32_t gen = generation(k);
    if (gen != before) memset(q, 0, sizeof *q);
    q->pad_mode = mode;
    cd_track *stale = NULL;
    if (gens[k] != gen) stale = trk[k], trk[k] = NULL, gens[k] = 0;
    in->loaded = (gen & NS_NATIVE) ? id_active(ns_gate(S, k) & 255) : atomic_load(&g_file[k]);
    in->detached = in->loaded && ms_detached(k, gen);
    if (named_track(k)) {
        if (!ms_private(k)) memcpy(in->title, g_title[k][0] ? g_title[k] : g_filename[k], sizeof in->title);
        memcpy(in->artist, g_artist[k], sizeof in->artist);
    }
    pthread_mutex_unlock(&g_mu);
    static stem_cache stems[4];
    if (G.stem[0] && trk[k] && !trk[k]->stream && !trk[k]->service && gens[k]==gen && confirmed_source(k,ns_gate(S,k))) {
        const stem_view v=stem_get(S,k,gen,now_ns());
        stem_overview(stems+k,S,k,v.mix ? v : stem_wave_get(S,k,gen,now_ns()),&in->stems);
        if (in->stems.tag) in->stem_pads=cd_stem_page(v,q->pad_mode);
    }
    free(stale);
    for (int j = 0; j < 4; j++) if (old[j]) free(old[j]);
    utf8_finish(in->title, sizeof in->title), utf8_finish(in->artist, sizeof in->artist);
    ms_cues(k, &in->bank, atomic_load(&g_t0[k]) / 1000000);
    in->wave_rgb = nt_mode(nt_settings(), k, 1) == NT_RGB ? (int)nt_soft : 0;
    ns_pilot_view pv;
    static ns_pilot_hold pilot[4];
    if (ns_pilot_paint(S,k,now,&pv,pilot+k) && (!ns_gate(S,k) || pv.gen==gen) &&
        ns_bank_matches(&in->bank,&pv)) {
        int lit=ns_pilot_lit(&pv,now);
        if (pv.pad) in->armed=1u<<(pv.pad-1), in->dark=lit ? 0 : in->armed;
        if (lit && pv.target_ms) in->target_ms=pv.target_ms, in->target_rgb=pv.target_rgb;
    }
    in->deck = k, in->on_air = q->on_air == 1;
    in->pos_s = ns_position(q) ? q->pos_s : 0, in->bpm = q->bpm, in->range = q->range;
    in->land = in->range != 100 && (__atomic_load_n(&S->bpm_land, __ATOMIC_ACQUIRE) >> k & 1); /* WIDE has no whole BPMs to land on */
    if (in->loaded) in->tone = ms_key(k, &in->sync, &in->mt_off);
    ctl_unpack(atomic_load_explicit(&g_ctl[k], memory_order_relaxed), &in->eject, &in->key_open, &in->shift, &in->shift_known, &in->busy);
    ms_error(k, in->error);
    in->loop = q->lp_ok && q->lp_active, in->lp_in_s = q->lp_in_ms / 1000, in->lp_out_s = q->lp_out_ms / 1000, in->lp_num = q->lp_num, in->lp_den = q->lp_den;
    const uint64_t w = hr_word(k);
    in->heard_ms = w & HS_MARK && trk[k] && fabs(trk[k]->len_s - hs_len(w)) < 3 ? (int)(hs_at(w) * 1000) + 1 : 0;
    const int64_t since = now - atomic_load(&g_t0[k]);
    in->wait_ms = since < 0 ? 0 : since > 3600000000000LL ? 3600000 : (int)(since / 1000000);
    return gen;
}
/* a card's changed parts into the window's picture; its map only if the drawing thread is not about to change it */
static void card_show(int *pending, Display *d, Pixmap m, GC g, XImage *im, cd_card *c, unsigned p, int form, int X, int Y, int anew, int k, uint32_t have, int wait)
{
    const int mp = FORM[form].map;
    const int small = form == FORM_SMALL, slot = small ? k : k & 1;
    const uint64_t key = wait == LD_LIVE && have ? cell_key(have, small, k) : 0;
    if (anew) atomic_store(&g_map_key[slot], key); /* g_cards published after XSync */
    if (anew || (!(p >> mp & 1) && !(p >> CP_N & 1 && !c->gaps))) {
        *pending |= card_put(d, m, g, im, c, p, form, X, Y, !anew, 0);
        return;
    }
    atomic_store(&g_busy, form == FORM_LARGE ? 5u << (k & 1) : 1u << k);
    const int hold = wait == LD_HOLD || card_wait(k, have, 0) != wait || (form == FORM_LARGE && sibling_copy(k ^ 2));
    FILM(film_hold(hold));
    card_put(d, m, g, im, c, p, form, X, Y, 1, hold);
    if (hold) c->was[mp] = 0;
    XSync(d, False); /* also completes the earlier cards on this connection */
    *pending = 0;
    if (!hold) atomic_store(&g_map_key[slot], key);
    atomic_store(&g_busy, 0);
}
/* LINK CUE preview of a deck, for its wave and its card. The place counts only on the very track that we draw: a load changes both, not in the same moment */
static int listened(int deck, double *at, double *mark)
{
    const uint64_t w = hr_word(deck);
    if (!(w & HS_MARK)) return 0;
    const ns_track *t = L[deck].t;
    if (!t || !t->n || fabs((t->stream_ms ? t->stream_ms / 1000.0 : t->n / COLS_S) - hs_len(w)) > 3) return 0;
    *at = *mark = hs_at(w);
    return w & HS_ON ? 3 : 2;
}
static int64_t g_cards_at; /* when the cards' thread last came round */
static void *cards_run(void *a)
{
    (void)a;
    /* A layout change invalidates every card. Small cards use only the top rows. */
    _Static_assert(NS4_CARD_W == CD_W && NS4_CARD_H <= CD_H, "card image dimensions");
    static cd_card c[4], pd[2]; /* pd: 2/4 DECK's pads, in the top CDP_H rows; the rest of them is never touched */
    static cd_track none, *trk[4];
    static uint32_t gens[4];
    static cd_card spare; /* for the shelf's cells */
    static cd_in was[2], was4[4];
    static cd_readout bpm[4];
    static int c4_sel[4];
    int mode[4] = { PM_UNKNOWN, PM_UNKNOWN, PM_UNKNOWN, PM_UNKNOWN }, seen[4] = { -1, -1, -1, -1 }, since[4] = {0}, known[4] = {0};
    int made = -1, master = 0; /* made: the layout the background holds */
    unsigned count = 0;
    enum { PAD_MS = 170 };
    static uint8_t pads_n[2][8], mem_was[2][8];
    static int64_t lit[2][8];
    memcpy(pads_n, S->pad_n, sizeof pads_n);
    setpriority(PRIO_PROCESS, 0, 5);
    Display *d = XOpenDisplay(getenv("DISPLAY") ? NULL : ":0");
    if (!d) { say("no X display for the cards"); return NULL; }
    const ns_geo *const geo = &NS_GEO[1]; /* the window is the same on both layouts (GE is the drawing thread's) */
    Pixmap m = XCreatePixmap(d, W.w, NS_W, (unsigned)geo->wh, (unsigned)W.depth);
    GC g = XCreateGC(d, m, 0, NULL);
    if (!g) { say("no memory for the cards"); return NULL; } /* the pictures stop counting (g_cards_at), and the mod starts us anew */
    XImage *im[4], *impd[2];
    for (int i = 0; i < 2; i++) if (!(impd[i] = XCreateImage(d, W.v, (unsigned)W.depth, ZPixmap, 0, (char *)pd[i].px, CD_W, CDP_H, 32, CD_W * 4))) return NULL;
    for (int i = 0; i < 4; i++) if (!(im[i] = XCreateImage(d, W.v, (unsigned)W.depth, ZPixmap, 0, (char *)c[i].px, CD_W, CD_H, 32, CD_W * 4))) return NULL;
    XImage *ims = XCreateImage(d, W.v, (unsigned)W.depth, ZPixmap, 0, (char *)spare.px, CD_W, CD_H, 32, CD_W * 4);
    if (!ims) return NULL;
    g_pix = m, g_shelf = XCreatePixmap(d, W.w, 4 * CELL_W, 4 * CELL_H, (unsigned)W.depth);
    XSetForeground(d, g, SC_BG), XFillRectangle(d, m, g, 0, 0, NS_W, (unsigned)geo->wh);
    XSetWindowBackgroundPixmap(d, W.w, m), XClearWindow(d, W.w), XSync(d, False);
    atomic_store(&g_shelf_ok, 1);
    for (int turn = 0; !g_quit; turn++) {
        usleep(33000);
        const int64_t turn_at = now_ns();
        __atomic_store_n(&g_cards_at, turn_at, __ATOMIC_RELAXED);
        if (!ns_window_draw(S)) continue;
        uint8_t f[128];
        int len, pending = 0, strip_dirty[2] = {0};
        led_get(f, &len);
        uint64_t goal[4]; /* the places that a deck's card is to have now (picture_sent()) */
        int fresh[4], ready[4], told_ = 0; /* fresh: all of it that is another is drawn in this turn, for a finger waits for it */
        for (int k = 0; k < 4; k++) goal[k] = atomic_load(&g_goal[k]), ready[k] = fresh[k] = goal[k] && goal[k] != __atomic_load_n(&S->touch.cards[k], __ATOMIC_ACQUIRE);
        const int decks = __atomic_load_n(&S->decks, __ATOMIC_ACQUIRE), four = ns_small(decks), mid = decks == NS_24;
        const int two = __atomic_load_n(&S->bpm_two, __ATOMIC_ACQUIRE) == 1;
        const int anew = decks != made; /* all of the other layout's cards, out of sight; the drawing thread shows them with its lanes */
        if (anew) {
            /* nothing of the old picture may be on its way to change: the drawing thread has a change in hand for one picture at most */
            atomic_store(&g_busy, 15);
            int due = 0;
            for (int k = 0; k < 4; k++) due |= atomic_load(&g_next[k]) != atomic_load(&g_show[k]);
            if (due) { atomic_store(&g_busy, 0); continue; }
            XFillRectangle(d, m, g, 0, 0, NS_W, (unsigned)geo->wh);
            for (int i = 0; i < 4; i++) c[i].bg_ok = 0;
            pd[0].bg_ok = pd[1].bg_ok = 0;
        }
        int shown[2], told[2];
        ns_lights(S, shown, told);
        master = ns_master(master, shown, told);
        for (int i = 0; four && i < 4; i++) {
            static uint32_t drew[4];
            const uint32_t ctl = atomic_load_explicit(&g_ctl[i], memory_order_relaxed);
            static uint32_t came[4];
            const uint32_t gen = generation(i);
            const unsigned tag=G.stem[0] ? stem_lit(stem_get(S,i,gen,now_ns())) : 0;
            if (tag == c[i].tag && !fresh[i] && c[i].bg_ok && ctl == drew[i] && !(mid && c4_sel[i] != (shown[i & 1] == i)) && (turn + i) % 2 && (came[i] == gen || !atomic_load(&g_file[i]))) continue; /* a track on its way: looked for every turn */
            drew[i] = ctl;
            ns_deck q;
            cd_in in;
            const uint32_t reading = card_in(i, &in, &q, trk, gens, turn_at);
            came[i] = gens[i];
            in.mid = mid, c4_sel[i] = in.sel = shown[i & 1] == i, in.master = master == i + 1, in.quantize = ms_quantize(i), in.remain = ms_remain(i);
            if (!ns_generation(S, i) && in.loaded && was4[i].loaded && !ns_position(&q)) in.pos_s = was4[i].pos_s, in.bpm = was4[i].bpm;
            { /* a deck that its side shows: with the one of the other side; the others: with the master */
                const int with = in.sel ? shown[!(i & 1)] : master - 1;
                in.fits = in.loaded && with >= 0 && with < 4 && was4[with].loaded && gens[i] == generation(i) && gens[with] == generation(with) && keys_go(i, trk[i], with, trk[with]);
            }
            cd_precision(&in, &bpm[i], reading, two);
            was4[i] = in;
            card_stage(d, g, ims, &spare, 1, i, i, &in, trk[i] ? trk[i] : &none, gens[i]);
            in.wait = card_wait(i, gens[i], anew);
            const cd_track *details = card_details(i, in.wait, trk[i], gens[i]);
            FILM(film_step(FC_SMALL, i, &in, details, fresh[i] ? C4_ALL : 2, anew));
            const unsigned p = cd4_step(&c[i], &in, details, fresh[i] ? C4_ALL : 2);
            if (mid && i<2) strip_dirty[i] = p & ~(1u<<C4_MAP);
            card_show(&pending, d, m, g, im[i], &c[i], p, FORM_SMALL, NS4_CARD_X[i], NS4_CARD_Y[i] - geo->wy, anew, i, gens[i], in.wait);
            if (p) bl_card(&in, details, p, 1, turn_at);
            /* Cancel and a seek share pixels. Certify the repaint both ways. */
            if (in.wait == LD_HOLD || (!in.loaded && in.eject) || !c[i].was[C4_HEAD] || !c[i].was[C4_MAP]) ready[i] = 0;
        }
        for (int i = 0; decks != 4 && i < 2; i++) { /* 2 DECK's cards; 2/4 DECK's pads */
            int k = shown[i];
            if (k < 0 || k > 3) k = i;
            ns_deck q;
            cd_in in;
            const uint32_t reading = card_in(k, &in, &q, trk, gens, turn_at);
            in.master = told[i], in.quantize = ms_quantize(k), in.remain = ms_remain(k);
            /* a tap shorter than a look still shows, for PAD_MS */
            const int64_t tn = now_ns();
            uint8_t mem_n[8];
            in.down = __atomic_load_n(&S->pads[i], __ATOMIC_ACQUIRE) | fxr_pads(i, mem_n);
            for (int j = 0; j < 8; j++) {
                const uint8_t pn = __atomic_load_n(&S->pad_n[i][j], __ATOMIC_RELAXED);
                if (pn != pads_n[i][j]) pads_n[i][j] = pn, lit[i][j] = tn;
                if (mem_n[j] != mem_was[i][j]) mem_was[i][j] = mem_n[j], lit[i][j] = tn;
                if (lit[i][j] && tn - lit[i][j] < PAD_MS * 1000000LL) in.down |= 1u << j;
            }
            in.fits = in.loaded && was[!i].loaded && was[!i].deck != k && gens[k] == generation(k) && gens[was[!i].deck & 3] == generation(was[!i].deck & 3) && keys_go(k, trk[k], was[!i].deck & 3, trk[was[!i].deck & 3]);
            if (!ns_generation(S, k) && in.loaded && was[i].loaded && was[i].deck == k && !ns_position(&q)) in.pos_s = was[i].pos_s, in.bpm = was[i].bpm; /* the core's slip (settle.h) */
            /* Only the fallback lights blink on a change. */
            const int pm = pad_pick(q.pad_mode, f, len, i);
            since[k] = pm == seen[k] ? since[k] + 1 : 0, seen[k] = pm;
            if (pm != PM_UNKNOWN && ((q.pad_mode >= 1 && q.pad_mode <= 8) || since[k] >= 2)) mode[k] = pm;
            in.mode = mode[k];
            in.jump2_first = __atomic_load_n(&S->jump2_first, __ATOMIC_ACQUIRE);
            if (!mid) {
                cd_precision(&in, &bpm[k], reading, two);
                card_stage(d, g, ims, &spare, 0, i, k, &in, trk[k] ? trk[k] : &none, gens[k]);
            }
            in.wait = card_wait(k, gens[k], anew);
            const cd_track *details = card_details(k, in.wait, trk[k], gens[k]);
            /* A feeder snapshot can predate our track or a successful
             * stem_get. It may postpone a label, never authorize one. */
            const int pads_waiting = !known[k] && G.stem[0] && in.wait!=LD_NONE &&
                ((q.loaded && !in.loaded) || ((!details || !in.stems.tag) &&
                 (__atomic_load_n(&S->stems[k].mix,__ATOMIC_ACQUIRE) >> 48 & NS_SP_ON)));
            in.mode = cd_first_mode(&known[k],in.mode,in.wait,pads_waiting);
            if (mid) {
                FILM(film_step(FC_PADS, i, &in, details, 0, anew));
                const unsigned p = cdp_step(&pd[i], &in, details);
                strip_dirty[i] |= p;
                if (p) pending |= card_put(d, m, g, impd[i], &pd[i], p, FORM_PADS, i ? CD_X1 : CD_X0, CD_Y - geo->wy, !anew, 0);
                continue;
            }
            const int touched = in.stem_pads != was[i].stem_pads || in.stems.tag != was[i].stems.tag || in.wait != was[i].wait || in.fits != was[i].fits || in.down != was[i].down || in.armed != was[i].armed || in.dark != was[i].dark || in.target_ms != was[i].target_ms || in.target_rgb != was[i].target_rgb || in.eject != was[i].eject || in.key_open != was[i].key_open || in.shift != was[i].shift || in.shift_known != was[i].shift_known || in.busy != was[i].busy || in.heard_ms != was[i].heard_ms;
            was[i] = in;
            /* a running deck's thousandths every other turn, the decks by turns: two small areas a frame at most, with the waves' */
            const int all = !c[i].bg_ok;
            if (!fresh[k] && !all && !touched && (turn + i) % 2) continue;
            /* Keep the toggles, tag and map together on a stem edge. */
            const int edge = c[i].tag != in.stems.tag && (c[i].stem_page || cd_stem_live(&in,details));
            const int most = fresh[k] ? CP_N : edge ? 3 : 2;
            FILM(film_step(FC_LARGE, i, &in, details, most, anew));
            const unsigned p = cd_step(&c[i], &in, details, most);
            strip_dirty[i] = p & ((1u<<CP_HEAD)|(1u<<CP_BPM)|(1u<<CP_PADS)|(1u<<CP_N));
            if (in.wait == LD_HOLD || (!in.loaded && in.eject) || !c[i].was[CP_HEAD] || !c[i].was[CP_KEY] || !c[i].was[CP_TIME]) ready[k] = 0;
            card_show(&pending, d, m, g, im[i], &c[i], p, FORM_LARGE, i ? CD_X1 : CD_X0, CD_Y - geo->wy, anew, k, gens[k], in.wait);
            if (p) bl_card(&in, details, p, 0, turn_at);
        }
        for (int k = 0; k < 4; k++) told_ |= ready[k];
        if (pending || anew || told_) XSync(d, False);
        for (int i=0;i<2;i++) if (anew || strip_dirty[i]) {
            static unsigned serial;
            if (!++serial) serial=1;
            atomic_store(&stem_picture[i],decks==4 ? 0 : serial);
        }
        for (int k = 0; k < 4; k++) if (ready[k] && ns_fits(S, goal[k]) && goal[k] == atomic_load(&g_goal[k])) {
            if (!ns_same(__atomic_load_n(&S->touch.cards[k], __ATOMIC_ACQUIRE), goal[k])) __atomic_store_n(&S->touch.cards_at[k], now_ns(), __ATOMIC_RELEASE);
            __atomic_store_n(&S->touch.cards[k], goal[k], __ATOMIC_RELEASE);
        }
        FILM(film_cards_done());
        if (anew) atomic_store(&g_busy, 0);
        if (anew) made = decks, atomic_store_explicit(&g_cards, ++count << 3 | (unsigned)decks, memory_order_release);
    }
    return NULL;
}
/* the Browse screen's strip of the deck that a side shows */
static void strip_deck(int side, br_deck *o, cd_track *t)
{
    static ns_hold h[4];
    static double pos[4], bpm[4];
    int which[2], master[2];
    ns_lights(S, which, master);
    int k = which[side];
    if (k < 0 || k > 3) k = side;
    const uint64_t before = ns_gate(S, k);
    ns_deck d;
    float rate;
    deck_read(k, &d, NULL, now_ns(), &rate);
    const int off = !ns_position(&d); /* the core's slip (settle.h) */
    if (!ns_generation(S, k)) settle_deck(&h[k], &d, now_ns());
    if (!off && !ns_uncertain(S, k)) pos[k] = d.pos_s, bpm[k] = d.bpm;
    const uint32_t had = o->deck == k && o->t ? o->n : 0;
    memset(o, 0, sizeof *o);
    o->wave_rgb = nt_mode(nt_settings(), k, 1) == NT_RGB;
    o->deck = k, o->master = master[side] == 1, o->remain = ms_remain(k), o->pos_s = pos[k], o->bpm = bpm[k], o->t = t, o->rate = rate;
    pthread_mutex_lock(&g_mu);
    const uint64_t gate = ns_gate(S, k);
    const unsigned phase = gate & 255;
    const int current = before == gate && named_track(k);
    const int loading = gate && id_active(phase) && (!current || !(gate & NS_SOUND) ||
        (phase != ID_NAME && !confirmed_source(k, gate)));
    o->loaded = gate ? id_active(phase) : current && atomic_load(&g_file[k]);
    if (loading) {
        ns_order p;
        const int expired = current && phase == ID_TRACK && order_get(k, &p) &&
            p.gen == (uint32_t)(gate >> 32) && wave_stage(&p, now_ns(), 0, 0, 0) == LD_NONE;
        strcpy(o->title, expired ? ns_load_words(LD_NONE) : "Loading");
        o->remain = 0; /* elapsed time until the duration is known */
    } else if (current && o->loaded && !ms_private(k))
        memcpy(o->title, g_title[k][0] ? g_title[k] : g_filename[k], sizeof o->title);
    if (!o->loaded || (gate && (before != gate || !(gate & NS_SOUND) || off))) o->pos_s = o->bpm = 0;
    if (loading || !current || !d.loaded || !o->loaded) memset(t, 0, sizeof *t);
    else {
        o->n = g_map_n[k] << 2 | (uint32_t)k;
        if (o->n != had) *t = g_map[k];
        /* t is the footer's private copy. Restore the original key on a
         * miss even when the map itself did not change. */
        const int tone = ms_key(k, &o->sync, &o->mt_off);
        if (tone) ns_sounding_key("",0,tone,t->key,sizeof t->key);
        else memcpy(t->key,g_map[k].key,sizeof t->key);
        o->detached = ms_detached(k, (uint32_t)(gate >> 32));
        ns_bank bank;
        static ns_bank_hold banks[4];
        if (ns_bank_paint(S,k,now_ns()/1000000,atomic_load(&g_t0[k])/1000000,&bank,banks+k))
            for (int i=0;i<8;i++) t->hot[i]=cd_live_cue(bank.pad[i]);
    }
    pthread_mutex_unlock(&g_mu);
    static stem_cache strips[4];
    if (G.stem[0] && t->have && !t->service && !t->stream)
        stem_overview(strips+k,S,k,stem_wave_get(S,k,gate>>32,now_ns()),&o->stems);
    utf8_finish(o->title, sizeof o->title);
}
/* the name of the track on deck k, for Select Deck To Load */
static void deck_name(int k, char *name, size_t n)
{
    pthread_mutex_lock(&g_mu);
    utf8_copy(name, n, !named_track(k) || ms_private(k) ? "" : *g_title[k] ? g_title[k] : g_filename[k]);
    pthread_mutex_unlock(&g_mu);
}
/* what deck k holds, for the INFO panel */
static void info_deck(int k, in_deck *o)
{
    static ns_hold h[4];
    static uint32_t had[4];
    static double len[4], bpm[4];
    ns_deck d;
    deck_get(k, &d);
    if (!ns_generation(S, k)) settle_deck(&h[k], &d, now_ns());
    memset(o, 0, sizeof *o);
    pthread_mutex_lock(&g_mu);
    const int current = named_track(k);
    o->loaded = current && atomic_load(&g_file[k]);
    memcpy(o->title, g_title[k][0] ? g_title[k] : g_filename[k], sizeof o->title), memcpy(o->artist, g_artist[k], sizeof o->artist);
    o->n = g_map_n[k] << 1 | (g_title[k][0] != 0);
    if (!current || !d.loaded || (ns_gate(S, k) & 255) == ID_ROW) {
        o->n = 0;
        if (!current) o->title[0] = o->artist[0] = 0;
    } else o->t = g_lib[k].t, o->usb = g_lib[k].usb, o->done = g_lib[k].done, memcpy(o->root, g_lib[k].root, sizeof o->root), memcpy(o->key, g_lib[k].key, sizeof o->key);
    pthread_mutex_unlock(&g_mu);
    utf8_finish(o->title, sizeof o->title), utf8_finish(o->artist, sizeof o->artist);
    if (ms_private(k)) {
        o->title[0] = o->t.title[0] = 0;
        if (o->n) o->n ^= 0x40000000u;
    }
    if (o->n != had[k] || len[k] <= 0) had[k] = o->n, len[k] = d.loaded == 1 ? d.len_s : 0, bpm[k] = d.loaded == 1 ? d.bpm : 0; /* the tempo it came with, not the fader's */
    o->len_s = len[k], o->bpm = bpm[k];
    if (len[k] > 0) o->n ^= 0x80000000u; /* told later than the rest: new content */
}
/* a tap on the cards. live 0: our picture is away, and a tap that came just before is not kept for the next time it shows */
static int browse_shows(void) { return __atomic_load_n(&br_shows, __ATOMIC_ACQUIRE); }
static int interactive(int i);
/* what the buttons of deck k's key say now (shared.h, NS_SAYS) */
static unsigned key_says(int k)
{
    const int n = UI.s.d[k].shift;
    return !UI.s.d[k].shift_known ? 0u : (unsigned)(NS_KEYED | (n ? 0 : NS_KEY0) | (n <= -CTL_SHIFT_MAX ? NS_KEYLOW : 0) | (n >= CTL_SHIFT_MAX ? NS_KEYHIGH : 0));
}
static void dispatch(ns_contact c)
{
    const int X = ns_tap_x(c.word), Y = ns_tap_y(c.word), kind = ns_kind(c.id);
    if (kind == NS_TOP) { tp_finger(X, Y, c.at); return; } /* on our strip: it has a thread of its own */
    if (kind == NS_GRID) { sg_touch(c, 0); return; }
    if (kind == NS_GL) {
        if (ns_has(c.id, NS_BOX)) card_touch(X, Y);
        else if (ns_has(c.id, NS_CTL)) { if (UI.open && ctl_tap(&UI.s, X, Y).what == CTL_CLOSE) ctl_close(&UI); }
        else if (N.s.ph != IN_SHUT) { if (N.s.ph == IN_THERE && ns_has(c.id, NS_INFO) && in_over(GE->lanes == 4, X, Y)) in_finger(X, Y, c.at); }
        else if (!ns_has(c.id, NS_INFO)) sg_touch(c, ns_has(c.id, NS_FX)); /* the BEAT FX tab, its panel */
        return;
    }
    const int d = kind - NS_WAVE;
    if (d < 0 || d > 3 || !S->whole || !ns_same(c.id, atomic_load(&g_goal[d])) || g_seen[d] != generation(d) || ns_uncertain(S, d)) return;
    const ctl_hit h = ctl_tap(&UI.s, X, Y);
    if (h.what == CTL_KEY || h.what == CTL_RESET) { if (((unsigned)c.id >> 4 ^ key_says(d)) & (NS_KEYED | NS_KEY0)) return; } /* it said another thing when it was touched */
    else if ((h.what == CTL_MINUS_1 && ns_has(c.id, NS_KEYLOW)) || (h.what == CTL_PLUS_1 && ns_has(c.id, NS_KEYHIGH))) return;
    pr_from = ns_took(S, c.id, h.deck);
    const int open = UI.open, deck = UI.deck;
    if (ctl_touch(&UI, X, Y, now_ns(), g_seen, pr_eject, pr_key)) {
        if (open != UI.open || deck != UI.deck) for (int k = 0; k < 4; k++) revoke_wave(k); /* a second finger that is here already did not see it */
        if (S->info_open && UI.open != CTL_O_NONE) in_shut(); /* what is asked next needs the stock buttons that lie under the stock INFO panel */
        return;
    }
    if (!UI.open && N.s.ph == IN_SHUT && !K.up && interactive(d) && fg_bpm_tap(S, c)) return;
    const int y = Y - CD_Y, i = X >= CD_X1;
    const int cx = X - (i ? CD_X1 : CD_X0);
    if (ns_small(g_decks)) {
        const int u = X - NS4_CARD_X[d], v = Y - NS4_CARD_Y[d];
        if (u >= NS4_REMAIN_X0 && u < NS4_REMAIN_X1 && v >= NS4_REMAIN_Y0 && v < NS4_REMAIN_Y1) ms_toggle_time(d);
    } else if (y >= CD_PART[CP_TIME].y - 4 && y < CD_PART[CP_TIME].y + CD_PART[CP_TIME].h && cx >= 0 && cx < 310) ms_toggle_time(d); /* Remain / Time */
}
static void taps(int live)
{
    static uint32_t lost;
    ns_contact c;
    for (int i = 0; i < NS_TAPS; i++) {
        const int got = ns_next(&S->touch.taps, &c, &lost);
        if (!got) break;
        if (got < 0) { ns_publish(S, NS_GRID, 0); break; }
        if (!live || !ns_live_contact(S,c.at) || now_ns() - c.at >= 600000000LL || !ns_current(S, c.id)) continue;
        pr_from = c.id;
        dispatch(c);
        pr_from = 0;
    }
}
/* eject and the key, each frame, after the taps; up 0: our screen is away */
static int ejecting(void) { pr_req r; pr_get(NULL, &r); return r.what == PR_EJECT && r.state == PR_WORKING; } /* the EJECT question is ours then */
static void controls(int up, const int shown[2])
{
    static pr_deck d[4];
    static pr_req r;
    pr_try(d, &r); /* else the last ones */
    { /* another deck or layout: EJECT and KEY are others now. The deck program may be a moment behind the lights */
        static int was = -1, left;
        static int64_t next;
        const int is = shown[0] | shown[1] << 2 | g_decks << 4;
        const int64_t t = now_ns();
        if (is != was) left = was < 0 ? 0 : 4, was = is, next = t;
        if (left && t >= next) left--, next = t + 60000000LL, pr_anew();
    }
    pr_deck offered[4];
    memcpy(offered, d, sizeof offered);
    for (int i = 0; i < 4; i++) if (!interactive(i) || ns_uncertain(S, i)) offered[i].known = 0;
    UI.s.straight = ns_straight(S);
    ctl_step(&UI, now_ns(), up && S->whole, g_decks == NS_24 ? CTL_MID24 : GE->lanes == 4, S->panel != 0, shown, g_seen, offered, &r);
    /* whose places are what: a new number only when a finger there would mean another thing. What is open closes by a tap on any card: all four */
    static uint32_t gen[4], serial;
    static int open;
    const int now_open = UI.open ? UI.open << 2 | UI.deck : 0, other = now_open != open;
    open = now_open;
    const unsigned all = ns_layout_for(S, g_decks, shown[0], shown[1]) | (UI.s.panel ? NS_PANEL : 0) | (UI.open ? NS_CTL : 0);
    for (int k = 0; k < 4; k++) {
        const uint32_t tracks = ns_u32(&S->touch.tracks[k]);
        const unsigned places = all | key_says(k) | (interactive(k) ? NS_BPM_READY : 0);
        const int here = up && S->whole && (ns_small(g_decks) || shown[k & 1] == k) && g_seen[k] == generation(k);
        uint64_t goal = atomic_load(&g_goal[k]);
        const uint64_t said = ns_picture(NS_WAVE + k, (uint32_t)(goal >> 32), places);
        if (!here || !goal || other || gen[k] != g_seen[k] || tracks != ns_u32(&S->touch.wave_tracks[k]) || !ns_same(goal, said)) {
            revoke_wave(k);
            __atomic_store_n(&S->touch.wave_tracks[k], tracks, __ATOMIC_RELEASE);
            goal = here ? ns_picture(NS_WAVE + k, ++serial, places) : 0;
        } else {
            const uint64_t is = ns_face(S, NS_WAVE + k);
            if (is && is != goal && __atomic_load_n(&S->touch.cards[k], __ATOMIC_ACQUIRE) == goal) ns_publish(S, NS_WAVE + k, goal); /* its cards say so by now */
            goal = said;
        }
        gen[k] = g_seen[k];
        atomic_store_explicit(&g_ctl[k], ctl_pack(&UI, k), memory_order_release);
        atomic_store(&g_goal[k], goal);
    }
    __atomic_store_n(&S->ctl_open, (uint8_t)(UI.open != CTL_O_NONE), __ATOMIC_RELEASE);
}
static void controls_in(sc_lane *l) /* 4 DECK's column */
{
    int eject;
    if (l->loaded) l->tone = ms_key(l->deck, &l->sync, &l->mt_off);
    ctl_unpack(atomic_load_explicit(&g_ctl[l->deck], memory_order_relaxed), &eject, &l->key_open, &l->shift, &l->shift_known, &l->busy);
}

/* ---- a frame ---- */
static ns_hold H[4];
/* A new track goes to the chip in pieces, one a frame, into the deck's textures not shown; only whole is it taken. Nothing is
 * freed here: the old ones go back to the reader. */
static ns_track *T[4], *g_pend[4], *g_junk; /* shown; on the way; to give back */
static int g_up = -1, g_piece; /* the deck whose track is on the way to the chip */
static int g_lane[4];          /* LD_*: what deck i's lane shows */
static int g_whole_at[4];      /* g_pend is whole on the chip */
static int64_t g_grey[4];      /* first grey presentation, including hidden time */
static void junk(ns_track **t) { if (*t) (*t)->next = g_junk, g_junk = *t, *t = NULL; }
static void show(int i, ns_track *t)
{
    junk(&T[i]);
    T[i] = t;
    L[i].t = t, L[i].k = 0, L[i].v.base = 1, L[i].lk.ok = 0, memset(&L[i].w, 0, sizeof L[i].w);
    G.color_y[i] = 0;
    if (g_peaks[i].width) {
        glBindBuffer(0x8892,G.peaks[i]);
        glBufferData(0x8892,0,NULL,0x88E0);
        g_peaks[i].width=g_peaks[i].seq=0;
    }
    g_far[i].t = NULL; /* the next track may come in the very same memory */
}
static void changes(int i)
{
    const uint64_t gate = ns_gate(S, i);
    const uint32_t g = gate ? (uint32_t)(gate >> 32) : generation(i);
    if (g == g_seen[i]) {
        /* Switching prediction off mid-load withdraws a live guess.
         * Keep its uploaded texture on the back for confirmation. */
        if ((gate & 255) == ID_ROW && g_lane[i] == LD_LIVE && T[i] && !predict_row() &&
            card_ready(i, g, LD_WORDS) && load_ask(i, g, LD_WORDS)) {
            g_pend[i] = T[i], T[i] = NULL, g_whole_at[i] = 1;
            G.front[i] = !G.front[i];
            show(i, NULL);
            g_lane[i] = LD_WORDS, g_grey[i] = 0;
        }
        return;
    }
    const int active = gate ? id_active(gate & 255) : atomic_load(&g_file[i]);
    const int stage = active ? LD_WORDS : LD_EMPTY;
    if (atomic_load(&g_cards) && !card_ready(i, g, stage)) return;
    if (!load_ask(i, g, stage)) return;
    g_seen[i] = g, g_lane[i] = stage, g_whole_at[i] = 0, g_grey[i] = 0;
    show(i, NULL);
    memset(&L[i], 0, sizeof L[i]), memset(&H[i], 0, sizeof H[i]);
    junk(&g_pend[i]);
    if (g_up == i) g_up = -1;
}
static int interactive(int i)
{
    const uint64_t gate = ns_gate(S, i);
    if (g_seen[i] != generation(i)) return 0;
    if (g_lane[i] == LD_LIVE) return !gate || confirmed_source(i, gate);
    return g_lane[i] == LD_NONE && (!gate || ns_confirmed(gate) || (unsigned)gate == (ID_NAME | NS_SOUND));
}
/* GRID ADJUST can move the grid before the file is written. Only the
 * SDK fallback still needs a timer in place of native confirmation. */
static void moved_grid(int i, int64_t t)
{
    int mv;
    if (!T[i] || T[i]->stream_ms || T[i]->phrase_picture || !T[i]->grid || g_lane[i] != LD_LIVE || ns_uncertain(S, i) ||
        (!(g_seen[i] & NS_NATIVE) && t - atomic_load(&g_t0[i]) <= 1000000000LL) ||
        !sg_moved(i, ns_u32(&S->touch.tracks[i]), &mv) || T[i]->td.moved == mv) return;
    if (pthread_mutex_trylock(&g_mu)) return; /* next frame */
    if (g_seen[i] == g_gen[i] && g_card_gen[i] == g_seen[i] && interactive(i)) {
        cd_track *m = &g_map[i];
        T[i]->td.moved = mv;
        cd_marks(T[i], CD_MAPW, m->ph, &m->nph, m->notch, &m->nnotch);
        g_map_n[i]++, g_shifted[i] = 1;
        br_grid_changed();
    }
    pthread_mutex_unlock(&g_mu);
}
/* The still period runs from the first grey frame, including a frame
 * committed behind BROWSE or for a deck without a slot. Only a visible
 * live map may listen. Only the ordinary picture grants a landing. */
static void presented(int64_t now)
{
    const int visible = S->visible && !browse_shows() && !__atomic_load_n(&S->touch.cover, __ATOMIC_ACQUIRE);
    for (int i = 0; i < 4; i++) {
        const int up = visible && (g_decks != 2 || slot_of(i) >= 0);
        if (g_lane[i] == LD_WORDS && !g_grey[i]) g_grey[i] = now;
        const int small = ns_small(g_decks);
        const int mapped = !S->whole || atomic_load(&g_map_key[small ? i : i & 1]) == cell_key(g_seen[i], small, i);
        const uint32_t wave = up && mapped && g_lane[i] == LD_LIVE && interactive(i) ? g_seen[i] : UINT32_MAX;
        const uint32_t picture = wave == g_seen[i] && T[i] ? T[i]->phrase_picture : 0;
        if (ns_u32(&S->phrases[i].shown) != picture)
            __atomic_store_n(&S->phrases[i].shown, picture, __ATOMIC_RELEASE);
        if (__atomic_load_n(&S->load[i].wave, __ATOMIC_RELAXED) != wave)
            __atomic_store_n(&S->load[i].wave, wave, __ATOMIC_RELEASE);
    }
}
static void lane_input(int i, int64_t t)
{
    static ns_reading readings[4];
    ns_deck d;
    deck_read(i, &d, &readings[i], t, NULL);
    place_get(i, &L[i].pl, 1);
    if (ns_uncertain(S, i) || g_seen[i] != generation(i)) {
        L[i].d.pos_s = L[i].at;
        L[i].d.playing = L[i].pl.way = L[i].c.ok = 0;
        return;
    }
    L[i].d = d;
    if (!(g_seen[i] & NS_NATIVE)) settle_deck(&H[i], &L[i].d, t);
    if (g_lane[i] == LD_WORDS) L[i].d.loaded = 1;
}
/* The phase and tempo timers belong to this pair too. A new load
 * can already be known while changes() waits for the map writer. */
static void frame_nudge(int64_t now)
{
    static ns_nudge ng;
    static uint64_t pair[2];
    static int64_t good;
    int blind=0;
    if (GE->lanes != 2) goto clear;
    for (int j = 0; j < 2; j++) {
        const int d = SC.l[j].deck;
        const uint64_t id = (uint64_t)g_seen[d] << 2 | (unsigned)d;
        if (g_seen[d] != generation(d)) goto clear;
        if (pair[j] != id) pair[j] = id, ng = (ns_nudge){ 0 }, good=0;
        blind |= ns_uncertain(S,d);
    }
    /* lane_input stopped prediction, not necessarily playback. */
    if (blind) {
        if (good && now>=good && now-good<=40000000) return;
        goto clear;
    }
    view_nudge(&ng, &L[SC.l[0].deck], &L[SC.l[1].deck], now, &SC);
    good=now;
    return;
clear:
    SC.nudge=NG_NONE;
    ng=(ns_nudge){0};
    good=0;
}
static void load_step(int64_t now)
{
    for (int i = 0; i < 4; i++) {
        const uint32_t gen = g_seen[i];
        if (!gen && !g_pend[i]) continue;
        if (gen != generation(i) || ns_uncertain(S, i) || g_due >> i & 1) continue;
        if (gen && g_lane[i] == LD_LIVE && T[i] && g_pend[i] && g_whole_at[i] &&
            (T[i]->stream_ms || T[i]->phrase_picture || g_pend[i]->phrase_picture) &&
            confirmed_source(i, ns_gate(S, i))) {
            /* Same load. Keep the transport clock and shelf. A new
             * prefix invalidates at most the last partial texture row. */
            ns_track *t = g_pend[i];
            if (!t->stream_ms) G.front[i] = !G.front[i]; /* late file */
            if (t->owner != T[i]->owner) G.color_y[i] = 0;
            else if (t->n > T[i]->n && G.color_y[i] > T[i]->n/GT_TEX_W) G.color_y[i] = T[i]->n/GT_TEX_W;
            junk(&T[i]);
            T[i] = t, L[i].t = t, g_far[i].t = NULL;
            g_pend[i] = NULL, g_whole_at[i] = 0;
            continue;
        }
        if (gen && g_lane[i] != LD_WORDS && g_lane[i] != LD_NONE) continue;
        if (gen && (!g_grey[i] || now - g_grey[i] < STILL_NS)) continue;
        ns_order p;
        if (gen & NS_NATIVE) {
            if (!order_get(i, &p) || p.gen != gen || !p.ready) continue;
        } else {
            if (L[i].d.loaded != 1) continue;
            /* Only the GL fixture injects a whole track without a generation. */
            p = (ns_order){ .gen = gen, .phase = gen ? ID_NAME : ID_TRACK, .ready = gen ? atomic_load(&g_t0[i]) : 1 };
        }
        const int whole = g_pend[i] && g_whole_at[i] &&
                          (!(gen & NS_NATIVE) || atomic_load(&g_bound[i]) == order_gate(&p));
        const int stage = wave_stage(&p, now, whole, whole && g_pend[i]->n > 0, predict_row());
        if (stage == LD_WORDS || (stage == LD_NONE && g_lane[i] == LD_NONE)) continue;
        if ((gen && !card_ready(i, gen, stage)) || !load_ask(i, gen, stage)) continue;
        if (stage == LD_LIVE) {
            G.front[i] = !G.front[i];
            show(i, g_pend[i]), g_pend[i] = NULL, g_whole_at[i] = 0;
        }
        g_lane[i] = stage;
    }
}
static int take_tracks(void)
{
    int uploaded = 0;
    for (int i = 0; i < 4; i++) changes(i); /* not under the lock: at once */
    if (!pthread_mutex_trylock(&g_mu)) {
        for (int i = 0; i < 4; i++) {
            changes(i); /* what g_new holds now belongs to this count */
            if (g_new[i] && g_seen[i] == g_gen[i] && g_seen[i] == generation(i)) {
                junk(&g_pend[i]);
                g_pend[i] = g_new[i], g_new[i] = NULL, g_whole_at[i] = g_pend[i]->stream_ms != 0 || g_pend[i]->n > GT_TEXTURE_COLS; /* strip works immediately */
                if (g_up == i) g_up = -1;
            }
        }
        while (g_junk) { ns_track *t = g_junk; g_junk = t->next; t->next = g_dead, g_dead = t; }
        pthread_mutex_unlock(&g_mu);
    }
    for (int i = 0; g_up < 0 && i < 4; i++)
        if (g_pend[i] && !g_whole_at[i]) {
            if (g_pend[i]->n > 0) g_up = i, g_piece = 0;
            else g_whole_at[i] = 1; /* no waveform: nothing to send */
        }
    if (g_up >= 0) {
        const int i = g_up, back = !G.front[i];
        const ns_track *t = g_pend[i];
        int avg, y, h;
        if (nt_piece(t->rows, 0, g_piece, &avg, &y, &h)) {
            glBindTexture(0x0DE1, G.tex[i][back]);
            glTexSubImage2D(0x0DE1, 0, 0, y, GT_TEX_W, h, 0x8D98, 0x1401, t->rgb + (size_t)y * GT_TEX_W * 3);
            g_piece++, uploaded = 1;
        }
        if (!nt_piece(t->rows, 0, g_piece, &avg, &y, &h)) g_whole_at[i] = 1, g_up = -1;
    }
    return uploaded || color_upload(nt_settings()) || stream_upload();
}

/* 2 DECK, 2/4 DECK, 4 DECK, between two frames. The first two have the same lanes: only what lies under them is another. For 4 DECK: once the cards' picture is made, the other window for the chip is put up with its
 * own surface. Neither window has a background: nothing is cleared, what was there stays until the first picture */
static void relayout(void)
{
    if (!S->whole) {
        /* No cards thread in Upper part. Follow 2 <-> 2/4 here too. */
        g_decks=__atomic_load_n(&S->decks,__ATOMIC_ACQUIRE);
        return;
    }
    const unsigned n = atomic_load_explicit(&g_cards, memory_order_acquire);
    if (n == cards_applied) return;
    for (int k = 0; k < 4; k++) ns_publish(S, NS_WAVE + k, 0);
    ns_publish(S, NS_GL, 0);
    cards_applied = n;
    g_decks = (int)(n & 7);
    const int four = g_decks == 4;
    if (four != (GE->lanes == 4)) {
        GE = &NS_GEO[1 + four];
        W.gl = W.kid[four];
        XMapRaised(W.d, W.gl), XUnmapWindow(W.d, W.kid[!four]);
        XSync(W.d, False);
        G.s = G.surf[four];
        if (!eglMakeCurrent(G.d, G.s, G.s, G.c)) { fail("eglMakeCurrent 0x%x", eglGetError()), g_quit = 1; return; }
        eglSwapInterval(G.d, 0);
        for (int i = 0; four && i < 4; i++) /* a deck that was not drawn: its place and speed are old */
            if (i != S->shown[0] && i != S->shown[1]) L[i].c.ok = L[i].lk.ok = L[i].held = L[i].wrap = 0, L[i].k = 0, L[i].v.t = 0, L[i].v.hand = 0;
    }
    XClearArea(W.d, W.w, 0, 0, 0, 0, False); /* the cards, as their thread left them */
    XFlush(W.d);
}

static int g_fdx, g_dx;
/* A different load can arrive after GL submission, even during a
 * scheduler stop. Replace only its lane, never discard the other
 * deck's scheduled swap. Reuse the overlays of THIS frame. */
static int late_load(void)
{
    int redraw = 0;
    for (int j = 0; j < GE->lanes; j++) {
        sc_lane *l = &SC.l[j];
        const int i = l->deck;
        if (generation(i) == g_seen[i]) continue;
        const uint32_t old = g_seen[i];
        changes(i);
        if (old == g_seen[i]) continue;
        *l = (sc_lane){ .deck = i, .master = l->master, .sel = l->sel, .count = -1,
                        .loaded = g_lane[i] == LD_WORDS, .wait = g_lane[i] == LD_WORDS ? LD_WORDS : 0 };
        glEnable(0x0C11); /* GL_SCISSOR_TEST */
        glScissor(0, GE->h - LY[j] - LH, NS_W, LH);
        if (g_stem[i].active) stem_edge(i,"off-late-load");
        g_stem[i]=(stem_frame){0};
        gl_draw(&SC);
        if (g_fdx < SG_AWAY) fx_draw(g_fdx);
        if (g_dx < IN_W) panel_draw(g_dx);
        if (K.up) card_again();
        glDisable(0x0C11);
        redraw = 1;
    }
    return redraw;
}
#ifdef NS_FILM
/* Called after the swap including late_load, before relayout or a new
 * upload changes the scene. The panel sees this swap two turns later. */
static void film_swap(int64_t stamp, int64_t period, int visible, int list)
{
    film_frame *a = &film_pending;
    a->stamp = stamp + 2 * period, a->period = period;
    a->screen = list && __atomic_load_n(&S->br_up, __ATOMIC_ACQUIRE) ? FS_LIST : visible ? FILM_WAVE : FS_STOCK;
    a->header = __atomic_load_n(&S->top_up, __ATOMIC_ACQUIRE) ? __atomic_load_n(&S->top_show, __ATOMIC_ACQUIRE) : 0;
    if (__atomic_load_n(&tp_strip.bound, __ATOMIC_ACQUIRE)) a->header = 0; /* SOURCE still uses its native lettering in film */
    a->sheet = __atomic_load_n(&S->sheet, __ATOMIC_ACQUIRE);
    a->warning = __atomic_load_n(&S->msg, __ATOMIC_ACQUIRE) == 1;
    a->look = ns_look, a->decks = g_decks, a->tone = nt_tone, a->soft = nt_soft, a->soft3 = nt_soft3;
    a->dx = g_dx, a->info = g_dx < IN_W && N.four[N.shown] == (GE->lanes == 4) ? film_panels[N.shown] : 0;
    a->fdx = g_fdx, a->fx = g_fdx < SG_AWAY ? F.ticket : 0;
    a->msg = K.up ? K.on : 0, a->mx = K.x, a->my = K.y;
    memcpy(a->rows, G.color_y, sizeof a->rows);
    memcpy(a->gen, g_seen, sizeof a->gen);
    for (int d=0;d<4;d++) {
        const ns_track *t=L[d].t;
        a->series[d]=t ? t->film_series : 0;
        a->prefix[d]=a->series[d] ? t->n : 0;
    }
    film_picture(a, &SC);
    memset(a->reveal, 0, sizeof a->reveal);
}
#endif
/* ---- measuring ---- */
#define NSAMP 1024
static struct { int n, caught, late, vlate, frames, skipped; int64_t v[NSAMP], max; double cpu0; int64_t t0; int64_t work, gpu; double mx[4], load; int why[4]; char slow[160]; } M; /* mx: the longest wake, draw, chip, swap; why: what was over in the picture before a skipped one */
static int cmp64(const void *a, const void *b) { int64_t x = *(const int64_t *)a, y = *(const int64_t *)b; return (x > y) - (x < y); }
/* what the program holds in memory: in every stat line, so that a leak shows on the deck too */
static long rss_kb(void)
{
    static int fd = -1;
    char b[96];
    if (fd < 0) fd = open("/proc/self/statm", O_RDONLY | O_CLOEXEC);
    const ssize_t n = fd < 0 ? -1 : pread(fd, b, sizeof b - 1, 0);
    if (n <= 0) return -1;
    b[n] = 0;
    const char *p = strchr(b, ' ');
    return p ? atol(p) * (sysconf(_SC_PAGESIZE) / 1024) : -1;
}
static void stat_out(int64_t now)
{
    double s = (double)(now - M.t0) * 1e-9;
    if (s < 1.0) return;
    stem_flush();
    qsort(M.v, (size_t)M.n, sizeof M.v[0], cmp64);
    char b[640];
    const ns_lane *x = &L[SC.l[0].deck], *y = &L[SC.l[1].deck];
    snprintf(b, sizeof b,
        "up %.0f hz %.3f skipped %d fps %.1f p50 %.2f p95 %.2f max %.2f ms late %d verylate %d cpu %.1f%% draw %.2f send %.2f ms pipe %d opt %d nudges %d/%d jumps %d/%d lanes %d%d walks %d%s late words %d caught %d max wake %.1f draw %.1f send %.1f swap %.1f load %.2f why %d/%d/%d/%d zoom %d rss %ld last %s\n",
        (double)now * 1e-9, 1 / g_pace.period, M.skipped, M.frames / s, M.n ? M.v[M.n / 2] * 1e-6 : 0, M.n ? M.v[M.n * 95 / 100] * 1e-6 : 0, M.max * 1e-6, M.late, M.vlate,
        (cpu_s() - M.cpu0) / s * 100, M.frames ? M.work * 1e-6 / M.frames : 0, M.frames ? M.gpu * 1e-6 / M.frames : 0, g_vb_pipe, g_opt, x->lk.nudges, y->lk.nudges, x->lk.jumps, y->lk.jumps, SC.l[0].on, SC.l[1].on, S->scans, S->scanning ? "+" : "", g_late_word, M.caught, M.mx[0], M.mx[1], M.mx[2], M.mx[3], M.load, M.why[0], M.why[1], M.why[2], M.why[3], S->zoom, rss_kb(), M.slow[0] ? M.slow : "-");
    if (M.skipped) say("%s", b);
    ns_stat_write(b);
    memset(&M, 0, sizeof M);
    M.t0 = now, M.cpu0 = cpu_s(), g_late_word = 0;
    for (int i = 0; i < 4; i++) L[i].lk.nudges = L[i].lk.jumps = 0;
}

/* start another copy in our place, with none of our files left open in it (the driver's stayed: five more at every change of
 * the program, seen on the deck 2026-12-26) */
/* Keep the same open-file description locked across both execs. */
static int page_fd = -1;
static void start(const char *path, char **argv)
{
    pr_stop(); /* never with a stock button held down */
    if (fl_end() < 0) say("flight recorder: could not be written");
    for (int fd = 3; fd < 1024; fd++) {
        if (fd == page_fd) continue;
        const int f = fcntl(fd, F_GETFD);
        if (f >= 0) fcntl(fd, F_SETFD, f | FD_CLOEXEC);
    }
    execv(path, argv);
}

/* a newer program for a test day, put there by our own user and by nobody else; never in a build for others (NS_RELEASE) */
#ifndef NS_RELEASE
static int trusted(const char *path, struct stat *st)
{
    return lstat(path, st) == 0 && S_ISREG(st->st_mode) && st->st_uid == geteuid() && !(st->st_mode & 022);
}
#endif
static int run_from_ram(char **argv)
{
#ifndef NS_RELEASE
    struct stat nx;
    if (!getenv("NS_NEXT_RUNS") && trusted(NS_NEXT, &nx) && (nx.st_mode & 0100)) {
        setenv("NS_NEXT_RUNS", "1", 1);
        start(NS_NEXT, argv);
    }
#endif
    char me[PATH_MAX];
    ssize_t n = readlink("/proc/self/exe", me, sizeof me - 1);
    if (n <= 0 || (size_t)n >= sizeof me - 1) return fail("cannot read my own path");
    me[n] = 0;
    if (!strncmp(me, "/dev/shm/", 9)) return 0;
    int in = open(me, O_RDONLY | O_CLOEXEC);
    unlink(NS_BIN);
    int out = open(NS_BIN, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0700);
    char buf[65536];
    ssize_t r = -1;
    if (in >= 0 && out >= 0)
        while ((r = read(in, buf, sizeof buf)) > 0)
        {
            const ssize_t w = write(out, buf, (size_t)r);
            if (w == r) continue;
            if (w >= 0) errno = ENOSPC; /* a part of it: no room for the rest */
            r = -1;
            break;
        }
    const int e = errno;
    if (in >= 0) close(in);
    if (out >= 0) close(out);
    if (r != 0) { unlink(NS_BIN); return fail("cannot copy myself to RAM: %s", strerror(e)); } /* a piece of it would only keep the RAM full */
    start(NS_BIN, argv);
    const int e2 = errno;
    unlink(NS_BIN);
    return fail("cannot start from RAM: %s", strerror(e2));
}

/* Loading is visible to the feeder even before the reader or the shelf
 * catches up. Cover the ID gap, predictions, pending promotions and the
 * last upload piece as well as a track step delayed by the scheduler. */
static int stutter_busy(int64_t now, int wave_upload, int64_t tracks)
{
    if (wave_upload || g_upload || tracks >= 2000000 || g_due || g_up >= 0 || browse_shows() || g_quit ||
        !__atomic_load_n(&S->visible, __ATOMIC_ACQUIRE)) return 1;
    for (int i = 0; i < 4; i++) {
        const uint64_t gate = ns_gate(S, i);
        const unsigned phase = gate & 255;
        const int64_t change = atomic_load(&g_t0[i]);
        /* The recorded file names arrived as late as +1.801 s. */
        if ((change && now - change < NO_ID_NS) || phase == ID_WAIT || phase == ID_ROW || phase == ID_COPY ||
            g_seen[i] != (gate ? (uint32_t)(gate >> 32) : generation(i)) || g_lane[i] == LD_WORDS || g_pend[i]) return 1;
    }
    return 0;
}

/* As when leaving WAVEFORM, forget the waiting picture and stamp.
 * Leave the last front visible throughout the pause and the redraw.
 * Never take control of a parent window placed by the core. */
static void reset_wave(ns_pace *p, pc_watch *w)
{
    if (Q.f) glDeleteSync(Q.f);
    Q.f = NULL;
    w->dropped = p->lastv;
    p->lastv = 0;
    g_remap = W.gl != W.w ? W.gl : None;
}
static void remap_wave(void)
{
    const Window w = g_remap;
    g_remap = None;
    if (w != W.gl || stutter_busy(now_ns(), 0, 0)) return;
    /* The replacement is ready. Adjacent requests on EGL's connection,
     * no raise, no round trip, no interval spent unmapped on purpose. */
    XUnmapWindow(W.d, w);
    XMapWindow(W.d, w);
}
#include "steer.h"
#include "welcome_x.h"
static void st_log(int64_t now) /* once in 10 s, only changes */
{
    static int64_t at, cpu;
    static int moves, leaves, looks;
    if (now - at < 10000000000LL) return;
    static uint32_t reported[4], fingers;
    const uint32_t fing = ns_u32(&S->touch.fingers[0]);
    if (fing != fingers) fingers = fing, say("fingers: %u landed, %u for the stock screen, %u for nobody", fing, ns_u32(&S->touch.fingers[1]), ns_u32(&S->touch.fingers[2]));
    for (int i = 0; i < 4; i++) {
        const uint32_t n = ns_u32(&S->load[i].faults);
        if (n != reported[i]) say("deck %d: %u failed LoadState/TrackID readings in total", i + 1, n), reported[i] = n;
    }
    const int m = st_moves, l = st_leaves, k = st_looks, t = st_tid;
    const int64_t c = t ? st_ran(t) : -1;
    if (m != moves && at) say("steering%s: %d moves, %d times off core 5, %d looks, %.1f ms of its own in %.0f s", st_old ? " (old way)" : "", m - moves, l - leaves, k - looks, (double)(c - cpu) * 1e-6, (double)(now - at) * 1e-9);
    at = now, moves = m, leaves = l, looks = k, cpu = c;
}
#ifndef NS_RELEASE
static void test_day(char **argv)
{
    static int64_t first = -1;
    struct stat st;
    int64_t m = trusted(NS_NEXT, &st) ? st.st_mtim.tv_sec * 1000000000LL + st.st_mtim.tv_nsec : 0;
    if (first < 0) first = m;
    if (m && m != first && (st.st_mode & 0100)) {
        say("a newer program: starting it");
        setenv("NS_NEXT_RUNS", "1", 1);
        st_finish();
        FILM(film_quiet());
        start(NS_NEXT, argv);
        _exit(2); /* the old press connection has already shut down */
    }
    FILE *f = fopen("/dev/shm/next-screen.opt", "r");
    int o = DEFAULT_OPT;
    if (f) { if (fscanf(f, "%d", &o) != 1) o = DEFAULT_OPT; fclose(f); }
#ifdef NS_STUTTER_TEST
    const unsigned raised = (unsigned)o & ~(unsigned)g_opt;
    if (raised & (1u << 27)) trial_swap = 1, say("stutter trial +14 ms before EGL");
    if (raised & (1u << 28)) trial_draw = 3, say("stutter trial +12 ms on three draws");
#endif
    if ((o ^ g_opt) >> 17 & 1) say("the decks' places: %s", o >> 17 & 1 ? "by the core, as before 0.12.5 (.opt 131072)" : "straight from the deck program again");
#if NS_WAVE_PHRASES
    if ((o ^ g_opt) & LEGACY_PHRASES_OPT)
        say("wave phrases on next load: %s",o & LEGACY_PHRASES_OPT ? "legacy" : "astra");
#endif
    g_opt = o; /* 131103: the decks' places by the core */
    if (((unsigned)o >> 20 & 7) != (nt_tone | nt_force << 2)) say("RGB: look %d%s", o >> 20 & 3, o >> 22 & 1 ? ", whatever the deck's setting" : "");
    { static const uint16_t K[4] = { NT_SOFT, 256, 184, 154 }; nt_soft = K[o >> 23 & 3]; static const uint16_t B[4] = { NT_SOFT, 256, 184, 154 }; nt_soft3 = B[o >> 25 & 3]; } /* + 8388608 k: the small RGB waves at 85 (as b.sr chose), 100, 72, 60 %; + 33554432 k: the small 3-Band and Blue ones likewise */
    nt_tone = (unsigned)o >> 20 & 3, nt_force = (unsigned)o >> 22 & 1; /* 31 + 1048576 k: the RGB wave's look k (nt_tones); + 4194304: RGB on every deck */
    __atomic_store_n(&br_trust, o >> 5 & 1, __ATOMIC_RELAXED); /* 63: Browse shows although a component is not known; the log says which */
    pr_opt(o >> 6 & 1, o >> 7 & 1);
    st_set(!(o >> 8 & 1), !(o >> 14 & 1)); /* 287: the drawing stays where the kernel puts it; 16415: the new steering, at home on core 5. Until it has been
                                            * measured on the deck the old one is the one in use: b.sr found the loads flawless with it, and in tests/test_steer.c the new one had more late pictures now and then */
    hr_opt((o >> 15 & 1 ? HR_PLAYS : 0) | (o >> 16 & 1 ? HR_THROUGH : 0)); /* 32799: a finger on a small wave counts on a playing deck only (a standing one is moved by it, as on the stock screen); 65567: it goes through our window by itself, as in 0.12.0 */
    const int fl = fl_opt(o >> 12 & 1);
    if (fl) say(fl == -2 ? "flight recorder: could not be written" : fl < 0 ? "flight recorder: no memory" : fl == 1 ? "flight recorder: on" : "flight recorder: saving");
    in_opt((o >> 11 & 1) | (o >> 6 & 1), !(o >> 9 & 1), o >> 10 & 1); /* 31: the stars only show; 543: a rating is written to the stick; 1567: it goes to CANCEL; 2079: as before the panel */
}

#endif
int main(int argc, char **argv)
{
    int rc;
    if (argc>=3 && !strncmp(argv[2],"logs=",5)) ns_log_adopt(argv[2]);
    if (chdir("/")) return 2;
    int fd = open(NS_SHM, O_RDWR | O_CLOEXEC | O_NOFOLLOW);
    struct stat sh;
    if (fd < 0) return 2;
    if (fstat(fd, &sh) || !S_ISREG(sh.st_mode) || sh.st_uid != geteuid() || sh.st_size < (off_t)sizeof *S) { close(fd); return 2; }
    struct stat held;
    enum { PAGE_FD = 198 };
    if (fd != PAGE_FD) {
        if (!fstat(PAGE_FD,&held)) {
            /* The owner replaced the page during exec. This instance
             * cannot adopt a new launcher's page or overwrite another fd. */
            if (held.st_dev != sh.st_dev || held.st_ino != sh.st_ino) return 2;
        } else if (errno != EBADF || dup2(fd,PAGE_FD) < 0) return 2;
        close(fd);
    }
    page_fd = PAGE_FD;
    if (fcntl(page_fd,F_SETFD,0) || flock(page_fd,LOCK_EX|LOCK_NB)) return 2;
    size_t mapped = sizeof *S;
#ifdef NS_FILM
    if (sh.st_size == sizeof(hi_shared)) mapped = sizeof(hi_shared);
#endif
    S = mmap(NULL, mapped, PROT_READ | PROT_WRITE, MAP_SHARED, page_fd, 0);
    if (S == MAP_FAILED || S->magic != NS_MAGIC || S->size != sizeof *S) return 2;
#ifdef NS_FILM
    film_inputs = mapped == sizeof(hi_shared) ? &((hi_shared *)S)->input : NULL;
    if (film_inputs) atomic_store(&film_inputs->active, 0);
#endif
    if ((rc = run_from_ram(argv))) return rc;
    ns_window_start(S);
    if (!XInitThreads()) return fail("cannot initialize Xlib threading");
#ifdef NS_RELEASE
    st_set(1,1);
    in_opt(0,0,0);
#endif
    for (int k = 1; k < NS_FACES; k++) ns_publish(S, k, 0);
    for (int k = 0; k < 4; k++) __atomic_store_n(&S->touch.cards[k], 0, __ATOMIC_RELEASE);
    __atomic_store_n(&S->touch.over, 0, __ATOMIC_RELEASE), __atomic_store_n(&S->touch.relay, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&S->touch.cover, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&S->touch.taps.out, __atomic_load_n(&S->touch.taps.in, __ATOMIC_ACQUIRE), __ATOMIC_RELEASE);
    __atomic_store_n(&S->touch.stock.out, __atomic_load_n(&S->touch.stock.in, __ATOMIC_ACQUIRE), __ATOMIC_RELEASE);
    __atomic_store_n(&S->thumbs.out, __atomic_load_n(&S->thumbs.in, __ATOMIC_ACQUIRE), __ATOMIC_RELEASE);
    for (int i = 0; i < 4; i++) {
        __atomic_store_n(&S->load[i].wave, UINT32_MAX, __ATOMIC_RELEASE);
        __atomic_store_n(&S->phrases[i].checked, 0, __ATOMIC_RELEASE);
    }
    __atomic_store_n(&S->touch.ready, 1, __ATOMIC_RELEASE);
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_sig;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    GE = &NS_GEO[ns_pic(S->whole, S->decks)], g_decks = S->decks;
    ns_look = S->look == 1; /* before the first picture and the first thread */
    setpriority(PRIO_PROCESS, 0, NICE); /* before the driver starts its threads: they take it over */
    say("nextscreen: window %dx%d, live %d", NS_W, GE->wh, GE->h);
#ifdef NS_STUTTER_TEST
    say("stutter trial ready");
#endif
    if ((rc = open_window(GE->wh))) return rc;
    int64_t offer_wave = now_ns() + 1000000000LL, offer_head = offer_wave;
    if ((rc = gl_init())) return rc;
    color_warm();
#ifdef NS_FILM
    if (S->whole) film_start(now_ns());
    if (film_on && film_inputs) film_listen(film_inputs);
    say("film recorder: %s", !film_on ? "unavailable" :
        film_inputs && atomic_load(&film_inputs->active) ? "ready with hands" : "picture only (check film mod)");
#endif
    if (vb_open(now_ns)) say("no panel clock: keeping time here");
    else say("panel clock: pipe %d", g_vb_pipe);
    pthread_t th;
    cd_atlas = ATLAS_BITS;
    pthread_t tc;
    g_cards_at = now_ns();
    static volatile int stop; /* the Browse screen is no reason to fail: without it the stock one shows */
    const br_host bh = { S, MEDIA, say, strip_deck, deck_name, &stop, W.w, S->whole ? &tp_strip : NULL };
    if (br_start(&bh)) say("browse: no threads");
    if (pthread_create(&th, NULL, reader, NULL)) return fail("no reader thread"); /* br_rdv now has its pid */
    const pr_host prh = { S, say, &stop, NULL };
    if (pr_start(&prh)) say("press: not in this program: no EJECT and KEY");
    const ms_host mh = { S, say, &stop, ejecting };
    if (ms_start(&mh)) return fail("no message thread");
    else view_fx = fxr_word, view_heard = listened;
    if (S->whole && pthread_create(&tc, NULL, cards_run, NULL)) return fail("no cards thread");
    const tp_host toph = { S, say, &stop, W.head, browse_shows, ms_banner };
    if (S->whole && tp_start(&toph)) say("strip: no thread: the stock header stays");
    const sg_host sgh = { S, say, &stop, W.w, (void (*)(void *, unsigned long, int, int, int, void *, int, int, int))W.shape };
    if (S->whole && sg_start(&sgh)) say("stage: no thread: the BEAT FX panel stays shut, GRID ADJUST is the stock one");
    const in_host inh = { S, say, info_deck, &stop };
    if (S->whole) { if (in_start(&inh)) say("info: no thread: the stock panel shows"); else in_ready(1); }
    __atomic_store_n(&S->state, NS_ST_RUNNING, __ATOMIC_RELEASE);
    if (st_start(S->br_pid)) say("no steering thread");
    M.t0 = now_ns(), M.cpu0 = cpu_s();
    uint64_t fx_kept = 0;
    int64_t prev = 0, next = 0;
#ifndef NS_RELEASE
    int64_t look = 0;
#endif
    int away = 0;
    double ph[4] = { 0 };
    static const double TYP[4] = { .2, 2.6, .3, .5 };
    ns_pace *const P = &g_pace;
    pc_watch watch_draw = { 0 };
    while (!g_quit) {
        /* the cards' thread counts too: its pictures can freeze as well */
        if (!S->whole || now_ns() - __atomic_load_n(&g_cards_at, __ATOMIC_RELAXED) < 150000000LL) __atomic_fetch_add(&S->alive, 1, __ATOMIC_RELAXED);
        /* one picture for each of the panel's, begun right after it took the last one; a little late for this one: shown a little late, not a whole frame later */
        const int fresh = watch_draw.rest != 0;
        if (fresh) {
            sleep_until(watch_draw.rest);
            watch_draw.rest = next = 0;
            P->told = P->slow = 0;
        }
        const int64_t was = now_ns();
        int64_t vt = fresh ? 0 : pc_late(P, was);
        const int caught = vt != 0;
        int clock = 0;
        if (vt) M.caught++;
        else if (g_vb_pipe >= 0) {
            clock = 1;
            if (vb_wait1(g_vb_pipe, &vt)) g_vb_pipe = -1, clock = 0, say("the panel's clock stopped: keeping time here");
        } else {
            int64_t c = now_ns();
            if (next < c - FRAME_NS || next > c + FRAME_NS) next = c;
            next += FRAME_NS;
            struct timespec ts = { next / 1000000000LL, next % 1000000000LL };
            while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) == EINTR && !g_quit) {}
        }
        int64_t t = now_ns();
        /* the panel's own time stamp, not the moment this thread woke: a late start must not bend the movement */
        if (!vt || clock) vt = pc_stamp(P, vt, was, t, clock);
        int frames = watch_draw.dropped ? pc_resume_frames(&watch_draw, P, vt) : pc_frames(P, vt);
        if (P->slow) {
            M.skipped += P->slow;
            int w = 0;
            for (int i = 1; i < 4; i++) if (ph[i] - TYP[i] > ph[w] - TYP[w]) w = i;
            M.why[w]++;
            snprintf(M.slow, sizeof M.slow, "%.1f+%.1f+%.1f+%.1f", ph[0], ph[1], ph[2], ph[3]);
        }
#ifndef NS_RELEASE
        if (t - look > 500000000LL) look = t, test_day(argv);
#endif
        if (t - __atomic_load_n(&S->beat_ns, __ATOMIC_ACQUIRE) > 3000000000LL) { say("the mod is gone: ending"); break; }
        events(t);
        ns_window_offer(S, W.d, W.w, NS_WIN_WAVE, t, &offer_wave);
        ns_window_offer(S, W.d, W.head, NS_WIN_INFO, t, &offer_head);
        if (!ns_window_draw(S)) {
            if (welcome_child || __atomic_load_n(&S->welcome_up,__ATOMIC_ACQUIRE)) welcome_hide();
            stem_windows(0,0);
            if (prev) bl_note(BL_HIDE, 0, t, 0);
            ns_publish(S, NS_GL, 0), g_gl_job = 0;
            prev = 0, P->lastv = 0, g_remap = None;
            pc_break(&watch_draw);
            if (Q.f) glDeleteSync(Q.f), Q.f = NULL;
            for (int i = 0; i < 4; i++) {
                changes(i);
                /* Play, CUE and loop wraps can all happen between two
                 * visits to WAVEFORM. No picture or upload is needed. */
                if (g_seen[i] && g_lane[i] != LD_EMPTY && (!T[i] || T[i]->stream_ms || T[i]->phrase_picture || !T[i]->nruns) &&
                    !ns_uncertain(S, i) && g_seen[i] == generation(i)) {
                    lane_input(i, t);
                    view_play(&L[i], vt + VIEW_AHEAD_NS);
                }
            }
            load_commit(), presented(t), taps(0), controls(0, SC.shown), g_over_job = 0, card_away();
            N.s = (in_slide){ IN_SHUT, IN_W, 0 }, N.since = 0, in_moves(0);
            F.s = sg_want() && F.shown >= 0 ? (sg_slide){ IN_THERE, 0, 0 } : (sg_slide){ IN_SHUT, SG_AWAY, 0 }, sg_moves(0); /* open before, open again with the first picture */
            FILM(film_swap(vt, pc_period(P), 0, browse_shows()));
            away = 1;
            usleep(20000);
            /* The hidden loop sleeps through a panel tick. Sample BROWSE's
             * independent painter there too, without waking or drawing. */
            FILM(if (now_ns() >= vt + pc_period(P) + 2000000)
                     film_swap(vt + pc_period(P), pc_period(P), 0, browse_shows()));
            continue;
        }
        if (away) away = 0, sg_wake();
        st_begin();
        const int word = g_late_word;
        const int hand = !(g_opt & 262144);
        P->late = hand ? HAND_LATE_NS : 0;
        if (hand) { /* the turn of the X server and the panel is over by then (pace.h) */
            const int64_t due = vt + HAND_NS;
            const struct timespec ts = { due / 1000000000LL, due % 1000000000LL };
            if (now_ns() < due) while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) == EINTR && !g_quit) {}
        }
        const int64_t call = now_ns();
#ifdef NS_FILM
        const int film_sent = Q.f != NULL;
#endif
        gl_swap(); /* the last picture, whole by now */
        FILM(if (film_sent && !g_quit) film_swap(vt, pc_period(P), 1, browse_shows() && !film_hand));
        /* PREPARE and the optional welcome use the same post-swap
         * branch. Never certify a first turn with no submitted frame. */
        if (ns_window_claimed(S,NS_WIN_PREPARE|NS_WIN_WELCOME) && G.done>=call) {
            ns_window_presented(S,W.d,cards_applied);
            if (ns_window_claimed(S,NS_WIN_WELCOME) && welcome_step(vt + pc_period(P))) {
                prev=next=P->lastv=0;
                pc_break(&watch_draw);
                continue;
            }
        }
        int64_t sw = now_ns();
        const int heal = healing();
        const int64_t cpu0 = heal ? draw_cpu_ns() : -1;
        g_upload = 0;
        relayout();
        const int wave_upload = take_tracks();
        const int64_t ready = now_ns();
        const double load = (double)(ready - sw) * 1e-6; /* the longest of the second is in the stat line */
        if (load > M.load) M.load = load;
        const int64_t begun = vt;
        const int more = pc_more(P, &vt, ready); /* the swap stood for so long: this picture will be seen later than its turn was */
        frames += more, M.skipped += more;
        for (int i = 0; i < 4; i++) lane_input(i, t);
        load_step(now_ns());
        for (int i = 0; S->whole && i < 4; i++) moved_grid(i, t);
        /* Latch once for paint, controls, messages and the touch certificate. */
        __atomic_store_n(&S->straight, ms_numeric(), __ATOMIC_RELEASE);
        view_build(L, S, P->period, frames, vt + VIEW_AHEAD_NS, &fx_kept, &SC);
        const int64_t viewed = now_ns();
        frame_nudge(vt + VIEW_AHEAD_NS);
        for (int i = 0; i < GE->lanes; i++) { /* a track on its way: the lane says what the card says */
            sc_lane *l = &SC.l[i];
            const int w = g_lane[l->deck];
            if (w == LD_LIVE) continue;
            const int64_t since = t - atomic_load(&g_t0[l->deck]);
            l->wait = w == LD_EMPTY ? 0 : w, l->wait_ms = since > 0 && since < 3600000000000LL ? (int)(since / 1000000) : 0;
        }
        for (int i = 0; i < GE->lanes; i++) { const int d = SC.l[i].deck; SC.l[i].lines = S->whole && d == sg_lines() && T[d] ? 1 + (T[d]->td.moved != 0) : 0; }
        view_labels(S,t,&SC);
        taps(1);
        controls(1, SC.shown);
        for (int i = 0; i < GE->lanes; i++) controls_in(&SC.l[i]);
        /* Queue the matching pixels before opening a new strip hole. */
        stem_windows(1,SC.fx_hole);
        const int dx = panel_step(vt, pc_period(P), g_up >= 0);
        const int fdx = fx_step(vt, pc_period(P), wave_upload);
        SC.fx_x = fdx < SG_AWAY && F.shown >= 0 ? SG_X + fdx : 0;
        uint32_t verified[4];
        for (int i=0;i<4;i++) verified[i]=confirmed_source(i,ns_gate(S,i)) ? g_seen[i] : 0;
        stem_lanes(&SC,S,verified,now_ns(),vt,pc_period(P));
        gl_draw(&SC);
        g_fdx = fdx, g_dx = dx;
        fx_draw(fdx), panel_draw(dx), card_draw();
#ifdef NS_STUTTER_TEST
        if (trial_draw) trial_draw--, sleep_until(now_ns() + 12000000);
#endif
        { /* what a finger finds in this frame. INFO: also which picture of it (inrun.c) */
            static uint32_t serial, box, info;
            static int box_x;
            const int in = N.s.ph == IN_THERE, fx = F.s.ph == IN_THERE;
            const unsigned what = ns_layout_for(S, g_decks, UI.s.shown[0], UI.s.shown[1]) | (UI.s.panel ? NS_PANEL : 0) | (UI.open ? NS_CTL : 0) | (K.up ? NS_BOX : 0) | (in ? NS_INFO : 0) | (fx ? NS_FX : 0) |
                (in_slide_moves(&N.s) || F.s.ph == IN_COMES || F.s.ph == IN_GOES ? NS_SLIDE : 0);
            const uint32_t version = in ? N.version[N.shown] : 0;
            const uint64_t id = ns_picture(NS_GL, serial, what | (in ? version & 32767 : fx ? F.buttons : 0) << 13);
            g_gl_job = g_gl_job && ns_same(g_gl_job, id) && box == K.on && box_x == K.x && info == version ? id : ns_picture(NS_GL, ++serial, (unsigned)(id >> 4) & 0xfffffff);
            box = K.on, box_x = K.x, info = version, g_over_job = K.up;
        }
        int64_t w = now_ns();
        const int64_t cpu = cpu0 < 0 ? -1 : draw_cpu_ns() - cpu0;
        M.work += w - sw;
        gl_send();
        st_end(begun + pc_period(P));
        int64_t n = now_ns();
        M.gpu += now_ns() - w;
        fl_rec *fr = &fl_recent[fl_count % FL_RECENT];
        if (heal || FL.r) {
            const int64_t at[FL_STEPS] = { was, t, call, sw, ready, viewed, w, n };
            fr->vt = vt, fr->period = P->period, fr->n = S->frames, fr->frames = (uint8_t)frames, fr->told = (uint8_t)P->told, fr->late_word = (uint8_t)(g_late_word != word), fr->opt = (uint8_t)g_opt;
            for (int i = 0; i < FL_STEPS; i++) fr->at[i] = (int32_t)(at[i] - vt > 2000000000 ? 2000000000 : at[i] - vt < -2000000000 ? -2000000000 : at[i] - vt);
            fl_times(fr, caught, g_egl_ns - call, cpu, g_clear_ns);
            fl_lanes(fr, S, L, &SC), fl_keep();
        }
        const int busy = !heal || stutter_busy(n, wave_upload, ready - sw);
        if (busy) g_remap = None;
        const int remedy = heal ? pc_stuck(&watch_draw, P, n, sw, w - sw, cpu, busy) : PC_OK;
        if (remedy) {
            char irq[256];
            irq_report(irq, sizeof irq, now_ns());
            if (remedy == PC_REMAP) reset_wave(P, &watch_draw);
            const int bad = fl_dump(); /* within the rest, on tmpfs */
            say("stutter %s up %.3f frame %u: 3 draws in %.1f ms mean %.2f peak %.2f cpu %.2f last clear %.2f swap %.2f caught %d late %d fly %s X acks pending %u %s",
                remedy == PC_DRAIN ? "drain" : g_remap ? "remap" : "reset", n * 1e-9, fr->n,
                (n - watch_draw.first) * 1e-6, watch_draw.draw * 1e-6 / 3,
                watch_draw.peak * 1e-6, watch_draw.cpu * 1e-6 / 3, g_clear_ns * 1e-6, (sw - call) * 1e-6,
                caught, fr->late_word, bad ? "failed" : FL_STALL_FILE, A.sent - A.back, irq);
        }
        if (prev) {
            int64_t v = n - prev;
            if (M.n < NSAMP) M.v[M.n++] = v;
            if (v > M.max) M.max = v;
            if (v > FRAME_NS * 3 / 2) M.late++;
            if (v > FRAME_NS * 3) M.vlate++;
        }
        ph[0] = (double)(t - begun) * 1e-6, ph[1] = (double)(w - sw) * 1e-6, ph[2] = (double)(n - w) * 1e-6, ph[3] = (double)(sw - call) * 1e-6;
        for (int i = 0; i < 4; i++) if (ph[i] > M.mx[i]) M.mx[i] = ph[i];
        prev = n;
        M.frames++;
        stat_out(n);
        st_log(n);
    }
    FILM(film_quiet(); film_stop());
    st_finish();
    pr_stop();
    if (fl_end() < 0) say("flight recorder: could not be written");
    __atomic_store_n(&stop, 1, __ATOMIC_RELAXED);
    unlink(NS_BIN);
    return 0;
}
