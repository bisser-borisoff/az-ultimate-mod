/* SPDX-License-Identifier: GPL-3.0-only */
#define _GNU_SOURCE
#include "film.h"
#include "stagerun.h"
#include "stagesm.h"
#include "fx_decode.h"
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <poll.h>
#include <limits.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <sys/eventfd.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>
#define MS 1000000LL
static sg_host H0;
#define S (H0.S)
#define SG_OLD (600 * MS) /* a load moves the memory of the screen for a moment; what was known holds so long */
static int64_t now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000LL + t.tv_nsec; }
/* ---- the looks ---- */
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static sg_now g_now;
static int g_ch;
static int64_t g_now_at;
static _Atomic int64_t g_whole_at; /* the last look at all of it */
static _Atomic uint64_t g_mv[4]; /* track << 32 | valid << 16 | signed ms */
static _Atomic int g_lines = -1;
int sg_moved(int d, uint32_t track, int *ms)
{
    const int64_t at = atomic_load_explicit(&g_whole_at, memory_order_acquire);
    const uint64_t w = atomic_load_explicit(&g_mv[d], memory_order_relaxed);
    *ms = (int16_t)w;
    return w && (uint32_t)(w >> 32) == track && now_ns() - at < SG_OLD;
}
int sg_lines(void) { return atomic_load_explicit(&g_lines, memory_order_relaxed); }
static _Atomic int g_alive, g_sheet_ok;
#define CLOSED_NS (250 * MS)
static void wake(void);
void sg_seen(const sg_now *n, int64_t at, int ch)
{
    if (!n) {
        pthread_mutex_lock(&g_mu);
        g_now_at = at;
        pthread_mutex_unlock(&g_mu);
        return;
    }
    for (int d = 0; d < 4; d++) {
        const uint64_t w = (uint64_t)n->moved_track[d] << 32 | 1u << 16 | (uint16_t)n->moved[d];
        atomic_store_explicit(&g_mv[d], n->moved_ok[d] ? w : 0, memory_order_relaxed);
    }
    pthread_mutex_lock(&g_mu);
    const int changed = !g_now_at || n->open != g_now.open || n->grid != g_now.grid || n->grid_can != g_now.grid_can || ch != g_ch || memcmp(&n->fx, &g_now.fx, sizeof n->fx) || at - g_now_at >= SG_OLD;
    g_now = *n, g_ch = ch, g_now_at = at;
    atomic_store(&g_whole_at, at);
    pthread_mutex_unlock(&g_mu);
    if (atomic_load(&g_alive) && changed) wake(); /* it sleeps while nothing of ours is there */
}
static int seen(sg_now *o, int *ch)
{
    pthread_mutex_lock(&g_mu);
    *o = g_now, *ch = g_ch;
    const int64_t at = g_now_at;
    pthread_mutex_unlock(&g_mu);
    return at && now_ns() - at < SG_OLD;
}
int sg_get(sg_now *o) { int c; return seen(o, &c); }
int sg_grid_ours(void) { sg_now n; return S && atomic_load(&g_alive) && atomic_load(&g_sheet_ok) && sg_get(&n) && n.deck >= 0; }
/* ---- the drawing thread's side ---- */
static _Atomic int g_want, g_moves, g_full;
static sg_job J;
int sg_want(void) { return atomic_load_explicit(&g_want, memory_order_acquire); }
const sg_job *sg_take(void) { return atomic_load_explicit(&g_full, memory_order_acquire) ? &J : NULL; }
void sg_done(void) { atomic_store_explicit(&g_full, 0, memory_order_release); }
void sg_moves(int on) { atomic_store(&g_moves, on); }
/* ---- fingers: from the drawing thread to ours ---- */
static ns_queue g_taps;
static int g_ev = -1;
static void wake(void)
{
    const uint64_t one = 1;
    if (write(g_ev, &one, sizeof one) < 0) {}
}
void sg_wake(void) { if (atomic_load(&g_alive)) wake(); }
int sg_touch(ns_contact c, int there)
{
    if (!atomic_load(&g_alive)) return 0;
    const int four = ns_decks(c.id) == 4, x = ns_tap_x(c.word), y = ns_tap_y(c.word);
    if (ns_kind(c.id) != NS_GRID && !(there ? sg_hit(four, x, y) != SG_HIT_NONE :
            sg_tab_hit(four, x, y))) return 0;
    ns_send(&g_taps, c);
    wake();
    return 1;
}
/* ---- the panel's pictures: two textures, one shows, the other is made ready; what each holds is kept here ---- */
static uint32_t T[2][SG_PH][SG_PW], N[SG_PH][SG_PW];
static int T_four[2] = { -1, -1 }, g_shows = 1; /* which texture shows, or will when the job is done */
static sg_model g_made; static int g_made_ok;
static void paint(const sg_model *m)
{
    if (atomic_load(&g_full) || atomic_load(&g_moves) || (g_made_ok && !memcmp(m, &g_made, sizeof *m))) return;
    const int t = !g_shows;
    int y0 = 0, y1 = sg_ink_h(0); /* both textures: include rows that may show on a later layout */
    sg_paint(N, m);
    if (g_made_ok && T_four[g_shows] == m->four && !memcmp(N, T[g_shows], sizeof N)) { g_made = *m; return; } /* it looks the same */
    if (T_four[t] >= 0) {
        while (y0 < y1 && !memcmp(N[y0], T[t][y0], sizeof N[0])) y0++;
        while (y1 > y0 && !memcmp(N[y1 - 1], T[t][y1 - 1], sizeof N[0])) y1--;
    }
    if (y0 < y1) memcpy(T[t][y0], N[y0], sizeof N[0] * (size_t)(y1 - y0));
    T_four[t] = m->four, g_shows = t, g_made = *m, g_made_ok = 1;
    const unsigned buttons = (unsigned)m->grid | (unsigned)m->grid_can << 1 | (unsigned)m->type << 2;
    J = (sg_job){ (const uint32_t (*)[SG_PW])T[t], t, m->four, y0, y1, J.ticket == INT_MAX ? 1 : J.ticket + 1, buttons };
    FILM(film_effect(J.ticket, m));
    atomic_store_explicit(&g_full, 1, memory_order_release);
}
/* ---- the sheet: a window of its own in ours, whose background is the picture, so X keeps it ---- */
static struct { Display *d; Window w; Pixmap m; GC g; XImage *im; int up, y, h; sg_sheet had; int ok; } X;
static uint32_t X_px[140 * NS_W];
static int sheet_open(void)
{
    if (!(X.d = XOpenDisplay(getenv("DISPLAY") ? NULL : ":0"))) return 0;
    const int s = DefaultScreen(X.d);
    XSetWindowAttributes a = { .background_pixmap = None, .event_mask = 0 };
    X.w = XCreateWindow(X.d, H0.window, 0, 424 - NS_GEO[1].wy, NS_W, 140, 0, CopyFromParent, InputOutput, CopyFromParent, CWBackPixmap | CWEventMask, &a);
    X.m = XCreatePixmap(X.d, X.w, NS_W, 140, (unsigned)DefaultDepth(X.d, s));
    X.g = XCreateGC(X.d, X.m, 0, NULL);
    X.im = XCreateImage(X.d, DefaultVisual(X.d, s), (unsigned)DefaultDepth(X.d, s), ZPixmap, 0, (char *)X_px, NS_W, 140, 32, NS_W * 4);
    if (!X.g || !X.im) return 0;
    if (H0.shape) H0.shape(X.d, X.w, 2 /* ShapeInput */, 0, 0, NULL, 0, 0, 0); /* our presses go through it, as through all of ours */
    XSetWindowBackgroundPixmap(X.d, X.w, X.m), XSync(X.d, False);
    return 1;
}
static void sheet(const sg_sheet *m, uint32_t tracks) /* NULL: away */
{
    atomic_store_explicit(&g_lines, m ? m->deck : -1, memory_order_relaxed);
    static uint32_t serial;
    if (!m) {
        if (X.up) {
            ns_publish(S, NS_GRID, 0);
            XUnmapWindow(X.d, X.w);
            XSync(X.d, False);
            __atomic_store_n(&S->touch.uncovered, now_ns(), __ATOMIC_RELEASE);
            __atomic_store_n(&S->sheet, 0, __ATOMIC_RELEASE);
            X.up = 0;
        }
        return;
    }
    int shown[2], master[2];
    ns_lights(S, shown, master);
    const unsigned layout = ns_layout_for(S, __atomic_load_n(&S->decks, __ATOMIC_ACQUIRE), shown[0], shown[1]);
    if ((ns_decks((uint64_t)layout << 4) == 4) != m->four) return;
    const uint64_t id = ns_face(S, NS_GRID);
    uint64_t is = ns_picture(NS_GRID, (uint32_t)(id >> 32), layout | (unsigned)m->deck << 7 | (unsigned)m->live << 13);
    const int change = !X.up || !ns_same(id, is) || tracks != __atomic_load_n(&S->touch.grid_tracks, __ATOMIC_ACQUIRE);
    if (!change && X.ok && !memcmp(m, &X.had, sizeof *m)) return;
    if (change) {
        ns_publish(S, NS_GRID, 0);
        is = ns_picture(NS_GRID, ++serial, (unsigned)(is >> 4) & 0xfffffff);
        __atomic_fetch_or(&S->sheet, (uint8_t)(1 + m->four), __ATOMIC_RELEASE);
    }
    /* on the screen's rows: from right under the waves (2 DECK), or all of the lower two cards */
    const int y0 = m->four ? 657 : 424, h = m->four ? 140 : 104;
    FILM(film_sheet(m));
    sg_sheet_paint(X_px, NS_W, 0, y0, NS_W, h, m);
    int a = 0, b = h; /* the rows that are new */
    static uint32_t was[140 * NS_W];
    if (X.up && X.ok && X.had.four == m->four) {
        while (a < b && !memcmp(X_px + a * NS_W, was + a * NS_W, NS_W * 4)) a++;
        while (b > a && !memcmp(X_px + (b - 1) * NS_W, was + (b - 1) * NS_W, NS_W * 4)) b--;
    }
    memcpy(was, X_px, sizeof was);
    if (b > a) XPutImage(X.d, X.m, X.g, X.im, 0, a, 0, a, NS_W, (unsigned)(b - a));
    if (!X.up || X.had.four != m->four) XMoveResizeWindow(X.d, X.w, 0, y0 - NS_GEO[1].wy, NS_W, (unsigned)h), XSetWindowBackgroundPixmap(X.d, X.w, X.m), XMapRaised(X.d, X.w);
    else if (b > a) XClearArea(X.d, X.w, 0, a, NS_W, (unsigned)(b - a), False);
    X.had = *m, X.ok = 1, X.up = 1;
    if (change) {
        XSync(X.d, False);
        __atomic_store_n(&S->sheet, (uint8_t)(1 + m->four), __ATOMIC_RELEASE);
        __atomic_store_n(&S->touch.grid_tracks, tracks, __ATOMIC_RELEASE);
        ns_grant(S, is, now_ns());
    } else if (is != id) XSync(X.d, False), ns_publish(S, NS_GRID, is); /* another button is live now: the same picture says more */
    else XFlush(X.d);
}
/* ---- the thread ---- */
static uint32_t ask_key(int what, int deck) { return what == SK_GRID ? pr_fx(PF_GRID) : what == SK_ZOOM ? pr_fx(PF_ZOOM) : pr_grid(deck, what); }
static uint32_t ask_door(int to) { return pr_fx(to ? PF_OPEN : PF_SHUT); }
static void *run(void *u)
{
    (void)u;
    static sg_door D = { .to = -1 };
    static sg_keys K = { .now = -1 };
    static sg_now fresh; /* read for the finger that opens the panel: what was looked at last is up to CLOSED_NS old */
    int channel = 0;
    int64_t fresh_at = 0, laid = 0, back = 0; /* back: since when our screen shows */
    int owed = 0; /* shut, and its picture is not the deck's yet */
    uint64_t door = 0, selecting = 0; /* the pictures (shared.h) of the finger on the handle, and of the one that chose another deck in the sheet */
    uint32_t lost = 0;
    setpriority(PRIO_PROCESS, 0, 5); /* this thread only: as the cards' */
    atomic_store(&g_sheet_ok, sheet_open());
    if (!atomic_load(&g_sheet_ok)) H0.say("grid: no window for it: the stock one shows");
    while (!__atomic_load_n(H0.quit, __ATOMIC_RELAXED)) {
        struct pollfd p = { g_ev, POLLIN, 0 };
        const int busy_ = D.n || D.to >= 0 || K.n || K.nk || X.up || (sg_want() && __atomic_load_n(&S->visible, __ATOMIC_ACQUIRE));
        if (poll(&p, 1, busy_ ? 12 : owed ? 100 : -1) > 0) { uint64_t n; if (read(g_ev, &n, sizeof n) < 0) {} }
        const int64_t t = now_ns();
        sg_now n;
        int ch;
        const int known = seen(&n, &ch), visible = __atomic_load_n(&S->visible, __ATOMIC_ACQUIRE), live = visible && S->pr_finger;
        if (!visible) back = 0;
        else if (!back) back = t;
        if (!live || !known) { /* our screen is away, or nothing is known: the tab as always, no panel, no sheet */
            __atomic_store_n(&g_taps.out, __atomic_load_n(&g_taps.in, __ATOMIC_ACQUIRE), __ATOMIC_RELEASE);
            sd_clear(&D), sk_clear(&K), fresh_at = 0;
            if (known) D.was = n.open == 1;
            else D.was = 0;
            if (!known || !live) sheet(NULL, 0);
            /* behind BROWSE nobody looks at the deck program's panel: ours comes back as it was, and the first look after that corrects it */
            if (!known) { if (!S->pr_finger || (visible && t - back > SG_OLD)) atomic_store(&g_want, 0); continue; }
        }
        const int four = __atomic_load_n(&S->decks, __ATOMIC_ACQUIRE) == 4;
        /* before the fingers: a press that failed is over for them */
        pr_req q;
        pr_get(NULL, &q);
        ns_contact c;
        for (int i = 0; i < NS_TAPS; i++) {
            const int got = ns_next(&g_taps, &c, &lost);
            if (!got) break;
            if (got < 0) { sk_clear(&K); break; }
            if (!ns_live_contact(S,c.at) || !ns_current(S, c.id) || t - c.at >= SD_NS) continue;
            const int x = ns_tap_x(c.word), y = ns_tap_y(c.word);
            const unsigned said = ns_said(c.id);
            int b, d = -1;
            if (ns_kind(c.id) == NS_GRID) {
                d = (int)(c.id >> 11 & 3);
                if (!X.up || n.grid != 1 || n.deck != d) continue;
                b = sg_sheet_hit(&X.had, x, y);
                if (b < 0 || !(said & n.live & 1u << b)) continue;
                /* what comes after a tap on another deck, but landed before the sheet showed that one, was meant for none that was to be seen */
                if (b <= SG_RIGHT || b >= SG_D1) { if ((b >= SG_D1 ? b - SG_D1 : ns_side(c.id, b == SG_RIGHT)) != d) selecting = c.id; }
                else if (ns_same(selecting, c.id) && b != SG_CLOSE) continue;
            } else {
                const int there = ns_has(c.id, NS_FX), hit = there ? sg_hit(four, x, y) : SG_HIT_HANDLE;
                if (hit == SG_HIT_HANDLE) {
                    if (sd_want(&D, n.open) != there) continue; /* it has been touched already */
                    int ch_;
                    static sg_now o;
                    if (!there && sg_present(&o, &ch_)) fresh = o, channel = ch_, fresh_at = now_ns();
                    door = ns_took(S, c.id, -1), sd_tap(&D, n.open, c.at);
                    continue;
                }
                /* Zoom and Grid by what the picture said: it shows the last finger's choice at once */
                if (hit == SG_HIT_ZOOM && (said & 1)) b = SK_ZOOM;
                else if (hit == SG_HIT_GRID && (said & 3) == 2) b = SK_GRID;
                else continue;
            }
            if (K.nk < SK_MOST) K.k[K.nk].id = ns_took(S, c.id, d);
            sk_put(&K, b, d < 0 ? 0 : d, c.at);
        }
        if (live) {
            if (!D.n && D.to >= 0 && (!ns_live_contact(S,D.at) || !ns_current(S, door))) sd_clear(&D);
            pr_from = door;
            sd_step(&D, n.open, &q, K.n != 0, t, ask_door);
            while (K.nk && (!ns_live_contact(S,K.k[0].at) || !ns_current(S, K.k[0].id))) K.nk--, memmove(K.k, K.k + 1, sizeof K.k[0] * (size_t)K.nk);
            pr_from = K.nk ? K.k[0].id : 0;
            sk_step(&K, &q, D.n != 0, t, ask_key);
            pr_from = 0;
            if (!K.n && !K.nk) selecting = 0;
        }
        const int want = S->pr_finger && sd_want(&D, n.open); /* also while our screen is away: a load does not shut it */
        const int64_t looked = atomic_load(&g_whole_at);
        if (fresh_at > looked) n.fx = fresh.fx, n.fx_ok = fresh.fx_ok, n.grid_can = fresh.grid_can, ch = channel;
        sg_model m = { .four = four, .known = n.fx_ok, .type = n.fx.type, .on = n.fx.on, .ch = ch, .beat = n.fx.beat, .off = n.fx.off, .ms = n.fx.ms, .len = n.fx.len, .bpm10 = n.fx.bpm10, .tap = n.fx.tap, .q = n.fx.q,
            .at = n.fx.at, .zone = n.fx.zone, .grid = n.grid == 1, .grid_can = n.grid_can };
        const int f = sk_first(&K);
        if (f == SK_GRID) m.grid = 1; /* under the finger at once */
        if (f == SK_ZOOM || f == SG_CLOSE) m.grid = 0;
        /* shut: kept as the deck has it, now and then, so that it can come at once with nothing old in it */
        if (want || !g_made_ok || t - laid >= CLOSED_NS) laid = t, paint(&m);
        owed = visible && !want && !(g_made_ok && !memcmp(&m, &g_made, sizeof m));
        /* it comes when the picture of just this is with the chip */
        if (!want) atomic_store(&g_want, 0);
        else if (g_made_ok && !memcmp(&m, &g_made, sizeof m)) atomic_store(&g_want, J.ticket);
        if (live && n.grid == 1 && n.deck >= 0 && atomic_load(&g_sheet_ok)) {
            const sg_sheet h = { .four = four, .deck = n.deck, .live = n.live, .down = f >= 0 && f < SG_BTNS ? f + 1 : 0 };
            sheet(&h, n.track);
        } else if (live && n.grid != 1) sheet(NULL, 0);
    }
    return NULL;
}
int sg_start(const sg_host *h)
{
    H0 = *h;
    if ((g_ev = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC)) < 0) return -1;
    pthread_t t;
    if (pthread_create(&t, NULL, run, NULL)) return -1;
    pthread_detach(t);
    atomic_store(&g_alive, 1);
    wake();
    return 0;
}
