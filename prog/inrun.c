/* SPDX-License-Identifier: GPL-3.0-only */
#define _GNU_SOURCE
#include "film.h"
#include "inrun.h"
#include "title_text.h"
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "insm.h"
#include "jpeg.h"
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "info_map.h"
#pragma GCC diagnostic pop

#define MS 1000000LL
#define TURN_US 8000
#define DECKS_NS (100 * MS)
#define LOOK_NS (30 * MS)       /* the stock panel, while it is open; closed: IDLE_NS, only to know that it can be read */
#define IDLE_NS (500 * MS)
#define OK_NS (400 * MS)        /* a look that caught it half way through a change is no reason to give up yet */
#define TAB_NS (1500 * MS)      /* a tab of ours that the engine could not press meanwhile */
#define NOT_NS (500 * MS)       /* the deck program says that the stars cannot be changed: so long, then the frame goes */

static in_host H0;
#define S (H0.S)
static int64_t now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000LL + t.tv_nsec; }

/* ---- between the two threads ---- */
static in_job J;
static _Atomic int J_full, J_moves, g_gl, g_failed, g_off, g_rate_off, g_rate_dry, g_shut;
static _Atomic unsigned g_wants;  /* deck | four << 2 | 8: the panel is to be there */
static _Atomic unsigned g_owes;   /* a bit a deck */
#define NTAP 16
static struct { int x, y; uint64_t id; int64_t at; } g_taps[NTAP];
static _Atomic unsigned g_tap_in, g_tap_out;
const in_job *in_take(void) { return atomic_load_explicit(&J_full, memory_order_acquire) ? &J : NULL; }
void in_done(void) { atomic_store_explicit(&J_full, 0, memory_order_release); }
int in_wants(int four, int *deck)
{
    const unsigned w = atomic_load_explicit(&g_wants, memory_order_acquire);
    *deck = (int)(w & 3);
    return (w & 8) && (int)(w >> 2 & 1) == four && S->info_open;
}
int in_owes(int deck) { return (int)(atomic_load_explicit(&g_owes, memory_order_acquire) >> deck & 1); }
void in_moves(int on) { atomic_store(&J_moves, on); }
void in_ready(int on) { atomic_store(&g_gl, on); }
void in_fail(void) { atomic_store(&g_failed, 1); }
void in_shut(void) { atomic_store(&g_shut, 1); }
void in_opt(int off, int rate_off, int rate_dry) { atomic_store(&g_off, off), atomic_store(&g_rate_off, rate_off), atomic_store(&g_rate_dry, rate_dry), pr_rate_opt(rate_off, rate_dry); }
void in_finger(int x, int y, int64_t at)
{
    const unsigned i = atomic_load(&g_tap_in);
    if (i - atomic_load(&g_tap_out) >= NTAP) return;
    g_taps[i % NTAP].x = x, g_taps[i % NTAP].y = y, g_taps[i % NTAP].id = pr_from, g_taps[i % NTAP].at = at;
    atomic_store_explicit(&g_tap_in, i + 1, memory_order_release);
}

/* ---- the thread's own ---- */
static in_deck D[4];
static struct { uint32_t *px; int w, h; uint32_t n; } C[4]; /* the covers */
static uint32_t g_cover_n;
static struct { int stars; uint32_t n; int not; } K[4]; /* what the deck program itself said of a deck's track (by its number): its stars, -1 not yet; that they cannot be changed */
static uint32_t M_gen[4], M_version[4], g_version;
static uint64_t g_tab_id;
static in_model M[4];            /* as painted last */
static int M_ok[4];
static uint32_t W[IN_H * IN_W], P[4][IN_H * IN_W]; /* the painting, and what the chip has of each deck */
static int P_four[4] = { -1, -1, -1, -1 };
static struct im_info I;
static int64_t I_at, I_ok, I_other; /* the last look, the last good one, since when a question that is not ours is up */
static in_rate R;
static int g_view, g_tab = -1;   /* the deck that shows; the tab that is asked for */
static int64_t g_tab_at, g_tab_landed;
static uint32_t g_tab_n, g_shut_n;

