/* SPDX-License-Identifier: GPL-3.0-only */
#define _GNU_SOURCE
#include "film.h"
#include "toprun.h"
#include "title_text.h"
#include "window_x.h"
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/shape.h>
#include <dlfcn.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/timex.h>
#include <time.h>
#include <unistd.h>
#include "area.h"
#include "press.h"
#include "topjoin.h"
#include "source_title.h"
#pragma GCC diagnostic ignored "-Wunused-function"
#include "top_map.h"

static tp_host H0;
tp_pair tp_strip={.mu=PTHREAD_MUTEX_INITIALIZER};
static ns_queue g_taps;
void tp_finger(int x, int y, int64_t at) { ns_send(&g_taps, (ns_contact){ ns_tap(0, x, y), pr_from, at }); }
static int same_buttons(const tp_model *a, const tp_model *b)
{
    return a->mode == b->mode && a->layout == b->layout && a->rec == b->rec && !memcmp(a->lamp, b->lamp, sizeof a->lamp);
}
static int64_t ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000LL + t.tv_nsec / 1000000; }

/* ---- the window ---- */
static struct { Display *d; Window w; Pixmap m; GC g; XImage *im, *banner; void (*shape)(Display *, Window, int, int, int, XRectangle *, int, int, int); } W;
static uint32_t g_banner[NS_W*TOP_H];
static uint32_t g_px[TOP_W * TOP_H], g_is[TOP_W * TOP_H]; /* drawn just now; what the pixmap holds */
static int open_window(void)
{
    if (!(W.d = XOpenDisplay(getenv("DISPLAY") ? NULL : ":0"))) return 0;
    const int sc = DefaultScreen(W.d);
    const unsigned depth = (unsigned)DefaultDepth(W.d, sc);
    XSetWindowAttributes a;
    memset(&a, 0, sizeof a);
    a.override_redirect = True, a.background_pixmap = None;
    W.w = XCreateWindow(W.d, RootWindow(W.d, sc), -NS_W - 16, 0, NS_W, TOP_H, 0, CopyFromParent, InputOutput, CopyFromParent, CWOverrideRedirect | CWBackPixmap | CWEventMask, &a);
    long pid = getpid();
    XChangeProperty(W.d, W.w, XInternAtom(W.d, "_NET_WM_PID", False), XA_CARDINAL, 32, PropModeReplace, (unsigned char *)&pid, 1);
    ns_window_name(H0.S, W.d, W.w, NS_TTITLE);
    void *xe = dlopen("libXext.so.6", RTLD_NOW);
    if (xe) *(void **)&W.shape = dlsym(xe, "XShapeCombineRectangles");
    if (!W.shape) return 0;
    XRectangle none = { 0, 0, 1, 1 };
    W.shape(W.d, W.w, ShapeInput, 0, 0, NULL, 0, ShapeSet, 0);
    W.shape(W.d, W.w, ShapeBounding, -8, -8, &none, 1, ShapeSet, 0); /* nothing of it shows until there is a picture */
    W.m = XCreatePixmap(W.d, W.w, NS_W, TOP_H, depth);
    if (!(W.g = XCreateGC(W.d, W.m, 0, NULL)) || !(W.im = XCreateImage(W.d, DefaultVisual(W.d, sc), depth, ZPixmap, 0, (char *)g_px, TOP_W, TOP_H, 32, TOP_W * 4))) return 0;
    W.banner=XCreateImage(W.d,DefaultVisual(W.d,sc),depth,ZPixmap,0,(char *)g_banner,NS_W,TOP_H,32,NS_W*4);
    XPutImage(W.d, W.m, W.g, W.im, 0, 0, 0, 0, TOP_W, TOP_H);
    /* A fixed caption keeps the native header from changing underneath
     * a held SOURCE. Upload once, before sharing either pixmap. */
    Pixmap fixed=XCreatePixmap(W.d,W.w,TOP_W,TOP_H,depth);
    for (int y=0;y<18;y++) for (int x=0;x<89;x++)
        g_px[(26+y)*TOP_W+25+x]=source_title[y][x]*0x010101u;
    XPutImage(W.d,fixed,W.g,W.im,0,0,0,0,TOP_W,TOP_H);
    memset(g_px,0,sizeof g_px);
    XSetWindowBackgroundPixmap(W.d, W.w, W.m), XMapWindow(W.d, W.w), XSync(W.d, False);
    pthread_mutex_lock(&tp_strip.mu);
    tp_strip.window=W.w, tp_strip.normal=W.m, tp_strip.fixed=fixed;
    pthread_mutex_unlock(&tp_strip.mu);
    return 1;
}
/* what is seen: mode 0 nothing. All at once; over the stock INFO header only our X stays beside it, for the strip lies over EDIT RATING itself */
static void visible(int mode)
{
    ns_shared *S = H0.S;
    XRectangle all = { 0, 0, mode==TP_BANNER ? NS_W : TOP_W, (unsigned short)tp_h(mode) }, none = { 0, 0, 1, 1 };
    XRectangle two[2] = { { 0, 0, IN_HEAD_W0, IN_HEAD_H }, { IN_HEAD_X1, 0, IN_HEAD_W - IN_HEAD_X1, IN_HEAD_H } };
    if (mode) __atomic_store_n(&S->top_show, (uint8_t)mode, __ATOMIC_RELEASE); /* the finger is ours before it is seen, and until it is no more */
    XGrabServer(W.d);
    if (mode) XClearWindow(W.d, W.w), W.shape(W.d, W.w, ShapeBounding, 0, 0, &all, 1, ShapeSet, 0);
    else W.shape(W.d, W.w, ShapeBounding, -8, -8, &none, 1, ShapeSet, 0);
    if (H0.head) W.shape(W.d, H0.head, ShapeBounding, 0, 0, mode ? two + 1 : two, mode ? 1 : 2, ShapeSet, 0);
    XUngrabServer(W.d), XSync(W.d, False);
    if (!mode) __atomic_store_n(&S->top_show, 0, __ATOMIC_RELEASE);
}
/* what of g_px differs from the pixmap goes there, and those places are shown anew: whole columns, so that X's chip can turn them (area.h). mode: what is seen now, 0 or another
 * than was drawn: only the pixmap. Returns how many places */
