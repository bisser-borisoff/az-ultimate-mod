/* SPDX-License-Identifier: GPL-3.0-only */
#define _GNU_SOURCE
#include "film.h"
#include "brrun.h"
#include "window_x.h"
#include "utf8.h"
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/XShm.h>
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ipc.h>
#include <sys/resource.h>
#include <sys/shm.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <time.h>
#include <unistd.h>
#include "anlz.h"
#include "area.h"
#include "brgate.h"
#include "topjoin.h"
#include "innerrun.h"
#include "brmarks.h"
#include "mttouch.h"
#include "brvals.h"
#include "brstem.h"
#include "ear.h"
#include "fingers.h"
#include "insm.h"
#include "msgrun.h"
#include "press.h"
#include "pdb.h"
#include "usbport.h"

static br_host H0st;
#define S (H0st.S)
#define say (H0st.say)
static int64_t now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000LL + t.tv_nsec; }

/* ---- the only way into the deck program: a copy of its bytes. It is not stopped, not attached to, not written to ---- */
static __thread int g_err;
static __thread unsigned long g_reads;
int br_rd(uint64_t a, void *out, size_t n)
{
    struct iovec l = { out, n }, r = { (void *)(uintptr_t)a, n };
    const int pid = __atomic_load_n(&S->br_pid, __ATOMIC_RELAXED);
    g_reads++;
    if (pid <= 1) return 0;
    if (process_vm_readv(pid, &l, 1, &r, 1, 0) == (ssize_t)n) return 1;
    g_err = errno;
    return 0;
}

/* many places in one call: a list is some 130 texts, a wave 64 lines */
int br_rdv(const br_vec *v, int n)
{
    struct iovec l[BR_VECS], r[BR_VECS];
    const int pid = __atomic_load_n(&S->br_pid, __ATOMIC_RELAXED);
    g_reads++;
    if (pid <= 1 || n < 1 || n > BR_VECS) return 0;
    for (int i = 0; i < n; i++) l[i] = (struct iovec){ v[i].to, v[i].n }, r[i] = (struct iovec){ (void *)(uintptr_t)v[i].at, v[i].n };
    ssize_t got = process_vm_readv(pid, l, (unsigned long)n, r, (unsigned long)n, 0);
    if (got < 0) { g_err = errno; return 0; }
    int k = 0;
    while (k < n && got >= (ssize_t)v[k].n) got -= (ssize_t)v[k++].n;
    if (k < n) g_err = EFAULT;
    return k;
}

/* The page walk has one contiguous destination and at most IOV_MAX
 * remote spans. Keep this separate from BR_VECS (also a wave sample cap). */
int br_batch(const br_vec *v, int n)
{
    static __thread struct iovec remote[BR_BATCH];
    const int pid = __atomic_load_n(&S->br_pid, __ATOMIC_RELAXED);
    if (pid <= 1 || n < 1 || n > BR_BATCH) return 0;
    struct iovec local = { v[0].to, 0 };
    for (int i = 0; i < n; i++) {
        remote[i] = (struct iovec){ (void *)(uintptr_t)v[i].at, v[i].n };
        local.iov_len += v[i].n;
    }
    g_reads++;
    const ssize_t got = process_vm_readv(pid, &local, 1, remote, (unsigned long)n, 0);
    if (got == (ssize_t)local.iov_len) return 1;
    g_err = got < 0 ? errno : EFAULT;
    return 0;
}
#if BR_SOURCE
static pthread_mutex_t mark_mu = PTHREAD_MUTEX_INITIALIZER;
static br_mark_cache marks;
/* Whichever comes first, SOURCE or a streamed load, makes the one read. */
static const uint32_t *shared_mark(int pid, int service, br_marks *page)
{
    pthread_mutex_lock(&mark_mu);
    br_marks_load(&marks, pid);
    if (page) *page = marks.art;
    const int k = service - CD_APPLE;
    const uint32_t *p = (unsigned)k < 4 && (marks.art.mask >> k & 1) ? marks.art.px[k] : NULL;
    pthread_mutex_unlock(&mark_mu);
    return p;
}
#endif
const uint32_t *br_deck_mark(int service)
{
#if BR_SOURCE
    return shared_mark(__atomic_load_n(&S->br_pid, __ATOMIC_ACQUIRE), service, NULL);
#else
    (void)service;
    return NULL;
#endif
}

/* ---- what the reader hands over ---- */
#define NPIC 64
/* Whose something read from a stick is. The id alone does not say it: on every stick they begin at 1. Nor does the deck's number for the stick with it: another one in the same port can get the
 * same number (emulator, 2026-12-27). So the title too, and gen, which goes up when the library's file is gone or another one: then all that was read by it is thrown away */
typedef struct { uint64_t media, title; uint32_t id, gen; } who;
static int same_track(const who *a, const who *b) { return a->id && a->id == b->id && a->title == b->title && a->media == b->media; } /* enough for what is EP147's own: it does not go with our library */
static int same(const who *a, const who *b) { return same_track(a, b) && a->gen == b->gen; }
typedef struct { uint64_t at; who w; uint32_t n, used; } slot; /* n: a number of its own, 0 empty */
static struct {
    pthread_mutex_t mu;
    pthread_cond_t go;
    int ok;                       /* m is a view of ours, as it is now */
    int hand;                     /* not ok, for our WAVEFORM takes over */
    int gap;                      /* the reader has no current list for a finger */
    int64_t source_until;         /* absolute painter cutoff, CLOCK_MONOTONIC ns */
    uint32_t turn;                /* up with every change of the above */
    _Atomic uint32_t painted;     /* last turn through XSync */
    br_model m;
    int8_t wave[2][BR_ROWS], art[2][BR_ROWS]; /* each row's place in the pictures, -1 none */
    slot ws[NPIC], as[NPIC];
    uint8_t w[NPIC][BR_WAVE][3];
    nt_raster color[NPIC]; int rgb[NPIC];
    uint32_t a[NPIC][BR_ART * BR_ART];
    /* the library's */
    uint64_t lib_media; pdb_track *lib; int nlib; uint32_t lib_n; char root[300];
    pdb_tags *tags;
    pdb_store *store;             /* its fields, for the columns that show one */
    br_model need; uint32_t need_n; /* the reader's: a view that waits for that library; up with each */
    int usb;                      /* the port that stick is in, 0 not known */
    br_big big;                   /* the last finger preview's track */
    br_big whole; who none;       /* INFO's: the chosen track, once the knob rests; the last one that has no analysis here */
    who big_of, whole_of;         /* whose they are */
    uint32_t gen;                 /* the library's, see who */
    struct { uint64_t at; who w; uint32_t n; uint32_t px[BR_COVER * BR_COVER]; } cov; /* its cover, by EP147's own picture of it */
    br_pop pop;                   /* the big letter while the knob jumps */
    mc_pic msg;                   /* a message of the stock program as our card */
    br_keys keys;                 /* SEARCH's keyboard as it is this moment, whatever the list does */
    int held;                     /* the button of a small window that a finger is on, or that is being pressed (BT_*) */
} Q = { .mu = PTHREAD_MUTEX_INITIALIZER };
static _Atomic int64_t g_seen;    /* when the reader last found the screen as it told */
static uint32_t g_num;            /* the reader's: the pictures' numbers */
static struct { _Atomic int64_t read_ns; _Atomic int reads, looks; _Atomic unsigned long calls; int64_t paint_ns, draw_ns, stood_ns; int paints; } T; /* the longest and how many since the last word about them: the reader's, the painter's */

static who whose(uint64_t media, uint32_t id, const char *title) { return (who){ media, anlz_hash(title, strlen(title)), id, __atomic_load_n(&Q.gen, __ATOMIC_ACQUIRE) }; }
/* the picture at an address of the deck program for a track: its slot, -1 not there. Under no lock: only this thread writes the slots. fetch 0: only one that is here already */
static int pic(slot *s, int art, uint64_t at, who id, uint32_t turn, int fetch)
{
    int old = 0;
    if (!at) return -1;
    for (int i = 0; i < NPIC; i++) {
        if (s[i].n && s[i].at == at && s[i].w.id == id.id && s[i].w.title == id.title && s[i].w.media == id.media && s[i].w.gen == id.gen) { s[i].used = turn; return i; }
        if (!s[i].n || (s[old].n && s[i].used < s[old].used)) old = i;
    }
    if (!fetch || (s[old].n && s[old].used == turn)) return -1; /* all of them are on the screen now */
    static uint8_t w[BR_WAVE][3];
    static uint32_t a[BR_ART * BR_ART];
    static nt_raster color;
    const int format = art ? br_art(at, a) : br_wave_read(at, w, &color);
    if (!format) return -1;
    pthread_mutex_lock(&Q.mu);
    if (art) memcpy(Q.a[old], a, sizeof a);
    else {
        Q.rgb[old] = format == 2;
        if (Q.rgb[old]) Q.color[old] = color;
        else memcpy(Q.w[old], w, sizeof w);
    }
    s[old] = (slot){ at, id, ++g_num ? g_num : ++g_num, turn };
    pthread_mutex_unlock(&Q.mu);
    return old;
}
static void pictures(const br_model *m, int8_t wave[2][BR_ROWS], int8_t art[2][BR_ROWS], int fetch)
{
    static uint32_t turn;
    turn++;
    memset(wave, -1, 2 * BR_ROWS), memset(art, -1, 2 * BR_ROWS);
    int prev = 0, cover = 0;
    for (int i = 0; i < m->ncol; i++) cover |= m->col[i].id == BC_ART && !m->col[i].name[0], prev |= m->col[i].id == BC_PREVIEW;
    for (int p = 0; p < 2; p++) {
        const br_list *l = &m->l[p];
        if (!l->tracks || (m->view == BV_LIST ? p : m->view != BV_PANES)) continue;
        const int service = cd_service((m->media >> 32) & 31);
        const int top = service ? br_list_top(m, p) : l->top, end = service ? br_list_height(m) : BR_ROWSH;
        for (int i = 0; i < l->n; i++) {
            const int rh = br_rowh(m), y = (l->first + i) * rh - top;
            if (y <= -rh || y >= end) continue; /* only what is on the screen */
            if (!(m->view == BV_LIST && prev) && !(m->view == BV_PANES || cover)) continue;
            const who w = whose(m->media, l->row[i].id, l->row[i].title);
            if (m->view == BV_LIST && prev) wave[p][i] = (int8_t)pic(Q.ws, 0, l->row[i].wave, w, turn, fetch);
            if (m->view == BV_PANES || cover) art[p][i] = (int8_t)pic(Q.as, 1, l->row[i].art, w, turn, fetch);
        }
    }
}
/* a journal of every change between ours and the stock screen, with how long the last one stood: for the flashes b.sr saw (2026-12-27) */
static char g_why[96], g_bare_why[96]; /* what kept the stock screen up when a view of ours was opened, and since when, ms */
static int64_t g_bare;
static int g_opens;
static void journal(int ok)
{
    static int is = -1, lines;
    static int64_t at;
    if (ok == is) return;
    const int64_t t = now_ns();
    if (lines++ < 400 || (!ok && !strncmp(g_why,"5 s without",11))) {
        if (ok) say("browse: %.2f ours, the stock screen stood %.0f ms", (double)t * 1e-9, is < 0 ? 0. : (double)(t - at) * 1e-6);
        else say("browse: %.2f stock after %.0f ms of ours: %s", (double)t * 1e-9, is < 0 ? 0. : (double)(t - at) * 1e-6, g_why);
    }
    is = ok, at = t;
}
/* ok 1: current picture; 2: ground only; 0: nothing of ours; -1: our WAVEFORM takes over */
static void tell(int ok, const br_model *m, const int8_t wave[2][BR_ROWS], const int8_t art[2][BR_ROWS])
{
    journal(ok > 0);
    pthread_mutex_lock(&Q.mu);
    Q.ok = ok > 0, Q.hand = ok < 0, Q.turn++;
    Q.gap = ok != 1;
    Q.source_until = 0;
    if (ok > 0) Q.m = *m;
    if (ok == 1) memcpy(Q.wave, wave, sizeof Q.wave), memcpy(Q.art, art, sizeof Q.art);
    pthread_cond_signal(&Q.go);
    pthread_mutex_unlock(&Q.mu);
}
/* A bridge keeps pixels, never the old list's permission to press.
 * During a results change keys_look can still prove the keyboard. */
static void block_until(int keys_live,int64_t until)
{
    const uint8_t block = NS_BLOCK_LIST | (keys_live ? 0 : NS_BLOCK_KEYS) | (until ? NS_BLOCK_ALL : 0);
    pthread_mutex_lock(&Q.mu);
    Q.gap = 1;
    __atomic_fetch_or(&S->br_block, block, __ATOMIC_RELEASE);
    if (until && Q.ok && !Q.source_until) {
        /* Reserve one normal SOURCE poll for scheduling and XSync. */
        Q.source_until=(until-8)*1000000LL;
        pthread_cond_signal(&Q.go);
    }
    pthread_mutex_unlock(&Q.mu);
}
static void block_list(int keys_live) { block_until(keys_live,0); }
/* Only the synchronized replacement may reopen touch. The reader
 * may have revoked it again while X was drawing. */