/* a cover: the larger copy beside it first. At most IN_COVER pixels a side stay */
static uint32_t *cover_file(const char *root, const char *art, int large, int *w, int *h)
{
    char p[700];
    struct stat st;
    const char *dot = strrchr(art, '.');
    if (!dot) return NULL;
    if (snprintf(p, sizeof p, "%s%.*s%s%s", root, (int)(dot - art), art, large ? "_m" : "", dot) >= (int)sizeof p) return NULL;
    const int fd = plain_open(p);
    if (fd < 0) return NULL;
    uint32_t *o = NULL;
    if (fstat(fd, &st) == 0 && st.st_size > 0 && st.st_size <= JP_FILE) {
        uint8_t *b = malloc((size_t)st.st_size);
        size_t k = 0;
        for (ssize_t r; b && k < (size_t)st.st_size && (r = read(fd, b + k, (size_t)st.st_size - k)) > 0;) k += (size_t)r;
        if (b) o = jpeg_read(b, k, w, h);
        free(b);
    }
    close(fd);
    return o;
}
static void cover(int k)
{
    free(C[k].px), memset(&C[k], 0, sizeof C[k]);
    if (!D[k].t.have || !D[k].t.art[0]) return;
    int w = 0, h = 0;
    uint32_t *a = cover_file(D[k].root, D[k].t.art, 1, &w, &h);
    if (!a) a = cover_file(D[k].root, D[k].t.art, 0, &w, &h);
    if (!a) return;
    const int most = w > h ? w : h;
    if (most > IN_COVER) { /* by area */
        const int nw = w * IN_COVER / most > 0 ? w * IN_COVER / most : 1, nh = h * IN_COVER / most > 0 ? h * IN_COVER / most : 1;
        uint32_t *o = malloc((size_t)nw * (size_t)nh * 4);
        for (int y = 0; o && y < nh; y++) for (int x = 0; x < nw; x++) {
            const int x0 = x * w / nw, x1 = (x + 1) * w / nw > x0 ? (x + 1) * w / nw : x0 + 1, y0 = y * h / nh, y1 = (y + 1) * h / nh > y0 ? (y + 1) * h / nh : y0 + 1;
            unsigned s[3] = { 0, 0, 0 };
            const unsigned n = (unsigned)((x1 - x0) * (y1 - y0));
            for (int j = y0; j < y1; j++) for (int i = x0; i < x1; i++) { const uint32_t v = a[j * w + i]; s[0] += v >> 16 & 255, s[1] += v >> 8 & 255, s[2] += v & 255; }
            o[y * nw + x] = (s[0] + n / 2) / n << 16 | (s[1] + n / 2) / n << 8 | (s[2] + n / 2) / n;
        }
        free(a), a = o, w = nw, h = nh;
    }
    if (a) C[k].px = a, C[k].w = w, C[k].h = h, C[k].n = ++g_cover_n;
}
static void decks(int64_t t)
{
    static in_deck d;
    static int64_t since[4];
    for (int k = 0; k < 4; k++) {
        H0.deck(k, &d);
        if (d.n == D[k].n) { since[k] = 0; continue; }
        /* between two tracks the old one stays: no "No track", no half a panel, unless it lasts (as the cards) */
        if (!d.loaded || !d.done) { if (!since[k]) since[k] = t; if (t - since[k] < 1500 * MS) continue; }
        since[k] = 0;
        /* the bytes of the picture's name decide: a track whose library came later keeps no old cover */
        const int same = d.t.have == D[k].t.have && !strcmp(d.t.art, D[k].t.art) && !strcmp(d.root, D[k].root);
        D[k] = d;
        if (!same) cover(k);
        K[k].stars = -1, K[k].not = 0, K[k].n = d.n;
    }
}
/* the stock panel */
static void look(int64_t t)
{
    char name[32];
    ea view = 0;
    static struct im_info i;
    I_at = t;
    if (!br_view(name, sizeof name, &view) || strcmp(name, "WaveformView") || !im_read(view, &i)) return;
    title_compose(i.title);
    I = i, I_ok = t;
    /* a rating given on the deck goes to the stick's exportLibrary.db only (seen in the emulator, 2026-12-26): export.pdb keeps the old stars. So the
     * deck program's own word counts, also while the panel is closed: then of the deck whose tab was chosen last */
    if (I.loaded && I.info_stars >= 0 && D[I.deck].loaded && !strncmp(I.title, D[I.deck].title, 120)) K[I.deck].stars = I.info_stars;
    pr_req q;
    pr_get(NULL, &q);
    if (!I.popup || q.state == PR_WORKING || pr_owes()) I_other = 0;
    else if (!I_other) I_other = t;
}
/* the deck program's own word on the track that shows: may it be rated now, and which one is it */
static in_now word(int64_t t)
{
    in_now w = { 0, { 0, 0, 0, 0, 0 } };
    const int d = I.deck;
    if (!S->info_open || t - I_ok > 200 * MS || !I.open || d < 0 || d != g_view || !I.loaded || !D[d].loaded) return w;
    if (strncmp(I.title, D[d].title, 120)) return w;
    w.q = (pr_stars){ d, I.info_stars, 0, I.media, I.id };
    w.able = !atomic_load(&g_rate_off) && im_rateable(I.media) && I.info_stars >= 0 && I.info_stars == I.stars && (I.can || I.popup);
    return w;
}
static void model(int k, in_model *m, int four)
{
    const in_deck *d = &D[k];
    memset(m, 0, sizeof *m);
    m->deck = k, m->four = four, m->pick = -1, m->stars = -1;
    for (int i = 0; i < 4; i++) m->on |= (D[i].loaded != 0) << i;
    if (!(m->have = d->loaded)) return;
    if (d->t.have) m->t = d->t, m->stars = d->t.stars;
    else snprintf(m->t.artist, sizeof m->t.artist, "%s", d->artist), m->t.len_s = d->len_s > 0 && d->len_s < 360000 ? (int)d->len_s : 0, m->t.bpm = d->bpm > 1 && d->bpm < 1000 ? (uint32_t)(d->bpm * 100 + .5) : 0;
    if (!m->t.title[0]) snprintf(m->t.title, sizeof m->t.title, "%s", d->title);
    m->t.id = 0, m->t.stars = 0, m->t.art[0] = 0, m->t.key[0] = 0; /* nothing of these is drawn: they make no new picture */
    memcpy(m->key, d->key, sizeof m->key), m->usb = d->usb, m->cover_n = C[k].n;
    if (K[k].stars >= 0) m->stars = K[k].stars;
    m->can = d->t.have && !K[k].not && !atomic_load(&g_rate_off);
    if (R.deck == k && R.n == d->n) m->pick = R.pick, m->say = R.say;
}
/* one picture, when there is something new and the last one is with the chip. The deck that shows goes first. 1: handed over */
static int paint(int four)
{
    unsigned owes = 0;
    int did = 0;
    const int full = atomic_load(&J_full) || atomic_load(&J_moves);
    for (int j = 0; j < 4; j++) {
        const int k = (g_view + j) & 3;
        static in_model m;
        model(k, &m, four);
        if (M_ok[k] && M_gen[k] == D[k].n && !memcmp(&m, &M[k], sizeof m)) continue;
        if (full || did) { owes |= 1u << k; continue; }
        in_paint(W, &m, C[k].px, C[k].w, C[k].h);
        int x0 = IN_W, y0 = IN_H, x1 = 0, y1 = 0;
        if (P_four[k] != four) x0 = y0 = 0, x1 = IN_W, y1 = four ? IN_H4 : IN_H;
        else for (int y = 0; y < IN_H; y++) {
            const uint32_t *a = W + y * IN_W, *b = P[k] + y * IN_W;
            if (!memcmp(a, b, IN_W * 4)) continue;
            int l = 0, r = IN_W;
            while (a[l] == b[l]) l++;
            while (a[r - 1] == b[r - 1]) r--;
            if (l < x0) x0 = l;
            if (r > x1) x1 = r;
            if (y < y0) y0 = y;
            y1 = y + 1;
        }
        /* another number for a finger (shared.h): the same picture may be of another track. The legend while it is saved is not another picture: nothing there takes a finger then */
        const int saving = R.asked && R.deck == k && M_gen[k] == D[k].n;
        if (!saving) M_version[k] = ++g_version;
        J.version = M_version[k];
        FILM(static unsigned serial; J.film_id = ++serial; film_panel(J.film_id, &m, C[k].px, C[k].w, C[k].h));
        M[k] = m, M_ok[k] = 1, M_gen[k] = D[k].n;
        if (x1 <= x0) x0 = y0 = 0, x1 = y1 = 1;
        memcpy(P[k], W, sizeof W), memcpy(J.px, W, sizeof W), P_four[k] = four;
        J.deck = k, J.four = four, J.x0 = x0, J.y0 = y0, J.x1 = x1, J.y1 = y1;
        atomic_store_explicit(&J_full, 1, memory_order_release);
        did = 1;
    }
    if (atomic_load(&J_full)) owes |= 1u << J.deck;
    atomic_store_explicit(&g_owes, owes, memory_order_release);
    return did;
}
static void fingers(int64_t t, int four)
{
    while (atomic_load(&g_tap_out) != atomic_load_explicit(&g_tap_in, memory_order_acquire)) {
        const unsigned i = atomic_load(&g_tap_out);
        const int x = g_taps[i % NTAP].x, y = g_taps[i % NTAP].y;
        const uint64_t id = g_taps[i % NTAP].id;
        const int64_t at = g_taps[i % NTAP].at;
        atomic_store(&g_tap_out, i + 1);
        if (!ns_live_contact(S,at)) continue;
        static in_model m;
        int n = 0;
        const in_now w = word(t); /* for each finger anew: the one before it may have gone to another deck, whose track the stock panel does not show yet */
        model(g_view, &m, four);
        if (id && (!ns_current(S, id) || !ns_has(id, NS_INFO) || M_gen[g_view] != D[g_view].n ||
            ns_said(id) != (M_version[g_view] & 32767) || memcmp(&m, &M[g_view], sizeof m) || R.asked)) continue;
        pr_from = id ? ns_took(S, id, in_tap(&m, x, y, &n) == IN_HIT_TAB ? -1 : g_view) : 0;
        switch (in_tap(&m, x, y, &n)) {
        case IN_HIT_TAB:
            if (n == g_view) break;
            if (!R.asked) in_rate_clear(&R);
            g_view = g_tab = n, g_tab_at = t, g_tab_n = 0, g_tab_id = pr_from, g_tab_landed = at;
            break;
        case IN_HIT_STAR: in_rate_star(&R, &m, n, &w, D[g_view].n, t); break;
        case IN_HIT_SAVE: in_rate_save(&R, &w, t, pr_rate); break;
        case IN_HIT_X: in_rate_x(&R); break;
        }
        pr_from = 0;
    }
}
/* the tab that the DJ chose on ours, on the stock panel too: both are of one deck, whatever happens after */
static void follow(int64_t t)
{
    pr_req q;
    if (g_tab < 0) { if (I.deck >= 0 && t - I_ok < 200 * MS) g_view = I.deck; return; }
    pr_get(NULL, &q);
    if (R.asked) { g_tab_at = t; return; } /* a rating first */
    if (!g_tab_n) {
        if (I.deck == g_tab) g_tab = -1;
        else if (t - g_tab_at > TAB_NS) g_tab = -1; /* it could not be asked for: back to the deck program's */
        else if (g_tab_id && (!ns_live_contact(S,g_tab_landed) || !ns_current(S, g_tab_id))) g_tab = -1;
        else pr_from = g_tab_id, g_tab_n = pr_tab(g_tab), pr_from = 0;
    } else if (q.n != g_tab_n || q.state != PR_WORKING) {
        if (I_at > g_tab_at && I.deck == g_tab) g_tab = -1;
        else if (q.n != g_tab_n || q.state != PR_DONE || t - g_tab_at > 2 * TAB_NS) g_tab = -1;
    }
}
static void *run(void *a)
{
    (void)a;
    setpriority(PRIO_PROCESS, 0, 5); /* this thread only: as the cards' */
    int64_t seen = 0, painted = 0, not_since = 0, moan = 0, opened = 0;
    int was = 0, up = 0;
    uint8_t beat = 0;
    in_rate_clear(&R);
    for (int k = 0; k < 4; k++) D[k].n = ~0u, K[k].stars = -1;
    while (!__atomic_load_n(H0.quit, __ATOMIC_RELAXED)) {
        usleep(TURN_US);
        const int64_t t = now_ns();
        const int open = S->info_open != 0, four = __atomic_load_n(&S->decks, __ATOMIC_ACQUIRE) == 4;
        const int live = __atomic_load_n(&S->visible, __ATOMIC_ACQUIRE) && !atomic_load(&g_off) && atomic_load(&g_gl) && S->pr_finger; /* pr_finger: a firmware that is known, and stock buttons can be pressed */
        if (!live) { /* our picture is away: nothing is read, nothing offered */
            __atomic_store_n(&S->in_ready, 0, __ATOMIC_RELEASE), atomic_store(&g_wants, 0), up = 0, was = open;
            in_rate_clear(&R), g_tab = -1, I_ok = 0;
            atomic_store(&g_tap_out, atomic_load(&g_tap_in)), atomic_store(&g_shut, 0);
            usleep(20000);
            continue;
        }
        if (t - seen > DECKS_NS) seen = t, decks(t);
        if (open != was) { /* a look of now, not the one from before */
            was = open, up = 0, opened = t;
            if (open) atomic_store(&g_failed, 0), g_tab = -1, not_since = 0;
            I_at = 0;
        }
        if (t - I_at > (open ? LOOK_NS : IDLE_NS)) look(t);
        const int known = I_ok && t - I_ok < (open ? OK_NS : 3 * IDLE_NS) && !I.link;
        const int fit = known && (!open || (!atomic_load(&g_failed) && !(I_other && t - I_other > 80 * MS) && (up || (I.open && I.deck >= 0) || t - opened < OK_NS)));
        if (open && !fit && t - moan > 1000 * MS) moan = t, H0.say("info: the stock panel shows: %s", atomic_load(&g_failed) ? "ours was not ready" : I.link ? "other players are linked" : !known ? "it cannot be read" : I_other ? "its Edit Rating question is open" : "not yet known");
        if (open && fit && I.open && I.deck >= 0) up = 1;
        if (open && fit && up) {
            follow(t);
            fingers(t, four);
            pr_req q;
            pr_get(NULL, &q);
            /* Refresh from EP before dropping the pending stars. A library
             * export can still have the old value after a successful OK. */
            if (R.asked && q.n == R.asked && q.state == PR_DONE) look(t);
            const in_now w = word(t); /* after them: of the deck that shows now */
            in_rate_step(&R, 1, g_view, D[g_view].n, &w, &q, t);
            /* the frame round the stars is drawn before the panel opens; it goes when the deck program disagrees for a while */
            if (w.able || R.asked || g_tab >= 0) not_since = 0, K[g_view].not = w.able ? 0 : K[g_view].not;
            else if (!not_since) not_since = t;
            else if (t - not_since > NOT_NS) K[g_view].not = 1;
            if (atomic_load(&g_shut) && !R.asked && (g_shut_n = pr_shut())) atomic_store(&g_shut, 0);
        } else {
            const in_now w = { 0, { 0, 0, 0, 0, 0 } };
            pr_req q;
            pr_get(NULL, &q);
            in_rate_step(&R, 0, g_view, 0, &w, &q, t);
            atomic_store(&g_tap_out, atomic_load(&g_tap_in));
            if (!open) atomic_store(&g_shut, 0);
        }
        if (open || t - painted > DECKS_NS || atomic_load(&g_owes)) painted = t, paint(four);
        atomic_store_explicit(&g_wants, open && fit && up ? 8u | (unsigned)four << 2 | (unsigned)g_view : 0, memory_order_release);
        if (!fit) beat = 0;
        else if (!++beat) beat = 1;
        __atomic_store_n(&S->in_ready, beat, __ATOMIC_RELEASE);
    }
    return NULL;
}
int in_start(const in_host *h)
{
    H0 = *h;
    pthread_t t;
    if (pthread_create(&t, NULL, run, NULL)) return -1;
    pthread_detach(t);
    return 0;
}