static int put(int mode, int seen)
{
    ar_rect r[24];
    const int h = tp_h(mode);
    int n = 0, from = -1, last = 0;
    for (int x = 0; x <= TOP_W; x++) {
        int diff = 0;
        for (int y = 0; x < TOP_W && y < TOP_H && !diff; y++) diff = g_px[y * TOP_W + x] != g_is[y * TOP_W + x];
        if (diff) { if (from < 0) from = x; last = x; }
        else if (from >= 0 && (x == TOP_W || x - last > 40)) { if (n < 24) r[n++] = (ar_rect){ from, 0, last - from + 1, TOP_H }; else r[23].w = last - r[23].x + 1; from = -1; }
    }
    for (int i = 0; i < n; i++) XPutImage(W.d, W.m, W.g, W.im, r[i].x, 0, r[i].x, 0, (unsigned)r[i].w, TOP_H);
    if (n) memcpy(g_is, g_px, sizeof g_is);
    if (seen != mode) return n;
    for (int i = 0; i < n; i++) r[i].h = h;
    const int k = ar_plan(r, n, TOP_W, h);
    for (int i = 0; i < k; i++) XClearArea(W.d, W.w, r[i].x, r[i].y, (unsigned)r[i].w, (unsigned)r[i].h, False);
    if (k) XSync(W.d, False);
    return k;
}

#include "rec_clock.h"
static void daytime(char out[20])
{
    static int64_t refresh, second;
    static rec_clock clock;
    static char last[20];
    const int64_t t = ms();
    if (t >= refresh) {
        rec_refresh(&clock);
        refresh = t + 2000;
        second = -1;
    }
    const time_t now = time(NULL);
    if (now != second) {
        struct timex tx = {0};
        struct timespec b = {0};
        const int sync = adjtimex(&tx) >= 0 && tx.maxerror < 16000000L;
        if (sync) clock.manual.has = 0;
        clock_gettime(CLOCK_BOOTTIME, &b);
        rec_format(&clock, now, sync, now - b.tv_sec, last);
        second = now;
    }
    strcpy(out, last);
}

/* ---- from what is read to what is drawn ---- */
/* Which port the stock's picture of the medium names. "USB 1" is known to the pixel (36 pictures of b.sr's deck and the emulator are the same); "USB 2" is all of it but the digit
 * and another digit there. 0: another medium, or drawn otherwise */