static void resume_list(uint32_t turn)
{
    pthread_mutex_lock(&Q.mu);
    if (!Q.gap && Q.turn == turn) __atomic_store_n(&S->br_block, 0, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&Q.mu);
}
/* Only the fields backed by export.pdb can require a library load. 0: not every row's can be established (yet): the view waits for the library, which is asked for */
static int values(br_model *m, char *why)
{
    if (!bv_wanted(m)) return 1;
    pthread_mutex_lock(&Q.mu);
    const int ok = bv_fill(m, Q.store && Q.lib_media == m->media ? Q.store : NULL, why);
    if (!ok) Q.need = *m, Q.need_n++;
    pthread_mutex_unlock(&Q.mu);
    if (ok) bv_cached(m, S->br_values);
    return ok;
}
/* why the stock screen stays: once for each reason, not for each look */
static void why_not(const char *why)
{
    static char said[8][96];
    static int n, lines;
    for (int i = 0; i < 8; i++) if (!strcmp(said[i], why)) return;
    snprintf(said[n++ % 8], sizeof said[0], "%s", why);
    if (lines++ < 200) say("browse: the stock screen: %s", why);
}
/* the letter's picture, new with each mark; 0 = it cannot be had */
static int letter(const br_model *m)
{
    static uint32_t px[BR_POP * BR_POP], n;
    static int64_t at;
    static uint32_t mark;
    if (!m->pop.on) { if (Q.pop.n) { pthread_mutex_lock(&Q.mu); Q.pop.n = 0; pthread_mutex_unlock(&Q.mu); } return 1; }
    const int64_t t = now_ns();
    if (Q.pop.n && mark == m->pop.mark && t - at < 100000000LL) return 1;
    if (!br_letter(m->pop.img, px)) return 0;
    at = t, mark = m->pop.mark;
    if (Q.pop.n && !memcmp(Q.pop.px, px, sizeof px) && Q.pop.x == m->pop.x && Q.pop.y == m->pop.y) return 1;
    pthread_mutex_lock(&Q.mu);
    memcpy(Q.pop.px, px, sizeof px), Q.pop.x = m->pop.x, Q.pop.y = m->pop.y, Q.pop.n = ++n ? n : ++n;
    pthread_mutex_unlock(&Q.mu);
    return 1;
}
/* INFO: the chosen track's cover, once for each picture of it */
static void cover(const br_model *m)
{
    static uint32_t px[BR_COVER * BR_COVER], n;
    const br_info *f = &m->info;
    if (!f->on || !f->have || !f->cover) return;
    const who w = whose(m->media, f->id, f->title);
    if ((Q.cov.n && Q.cov.at == f->cover && same_track(&Q.cov.w, &w)) || !br_cover(f->cover, px)) return;
    pthread_mutex_lock(&Q.mu);
    memcpy(Q.cov.px, px, sizeof px), Q.cov.at = f->cover, Q.cov.w = w, Q.cov.n = ++n ? n : ++n;
    pthread_mutex_unlock(&Q.mu);
}
/* a message box over the list: our card of it. 1 there is none, or it is drawn; 0 the stock screen has to show it; -1 not sure */
static int message(const br_model *m)
{
    static mc_pic p;
    static uint32_t n, sum;
    if (!m->box) { sum = 0; return 1; }
    if (m->box_sum == sum) return 1;
    const int r = ms_card_of(m->box, m->box_sum, &p);
    if (r <= 0) return r;
    p.n = ++n ? n : ++n, sum = m->box_sum;
    pthread_mutex_lock(&Q.mu), Q.msg = p, pthread_mutex_unlock(&Q.mu);
    say("browse: a message as our card");
    return 1;
}
/* ---- a finger on a small window over the list (brwin.h): the mod keeps it from the stock program, the button acts when it lifts, as the stock ones do, and the engine presses the stock one ---- */
/* The painter owns this copy. The two other readers only borrow it for a
 * comparison, never across a read of EP147 or a call to X. */
static pthread_mutex_t g_offer_mu = PTHREAD_MUTEX_INITIALIZER;
static br_model g_offer;
static _Atomic unsigned g_mt_epoch; /* the reader revokes even across a short NOTYET */
static _Atomic int g_mt_ok;
static unsigned g_mt_seen, g_mt_lib;
static int tag_page(const br_model *m) { return m->view == BV_FILTER && m->f.page && !m->box && !m->win.kind && !m->pop.on; }
static int same_page(const br_model *a, const br_model *b)
{
    return tag_page(a) && tag_page(b) && a->media == b->media && mt_catalog(&a->f.mytag, &b->f.mytag);
}
static struct { int is; int64_t since; } g_said[4]; /* Select Deck: what each deck's button says on the screen (BD_*) */
int br_offers(uint64_t id, const br_model *m)
{
    if (ns_kind(id) != NS_LIST || !ns_current(S, id)) return 0;
    pthread_mutex_lock(&g_offer_mu);
    const int ok = ns_current(S, id) && (
#if BR_INNER
        ns_has(id,NS_LIST_INNER) ? ns_inner_ready(S,id,now_ns()) && br_inner_same(&g_offer,m) :
#endif
        ns_has(id, NS_LIST_TAGS) ?
        atomic_load(&g_mt_ok) && g_mt_seen == atomic_load(&g_mt_epoch) && g_mt_lib == __atomic_load_n(&Q.lib_n, __ATOMIC_ACQUIRE) &&
        now_ns() - atomic_load(&g_seen) < 90000000LL && same_page(&g_offer, m) : bw_same(&g_offer, m));
    pthread_mutex_unlock(&g_offer_mu);
    return ok;
}

#if BR_SOURCE
/* The worker borrows a copy of the validated plan. Discovery is never
 * part of the freshness interval. The lock protects only the copy. */
static br_page_cache src_plan;
static uint32_t src_serial;
int br_src_look(uint64_t id, br_model *m)
{
    if (!ns_inner_ready(S,id,now_ns())) return 0;
    pthread_mutex_lock(&g_offer_mu);
    br_page_cache p=src_plan;
    int match=src_serial==(id>>32) && g_offer.view==BV_SOURCE;
    pthread_mutex_unlock(&g_offer_mu);
    if (!match || p.building || !p.n) return 0;
    m->view=BV_SOURCE;
    return br_source_read(&p,&m->source)==BR_GOOD && !m->source.message && !m->source.chooser && br_offers(id,m);
}
#endif
/* INFO's wave over the list, for a finger (ear.h). The painter offers it once it is seen and takes it back before anything else is drawn there; what ends it sooner than the next picture,
 * the reader's newest word says. Under g_offer_mu */
#define EAR_STALE_NS 90000000LL /* the reader looks 60 times a second: silent for so long, and a finger that listens is let go */
static br_ear_t g_ear_at;
int br_ear(br_ear_t *e)
{
    pthread_mutex_lock(&g_offer_mu);
    *e = g_ear_at;
    pthread_mutex_unlock(&g_offer_mu);
    if (!e->id) return 0;
    pthread_mutex_lock(&Q.mu);
    const br_model *m = &Q.m;
    const int ok = Q.ok && !Q.gap && now_ns() - atomic_load(&g_seen) < EAR_STALE_NS && m->view == BV_LIST && !m->search && m->info.on && m->info.id == e->id && m->media == e->media && !m->box && !m->win.kind;
    pthread_mutex_unlock(&Q.mu);
    return ok;
}
/* id 0: none. The same one stays as it was */
static void ear_offer(uint64_t media, uint32_t id)
{
    static uint32_t n; /* the painter's alone */
    pthread_mutex_lock(&g_offer_mu);
    if (!id) g_ear_at.id = 0;
    else if (g_ear_at.id != id || g_ear_at.media != media) g_ear_at = (br_ear_t){ media, id, ++n, now_ns() };
    pthread_mutex_unlock(&g_offer_mu);
}
static void show_held(int b)
{
    if (Q.held == b) return; /* only this thread writes it */
    pthread_mutex_lock(&Q.mu), Q.held = b, pthread_cond_signal(&Q.go), pthread_mutex_unlock(&Q.mu);
}
static void window_finger(const br_model *m, int ok) /* each look of the reader; ok: m is what the screen shows */
{
    static int had = -1, on, down;    /* the landing seen last; the button it landed on, 0 none; it still lies there */
    static uint32_t which, asked;     /* the window it landed on; the request at work, 0 none */
    static int pressing, deck;        /* deck: what its button said when it was touched */
    static uint64_t id;
    static uint32_t plays;            /* that deck's play[], as its button said it at the landing */
    static int64_t good, landed;
    if (asked) {
        pr_req r;
        pr_get(NULL, &r);
        if (r.n != asked || r.state != PR_WORKING) asked = 0, pressing = 0;
    }
    const fg_now f = fg_get(S);
    const int64_t t = now_ns();
    if (!ok) { if (t - good > 300000000LL) on = 0; show_held(pressing); return; } /* a look that failed says nothing of the window; the finger is looked at with the next good one */
    if (t - good > 300000000LL) on = 0;
    good = t;
    const uint32_t is = bw_which(&m->win);
    if (had < 0) { had = f.n; return; } /* one from before our time */
    if (f.n != had) { /* another one landed; where, its first word says */
        const ns_contact c = ns_landing(S);
        const fg_now l = fg_of(c.word);
        if (!c.word || l.n != f.n) return;
        id = c.id, landed = c.at;
        had = f.n, on = 0, down = 1, which = is;
        if (is && !m->box && br_offers(id, m) && ns_win_takes(bw_takes(&m->win), l.y)) on = bw_hit(&m->win, l.x, l.y);
        const int d = on >= BT_DECK && on < BT_DECK + 4 ? on - BT_DECK : -1;
        deck = d < 0 ? 0 : bw_deck(&m->win, d);
        if (d >= 0) { /* the button said just this when it was touched, and the deck has not started or stopped since, not even both */
            pthread_mutex_lock(&g_offer_mu);
            if (g_said[d].is != deck || g_said[d].since > c.at) on = 0;
            pthread_mutex_unlock(&g_offer_mu);
            plays = ns_u32(&S->touch.play[d]);
            if (__atomic_load_n(&S->touch.play_at[d], __ATOMIC_ACQUIRE) > c.at) on = 0;
        }
    }
    if (on >= BT_DECK && on < BT_DECK + 4 && deck != bw_deck(&m->win, on - BT_DECK)) on = 0; /* the deck starts under the finger: that is not what was touched */
    if (on && (!ns_live_contact(S,landed) || !br_offers(id, m))) on = 0;
    const int over = on && is == which && bw_hit(&m->win, f.x, f.y) == on;
    if (on && is != which) on = 0; /* the window has changed under it */
    if (!f.down && down) { /* it lifts: over the button it landed on, or it was none */
        if (over && asked) return; /* already on the next picture while the last request finishes */
        down = 0;
        if (over) {
            const br_list *l = &m->l[0];
            const int k = l->sel - l->first, d = on - BT_DECK;
            pr_win_ask q = { .at = m->win.at, .which = which, .button = (uint8_t)on, .row = k >= 0 && k < l->n ? l->row[k].id : 0 };
            if (d >= 0 && d < 4) q.deck = (uint8_t)deck, q.plays = plays;
            pr_from = id;
            if ((asked = pr_window(&q))) pressing = on;
            pr_from = 0;
        }
        on = 0;
    }
    show_held(pressing ? pressing : over && f.down ? on : 0);
}
/* SEARCH's keyboard, at each look. A key that was tapped stays lit for KEY_MS at least: the stock one is down for as long as the finger, which may be a single look of ours, or none.
 * 1: it is as it was told; else as br_keys_now() */