static int port_seen(const uint8_t *v)
{
    uint32_t a = 2166136261u, b = a;
    int n = 0;
    for (int y = 0; y < TP_DEVH; y++) for (int x = 0; x < TP_DEVW; x++) {
        const uint32_t on = v[y * TP_DEVW + x] > 90;
        if (x < 59) a = (a ^ on) * 16777619u; else { b = (b ^ on) * 16777619u; if (on) { if (x > 74 || y < 40 || y > 56) return 0; n++; } }
    }
    return a != 0xe84c128au || !n ? 0 : b == 0x05d4e977u ? 1 : 2;
}
/* the medium's color as the DJ chose it: the stock's are dark, for a bar 70 px high; on ours the same hue at full light */
static uint32_t bright(uint32_t c)
{
    const uint32_t r = c >> 16 & 255, g = c >> 8 & 255, b = c & 255, m = r > g ? r > b ? r : b : g > b ? g : b;
    return !(c >> 24) || !m ? 0 : 0xff000000 | r * 245 / m << 16 | g * 245 / m << 8 | b * 245 / m;
}
static tp_btn btn(const tm_btn *b) { return (tp_btn){ (int8_t)b->on, (int8_t)b->dis, (int8_t)b->state, (int16_t)b->x, (int16_t)b->w }; }
static void wave_model(const tm_wave *r, tp_model *m)
{
    m->mode = TP_WAVE, m->layout = r->b[TB_4].state ? 2 : r->b[TB_24].state ? 1 : 0;
    m->lamp[0] = (int8_t)r->b[TB_SMART].state, m->lamp[1] = (int8_t)r->b[TB_AHOT].state, m->lamp[2] = (int8_t)r->b[TB_ACUE].state, m->lamp[3] = !r->b[TB_SINGLE].state;
    m->rec = r->rec;
    if (m->rec) daytime(m->clock); else m->clock[0] = 0;
}
/* 0: something of it cannot be drawn as it is: the stock header shows */
static int browse_model(const tm_browse *r, tp_model *m)
{
    static ea associated;
    static struct { ea at; int w, h; } had[3]; /* the pictures are fetched when they are others, not in each turn */
    static uint32_t px[TP_DEVW * TP_DEVH];
    int w, h;
    const char *title = r->find ? r->field.text : r->title;
    if (r->other) return 0;
    utf8_copy(m->title, sizeof m->title, title);
    m->caret = title_prepare(m->title, r->find && r->typing ? r->field.caret : 0);
    if (!tp_can(m->title)) return 0;
    m->mode = TP_BROWSE, m->press = TK_NONE;
    m->back = btn(&r->b[TB_BACK]), m->columns = btn(&r->b[TB_COLUMNS]), m->reset = btn(&r->b[TB_RESET]), m->preview = btn(&r->b[TB_PREVIEW]), m->font = btn(&r->b[TB_FONT]);
    if ((m->font.on && m->font.w != 110) || (m->preview.on && m->preview.w != 110) || (m->columns.on && m->columns.w != 110) || (m->reset.on && m->reset.w != 110) || (m->back.on && m->back.x != 112)) return 0;
    m->title_x = r->title_x, m->bar = bright(r->bar);
    m->find = r->find, m->typing = r->typing;
    m->icon = r->icon != 0;
    if (r->icon != had[0].at) {
        had[0].at = 0;
        if (r->icon) {
            if (!tm_pixels(r->icon, TP_ICON, TP_ICON, px)) return 0;
            for (int i = 0; i < TP_ICON * TP_ICON; i++) m->mask[i] = (uint8_t)(px[i] >> 8 & 255); /* light lines on nothing: colors are multiplied by alpha already */
        } else memset(m->mask, 0, sizeof m->mask);
        had[0].at = r->icon;
    }
    if (r->stream != had[1].at) {
        had[1].at = 0, m->sw = m->sh = 0;
        if (r->stream) {
            uint64_t q;
            if (!br_u64(r->stream + 0x10, &q)) return 0;
            w = (int)(q & 63), h = (int)(q >> 32 & 63);
            if (w > 32 || h > 32 || !tm_pixels(r->stream, w, h, m->stream)) return 0;
            m->sw = w, m->sh = h;
        }
        had[1].at = r->stream;
    }
    if (r->device != had[2].at || r->associated != associated) {
        had[2].at = 0;
        if (!tm_pixels(r->device, TP_DEVW, TP_DEVH, px)) return 0;
        const int service = tm_service_tile(px);
        if (service != !!r->associated) return 0;
        if (service) {
            uint32_t label[79*16];
            if (!tm_pixels(r->associated, 79, 16, label)) return 0;
            int port = tm_service_port(label);
            if (!port) return 0;
            m->usb = -port;
            /* The logo occupies 44 x 44 at (25,21) on the stock tile. */
            for (int y = 0; y < 22; y++) for (int x = 0; x < 22; x++) {
                const uint32_t *q = px + (21+2*y)*TP_DEVW + 25+2*x;
                m->tile[y*22+x] = ((q[0] & 0xfcfcfc) + (q[1] & 0xfcfcfc) +
                    (q[TP_DEVW] & 0xfcfcfc) + (q[TP_DEVW+1] & 0xfcfcfc)) >> 2;
            }
        } else {
            const int ground = (int)(px[2 * TP_DEVW + 90] >> 8 & 255); /* light on an even dark ground */
            for (int i = 0; i < TP_DEVW * TP_DEVH; i++) { const int v = ((int)(px[i] >> 8 & 255) - ground) * 255 / (256 - ground); m->device[i] = (uint8_t)(v < 0 ? 0 : v); }
            m->usb = port_seen(m->device);
        }
        associated = r->associated;
        had[2].at = r->device;
    }
    return 1;
}