#define KEY_MS 90
static int keys_look(const br_sig *sig, char *why)
{
    static int64_t lit[BK_KEYS];
    static int page;
    br_keys k = { 0 };
    const int64_t t = now_ns() / 1000000;
    const int rc = br_keys_now(sig, &k, why);
    if (rc != BR_GOOD) return rc; /* what was told stands: the list's gate knows how long */
    if (!k.up || k.page != page) memset(lit, 0, sizeof lit), page = k.page;
    for (int i = 0; k.up && i < BK_KEYS; i++) {
        if (k.down >> i & 1) lit[i] = t;
        else if (lit[i] && t - lit[i] < KEY_MS) k.down |= 1u << i;
        else lit[i] = 0;
    }
    if (memcmp(&k, &Q.keys, sizeof k)) { pthread_mutex_lock(&Q.mu), Q.keys = k, pthread_cond_signal(&Q.go), pthread_mutex_unlock(&Q.mu); } /* only this thread writes it */
    return BR_GOOD;
}
static const char *const LACK[] = { "", "no rows", "the lists of the view before", "rows without a text", "the cursor out of sight" };
#define ROWS_ (const int8_t (*)[BR_ROWS])
static void *reader(void *u)
{
    (void)u;
    setpriority(PRIO_PROCESS, 0, 0); /* this thread only: the program's first one is at -10 */
    static br_model m, kept[BS_N], empty; /* only a confirmed model is ever actionable */
    static int has[BS_N];
    static struct { int view, native, pane; uint64_t media; } list; /* the list that is shown */
    static int8_t wave[2][BR_ROWS], art[2][BR_ROWS];
    static br_sig last, sig;
    br_lines rows = { 0 };
    int64_t next_download = 0;
#if BR_STEM_MARKS
    int64_t next_marks = 0;
#endif
    static br_gate g;
#if BR_INNER
    static inner_reader inner;
    static br_model sample;
#endif
    int opened = 0; /* the view of ours that was last told of as opened */
    int rc = BR_NOTYET, untold = 0, held = 0, lines = 0, again = 0;
    int64_t full = 0, none = 0, asked = 0, colors_at = 0;
    uint32_t f0 = 0, lib_seen = 0;
    int no_value = 0, missing = 0;
    char why[96] = "", over[96] = "", refusal[96] = "";
    while (!__atomic_load_n(H0st.quit, __ATOMIC_RELAXED)) {
        const int64_t stamp = now_ns();
#if BR_INNER
        int pid=__atomic_load_n(&S->br_pid,__ATOMIC_ACQUIRE);
        if (pid!=inner.pid) { inner_drop(&inner,S); inner.pid=pid; }
#if BR_SOURCE
        /* The first bounded probe can start at the typed SOURCE root.
         * A different view goes back to the ordinary dispatcher. */
        if (!inner.screen && pid>0 && !__atomic_load_n(&S->br_look,__ATOMIC_ACQUIRE)
            && __atomic_load_n(&S->br_want,__ATOMIC_ACQUIRE)==1) inner.screen=BS_SOURCE;
#endif
        if (!inner.screen)
#endif
        if (stamp >= colors_at) {
            const unsigned modes = br_wave_modes();
            if (modes != nt_settings()) {
                __atomic_store_n(&nt_modes, modes, __ATOMIC_RELAXED);
                /* A stock bitmap may be repainted in place. */
                for (int i = 0; i < NPIC; i++) Q.ws[i].at = 0;
                full = 0;
            }
            colors_at = stamp + 50000000LL;
        }
        const int want = __atomic_load_n(&S->br_want, __ATOMIC_ACQUIRE);
#if BR_INNER
        if (want!=1 && inner.screen) inner_drop(&inner,S);
#endif
        if (want != 1 && atomic_exchange(&g_mt_ok, 0)) atomic_fetch_add(&g_mt_epoch, 1);
        if (!want) {
            if (g.up) snprintf(g_why, sizeof g_why, "not asked for"), tell(0, NULL, NULL, NULL);
            window_finger(&m, 0);
            gate_shut(&g), memset(&last, 0, sizeof last), full = 0;
            memset(has, 0, sizeof has);
            __atomic_store_n(&S->touch.stock.source, 0, __ATOMIC_RELEASE);
            __atomic_store_n(&S->br_view, 0, __ATOMIC_RELEASE);
            usleep(50000);
            continue;
        }
        const int64_t t0 = now_ns();
        const unsigned long c0 = g_reads;
        g_err = 0;
        T.looks++;
        int can, screen, change=G_SAME;
#if BR_INNER
        if (inner.screen) {
            screen=inner.screen;
            can=1;
            memset(&sig,0,sizeof sig);
        } else
#endif
        {
            can=br_quick(&sig);
            screen=br_screen_of(&sig);
#if BR_INNER
            if (want==1 && can && (screen==BS_SHORT || screen==BS_SOURCE))
                inner.screen=screen;
#endif
        }
        if (screen == BS_NONE && (g_err == EPERM || g_err == ESRCH)) screen = BS_OTHER; /* nothing will come */
        /* the word for the mod, at once. It holds through a moment in which nothing can be read (a track being loaded moves the memory) */
#if BR_SOURCE
        __atomic_store_n(&S->touch.stock.source, screen==BS_SOURCE, __ATOMIC_RELEASE);
#endif
        if (screen != BS_NONE) none = 0;
        else if (!none) none = t0;
        if (screen != BS_NONE || t0 - none > GATE_ALL_MS * 1000000LL) { const uint8_t w = screen == BS_WAVE ? 1 : !BS_OURS(screen) ? 0 : g.up ? 4 : S->br_view == 3 && g.is == screen ? 3 : 2; __atomic_store_n(&S->br_view, w, __ATOMIC_RELEASE); }
        __atomic_store_n(&S->br_look, (uint8_t)(S->br_look == 255 ? 1 : S->br_look + 1), __ATOMIC_RELEASE); /* 0: never looked */
        if (want != 1) { /* something of the core's lies there, or TRACK INFO */
            if (g.up) snprintf(g_why, sizeof g_why, "the mod yielded to the deck"), tell(0, NULL, NULL, NULL);
            window_finger(&m, 0);
            gate_shut(&g), memset(&last, 0, sizeof last), full = 0;
            memset(has, 0, sizeof has);
            atomic_store(&g_seen, now_ns());
            usleep(16000);
            continue;
        }
#if BR_INNER
        if (inner.screen) {
            const int probed=inner.screen;
            rc=inner_sample(&inner,&sample);
            if (!inner.plan.body && rc!=BR_GOOD) change=G_PROBE;
            if (inner.plan.changed || (probed==BS_SOURCE && list.view==BS_SOURCE &&
                inner.plan.pane && inner.plan.pane!=list.pane)) change=G_CHANGED;
            if (inner.plan.different) {
                ns_inner_live(S,0,0);
                can=br_quick(&sig);
                screen=br_screen_of(&sig);
                const char *reason=inner.plan.reason;
                rc=inner_redirect(&inner,S,screen);
                change=screen==BS_SOURCE || screen==BS_SHORT ? G_PROBE : G_SAME;
                if (rc==BR_STOCK) inner.plan.reason=reason;
            }
#if BR_SHORT
            if (rc==BR_GOOD && sample.view==BV_SHORT) {
                sample.shortcut.pilot=(uint8_t)ns_u32(&S->touch.pilot);
                if (sample.shortcut.message) rc=sh_present(&sample,message);
            }
#endif
#if BR_SOURCE
            if (rc==BR_GOOD && sample.view==BV_SOURCE) {
                if (!br_source_letters(&sample.source)) rc=BR_NOTYET, inner.plan.reason="missing glyph";
                else if (sample.source.message) rc=src_present(&sample,message);
                else if (sample.source.root && (!ns_u32(&S->touch.relay) || !ns_u32(&S->touch.ready) ||
                         !__atomic_load_n(&S->pr_finger,__ATOMIC_ACQUIRE))) {
                    rc=BR_NOTYET;
                    inner.plan.reason="touch relay unavailable";
                    if (!g.up && !ns_u32(&S->touch.ready)) {
                        rc=BR_NOTYET; /* the relay has not started yet */
                        inner.plan.building=1;
                    }
                }
            }
#endif
            if (pid!=__atomic_load_n(&S->br_pid,__ATOMIC_ACQUIRE) ||
                __atomic_load_n(&S->br_want,__ATOMIC_ACQUIRE)!=1) rc=BR_STOCK, inner.plan.uncovered=1;
            untold=inner_commit(&inner,S,&m,&sample,rc,t0);
#if BR_SOURCE
            if (untold && m.view==BV_SOURCE) {
                pthread_mutex_lock(&g_offer_mu);
                src_plan=inner.plan;
                src_serial=m.inner_id;
                pthread_mutex_unlock(&g_offer_mu);
            }
#endif
            if (rc!=BR_GOOD) {
                const int building=inner.plan.building;
                const char *reason=inner.plan.reason;
                if (!reason) reason=inner.plan.uncovered ? "foreground message" :
                    building ? "discovering page" : "page changed";
                snprintf(why,sizeof why,"%s: %s",probed==BS_SOURCE ? "SOURCE" :
                         probed==BS_SHORT ? "SHORTCUT" : "BROWSE",reason);
                rc=inner_result(&inner,S,rc);
            } else if (untold) {
                memset(wave,-1,sizeof wave);
                memset(art,-1,sizeof art);
            }
            full=again=no_value=0;
            memset(&last,0,sizeof last);
            T.reads++;
            if (g_reads-c0>T.calls) T.calls=g_reads-c0;
            int64_t elapsed=now_ns()-t0;
            if (elapsed>T.read_ns) T.read_ns=elapsed;
        } else
#endif
        if (!BS_OURS(screen)) {
            rc = BR_NOTYET, memset(&last, 0, sizeof last), full = 0;
            if (g_err == EPERM || g_err == ESRCH) snprintf(why, sizeof why, g_err == EPERM ? "not allowed to read the deck program" : "the deck program is gone"), why_not(why);
            else snprintf(why, sizeof why, screen == BS_NONE ? "no view can be read" : screen == BS_WAVE ? "WAVEFORM" : "a view that is not ours");
        } else if (!can) rc = BR_NOTYET, snprintf(why, sizeof why, "nothing to read"), memset(&last, 0, sizeof last);
        else {
            /* and all of it once a second, whatever the counter says */
            const int new = memcmp(&sig, &last, sizeof sig) != 0;
            if (no_value && __atomic_load_n(&Q.lib_n, __ATOMIC_ACQUIRE) != lib_seen) full = 0; /* another library: read again at once */
            int retried_tag=0;
read_page:
            if (new || again || t0 - full > 1000000000LL || (rc == BR_NOTYET && g.up)) {
                const int menu_block = !!(sig.w[16] & (BR_MENU_STOP | BR_MENU_MISS));
                /* MY TAG still requires two full reads. Only its final
                 * signature check can follow native viewport motion. */
                const int had = again, same = !menu_block && new && rc == BR_GOOD && !tag_page(&m) &&
                    t0 - full <= 1000000000LL && br_follow(&m, &last, &sig);
                again = 0;
                /* An unreadable or moving menu retires every gesture.
                 * Recheck the same vetoes if a full read caught it mid-write. */
                if (menu_block) {
                    block_list(0);
                    rc=gate_menu(sig.w[16]);
                    snprintf(why,sizeof why,"%s",sig.w[16]&BR_MENU_CLOSE ? "menu closing" :
                             sig.w[16]&BR_MENU_BUILD ? "menu buttons changing" :
                             sig.w[16]&BR_MENU_MISS ? "the menu cannot be read" : "unknown menu");
                } else rc = same ? BR_GOOD : br_read_live(&m, why, &rows);
                if (rc == BR_GOOD && m.view == BV_FILTER && m.f.page) {
                    if (!tag_page(&m) || !br_mt_letters(&m.f.mytag))
                        rc = tag_page(&m) ? BR_NOTYET : BR_STOCK, snprintf(why, sizeof why, "MY TAG overlay or missing glyph");
                    else if (!ns_u32(&S->touch.relay) || !ns_u32(&S->touch.ready) || !__atomic_load_n(&S->pr_finger, __ATOMIC_ACQUIRE))
                        rc = BR_NOTYET, snprintf(why, sizeof why, "MY TAG touch relay unavailable");
                }
                /* the view may have changed since br_quick() told of it: "WaveformView is not ours" is no reason for the stock screen, it is the way to WAVEFORM (64 to 91 ms of the
                 * stock screen were seen in tests, 2026-12-27). So which view it is, is asked once more, after the reading */
                if (rc == BR_STOCK) {
                    br_sig after;
                    br_quick(&after);
                    const int is = br_screen_of(&after);
                    /* A failed second lookup cannot clear a known dialog. */
                    if (is != BS_NONE && is != screen) can=0, screen = is, rc = BR_NOTYET, snprintf(why, sizeof why, "%s", is == BS_WAVE ? "WAVEFORM" : "the view changed while it was read");
                }
                if (rc == BR_GOOD) { const int k = message(&m); if (k <= 0) rc = BR_STOCK, snprintf(why, sizeof why, "a message that our letters cannot show"); }
                lib_seen = __atomic_load_n(&Q.lib_n, __ATOMIC_ACQUIRE), no_value = 0;
                if (rc == BR_GOOD && !values(&m, why)) rc = BR_NOTYET, no_value = 1;
                if (rc == BR_GOOD) missing = !br_list_letters(&m);
                if (rc == BR_GOOD && !letter(&m)) rc = BR_NOTYET, snprintf(why, sizeof why, "the knob's jump: its letter cannot be read");
                if (rc == BR_GOOD) {
                    br_sig after;
                    pictures(&m, wave, art, 1), cover(&m);
                    untold = 1;
                    int checked=br_quick(&after);
                    if (checked && !memcmp(&after,&sig,sizeof sig)) {
                        last=sig;
                        if (!same) again=new, full=new || had ? t0-850000000LL : t0;
                    } else {
                        /* The two full copies can agree just before a
                         * new page, dialog or generation is published. */
                        int is=br_screen_of(&after);
                        if (!checked || is!=screen || !br_follow(&m,&sig,&after)) {
                            /* A selection can finish between the two signatures.
                             * Re-read the entire page once around that result.
                             * Never retry a lost view, partial walk or overlay. */
                            if (!retried_tag && checked && is==BS_FILTER && is==screen && tag_page(&m) &&
                                after.w[0]==sig.w[0] && after.w[18]==BR_GOOD+2 && sig.w[18]==BR_GOOD+2 &&
                                after.w[13]==sig.w[13] && !after.w[16] && after.w[14]==sig.w[14] &&
                                after.w[19]!=sig.w[19]) {
                                retried_tag=again=1;
                                sig=after;
                                goto read_page;
                            }
                            if (is==screen && checked && br_media_of(&after)!=br_media_of(&sig))
                                change=G_CHANGED;
                            rc=BR_NOTYET;
                            if (checked && is==screen && ((after.w[13]&255)==BR_STOCK+1 ||
                                (after.w[16]&BR_FOREIGN_MENU))) rc=BR_STOCK;
                            can=0;
                            screen=is;
                            snprintf(why,sizeof why,"the view changed while it was read");
                        }
                        memset(&last,0,sizeof last);
                    }
                } else if (!BS_OURS(screen)) memset(&last, 0, sizeof last), full = 0;
                else { last = sig, full = t0; if (rc == BR_STOCK) why_not(why); }
                const int64_t e = now_ns() - t0;
                const unsigned long c = g_reads - c0;
                T.reads++;
                if (e > T.read_ns) T.read_ns = e;
                if (c > T.calls) T.calls = c;
            }
        }
#if BR_SOURCE
        if (rc==BR_GOOD && m.view==BV_BEFORE && !inner.screen) {
            inner.screen=BS_BROWSE;
            inner_commit(&inner,S,&m,&m,rc,t0);
        }
#endif
        char kw[96] = "";
        if (can && screen == BS_SEARCH) { /* (on the way to another view our last picture keeps its keyboard) */ const int kr = keys_look(&sig, kw); if (kr != BR_GOOD && rc == BR_GOOD) rc = kr, snprintf(why, sizeof why, "%s", kw), memset(&last, 0, sizeof last); } /* before the list is told */
        /* The independent warning walk can miss the view while this
         * reader still sees rows. Share this same deadline and revoke. */
        if (BS_OURS(screen) && rc==BR_GOOD && __atomic_load_n(&S->msg_gap,__ATOMIC_ACQUIRE)) {
            rc=BR_NOTYET;
            snprintf(why,sizeof why,"page warning scan incomplete");
            memset(&last,0,sizeof last);
        }
        const int was = g.up, s = BS_OURS(screen) ? screen : 0;
        const int64_t since = g.since, now = now_ns() / 1000000;
        const int hollow=rc==BR_GOOD ? m.hollow : 0;
        if (s && g.up && s==list.view && change!=G_PROBE && ((can && s!=BS_SOURCE && s!=BS_SHORT &&
            br_media_of(&sig) && br_media_of(&sig)!=list.media) || list.native)) change=G_CHANGED;
        /* our WAVEFORM: asked for, and three pictures of it since: the first is an old one */
        const uint32_t f = __atomic_load_n(&S->frames, __ATOMIC_RELAXED);
        if (!__atomic_load_n(&S->visible, __ATOMIC_ACQUIRE)) asked = 0;
        else if (!asked) asked = t0, f0 = f;
        const int ours = asked ? f - f0 >= 3 ? 3 : 2 : !(__atomic_load_n(&S->decks, __ATOMIC_RELAXED) == 4 && S->whole != 1);
        /* Even a page held by the gate during a short read gap loses
         * its gestures. A later successful look gets a new grant. */
        const int is_tag = rc == BR_GOOD && tag_page(&m);
        if (atomic_load(&g_mt_ok) && (!is_tag || (untold && !same_page(&kept[BS_FILTER], &m)))) atomic_fetch_add(&g_mt_epoch, 1);
        atomic_store(&g_mt_ok, is_tag);
        /* Keep the read result intact so a timed change can return to
         * the current model without waiting for another signature. */
        int result=gate_letters(rc,missing && (m.view==BV_LIST || m.view==BV_PANES));
        /* G_NEW can still be queued behind a frame or a native cut. */
        if (result==G_SOURCE_GAP && (!__atomic_load_n(&S->br_up,__ATOMIC_ACQUIRE) ||
            !__atomic_load_n(&S->br_beat,__ATOMIC_ACQUIRE) || atomic_load(&Q.painted)!=Q.turn))
            result=BR_STOCK;
        if (result==BR_NOTYET && rc==BR_GOOD)
            snprintf(why,sizeof why,"deck fonts unavailable for a visible script");
        if (result==BR_GOOD && hollow) snprintf(why,sizeof why,"%s",LACK[hollow]);
        if (result!=BR_GOOD && (s==BS_SOURCE || s==BS_SHORT) && !can)
            change=G_PROBE;
        /* Discovery polls must not drown out the actual refusal. */
        if (!since || (change!=G_PROBE && !strstr(why,"discovering page")))
            snprintf(refusal,sizeof refusal,"%s",why);
        const int expired=g.spent;
        const int action=gate_step(&g,now,screen,result,hollow,change,ours);
        /* On a veto the painter retires a held TRACK with the body. */
        if (H0st.strip && action!=G_STOCK && !(action==G_NEW && s==BS_SOURCE)) {
            int hold=action==G_KEEP && list.view==BS_BROWSE && g.bridge==G_VIA_SOURCE;
            __atomic_store_n(&H0st.strip->hold,hold ? g.since+SOURCE_HOLD_MS : 0,__ATOMIC_RELEASE);
        }
        if (!expired && g.spent) {
            snprintf(g_why,sizeof g_why,"5 s without confirmation: %.65s",refusal[0] ? refusal : why);
            if (!was) say("browse: stock: %s",g_why);
        }
        if (action!=G_NEW && (was || g.up))
            block_until(action==G_KEEP && screen==BS_SEARCH && result==BR_GOOD && !g.frame && g.pending==0,
                        g.source_until);
        switch (action) {
        case G_STOCK:
            if (!s) opened = 0, g_bare = 0;
            else if (!g_bare && !opened) g_bare = now, snprintf(g_bare_why, sizeof g_bare_why, "%s", result == BR_GOOD ? LACK[m.hollow] : why);
            if (was) {
                if (!g.spent) snprintf(g_why,sizeof g_why,"%.95s",why);
                tell(ours==3 && screen==BS_WAVE ? -1 : 0,NULL,NULL,NULL);
            }
            if (s && g.veto) has[s] = 0; /* no pre-menu / pre-grab list on a missed read */
            if (s || g.spent) __atomic_store_n(&S->br_view,3,__ATOMIC_RELEASE);
            break;
        case G_NEW:
            if (!was && s != opened && g_opens++ < 200) say("browse: view %d is ours %d ms after it came, %d ms of them the stock screen's%s%s", s, (int)(now - g.came), g_bare ? (int)(now - g_bare) : 0, g_bare ? ": " : "", g_bare ? g_bare_why : "");
            opened = s, g_bare = 0;
#if BR_STEM_MARKS
            if (untold || !was || since || now >= next_marks) {
                untold |= bm_update(&m,S->br_stem_base,now);
                next_marks=now+80;
            }
#endif
            if (untold || !was || since || now >= next_download)
                untold |= br_downloads(&m, &rows, has[s] && was && !since ? &kept[s] : NULL, now, &next_download);
            if (untold || !was || since) tell(1, &m, ROWS_ wave, ROWS_ art);
            untold = 0;
            list.view=s, list.media=m.media, list.native=m.box || bw_native(&m);
#if BR_SOURCE
            if (m.view==BV_SOURCE) list.pane=m.source.pane+1, list.native=m.source.hole || m.source.message || m.source.chooser;
#endif
#if BR_SHORT
            if (m.view==BV_SHORT) list.native=m.shortcut.fine || m.shortcut.message;
#endif
            if (list.native) g.bridge=G_NO_BRIDGE; /* a hole onto native controls cannot be frozen */
            if (!br_inner(m.view) && (s == BS_TAGS || s == BS_FILTER || s == BS_SEARCH || (m.hollow != BH_EMPTY && m.hollow != BH_BEFORE && m.hollow != BH_BARE))) kept[s] = m, has[s] = 1; /* the Tag List may well be empty */
            break;
        case G_FRAME:
            memset(&empty,0,sizeof empty);
            /* The SOURCE hold can expire on a missed lookup. */
            empty.view=g.is==BS_SOURCE ? BV_SOURCE : g.is==BS_SHORT ? BV_SHORT : g.is==BS_FILTER ? BV_FILTER :
                       g.is==BS_BROWSE ? BV_PANES : BV_LIST;
            empty.frame=1;
            empty.tag=s==BS_TAGS;
            empty.search=s==BS_SEARCH;
            empty.menu_n=s==BS_SEARCH || s==BS_TAGS ? -1 : 0;
            empty.x0=empty.menu_n<0 ? 0 : 104;
            tell(2,&empty,NULL,NULL);
            list.view=list.native=0;
            break;
        }
        window_finger(&m, action == G_NEW);
        if (s && g.up) __atomic_store_n(&S->br_view, 4, __ATOMIC_RELEASE);
        /* how long something else than the truth was shown, and for what */
        if (g.since && !since) held = (int)(now - g.since), snprintf(over, sizeof over, "%s", result == BR_GOOD ? LACK[hollow] : why);
        if (g.since) held = (int)(now - g.since);
        else if (since && !g.spent && lines++ < 400) say("browse: %.2f a gap of %d ms bridged, %s: %s", (double)now * 1e-3, held, g.up ? "then ours" : "then the stock screen", over);
        atomic_store(&g_seen, now_ns());
#if BR_INNER
        if (inner.screen) { usleep(inner_sleep_us(&inner)); continue; }
#endif
        usleep(g_err == EPERM || g_err == ESRCH ? 1000000 : screen == BS_NONE && !g.up ? 100000 : g.since || g.wait ? 6000 : 16000);
    }
    return NULL;
}

/* ---- the stick: the library's table (colors, where a track's analysis is) and the finger preview's track ---- */
static int slurp(const char *p, uint8_t **out, size_t *len) /* in pieces with a sleep between, so that it does not fill the memory bus; opened and closed at once */
{
    struct stat st;
    const int fd = plain_open(p);
    *out = NULL;
    if (fd < 0) return 0;
    size_t k = 0;
    if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0 && st.st_size < 64 << 20 && (*out = malloc((size_t)st.st_size)))
        while (k < (size_t)st.st_size) {
            const size_t w = (size_t)st.st_size - k < 131072 ? (size_t)st.st_size - k : 131072;
            const ssize_t r = pread(fd, *out + k, w, (off_t)k);
            if (r < 0 && errno == EINTR) continue;
            if (r <= 0) break;
            k += (size_t)r;
            usleep(2000);
        }
    close(fd);
    if (!*out || k != (size_t)st.st_size) { free(*out), *out = NULL; return 0; }
    *len = k;
    return 1;
}
static void nap(int files) { (void)files, usleep(2000); }
/* a library's file as it was when it was read */
typedef struct { dev_t dev; ino_t ino; off_t size; struct timespec m; } lib_file;
static lib_file g_lib, g_ext; /* this thread's, as the next */
static char g_pdb[600];
static int file_of(const char *p, lib_file *f)
{
    struct stat st;
    memset(f, 0, sizeof *f);
    if (stat(p, &st) || !S_ISREG(st.st_mode)) return 0;
    f->dev = st.st_dev, f->ino = st.st_ino, f->size = st.st_size, f->m = st.st_mtim;
    return 1;
}
static int file_same(const lib_file *a, const lib_file *b) { return a->dev == b->dev && a->ino == b->ino && a->size == b->size && a->m.tv_sec == b->m.tv_sec && a->m.tv_nsec == b->m.tv_nsec; }
/* the library in use is another one from here on (t NULL: none), or its stick is gone: what was read by the one before goes with it */
static void use_library(pdb_track *t, int n, pdb_store *s, const char *root, int port, uint64_t media)
{
    pthread_mutex_lock(&Q.mu);
    pdb_track *old = Q.lib;
    pdb_store *os = Q.store;
    pdb_tags *tags = Q.tags;
    Q.tags = NULL;
    memset(&g_ext, 0, sizeof g_ext);
    Q.store = s;
    Q.usb = port, Q.lib = t, Q.nlib = n, Q.lib_media = media, snprintf(Q.root, sizeof Q.root, "%s", root);
    __atomic_fetch_add(&Q.lib_n, 1, __ATOMIC_RELEASE);
    if (old) __atomic_fetch_add(&Q.gen, 1, __ATOMIC_RELEASE), Q.big.n = Q.whole.n = 0;
    if (old || t) memset(&Q.none, 0, sizeof Q.none); /* looked for again and again and none there: what is known to have no wave stays so, else INFO was drawn twice every 5 s */
    pthread_cond_signal(&Q.go);
    pthread_mutex_unlock(&Q.mu);
    free(old), pdb_store_free(os), pdb_tags_free(tags);
}
static int library_is_there(void)
{
    lib_file f;
    if (!Q.lib || (file_of(g_pdb, &f) && file_same(&f, &g_lib))) return 1;
    say("browse: the library of port %d is gone, or another one", Q.usb);
    use_library(NULL, 0, NULL, "", 0, 0);
    return 0;
}
/* Of the sticks in the deck, the one whose library has the tracks of this list under these ids: the deck's own number for a stick is not a mount point. 0: it is not certain which: two have as
 * many of them (the same playlist on both), or one cannot be read. Then none is used: the rows keep the deck's own small waves, and INFO shows no analysis rather than another track's */
static int find_library(const br_model *m)
{
    const br_list *l = m->l[0].tracks ? &m->l[0] : &m->l[1];
    pdb_track *best = NULL;
    pdb_store *store = NULL;
    int nbest = 0, hits = 0, blind = 0;
    char root[300] = "";
    /* A streaming service (Apple 8, Beatport 6, TIDAL 7, Spotify 11) has no library on any stick. On b.sr's deck the whole
     * export.pdb was read again every 5 s of a Beatport list, 66 times in nine minutes (2026-12-28) */
    const unsigned kind = (unsigned)(m->media >> 32) & 31;
    const int service = sw_remote(kind);
    const int port = kind == 2 && (uint8_t)m->media == 1 ? 1 + ((m->media >> 37) & 7) : 0;
    nt_media media = {0};
    if (!service) nt_mounts(&media,H0st.media);
    /* Same local USB slot encoding as brsource.h. A rival's broken
     * export cannot disqualify a known port. Never give its vote to
     * the other stick when either port is ambiguous. */
    const nt_root *chosen = NULL;
    for (int j=0; j<media.n; j++) {
        const nt_root *r = media.root+j;
        if (port && r->port && r->port != port) continue;
        if (chosen) { chosen=NULL; break; }
        chosen=r;
    }
    if (media.incomplete || (chosen && media.n>1 && (!port || chosen->port != port))) chosen=NULL;
    if (chosen) {
        for (int i=0; i<2; i++) {
            char p[600];
            lib_file f, after;
            snprintf(p,sizeof p,"%s/%sPIONEER/rekordbox/export.pdb",chosen->dir,i ? "." : "");
            if (!file_of(p,&f)) continue;
            const int fd=plain_open(p);
            if (fd>=0) {
                nbest=pdb_library_fd(fd,(size_t)f.size,&best,&store,nap);
                close(fd);
            }
            blind = !nbest || !file_of(p,&after) || !file_same(&f,&after);
            if (blind) break;
            for (int j=0; j<l->n; j++)
                hits += pdb_lookup(best,nbest,l->row[j].id,l->row[j].title,0) != NULL;
            g_lib=f;
            strcpy(root,chosen->dir);
            strcpy(g_pdb,p);
            break;
        }
    }
    const int sure = 2*hits > l->n && !blind;
    static uint64_t told;
    if (!service || told != m->media) say("browse: the library of %012llx: %s, %d tracks, %d of %d rows known%s", (unsigned long long)m->media, hits ? "local" : service ? "none, a service" : "not found", nbest, hits, l->n, sure || !hits ? "" : ": not certain, not used");
    if (service) told = m->media;
    if (!sure) free(best), best = NULL, pdb_store_free(store), store = NULL, nbest = 0, root[0] = 0;
    /* A periodic miss on the same medium changes nothing. Publishing it
     * again would revoke MY TAG's offer mid-stroke and clear its queue.
     * This thread alone replaces Q.lib. Keep every real replacement. */
    if (best || Q.lib || Q.lib_media != m->media)
        use_library(best, nbest, store, root, root[0] ? chosen->port : 0, m->media);
    return !service && (sure || !hits); /* 0: the same list is not looked for again */
}
/* A changed companion invalidates only the shortcut. The primary export
 * identity (device, inode, size, mtime) must survive the entire read. */
static void tag_library(void)
{
    char path[640];
    lib_file found, after;
    snprintf(path, sizeof path, "%s", g_pdb);
    char *tail = strrchr(path, '/');
    if (!tail) return;
    strcpy(tail + 1, "exportExt.pdb");
    const int have = file_of(path, &found) && found.dev == g_lib.dev;
    if (file_same(&found, &g_ext)) return;
    pthread_mutex_lock(&Q.mu);
    pdb_tags *old = Q.tags;
    Q.tags = NULL;
    if (old) __atomic_fetch_add(&Q.lib_n, 1, __ATOMIC_RELEASE), pthread_cond_signal(&Q.go);
    pthread_mutex_unlock(&Q.mu);
    pdb_tags_free(old);
    g_ext = found;
    if (!have) return;
    uint8_t *b;
    size_t n;
    if (!slurp(path, &b, &n)) { memset(&g_ext, 0, sizeof g_ext); return; }
    pdb_tags *tags = pdb_tags_new(b, n, Q.lib, Q.nlib);
    free(b);
    if (!library_is_there() || !file_of(path, &after) || !file_same(&found, &after)) {
        pdb_tags_free(tags);
        memset(&g_ext, 0, sizeof g_ext);
        return;
    }
    pthread_mutex_lock(&Q.mu);
    Q.tags = tags;
    __atomic_fetch_add(&Q.lib_n, 1, __ATOMIC_RELEASE);
    pthread_cond_signal(&Q.go);
    pthread_mutex_unlock(&Q.mu);
}
/* Entering the editor without a prior list: a loaded track from the
 * selected medium can identify a library by the same uniqueness test. */