/* One look at the stock header of the view that is on the screen. *on: TP_*, 0 another view or none. 1: read whole, the same as at the look before, and it can be drawn: in *m */
static int look(int *on, tp_model now[3], int *again, int *browse_view)
{
    static tm_wave w, w1;
    static tm_browse b, b1;
    static ea last;
    char name[32];
    ea view = 0;
    int rc = TM_NOT;
    *on = 0, *again = 0, *browse_view = 0;
    if (!br_view(name, sizeof name, &view)) return TM_NOT;
    if (!strcmp(name, "WaveformView") && br_is(view, VT_WAVEVIEW)) *on = TP_WAVE, rc = tm_read_wave(view, &w);
    else if (br_is(view, VT_BROWSEVIEW) || br_is(view, VT_PLAYLISTVIEW) || br_is(view, VT_TAGLISTVIEW) || br_is(view, VT_FILTERVIEW) || br_is(view, VT_SEARCHVIEW)) *on = TP_BROWSE, rc = tm_read_browse(view, &b);
    if (rc != TM_GOOD) { last = 0; return rc; }
    const int same = view == last && (*on == TP_WAVE ? !memcmp(&w, &w1, sizeof w) : !memcmp(&b, &b1, sizeof b));
    last = view;
    if (*on == TP_WAVE) w1 = w; else b1 = b;
    *again = !same;
    if (!same) return TM_NOT;
    FILM(film_recording(ms() * 1000000LL, *on == TP_WAVE ? w.rec : b.rec));
    if (*on == TP_WAVE) wave_model(&w, &now[TP_WAVE]);
    else {
        /* Never publish a new title with the previous medium when a
         * picture or its associated port failed validation. */
        static tp_model candidate;
        if (!browse_model(&b, &candidate)) return TM_OTHER;
        now[TP_BROWSE] = candidate;
        *browse_view = !strcmp(name,"BrowseView");
    }
    return TM_GOOD;
}
#define TURN_MS 8   /* what the page says is looked at so often */
#define LOOK_MS 24  /* and EP147's memory, about 50 small reads, so often, or as soon as the page says something new */
static void *run(void *u)
{
    (void)u;
    ns_shared *S = H0.S;
    setpriority(PRIO_PROCESS, 0, 5); /* this thread only */
    pthread_setname_np(pthread_self(), "ns-strip");
    if (!open_window()) { H0.say("strip: no window: the stock header stays"); return NULL; }
    static tp_model now[3], drawn;          /* by mode: as read last; what the pixmap holds */
    int64_t good[3] = { -1, -1, -1 }, looked = 0, shown = -100000;
    int is = 0, on = 0, again = 0, bad = 0, lines = 0, was_page = -1;
    uint32_t lost = 0, serial = 0;
    int64_t landed = 0;
    uint64_t id = 0;
    uint8_t beat = 0;
    top_sm sm;
    top_sm_clear(&sm);
    for (int m = 0; m < 3; m++) now[m].press = TK_NONE;
    int64_t offer_top = (ms() + 1000) * 1000000LL;
    while (!__atomic_load_n(H0.quit, __ATOMIC_RELAXED)) {
        ns_window_offer(S, W.d, W.w, NS_WIN_TOP, ms() * 1000000LL, &offer_top);
        pthread_mutex_lock(&tp_strip.mu);
        const int lies = __atomic_load_n(&S->top_up, __ATOMIC_ACQUIRE);
        const int msg = __atomic_load_n(&S->msg, __ATOMIC_ACQUIRE), wave = __atomic_load_n(&S->visible, __ATOMIC_ACQUIRE) != 0, browse = H0.browse();
        if (tp_strip.bound && (!lies || msg || !browse)) {
            tp_bind(&tp_strip,S,W.d,W.shape,0,0);
            XSync(W.d,False);
            tp_strip.ready=0;
        }
        is=tp_strip.bound ? 0 : __atomic_load_n(&S->top_show,__ATOMIC_ACQUIRE);
        pthread_mutex_unlock(&tp_strip.mu);
        if (!lies && !is) {
            ns_publish(S, NS_TOP, 0);
            top_sm_clear(&sm), good[1] = good[2] = -1, was_page = -1;
            __atomic_store_n(&S->top_beat, 0, __ATOMIC_RELEASE), usleep(30000);
            continue;
        }
        const int64_t t = ms();
        static const char *last;
        const char *words = lies && msg==1 && (browse || wave) && W.banner && H0.banner ? H0.banner() : NULL;
        if (words && (words==last || tp_banner(g_banner,words))) {
            if (words!=last) {
                pthread_mutex_lock(&tp_strip.mu);
                if (!__atomic_load_n(&S->top_up,__ATOMIC_ACQUIRE) ||
                    __atomic_load_n(&S->msg,__ATOMIC_ACQUIRE)!=1 || tp_strip.bound) {
                    pthread_mutex_unlock(&tp_strip.mu);
                    continue;
                }
                ns_publish(S, NS_TOP, 0);
                XPutImage(W.d,W.m,W.g,W.banner,0,0,0,0,NS_W,TOP_H);
                visible(TP_BANNER);
                is=TP_BANNER;
                pthread_mutex_unlock(&tp_strip.mu);
                last=words;
                H0.say("strip: header caution as our card");
            }
            if (!++beat) beat=1;
            __atomic_store_n(&S->top_beat,beat,__ATOMIC_RELEASE);
            usleep(TURN_MS*1000);
            continue;
        }
        if (last) {
            pthread_mutex_lock(&tp_strip.mu);
            visible(0);
            pthread_mutex_unlock(&tp_strip.mu);
            is=0;
            __atomic_store_n(&S->top_beat,0,__ATOMIC_RELEASE);
            last=NULL;
            memset(g_is,0xff,sizeof g_is); /* restore every column */
            drawn.mode=0;
            was_page=-1;
        }
        const int source=__atomic_load_n(&S->touch.stock.source,__ATOMIC_ACQUIRE);
        const int page = msg | wave << 8 | (browse != 0) << 9 | source << 10 |
            (source && __atomic_load_n(&S->br_block,__ATOMIC_ACQUIRE) ? 1<<11 : 0);
        pr_req q;
        pr_get(NULL, &q);
        const int busy = q.state == PR_WORKING || sm.want != TK_NONE;
        int browse_view=0;
        if (again || busy || page != was_page || t - looked >= LOOK_MS || (is && on != is)) {
            const int rc = look(&on, now, &again, &browse_view);
            looked = t;
            if (rc == TM_GOOD) good[on] = t, bad = 0;
            if (rc == TM_OTHER && ++bad >= 3) { if (good[on] >= 0 && lines++ < 40) H0.say("strip: something in the stock header is not known: it shows itself"); good[on] = -1; }
        }
        was_page = page;
        /* a finger, and the engine */
        ns_contact c;
        if (ns_next(&g_taps, &c, &lost) == 1 && ns_live_contact(S,c.at) && is == TP_WAVE && on == TP_WAVE && (!c.id || ns_current(S, c.id)) && same_buttons(&drawn, &now[TP_WAVE])) {
            id = c.id, landed = c.at;
            top_sm_tap(&sm, tp_hit(&drawn, ns_tap_x(c.word), ns_tap_y(c.word)), t);
        }
        if (id && (!ns_live_contact(S,landed) || !ns_current(S, id) || !same_buttons(&drawn, &now[TP_WAVE]))) sm.want = TK_NONE;
        pr_from = id;
        int k = TK_NONE;
        const int todo = is != TP_WAVE ? (sm.want = TK_NONE, TA_NOTHING) : top_sm_step(&sm, t, __atomic_load_n(&S->info_open, __ATOMIC_ACQUIRE), q.state == PR_WORKING || pr_owes(), q.n, q.state != PR_WORKING, &k);
        if (todo == TA_SHUT) pr_shut();
        else if (todo == TA_PRESS) top_sm_asked(&sm, k, pr_top(k));
        pr_from = 0;
        now[TP_WAVE].press = top_sm_shows(&sm);
        /* what is to be seen */
        pthread_mutex_lock(&tp_strip.mu);
        if (lies!=__atomic_load_n(&S->top_up,__ATOMIC_ACQUIRE) ||
            msg!=__atomic_load_n(&S->msg,__ATOMIC_ACQUIRE) || browse!=H0.browse()) {
            pthread_mutex_unlock(&tp_strip.mu);
            continue;
        }
        if (good[TP_BROWSE]<=tp_strip.since) good[TP_BROWSE]=-1;
        if (browse && tp_strip.source && lies && !msg) {
            if (!tp_strip.bound && !__atomic_load_n(&S->msg_gap,__ATOMIC_ACQUIRE)) {
                ns_publish(S,NS_TOP,0);
                tp_bind(&tp_strip,S,W.d,W.shape,1,1);
                XSync(W.d,False);
            }
            /* Prepare only a checked BrowseView behind SOURCE. Complete
             * this connection's upload before the painter can use it. */
            if (looked==t) {
                tp_strip.ready=0;
                if (browse_view && good[TP_BROWSE]==t) {
                    if (memcmp(&drawn,&now[TP_BROWSE],sizeof drawn)) {
                        drawn=now[TP_BROWSE];
                        tp_paint(g_px,&drawn);
                        put(TP_BROWSE,0);
                        XSync(W.d,False);
                        FILM(film_top(&drawn));
                    }
                    tp_strip.usb=drawn.usb;
                    tp_strip.ready=t;
                } else good[TP_BROWSE]=-1;
            }
            if (!++beat) beat=1;
            __atomic_store_n(&S->top_beat,beat,__ATOMIC_RELEASE);
            pthread_mutex_unlock(&tp_strip.mu);
            usleep(again ? 4000 : TURN_MS*1000);
            continue;
        }
        is=__atomic_load_n(&S->top_show,__ATOMIC_ACQUIRE);
        if (is==TP_BROWSE && lies && !msg && browse &&
            t<__atomic_load_n(&tp_strip.hold,__ATOMIC_ACQUIRE)) {
            if (!++beat) beat=1;
            __atomic_store_n(&S->top_beat,beat,__ATOMIC_RELEASE);
            pthread_mutex_unlock(&tp_strip.mu);
            usleep(TURN_MS*1000);
            continue;
        }
        const int64_t age[3] = { -1, good[1] < 0 ? -1 : t - good[1], good[2] < 0 ? -1 : t - good[2] };
        if (wave || browse) shown = t;
        /* MY TAG leaves the live TRACK FILTER count to EP147, including
         * when the optional BROWSE header is enabled. */
        const int sees = browse && ns_has(ns_face(S, NS_LIST), NS_LIST_TAGS) ? 0 :
            top_sees(lies, msg, wave, browse, (int)(t - shown > 10000 ? 10000 : t - shown), is, age);
        const int change = sees != is || (sees == TP_WAVE && !same_buttons(&drawn, &now[sees]));
        if (change) ns_publish(S, NS_TOP, 0);
        if (sees) {
            if (memcmp(&drawn, &now[sees], sizeof drawn)) {
                drawn = now[sees], tp_paint(g_px, &drawn), put(sees, is);
                FILM(film_top(&drawn));
            }
            if (!++beat) beat = 1;
            __atomic_store_n(&S->top_beat, beat, __ATOMIC_RELEASE);
            if (sees != is) visible(sees);
            if (change && sees == TP_WAVE) ns_grant(S, ns_picture(NS_TOP, ++serial, (unsigned)drawn.layout), (ms() + 1) * 1000000LL);
        } else if (is) visible(0), __atomic_store_n(&S->top_beat, 0, __ATOMIC_RELEASE);
        is = sees;
        pthread_mutex_unlock(&tp_strip.mu);
        usleep(again || busy || (sees && on != sees) ? 4000 : TURN_MS * 1000);
    }
    return NULL;
}
int tp_start(const tp_host *h)
{
    pthread_t t;
    H0 = *h;
    if (pthread_create(&t, NULL, run, NULL)) return -1;
    pthread_detach(t);
    return 0;
}