static void filter_library(const br_model *m, int64_t now)
{
    static int64_t probed, tried;
    if (now - probed < 90000000LL) return;
    probed = now;
    library_is_there();
    if (!m->media || !m->f.page) return;
    if ((!Q.lib || Q.lib_media != m->media) && now - tried >= 3000000000LL) {
        static br_model sample;
        br_list *l = sample.l;
        l->tracks = 1, l->n = 0, sample.media = m->media;
        for (int d = 0; d < 4; d++) if (m->deck_id[d]) {
            br_row *r = l->row + l->n;
            H0st.track(d, r->title, sizeof r->title);
            if (r->title[0]) r->id = m->deck_id[d], l->n++;
        }
        if (l->n) tried = now, find_library(&sample);
    }
    if (Q.lib && Q.lib_media == m->media) tag_library();
}
/* the list and the sticks: a library that was not found, or not certain, is looked for again when they change */
static uint64_t place_of(const br_model *m)
{
    const br_list *l = m->l[0].tracks ? &m->l[0] : &m->l[1];
    uint64_t h = m->media * 31 + (uint64_t)l->total * 1000003 + (uint64_t)l->kind;
    return h | 1;
}
static uint64_t mounts_now(uint64_t media)
{
    if (sw_remote((media>>32)&31)) return 0;
    nt_media devices;
    nt_mounts(&devices,H0st.media);
    uint64_t h=devices.incomplete;
    for (int i=0; i<devices.n; i++) {
        const nt_root *r=devices.root+i;
        h += anlz_hash(r->dir,strlen(r->dir)) + r->mount*31ull + r->dev*131ull + r->ino + r->port;
    }
    return h | 1;
}
/* the analysis of the track w, into g: 1 it is there; 0 none, or it is not in the library */
static _Atomic unsigned g_grids;
void br_grid_changed(void) { atomic_fetch_add(&g_grids, 1); }
static int whole_of(const who *w, const char *title, br_big *g, const char *what)
{
    char root[300], rel[24] = "";
    uint64_t path = 0;
    const int64_t t = now_ns();
    pthread_mutex_lock(&Q.mu);
    const pdb_track *k = pdb_lookup(Q.lib, Q.nlib, w->id, title, 0);
    if (k) memcpy(rel, k->rel, sizeof rel), path = k->path;
    memcpy(root, Q.root, sizeof root);
    pthread_mutex_unlock(&Q.mu);
    ns_track *nt = rel[0] ? calloc(1, sizeof *nt) : NULL;
    if (!nt) return 0;
    const int rc = nt_load(root, rel, path, nt, nap);
    br_big_make(nt, g);
    nt_free(nt), free(nt);
    static int lines;
    if (lines++ < 400) say("browse: %s %u: %s, %d phrases, %lld ms", what, w->id, rc ? "no analysis" : "ok", g->nph, (long long)((now_ns() - t) / 1000000));
    static uint32_t n;
    g->n = ++n ? n : ++n, g->id = w->id;
    return !rc;
}
#define REST_NS 150000000LL /* INFO: the knob has stood on the track so long: then its analysis is read, not at each step */
static void *library(void *u)
{
    (void)u;
    setpriority(PRIO_PROCESS, 0, 10);
    static br_model m;
    static br_big g;
    static const who nobody;
    who tried = nobody, info = nobody, done = nobody;
    uint32_t turn = 0, need = 0;
    uint64_t place = 0;
    int sure = 1;
    int64_t looked = 0, came = 0, there = 0;
    while (!__atomic_load_n(H0st.quit, __ATOMIC_RELAXED)) {
        usleep(30000);
        pthread_mutex_lock(&Q.mu);
        const int active = Q.ok, is = active && Q.turn != turn;
        const uint64_t media = m.media;
        const int total = m.l[0].total, kind = m.l[0].kind;
        if (is) turn = Q.turn, m = Q.m;
        const int asks = Q.need_n != need; /* a view that is not shown before this library is read */
        if (asks) need = Q.need_n, m = Q.need;
        pthread_mutex_unlock(&Q.mu);
        if (!turn && !need) continue;
        if (br_inner(m.view)) continue;
        static int64_t checked;
        static uint64_t mounts;
        if (active && (m.media!=media || now_ns()-checked>=1000000000LL)) {
            const uint64_t next=mounts_now(m.media);
            checked=now_ns();
            if (mounts!=next) {
                if (Q.lib) use_library(NULL,0,NULL,"",0,0);
                mounts=next; looked=0; tried=info=done=nobody;
            }
        }
        if (m.view == BV_FILTER) { if (active) filter_library(&m, now_ns()); continue; }
        const br_list *l = m.l[0].tracks ? &m.l[0] : &m.l[1];
        const int64_t t = now_ns();
        /* is the stick still the one that was read? With another list at once, with anything else new on the screen once a second, while nothing changes not at all */
        static int look = 0;
        look |= is || asks;
        if (look && (m.media != media || m.l[0].total != total || m.l[0].kind != kind || t - there > 1000000000LL)) { there = t, look = 0; if (!library_is_there()) looked = 0; }
        const int here = Q.lib != NULL && Q.lib_media == m.media, nolib = Q.lib == NULL; /* only this thread writes them */
        /* another stick, or another list, or none was found: not more than twice a second. With the same list and the same sticks every 5 s, and not at all when it was not certain: that stays so */
        static int64_t asked;
        if (l->tracks && l->n && !here && (!looked || t - asked > 500000000LL)) {
            const uint64_t p = place_of(&m);
            asked = t;
            if (!looked || p != place || (sure && t - looked > 5000000000LL)) { place = p, sure = find_library(&m), looked = asked = now_ns(), done = nobody; continue; }
        }
        static unsigned grids;
        const unsigned changed = atomic_load(&g_grids);
        if (grids != changed) {
            grids = changed;
            tried = done = nobody;
            pthread_mutex_lock(&Q.mu);
            Q.big.n = Q.whole.n = 0;
            pthread_mutex_unlock(&Q.mu);
        }
        if (!m.cue_on) tried = nobody;
        if (!here && !(nolib && looked)) continue;
        /* the track under the finger, and INFO's, which may be scrolled away: then the deck's record has its title */
        const br_row *r = NULL, *q = NULL;
        for (int i = 0; i < l->n; i++) { if (m.cue_on && m.cue_id && l->row[i].id == m.cue_id) r = &l->row[i]; if (m.info.on && m.info.id && l->row[i].id == m.info.id) q = &l->row[i]; }
        const char *const title = q ? q->title : m.info.have ? m.info.title : NULL;
        const who c = r ? whose(m.media, r->id, r->title) : nobody, f = m.info.on && m.info.id && title ? whose(m.media, m.info.id, title) : nobody;
        const int cue = c.id && !same(&c, &tried); /* the finger goes first */
        if (!f.id) info = done = nobody;
        else if (!same(&f, &info)) info = f, came = t;
        if (!cue && (!info.id || same(&info, &done) || t - came < REST_NS)) continue;
        const who w = cue ? c : info;
        if (cue) tried = w; else done = w;
        br_big *to = cue ? &Q.big : &Q.whole;
        const br_big *other = cue ? &Q.whole : &Q.big; /* this thread alone writes them */
        who *of = cue ? &Q.big_of : &Q.whole_of;
        if (to->n && same(of, &w)) continue;
        int got = 1;
        if (other->n && same(cue ? &Q.whole_of : &Q.big_of, &w)) g = *other;
        else {
            got = here && whole_of(&w, cue ? r->title : title, &g, cue ? "preview" : "INFO");
            if (here && !library_is_there()) { looked = 0, tried = done = nobody; continue; } /* the stick went while it was read: whose it was is not certain */
        }
        pthread_mutex_lock(&Q.mu);
        if (got) *to = g, *of = w;
        else if (!cue) Q.none = w;
        pthread_cond_signal(&Q.go);
        pthread_mutex_unlock(&Q.mu);
    }
    return NULL;
}

#define STALE_NS (GATE_ALL_MS * 1000000LL)
/* ---- the window ---- */
static struct { Display *d; Window w; Pixmap m; GC g; XImage *im; void (*shape)(Display *, Window, int, int, int, XRectangle *, int, int, int);
                Bool (*put)(Display *, Drawable, GC, XImage *, int, int, int, int, unsigned, unsigned, Bool); /* NULL: through the socket */ } W;
static br_screen *P;
#include "brshape.h"
#if BR_SOURCE
#include "bricon.h"
#endif
static _Atomic int g_ask, g_no; /* the X server is asked for something it may refuse; it did */
int br_x_error(void *d) { if (d != (void *)W.d || !atomic_load(&g_ask)) return 0; atomic_store(&g_no, 1); return 1; }
/* The picture in memory that the X server sees too: else 3.7 MB go through a socket when the view changes. The memory goes with the last of the two programs. 0: as before */
static int shared_picture(void *xe, Visual *v, unsigned depth)
{
    Bool (*there)(Display *), (*attach)(Display *, XShmSegmentInfo *);
    XImage *(*make)(Display *, Visual *, unsigned, int, char *, XShmSegmentInfo *, unsigned, unsigned);
    static XShmSegmentInfo i;
    *(void **)&there = dlsym(xe, "XShmQueryExtension"), *(void **)&attach = dlsym(xe, "XShmAttach"), *(void **)&make = dlsym(xe, "XShmCreateImage"), *(void **)&W.put = dlsym(xe, "XShmPutImage");
#ifndef NS_RELEASE
    if (getenv("NS_NO_SHM")) { W.put = NULL; return 0; }
#endif
    if (!there || !attach || !make || !W.put || !there(W.d)) { W.put = NULL; return 0; }
    if ((i.shmid = shmget(IPC_PRIVATE, sizeof *P, IPC_CREAT | 0600)) < 0) { W.put = NULL; return 0; }
    void *m = shmat(i.shmid, NULL, 0);
    if (m != (void *)-1) {
        i.shmaddr = m, i.readOnly = True; /* the server only reads */
        atomic_store(&g_ask, 1);
        const int ok = attach(W.d, &i);
        XSync(W.d, False);
        atomic_store(&g_ask, 0);
        if (ok && !atomic_load(&g_no)) W.im = make(W.d, v, depth, ZPixmap, (char *)m + offsetof(br_screen, px), &i, BR_W, BR_H);
    }
    shmctl(i.shmid, IPC_RMID, NULL); /* nobody else finds it, and nothing stays behind */
    if (W.im && W.im->bytes_per_line == BR_W * 4 && W.im->bits_per_pixel == 32) { P = m; return 1; }
    if (W.im) XFree(W.im), W.im = NULL;
    if (m != (void *)-1) shmdt(m);
    W.put = NULL;
    return 0;
}
static void put(const br_rect *r)
{
    if (W.put) W.put(W.d, W.m, W.g, W.im, r->x, r->y, r->x, r->y, (unsigned)r->w, (unsigned)r->h, False);
    else XPutImage(W.d, W.m, W.g, W.im, r->x, r->y, r->x, r->y, (unsigned)r->w, (unsigned)r->h);
}
static void open_x(int sc, unsigned depth, Visual *v, XSetWindowAttributes *a, long pid);
static int open_window(void)
{
    if (!(W.d = XOpenDisplay(getenv("DISPLAY") ? NULL : ":0"))) return 0;
    const int sc = DefaultScreen(W.d);
    Visual *v = DefaultVisual(W.d, sc);
    const unsigned depth = (unsigned)DefaultDepth(W.d, sc);
    XSetWindowAttributes a;
    memset(&a, 0, sizeof a);
    a.override_redirect = True, a.background_pixmap = None;
    W.w = XCreateWindow(W.d, RootWindow(W.d, sc), -BR_W - 16, 0, BR_W, BR_H, 0, CopyFromParent, InputOutput, CopyFromParent, CWOverrideRedirect | CWBackPixmap | CWEventMask, &a);
    long pid = getpid();
    XChangeProperty(W.d, W.w, XInternAtom(W.d, "_NET_WM_PID", False), XA_CARDINAL, 32, PropModeReplace, (unsigned char *)&pid, 1);
    ns_window_name(S, W.d, W.w, NS_BTITLE);
    void *xe = dlopen("libXext.so.6", RTLD_NOW);
    if (xe) *(void **)&W.shape = dlsym(xe, "XShapeCombineRectangles");
    if (!W.shape) return 0;
#if BR_SOURCE
    *(void **)&icon.rects = dlsym(xe, "XShapeGetRectangles");
#endif
    XRectangle none = { 0, 0, 1, 1 };
    W.shape(W.d, W.w, 2 /* ShapeInput */, 0, 0, NULL, 0, 0, 0); /* touches are for the stock screen under it */
    W.shape(W.d, W.w, 0 /* ShapeBounding */, -8, -8, &none, 1, 0, 0); /* nothing of it shows until there is a picture */
    W.m = XCreatePixmap(W.d, W.w, BR_W, BR_H, depth);
    if (!(W.g = XCreateGC(W.d, W.m, 0, NULL))) return 0;
    if (!shared_picture(xe, v, depth) && (!(P = calloc(1, sizeof *P)) || !(W.im = XCreateImage(W.d, v, depth, ZPixmap, 0, (char *)P->px, BR_W, BR_H, 32, BR_W * 4)))) return 0;
    say("browse: pictures go to the X server by %s", W.put ? "shared memory" : "its socket");
    XSetWindowBackgroundPixmap(W.d, W.w, W.m), br_window = W.w;
    XMapWindow(W.d, W.w);
    open_x(sc, depth, v, &a, pid);
    XSync(W.d, False);
    return 1;
}
int br_shows;
unsigned br_wave_cut;
unsigned long br_window;
static Window g_x; /* the round X for the stock header: the mod places it */
static void open_x(int sc, unsigned depth, Visual *v, XSetWindowAttributes *a, long pid)
{
    static uint32_t px[IB_XW * IB_XH];
    ib_x(px);
    g_x = XCreateWindow(W.d, RootWindow(W.d, sc), -BR_W - 16, 0, IB_XW, IB_XH, 0, CopyFromParent, InputOutput, CopyFromParent, CWOverrideRedirect | CWBackPixmap | CWEventMask, a);
    XChangeProperty(W.d, g_x, XInternAtom(W.d, "_NET_WM_PID", False), XA_CARDINAL, 32, PropModeReplace, (unsigned char *)&pid, 1);
    ns_window_name(S, W.d, g_x, NS_XTITLE);
    W.shape(W.d, g_x, 2 /* ShapeInput */, 0, 0, NULL, 0, 0, 0); /* the finger is for the stock "i" */
    const Pixmap m = XCreatePixmap(W.d, g_x, IB_XW, IB_XH, depth);
    XImage *im = XCreateImage(W.d, v, depth, ZPixmap, 0, (char *)px, IB_XW, IB_XH, 32, IB_XW * 4);
    if (im) XPutImage(W.d, m, W.g, im, 0, 0, 0, 0, IB_XW, IB_XH), im->data = NULL, XFree(im);
    XSetWindowBackgroundPixmap(W.d, g_x, m), XFreePixmap(W.d, m);
    XMapWindow(W.d, g_x);
}
/* what is to be seen of it: n places, none = nothing. on: nothing of our WAVEFORM meanwhile: it begins higher, and the core, when it brings that window up, lays it over
 * this one for a moment. All at once, without waiting for the mod */
static void cut(int on, XRectangle *r, int n)
{
    XRectangle none = { 0, 0, 1, 1 };
    __atomic_store_n(&br_shows, on, __ATOMIC_RELEASE);
    /* Closing SOURCE for a menu is not a WAVEFORM handoff. Only the
     * drawing thread may reopen the parent, once it can show again. */
    if (on) {
        W.shape(W.d, H0st.wave, 0, 0, 0, NULL, 0, 0, 0);
        __atomic_add_fetch(&br_wave_cut,1,__ATOMIC_RELEASE);
    }
    if (n) W.shape(W.d, W.w, 0, 0, 0, r, n, 0, 0); else W.shape(W.d, W.w, 0, -8, -8, &none, 1, 0, 0);
}
/* A part of the page may be the deck's own (AZ-MODS' bar for Fine Vinyl, what stands beside SOURCE's list): there our window has a hole */
enum { OPEN_NO, OPEN_VINYL, OPEN_BESIDE, OPEN_PANEL, OPEN_ROW = 4 };
static int g_open, g_want;
static br_rect g_panel;
static int open_of(const br_model *m)
{
#if BR_SHORT
    if (m->view == BV_SHORT && m->shortcut.native.w) return OPEN_PANEL;
    if (m->view == BV_SHORT && m->shortcut.fine) return OPEN_VINYL;
#endif
#if BR_SOURCE
    if (m->view == BV_SOURCE) {
        const br_source *p = &m->source;
        if (p->native.w) return OPEN_PANEL; /* keep the local AZ tile for this frame */
        const int slot = !p->top && p->n && p->n <= 9 && p->row[p->n-1].kind == SRC_MOD ? p->n : 0;
        return slot * OPEN_ROW | (p->hole ? OPEN_BESIDE : 0);
    }
#endif
    if (bw_native(m)) return OPEN_PANEL;
    return OPEN_NO;
}
static void visible(int on)
{
    enum { VX = 58, VY = 448 - 70, VW = 527, VH = 62 };
    XRectangle all[] = { { 0, 0, BR_W, BR_H } }, vinyl[] = { { 0, 0, BR_W, VY }, { 0, VY, VX, VH }, { VX + VW, VY, BR_W - VX - VW, VH }, { 0, VY + VH, BR_W, BR_H - VY - VH } },
               source[4];
    if (g_open == OPEN_VINYL) cut(on, vinyl, on ? 4 : 0);
    else if (g_open == OPEN_PANEL) cut(on, source, on ? source_panel_shape(source,g_panel.x,g_panel.y,g_panel.w,g_panel.h) : 0);
    else if (g_open) cut(on, source, on ? source_shape(source, !!(g_open & OPEN_BESIDE), g_open / OPEN_ROW - 1) : 0);
    else cut(on, all, on);
}
/* The back pixmap is ready. Commit damage and a changed shape together.
 * A still page with no relevant root event costs no tree walk or grab. */
static void br_picture_open(int was, int on, int want, const ar_rect *v, int n, const br_model *m)
{
    int moved=0;
    if (want==OPEN_PANEL) {
        br_rect panel={m->win.x,m->win.y,m->win.w,m->win.h};
#if BR_SOURCE
        if (m->view==BV_SOURCE) {
            src_panel p=m->source.native;
            panel=(br_rect){p.x,p.y,p.w,p.h};
        }
#endif
#if BR_SHORT
        if (m->view==BV_SHORT) {
            src_panel p=m->shortcut.native;
            panel=(br_rect){p.x,p.y,p.w,p.h};
        }
#endif
        moved=memcmp(&panel,&g_panel,sizeof panel)!=0;
        g_panel=panel;
    }
    const int browse=on && m && !m->frame && (m->view==BV_PANES || m->view==BV_LIST) && m->menu_n>0;
    int grab = was != on || moved;
#if BR_SOURCE
    const int before = g_want / OPEN_ROW - 1;
    const Window old = icon.peer;
    /* Only carry a verified, already visible SOURCE icon into BROWSE.
     * Keep its existing cut and backing so neither stacking order needs
     * a raise. A held list cannot start a copy. */
    int rail = old && !(g_want % OPEN_ROW) && !want && browse &&
        !m->box && !m->win.kind && !m->search && !m->info.on && icon_allowed();
    if (rail) want=g_want;
    int row = want / OPEN_ROW - 1;
    int check = (before >= 0 || row >= 0) && icon_update(before, row);
    check |= rail != !!icon.until;
    int dirty = 0;
    if (icon.peer) for (int i = 0; i < n; i++)
        dirty |= v[i].x < AZ_W && v[i].y < (row + 1) * AZ_H && v[i].y + v[i].h > row * AZ_H;
    grab |= check || dirty;
#endif
    grab |= want != g_want;
    tp_pair *strip=H0st.strip;
    const int source=on && m && m->view==BV_SOURCE && !m->frame;
    /* A NULL model with on set only retires the icon. */
    const int retire=!on && strip && __atomic_load_n(&br_shows,__ATOMIC_ACQUIRE) &&
                     __atomic_load_n(&strip->hold,__ATOMIC_ACQUIRE);
    const int crossing=strip && (!on || m) && (source!=strip->source || retire);
    if (crossing) {
        pthread_mutex_lock(&strip->mu);
        grab=1;
    }
    if (grab) XGrabServer(W.d);
    g_want = want;
#if BR_SOURCE
    if (grab && icon.until) {
        /* Destroying the peer destroys our child too, even between
         * icon_update and the grab. Drain that notification first. */
        XSync(W.d,False);
        check |= icon_update(row,row);
    }
    /* Close the old row before moving its backing window to a new one. */
    if (old && row >= 0 && before != row) g_open = want % OPEN_ROW, visible(on);
    if (check) icon.peer = icon_find(row,rail ? old : None);
    if (rail && grab && (!icon.peer || !icon_allowed())) {
        icon_update(row,-1);
        icon.peer=None;
        row=-1;
        g_want=want=OPEN_NO;
        rail=0;
    }
    if (!rail && icon.until) {
        if (icon.rail) XDestroyWindow(W.d,icon.rail);
        icon.rail=None;
        icon.until=0;
    }
    if (!icon.peer) want %= OPEN_ROW;
    else if (check || dirty) icon_back(row);
    if (rail && !icon.until) icon_rail();
#endif
    if (was != on || want != g_open || moved) g_open = want, visible(on);
    for (int i = 0; i < n; i++) XClearArea(W.d, W.w, v[i].x, v[i].y, (unsigned)v[i].w, (unsigned)v[i].h, False);
#if BR_SOURCE
    if (old && !icon.peer) XUnmapWindow(W.d, icon.tile);
#endif
    if (crossing) {
        tp_cross(strip,S,W.d,W.shape,source,browse,browse ? m->media : 0,now_ns()/1000000);
    }
    if (grab) XUngrabServer(W.d);
    XSync(W.d, False);
    if (crossing) pthread_mutex_unlock(&strip->mu);
#if BR_SOURCE
    /* Both the icon cut and the blue native row must already be on glass.
     * A stale blue row alone cannot distinguish preview from focus. */
    int preview = on && icon.peer && icon.dock && row>=0 && m && m->view==BV_SOURCE &&
        m->source.hole && m->source.cursor==row && m->source.blue==row &&
        !m->source.dragging && !m->source.right;
    __atomic_store_n(&S->touch.stock.preview,preview,__ATOMIC_RELEASE);
#endif
}
/* The core puts this window over our WAVEFORM one of its turns after the view changed (30 ms at most). Shown before that, only its first lines would be seen */
static int above(void)
{
    Window root, parent, *c = NULL;
    unsigned n = 0;
    int me = -1, wave = -1;
    if (!XQueryTree(W.d, RootWindow(W.d, DefaultScreen(W.d)), &root, &parent, &c, &n)) return 1;
    for (unsigned i = 0; i < n; i++) { if (c[i] == W.w) me = (int)i; if (c[i] == H0st.wave) wave = (int)i; } /* from the lowest up */
    if (c) XFree(c);
    return me > wave;
}
/* Our WAVEFORM draws under this window: its next picture and the end of this one are one thing, so its own thread does it (main.c's gl_swap()) */
static _Atomic int g_hand; /* 0 nothing, 1 asked, 2 being done, 3 done */
int br_take(void) { int a = 1; return atomic_load_explicit(&g_hand, memory_order_relaxed) == 1 && atomic_compare_exchange_strong(&g_hand, &a, 2); }
void br_given(void) { atomic_store(&g_hand, 3); }
/* The core puts our WAVEFORM over the stock screen one of its turns after it was asked, later when the deck is busy, and three pictures of it can be drawn by then: handed over so soon, the
 * stock screen was seen until it came (12 to 39 ms, in a test with a core 90 ms late, 2026-12-27). Until then it lies under the deck program's window, the only one as large as the screen, or
 * beside the screen when it was never up. Not known: as if it were there */
static int in_place(void)
{
    Window root, parent, *c = NULL;
    unsigned n = 0, w, h, b, d;
    int x, y, wave = -1, is = 1;
    if (!XQueryTree(W.d, RootWindow(W.d, DefaultScreen(W.d)), &root, &parent, &c, &n)) return 1;
    atomic_store(&g_ask, 1); /* one of them may be gone by now: no error */
    for (unsigned i = 0; i < n; i++) if (c[i] == H0st.wave) wave = (int)i;
    if (wave >= 0 && XGetGeometry(W.d, H0st.wave, &root, &x, &y, &w, &h, &b, &d) && x != 0) is = 0;
    for (int i = wave + 1; is && wave >= 0 && i < (int)n && c[i] != W.w; i++) if (XGetGeometry(W.d, c[i], &root, &x, &y, &w, &h, &b, &d) && x == 0 && y == 0 && w >= NS_W && h >= 800) is = 0;
    atomic_store(&g_ask, 0);
    if (c) XFree(c);
    return is;
}
/* 0: BROWSE is asked for again meanwhile, and stays */
static int hand_over(uint8_t *beat)
{
    int a = 1;
#if BR_SOURCE
    if (icon.until) br_picture_open(1,1,OPEN_NO,NULL,0,NULL);
#endif
    for (const int64_t t0 = now_ns(); !in_place() && now_ns() - t0 < GATE_MS * 1000000LL;) {
        usleep(4000);
        if (!++*beat) *beat = 1;
        __atomic_store_n(&S->br_beat, *beat, __ATOMIC_RELEASE); /* it still shows: the mod may not take it away */
        pthread_mutex_lock(&Q.mu);
        const int back = Q.ok;
        pthread_mutex_unlock(&Q.mu);
        if (back) return 0;
        if (!__atomic_load_n(&S->visible, __ATOMIC_ACQUIRE)) break; /* it will not come */
    }
    if (g_want >= OPEN_ROW) br_picture_open(1, 1, g_want & OPEN_BESIDE, NULL, 0, NULL);
    __atomic_store_n(&S->br_beat, 0, __ATOMIC_RELEASE); /* told before it is so: else a DJ who is back in BROWSE in this very moment has the mod take WAVEFORM away for a window that is empty */
    __atomic_store_n(&br_shows, 0, __ATOMIC_RELEASE);
    atomic_store(&g_hand, 1);
    const int64_t t = now_ns();
    while (atomic_load(&g_hand) == 1 && now_ns() - t < 250000000LL) usleep(1000);
    if (atomic_compare_exchange_strong(&g_hand, &a, 0)) say("browse: our WAVEFORM has not drawn for %.0f ms: taken away without it", (double)(now_ns() - t) * 1e-6);
    else for (int i = 0; i < 1000 && atomic_load(&g_hand) == 2; i++) usleep(1000);
    atomic_store(&g_hand, 0);
    return 1;
}
/* ours shows, but is the window where it can be seen? The mod takes it away by itself when the painter stood still, for the Mod Menu, for TRACK INFO: for the journal. t 0: ours does not show */
static void placed(int64_t t)
{
    static int is = -1, lines;
    static int64_t at;
    const int up = t ? __atomic_load_n(&S->br_up, __ATOMIC_ACQUIRE) : -1;
    if (up == is) return;
    if (t && !(is < 0 && up) && lines++ < 200) say(up ? "browse: %.2f the mod has put the window up, %.0f ms later" : "browse: %.2f the window is not up (%.0f ms)", (double)t * 1e-9, is < 0 ? 0. : (double)(t - at) * 1e-6);
    is = up, at = t;
}
/* ---- INFO over the list: what of the chosen track is known goes into one picture (info.h), which then comes from the right and lies there (browse.h: br_ib). All in the painter's thread ---- */
#define IB_OUT (BR_IBOUT + 20) /* its shadow too */
#define PAGE_NS 4000000000LL   /* two rows of a long comment: so long each, three times round */
static struct {
    uint32_t px[IB_H * IB_W], was[IB_H * IB_W], n; /* the picture, the one before */
    ib_model m;                   /* what is on it */
    who w;                        /* the track that it is of, id 0 none */
    int64_t since, came;          /* another one is chosen, and nothing of it is here yet; when this one came */
    in_slide s;
    int kind, up;                 /* the list it lies over, and whether it was to be there, as painted last */
    who none;                     /* the track that has no wave */
    who big_of, small_of;         /* whose the whole wave is; whose the row's small one was, which goes on showing when the row is scrolled away */
    uint8_t small[BR_WAVE][3]; uint32_t small_n;
    nt_raster color; int rgb;
    uint32_t cn; uint32_t cov[BR_COVER * BR_COVER];
    br_big big;
} N = { .s = { IN_SHUT, IN_W, 0 } };
static void copy_text(char *to, size_t n, const char *s) { utf8_copy(to, n, s); }
/* the wave: the whole track's with its phrases and cues, until that is read the row's small one, which the list has */
static uint32_t wave_of(const who *w, const br_look *o, ib_wave *g, int medium_rgb)
{
    memset(g, 0, sizeof *g);
    if (o->wave_n) {
        N.rgb = o->rgb != NULL;
        if (N.rgb && (N.small_n != o->wave_n || !same_track(&N.small_of, w))) N.color = *o->rgb;
        if (!N.rgb) for (int i = 0; i < BR_WAVE; i++) for (int k = 0; k < 3; k++) { const int v = o->wave[i][k] * 52 / 50; N.small[i][k] = (uint8_t)(v > 255 ? 255 : v); }
        N.small_of = *w, N.small_n = o->wave_n & ~(1u << 31);
    }
    const int row = same_track(&N.small_of, w);
    if (N.big.n && same(&N.big_of, w)) {
        const br_big *b = &N.big;
        g->cols = BR_BIG, g->h = b->h;
        if (b->rgb && (b->only_rgb || (row ? N.rgb : medium_rgb))) g->rgb = b->color;
        for (int i = 0; i < b->nph && i < 64; i++) { /* INTRO -> Intro */
            char *s = g->ph[i].name;
            copy_text(s, sizeof g->ph[i].name, phrase_name(b->ph[i].fam));
            for (int k = 1; s[0] && s[k]; k++) if (s[k] >= 'A' && s[k] <= 'Z') s[k] = (char)(s[k] + 32);
            g->ph[i].x0 = (float)b->ph[i].x0 / BR_BIG, g->ph[i].x1 = (float)b->ph[i].x1 / BR_BIG, g->ph[i].rgb = b->ph[i].rgb, g->nph++;
        }
        for (int i = 0; i < b->nmem; i++) g->mem[i].x = b->mem[i].x, g->mem[i].rgb = b->mem[i].rgb, g->nmem++;
        for (int i = 0; i < 8; i++) g->hot[i].on = b->hot[i].on, g->hot[i].loop = b->hot[i].loop, g->hot[i].rgb = b->hot[i].rgb, g->hot[i].x = b->hot[i].x;
        return b->n | 1u << 31;
    }
    if (!row) return 0;
    if (N.rgb) g->row = &N.color;
    g->cols = BR_WAVE, g->h = (const uint8_t (*)[3])N.small;
    return N.small_n;
}
/* what the other threads have for it, under their lock */
static void info_take(const br_model *m)
{
    if (N.big.n != Q.whole.n) N.big = Q.whole, N.big_of = Q.whole_of;
    N.none = Q.none;
    if (!m->info.on) return;
    const who w = whose(m->media, m->info.id, m->info.title);
    if (!Q.cov.n || !same_track(&Q.cov.w, &w) || Q.cov.at != m->info.cover) N.cn = 0;
    else if (N.cn != Q.cov.n) N.cn = Q.cov.n, memcpy(N.cov, Q.cov.px, sizeof N.cov);
}
/* the picture for what the deck shows now. ib: where to tell what is new in it */
static void info_picture(const br_model *m, const br_look *look, int usb, int64_t t, br_ib *ib)
{
    static ib_model k;
    static ib_wave g;
    static uint32_t px[IB_H * IB_W];
    const br_info *f = &m->info;
    const br_list *l = &m->l[0];
    const int i = l->sel - l->first;
    const br_row *r = l->sel >= 0 && i >= 0 && i < l->n && l->row[i].held ? &l->row[i] : NULL;
    static const br_look blank;
    static br_row far; /* it is scrolled away: from the deck's record of it. Whether its key goes with the master a row in sight with the same key says; else it is not said */
    ib->head = -1;
    if (!r && f->have && f->id) {
        memset(&far, 0, sizeof far), far.id = f->id, copy_text(far.title, sizeof far.title, f->title);
        if (N.w.id == f->id && N.w.media == m->media && !strcmp(N.m.title, far.title)) copy_text(far.key, sizeof far.key, N.m.key); /* as its row had it. The record's own is as in the library ("1A"), not as the deck is set ("Abm") */
        for (int j = 0; far.key[0] && j < l->n; j++) if (!strcmp(l->row[j].key, far.key)) far.match = l->row[j].match;
        r = &far;
    }
    if (r && f->have) N.since = 0;
    else { /* the record is a moment away: the track before stays whole until then, but not for long */
        if (!N.since) N.since = t;
        if (m->view == BV_LIST && N.w.id && N.up && r && r->id == N.w.id &&
            m->media == N.w.media && t - N.since < GATE_MS * 1000000LL) return;
        if (!r) { memset(&far, 0, sizeof far), r = &far; look = &blank; } /* and then nothing is known of the chosen one: an empty panel, not another track's */
    }
    const who w = whose(m->media, r->id, r->title);
    if (!same_track(&w, &N.w) || !N.up) N.came = t;
    N.w = w;
    memset(&k, 0, sizeof k);
    k.have = f->have, k.stars = -1, k.match = r->match, k.page = -1;
    copy_text(k.title, sizeof k.title, f->title[0] ? f->title : r->title), copy_text(k.key, sizeof k.key, m->view == BV_PANES && f->key[0] ? f->key : r->key);
    if (f->have) {
        copy_text(k.artist, sizeof k.artist, f->artist), copy_text(k.album, sizeof k.album, f->album), copy_text(k.genre, sizeof k.genre, f->genre), copy_text(k.comment, sizeof k.comment, f->comment);
        copy_text(k.color_name, sizeof k.color_name, f->color_name), copy_text(k.added, sizeof k.added, f->added);
        k.rate = f->rate, k.len_s = f->len_s, k.year = f->year, k.color = f->color, k.stars = f->stars, k.usb = usb, k.bpm = f->bpm;
        k.cover_n = N.cn, k.cover_waits = f->art && !N.cn && t - N.came < 1000000000LL;
    }
    if (!k.bpm) { unsigned a = 0, b = 0; if (sscanf(r->bpm, "%u.%1u", &a, &b) >= 1 && a < 1000) k.bpm = a * 100 + b * 10; }
    k.wave_n = wave_of(&w, look, &g, m->medium_rgb), k.no_wave = !k.wave_n && same(&N.none, &w);
    k.wave_rgb = g.rgb != NULL || g.row != NULL;
    const int pages = ib_pages(&k);
    if (pages > 1) { const int64_t p = (t - N.came) / PAGE_NS; if (p < 3 * pages) k.page = (int)(p % pages); }
    if (m->cue_on && r->id && m->cue_id == r->id) ib->head = 20 + (int)(m->cue_pos * (IB_W - 40));
    if (N.n && !memcmp(&k, &N.m, sizeof k)) return;
    ib_paint(px, &k, N.cn ? N.cov : NULL, BR_COVER, BR_COVER, k.wave_n ? &g : NULL);
    FILM(film_list_info(&k, k.wave_n ? &g : NULL, N.cn ? N.cov : NULL));
    N.m = k;
    int x0 = IB_W, y0 = IB_H, x1 = 0, y1 = 0;
    for (int y = 0; y < IB_H; y++) {
        const uint32_t *a = px + y * IB_W, *b = N.px + y * IB_W;
        if (!memcmp(a, b, IB_W * 4)) continue;
        int p = 0, q = IB_W;
        while (a[p] == b[p]) p++;
        while (a[q - 1] == b[q - 1]) q--;
        if (p < x0) x0 = p;
        if (q > x1) x1 = q;
        if (y < y0) y0 = y;
        y1 = y + 1;
    }
    if (x1 <= x0) return; /* it looks the same */
    memcpy(N.px, px, sizeof px), N.n++;
    ib->x0 = (short)x0, ib->y0 = (short)y0, ib->x1 = (short)x1, ib->y1 = (short)y1;
}
/* what to lay over the list now. shows: our Browse is on the screen already. 1: it moves */
static int info_step(const br_model *m, const br_look look[2][BR_ROWS], int usb, int shows, int64_t t, br_ib *ib)
{
    const int up = (m->view == BV_LIST || m->view == BV_PANES) && m->info.on, kind = m->view * 8 + (m->menu_n < 0 ? 0 : m->menu_n ? 1 : 2) + (m->x0 != 0) * 4, i = m->l[0].sel - m->l[0].first;
    static const br_look none;
    if (up) info_picture(m, i >= 0 && i < m->l[0].n ? &look[0][i] : &none, usb, t, ib);
    else N.since = 0;
    if (m->view == BV_PANES || !shows || kind != N.kind) N.s = up ? (in_slide){ IN_THERE, 0, t } : (in_slide){ IN_SHUT, IN_W, t }; /* it comes with its list, and goes with it */
    else in_slide_step(&N.s, up, t, 8000000);
    N.kind = kind, N.up = up;
    ib->on = N.s.ph != IN_SHUT, ib->dx = N.s.dx * IB_OUT / IN_W, ib->still = N.s.ph == IN_THERE, ib->px = N.px, ib->n = N.n;
    if (!ib->on) ib->head = -1;
    return in_slide_moves(&N.s);
}
/* Require one playing master. BrowserData supplies IDs only for decks
 * on the selected medium. Cross-check the loader's independently sampled
 * TrackID when present and the actual title in this stick's export. */
static mt_master master_tags(const br_model *m, const br_deck deck[2], uint32_t version)
{
    mt_master out = { 0 };
    if (!m->media || deck[0].master == deck[1].master) return out;
    const br_deck *a = &deck[deck[1].master != 0];
    const int d = a->deck;
    if (d < 0 || d > 3 || !a->loaded || !*a->title || !m->deck_id[d] || ns_uncertain(S, d)) return out;
    const uint32_t play = ns_u32(&S->touch.play[d]);
    const uint64_t gate = ns_gate(S, d);
    const uint32_t id = m->deck_id[d];
    if ((play & 3) != 3) return out;
    if (gate) {
        const ns_load *l = &S->load[d];
        const uint32_t seq = ns_u32(&l->seq);
        const uint32_t gen = l->order.gen;
        const ns_tid tid = l->order.tid;
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (!ns_confirmed(gate) || (seq & 1) || seq != ns_u32(&l->seq) || gate != ns_gate(S, d) ||
            gen != (uint32_t)(gate >> 32) || tid.id != id || (tid.media & 0xffffffffffffull) != m->media) return out;
    }
    pthread_mutex_lock(&Q.mu);
    if (Q.tags && Q.lib_n == version && Q.lib_media == m->media &&
        pdb_lookup(Q.lib, Q.nlib, id, a->title, 0) && pdb_tags_of(Q.tags, &m->f.mytag, id, &out))
        out.deck = d, out.play = play, out.gen = (uint32_t)(gate >> 32);
    pthread_mutex_unlock(&Q.mu);
    return out;
}
static void *painter(void *u)
{
    (void)u;
    static br_model m;
    static br_look look[2][BR_ROWS];
    static uint8_t w[NPIC][BR_WAVE][3];
    static nt_raster color[NPIC];
    static uint32_t a[NPIC][BR_ART * BR_ART], wn[NPIC], an[NPIC];
    static br_big big;
    who big_of = { 0 };
    static br_pop pop;
    static mc_pic msg;
    static br_deck deck[2];
    static cd_track map[2];
    uint32_t turn = 0, lib_n = 0, serial = 0, mine_was = 0, offered = 0;
    br_keys keys = { 0 };
    int on = 0, ok = 0, hand = 0, moves = 0, usb = 0, held = 0;
    uint8_t beat = 0;
    int64_t told = 0;
    setpriority(PRIO_PROCESS, 0, 5);
    if (!open_window()) { say("browse: no window: the stock screen stays"); return NULL; }
    int64_t offer_list = now_ns() + 1000000000LL, offer_x = offer_list;
    while (!__atomic_load_n(H0st.quit, __ATOMIC_RELAXED)) {
        const int64_t now = now_ns();
#if BR_SOURCE
        /* Even a stream of cancelled paints must honour the cutoff. */
        if (icon.until && now>=icon.until) br_picture_open(1,1,OPEN_NO,NULL,0,NULL);
#endif
        ns_window_offer(S, W.d, W.w, NS_WIN_BROWSE, now, &offer_list);
        ns_window_offer(S, W.d, g_x, NS_WIN_X, now, &offer_x);
        /* something new, or the decks' time again */
        struct timespec ts;
        pthread_mutex_lock(&Q.mu);
        if ((Q.ok && Q.gap && !Q.m.frame) || (Q.turn == turn && Q.lib_n == lib_n && Q.big.n == big.n && Q.whole.n == N.big.n && Q.held == held && !memcmp(&Q.keys, &keys, sizeof keys))) {
            clock_gettime(CLOCK_MONOTONIC, &ts);
            ts.tv_nsec += on && (tag_page(&m) || (BR_SHORT && m.view==BV_SHORT)) ? 8000000 : moves ? 9000000 : on ? 33000000 : 200000000;
            if (ts.tv_nsec >= 1000000000) ts.tv_nsec -= 1000000000, ts.tv_sec++;
            /* Do not wait for a reader poll (or a slow new list) to
             * uncover a possible dialog. Only tell() cancels the alarm. */
            if (Q.source_until && ts.tv_sec*1000000000LL+ts.tv_nsec>Q.source_until)
                ts=(struct timespec){Q.source_until/1000000000LL,Q.source_until%1000000000LL};
#if BR_SOURCE
            if (icon.until && ts.tv_sec*1000000000LL+ts.tv_nsec>icon.until)
                ts=(struct timespec){icon.until/1000000000LL,icon.until%1000000000LL};
#endif
            pthread_cond_timedwait(&Q.go, &Q.mu, &ts);
        }
        if (Q.source_until && now_ns()>=Q.source_until) Q.ok=0, Q.source_until=0;
        hand = Q.hand;
        const int64_t age=now_ns()-atomic_load(&g_seen);
        const int delayed=age>=EAR_STALE_NS;
        const int gap=Q.gap || delayed;
        if (Q.ok && delayed) __atomic_fetch_or(&S->br_block,NS_BLOCK_LIST|NS_BLOCK_KEYS,__ATOMIC_RELEASE);
        const unsigned resume = gap ? 0 : __atomic_load_n(&S->br_block, __ATOMIC_ACQUIRE);
        ok = Q.ok && age<=STALE_NS;
        if (ok && gap && !Q.m.frame) {
            if (!on) { pthread_mutex_unlock(&Q.mu); usleep(1000); continue; }
            /* The reader withdrew the grant. Leave the actual pixels alone,
             * but keep telling the core the painter is alive. In particular
             * inner_fresh is now false and must not starve br_beat. */
            pthread_mutex_unlock(&Q.mu);
#if BR_SOURCE
            if (icon.until) {
                const int row=g_want/OPEN_ROW-1;
                if (!icon_allowed() || icon_update(row,row)) br_picture_open(1,1,OPEN_NO,NULL,0,NULL);
            }
#endif
            if (!++beat) beat=1;
            __atomic_store_n(&S->br_beat,beat,__ATOMIC_RELEASE);
            placed(now_ns());
            continue;
        }
        if (!ok && Q.ok && on) say("browse: stock: 5 s without reader");

        if (ok && (!on || turn != Q.turn || lib_n != Q.lib_n)) {
            m = Q.m;
            for (int i = 0; i < NPIC; i++) {
                if (wn[i] != Q.ws[i].n) {
                    wn[i] = Q.ws[i].n;
                    if (Q.rgb[i]) color[i] = Q.color[i];
                    else memcpy(w[i], Q.w[i], sizeof w[i]);
                }
                if (an[i] != Q.as[i].n) an[i] = Q.as[i].n, memcpy(a[i], Q.a[i], sizeof a[i]);
            }
            memset(look, 0, sizeof look);
            const int lib = Q.lib && Q.lib_media == m.media;
            for (int p = 0; p < 2; p++) for (int i = 0; i < m.l[p].n; i++) {
                const int x = Q.wave[p][i], y = Q.art[p][i];
                br_look *o = &look[p][i];
                if (x >= 0) o->wave = (const uint8_t (*)[3])w[x], o->wave_n = wn[x], o->rgb = Q.rgb[x] ? &color[x] : NULL;
                if (y >= 0) o->art = a[y], o->art_n = an[y];
                if (lib && m.l[p].tracks) { const pdb_track *k = pdb_lookup(Q.lib, Q.nlib, m.l[p].row[i].id, m.l[p].row[i].title, 0); o->color = k ? k->color : 0; }
            }
        }
        turn = Q.turn, lib_n = Q.lib_n, held = Q.held, keys = Q.keys;
        if (big.n != Q.big.n) big = Q.big, big_of = Q.big_of;
        if (ok) usb = Q.lib && Q.lib_media == m.media ? Q.usb : 0;
        info_take(&m);
        if (m.search) m.keys = m.win.kind ? (br_keys){ 0 } : keys;
        if (pop.n != Q.pop.n) pop = Q.pop;
        if (msg.n != Q.msg.n) msg = Q.msg;
        pthread_mutex_unlock(&Q.mu);
        if (!ok) {
            ns_publish(S, NS_KEYS, 0);
            ns_publish(S, NS_LIST, 0);
            ear_offer(0, 0);
            if (on && hand && !hand_over(&beat)) continue;
            if (on) br_picture_open(1, 0, OPEN_NO, NULL, 0, NULL), on = 0;
            __atomic_store_n(&S->br_beat, 0, __ATOMIC_RELEASE), __atomic_store_n(&S->br_ib, 0, __ATOMIC_RELEASE), __atomic_store_n(&S->br_win, 0, __ATOMIC_RELEASE), placed(0);
            if (__atomic_load_n(&S->touch.cover, __ATOMIC_ACQUIRE)) __atomic_store_n(&S->touch.uncovered, now_ns(), __ATOMIC_RELEASE);
            __atomic_store_n(&S->touch.cover, 0, __ATOMIC_RELEASE);
            moves = 0;
            continue;
        }
        for (int i = 0; i < 2; i++) {
            H0st.deck(i, &deck[i], &map[i]);
            ms_footer(deck[i].deck, m.caution[i], P->other_error[i]); /* may change without a new list */
        }
        static cd_readout precision[4];
        br_precision(&m,deck,precision,__atomic_load_n(&S->bpm_two,__ATOMIC_ACQUIRE)==1);
        br_rect r[BR_PARTS];
        const int64_t t0 = now_ns();
        P->card = m.box ? (br_card){ msg.n, MC_X, 1 - MC_EDGE, MC_W, msg.h, &msg.px[0][0] } : (br_card){ 0 };
        P->pop = m.pop.on ? &pop : NULL, P->now = t0 / 1000000;
        moves = info_step(&m, (const br_look (*)[BR_ROWS])look, usb, on, t0, &P->ib);
        uint32_t mine = 0; /* the fingers that INFO takes: from before it is seen until it is gone. A message lies over all, and is for the deck */
        if (m.view == BV_LIST && P->ib.on) { int a, b; br_ib_heading(&m, &a, &b), mine = ns_ib(m.menu_n < 0, a, b) | (m.box ? NS_IB_PASS : 0) | (m.search && m.keys.up ? NS_IB_KEYS : 0); }
        /* Q.keys can change without Q.turn. Retire a page before painting,
         * and never revoke it just because the results need a new grant. */
        const unsigned page = bw_keyboard(&m);
        const int new_page = (resume & NS_BLOCK_KEYS) || page != ns_key_page(ns_face(S, NS_KEYS));
        if (new_page) ns_publish(S, NS_KEYS, 0);
        const uint64_t face = ns_face(S, NS_LIST);
        const int tags = tag_page(&m);
        const unsigned epoch = atomic_load(&g_mt_epoch);
        const mt_master master = tags ? master_tags(&m, deck, lib_n) : (mt_master){ 0 };
        const int change = resume || (
#if BR_INNER
            br_inner(m.view) ? !ns_has(face,NS_LIST_INNER) || (face>>32)!=m.inner_id :
            ns_has(face,NS_LIST_INNER) ||
#endif
            !face || mine != mine_was || m.keys.up != g_offer.keys.up ||
            (tags ? !ns_has(face, NS_LIST_TAGS) || g_mt_seen != epoch || g_mt_lib != lib_n ||
                    memcmp(&master, &P->tags.master, sizeof master) || (turn != offered && !same_page(&m, &g_offer))
                  : turn != offered && !bw_same(&m, &g_offer)));
        if (change) ns_publish(S, NS_LIST, 0);
        if (tags) {
            if (!same_page(&m, &g_offer)) P->tags.scroll = 0;
            if (change) P->tags.preview = 0;
            pr_mt_frame(S, change ? 0 : face, &m.f.mytag, &master, t0, &P->tags);
            if (!change && (int)ns_said(face) != P->tags.scroll)
                __atomic_store_n(&S->touch.since[NS_LIST], INT64_MAX, __ATOMIC_RELEASE);
        }
        if (mine) __atomic_store_n(&S->br_ib, mine, __ATOMIC_RELEASE);
        int its = 0; /* the wave under the finger is of the row that is held */
        for (int p = 0; big.n && m.cue_on && p < 2; p++) for (int i = 0; i < m.l[p].n && m.l[p].tracks; i++) if (m.l[p].row[i].id == m.cue_id) { const who w = whose(m.media, m.cue_id, m.l[p].row[i].title); its |= same(&w, &big_of); }
        /* a small window: its fingers too, from before it is seen. A message lies over it, and is for the deck */
        const uint32_t takes = m.box ? 0 : bw_takes(&m.win);
        if (takes) __atomic_store_n(&S->br_win, takes, __ATOMIC_RELEASE);
        P->held = held;
#if BR_SHORT
        if (m.view==BV_SHORT) {
            uint64_t hit=ns_face(S,0);
            uint32_t age=(uint32_t)(t0/1000000)-ns_tap_n(hit);
            P->held=!m.shortcut.message && !change && age<90 && ns_inner_ready(S,face,t0) ?
                sh_hit(&m.shortcut,ns_tap_x(hit),ns_tap_y(hit)) : 0;
        }
#endif
#if BR_SOURCE
        if ((m.view==BV_SOURCE && m.source.n) ||
            ((m.view==BV_PANES || m.view==BV_LIST) && cd_service((m.media>>32)&31))) {
            static int from;
            int pid=__atomic_load_n(&S->br_pid,__ATOMIC_ACQUIRE);
            if (pid!=from) { shared_mark(pid, CD_LOCAL, &P->marks); from=pid; }
        }
#endif
        /* the finger on INFO's wave: only while it stands, with a wave on it of the chosen track, and the list has its small ones (PREVIEW is on): one of them is what the engine holds (press.c) */
        int small = 0;
        for (int i = 0; i < m.ncol; i++) small |= m.col[i].id == BC_PREVIEW;
        const uint32_t ear = P->ib.on && P->ib.still && m.view == BV_LIST && !m.search && !m.box && !takes && small && N.m.wave_n && N.w.id == m.info.id && N.w.media == m.media ? N.w.id : 0;
        if (!ear || ear != g_ear_at.id || m.media != g_ear_at.media) ear_offer(0, 0); /* before anything else is seen there */
        if (m.win.kind == BW_LOAD) for (int i = 0; i < 4; i++) H0st.track(i, P->who[i], sizeof P->who[i]);
        const int n = br_paint(P, &m, (const br_look (*)[BR_ROWS])look, deck, its ? &big : NULL, r);
        const int64_t t2 = now_ns();
#if BR_INNER
        if (!m.frame && br_inner(m.view) && !ns_inner_fresh(S,m.inner_id,t2)) {
            P->bg_is=0; /* A skipped damage pass must be redrawn in full. */
            continue;
        }
#endif
        FILM(film_browse(P, &m, (const br_look (*)[BR_ROWS])look, deck, its ? &big : NULL, r, n));
        int64_t stood = 0; /* for the core to put the window up */
        ar_rect v[BR_PARTS];
        int damage = 0;
        for (int i = 0; i < n; i++) put(&r[i]);
        if (on) { /* a single row is 22 times as long as high, the scroll bar 70: the chip that turns the picture refuses such (area.h) */
            for (int i = 0; i < n; i++) v[i] = (ar_rect){ r[i].x, r[i].y, r[i].w, r[i].h };
            damage = ar_plan(v, n, BR_W, BR_H);
        }
        else {
            XClearArea(W.d, W.w, 0, 0, 0, 0, False);
            XSync(W.d, False);
            stood = now_ns();
            for (int i = 0; i < 40 && __atomic_load_n(&S->visible, __ATOMIC_ACQUIRE) && !(__atomic_load_n(&S->br_up, __ATOMIC_ACQUIRE) && above()); i++) usleep(3000);
            stood = now_ns() - stood;
        }
        int back = 0;
        for (const int64_t w0 = now_ns(); !on;) { /* a finger that the stock screen has goes first: a second one would go through our picture (next-screen.c, pass_glass()) */
            __atomic_store_n(&S->touch.cover, 1, __ATOMIC_SEQ_CST);
            if (!__atomic_load_n(&S->touch.glass, __ATOMIC_SEQ_CST) || now_ns() - w0 > 11000000000LL) break;
            __atomic_store_n(&S->touch.cover, 0, __ATOMIC_SEQ_CST);
            usleep(2000);
            pthread_mutex_lock(&Q.mu);
            back = !Q.ok || Q.turn != turn;
            pthread_mutex_unlock(&Q.mu);
            if (back || !__atomic_load_n(&S->visible, __ATOMIC_ACQUIRE)) { back = 1; break; }
        }
#if BR_INNER
        if (!m.frame && br_inner(m.view) && !ns_inner_fresh(S,m.inner_id,now_ns())) back=1;
#endif
        pthread_mutex_lock(&Q.mu);
        back |= !Q.ok || (Q.gap && !m.frame) || (m.frame && Q.turn!=turn);
        pthread_mutex_unlock(&Q.mu);
        if (back) { P->bg_is=0; continue; } /* another picture by now */
        __atomic_store_n(&S->touch.cover, 1, __ATOMIC_SEQ_CST);
        if (!++beat) beat = 1;
        __atomic_store_n(&S->br_beat, beat, __ATOMIC_RELEASE); /* before it shows: a program that ends or hangs here leaves nothing up that the mod takes for hidden */
        br_picture_open(on, 1, open_of(&m), v, damage, &m);
        atomic_store(&Q.painted,turn);
        on = 1;
        if (tags && P->tags.landed && n) {
            static int logged;
            if (logged++ < 120) say("MY TAG: contact to XSync %.1f ms", (double)(now_ns() - P->tags.landed) * 1e-6);
        }
        if (!mine) __atomic_store_n(&S->br_ib, 0, __ATOMIC_RELEASE);
        if (!takes) __atomic_store_n(&S->br_win, 0, __ATOMIC_RELEASE);
        if (ear) ear_offer(m.media, ear); /* seen now */
        if (m.frame) {
            ns_publish(S, NS_LIST, 0);
            ns_publish(S, NS_KEYS, 0);
            placed(now_ns());
            continue;
        }
        if (new_page && page) ns_grant(S, ns_picture(NS_KEYS, ++serial, page), now_ns());
        if (change) {
            pthread_mutex_lock(&g_offer_mu);
            g_offer = m, g_mt_seen = epoch, g_mt_lib = lib_n;
            pthread_mutex_unlock(&g_offer_mu);
            mine_was = mine;
#if BR_INNER
            if (br_inner(m.view)) {
                int64_t at=now_ns();
                if (ns_inner_fresh(S,m.inner_id,at))
                    ns_grant(S,ns_picture(NS_LIST,m.inner_id,inner_places(&m)),at);
            } else
#endif
            if (!tags || (atomic_load(&g_mt_ok) && epoch == atomic_load(&g_mt_epoch)))
                ns_grant(S, ns_picture(NS_LIST, ++serial, tags ? NS_LIST_TAGS | ((unsigned)P->tags.scroll << 13) : m.win.kind | (unsigned)!!m.box << 3 | (m.keys.up && !m.box ? NS_LIST_KEYS : 0)), now_ns());
        }
        else if (tags && (int)ns_said(face) != P->tags.scroll) {
            /* The serial identifies the catalog. A new landing also owns the
             * exact offset on glass, even during a long queued stock drag. */
            ns_grant(S, (face & ~(uint64_t)NS_SAYS) | ((uint64_t)P->tags.scroll << 17), now_ns());
        }
        pthread_mutex_lock(&g_offer_mu); /* what a deck's button says is for its own finger alone: it does not make another picture for the rest */
        for (int d = 0; d < 4; d++) { const int is = m.win.kind == BW_LOAD ? bw_deck(&m.win, d) : -1; if (g_said[d].is != is) g_said[d].is = is, g_said[d].since = now_ns(); }
        pthread_mutex_unlock(&g_offer_mu);
        if (resume) resume_list(turn);
        offered = turn;
        const int64_t t1 = now_ns();
        if (n) T.paints++;
        if (t1 - t0 - stood > T.paint_ns) T.paint_ns = t1 - t0 - stood, T.draw_ns = t2 - t0;
        if (stood > T.stood_ns) T.stood_ns = stood;
        placed(t1);
        if (t1 - told > 10000000000LL) {
            if (told) say("browse: 10 s: %d looks, %d changes read (longest %.1f ms, most %lu copies), %d drawings (longest %.1f ms, %.1f of it ours, the rest X's), the window waited %.1f ms", (int)T.looks, (int)T.reads, (double)T.read_ns * 1e-6, (unsigned long)T.calls, T.paints, (double)T.paint_ns * 1e-6, (double)T.draw_ns * 1e-6, (double)T.stood_ns * 1e-6);
            told = t1;
            T.looks = 0;
            T.reads = 0;
            T.calls = 0;
            T.read_ns = 0;
            T.paints = 0, T.paint_ns = T.draw_ns = T.stood_ns = 0;
        }
    }
    return NULL;
}
int br_start(const br_host *h)
{
    H0st = *h;
    pthread_condattr_t attr;
    if (pthread_condattr_init(&attr)) return -1;
    int err = pthread_condattr_setclock(&attr, CLOCK_MONOTONIC) || pthread_cond_init(&Q.go, &attr);
    pthread_condattr_destroy(&attr);
    if (err) return -1;
    pthread_t t;
    void *(*const run[3])(void *) = { painter, reader, library };
    for (int i = 0; i < 3; i++) { if (pthread_create(&t, NULL, run[i], NULL)) return -1; pthread_detach(t); }
    return 0;
}
