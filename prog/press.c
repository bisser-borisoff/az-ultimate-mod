/* SPDX-License-Identifier: GPL-3.0-only
 * The presses on the stock program's own buttons: press.h has the rules. How a press goes (push()):
 *
 *   look at the stock screen: is it there, on top, enabled, nothing over it, our side allows it, the deck as it must be
 *   move the pointer there; which window has the X server under it? wait until the deck program itself has seen it there: so its queue is empty
 *   and it answers; which control does it name under the pointer?
 *   look again: exactly the same picture, the deck still as it must be -> button down (the last look is 1 to 3 ms old)
 *   wait until the deck program has it; OK only: look at the deck again, and if it moved, leave OK with the button held
 *   button up, wait until the deck program has that too
 *
 * The button is never left down: pr_stop() waits for it, a crash of ours lets it go (on_crash), and what a killed program left is let go at the start. */
#define _GNU_SOURCE
#include "press.h"
#include "fingers.h"
#include "identity.h"
#include "msgrun.h"
#include "brwin.h"
#include "innertouch.h"
#include "ear.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <linux/futex.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

const char *const PR_WHY[PW_N] = { "ok", "switched off", "the stock screen cannot be read", "our WAVEFORM is not up", "not in this layout", "no track", "the deck plays", "the track moves",
    "a computer has the deck", "no further", "busy", "a finger is on the screen", "a stock popup is up", "something lies over it", "disabled", "another track or value than before",
    "no way to the X server", "the deck program does not follow", "the press did nothing", "it did something else", "dry run", "LOAD/EJECT LOCK is off", "this track cannot be rated", "the finger is no longer told of" };
int pr_lock_only = 1;
_Thread_local uint64_t pr_from;

#ifdef NS_NO_PRESS /* a build without any of it */
void pr_mt_frame(ns_shared *s, uint64_t id, const br_mytag *p, const mt_master *a, int64_t t, mt_screen *out)
{ (void)s; (void)id; (void)p; (void)a; (void)t; (void)out; }
int pr_start(const pr_host *h) { (void)h; return -1; }
void pr_stop(void) {}
void pr_opt(int off, int dry) { (void)off, (void)dry; }
uint32_t pr_eject(int deck) { (void)deck; return 0; }
uint32_t pr_key(int deck, int step) { (void)deck, (void)step; return 0; }
uint32_t pr_rate(const pr_stars *q) { (void)q; return 0; }
uint32_t pr_tab(int deck) { (void)deck; return 0; }
uint32_t pr_shut(void) { return 0; }
uint32_t pr_top(int k) { (void)k; return 0; }
uint32_t pr_box(uint64_t box) { (void)box; return 0; }
uint32_t pr_window(const pr_win_ask *q) { (void)q; return 0; }
uint32_t pr_fx(int what) { (void)what; return 0; }
uint32_t pr_grid(int deck, int button) { (void)deck, (void)button; return 0; }
void pr_rate_opt(int off, int dry) { (void)off, (void)dry; }
void pr_hear(int deck, int n) { (void)deck, (void)n; }
void pr_heard(uint32_t *n, int *us) { *n = 0, *us = 0; }
void pr_anew(void) {}
int pr_owes(void) { return 0; }
int pr_try(pr_deck d[4], pr_req *r) { pr_get(d, r); return 1; }
void pr_get(pr_deck d[4], pr_req *r) { if (d) memset(d, 0, 4 * sizeof *d); if (r) memset(r, 0, sizeof *r), r->state = PR_REFUSED, r->why = PW_OFF; }
#else

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-variable"
#include "stage_map.h"
#include "info_map.h"
#include "heard_map.h"
#include "msg_box.h"
#include "list_map.h"
#pragma GCC diagnostic pop
#include "top.h"
/* the controls of the stock INFO panel, beside stock_map.h's */
enum { IN_TAB = SM_KINDS, IN_CLOSE, IN_EDIT, IN_STAR /* deck: how many */, IN_OK, IN_CANCEL, K_BOX /* a message box */, K_WIN /* a button of a small window over BROWSE's list */ };
static const char *name_of(int k) { static const char *const N[] = { "INFO tab", "INFO X", "EDIT RATING", "stars", "Edit Rating? OK", "Edit Rating? CANCEL", "a message", "a window's button" }; return k < SM_KINDS ? SM_NAME[k] : N[k - IN_TAB]; }

#define MS 1000000LL
#define LOOK_NS 500000000LL  /* the idle look: twice a second. Loaded and playing come from the mod anyway (pr_get); what is left is the shift changed
                              * by the pads and the lock, for which half a second is soon enough. About 1.3 ms of processor each on the Mac */
#define STEP_NS (700 * MS)   /* a control that cannot be pressed: how long it is waited for */
#define FINGER_NS (1500 * MS) /* the finger on our own button has to lift first */
#define SEEN_NS (400 * MS)   /* the deck program's word that it has the pointer, the button */
#define ANSWER_NS (900 * MS) /* what a press did: the question, the panel, the shift. The tray slides for 0.2 s */
#define UNLOAD_NS (3000 * MS)
#define STAND_NS (300 * MS)  /* a deck stands when its place has not changed for so long */
#define PASS_NS (300 * MS)   /* a finger that went to the deck program: until this one shows it by itself */
#define LATE_NS (3000 * MS)  /* a press that did nothing may still do it: what it opens then is closed */
#define LINGER_NS (1200 * MS) /* the key panel stays open for the next step */
#define HOLD_NS (40 * MS)
#define ANSWERS_NS (60 * MS) /* longer than this it does not answer: no press is let go into its queue */
#define FRESH_NS (3 * MS)
#define TURN_US 12000
#define AWAY_X 640 /* over the question, beside its two buttons; in WAVEFORM a wave */
#define AWAY_Y 300
#define AWAY_IN_Y 399 /* over Edit Rating: between OK and CANCEL. (At AWAY_Y are its stars) */
#define SAVED_NS (4000 * MS) /* the library is written and the track's info made anew [assumption: not measured on the deck yet] */
#define ROW 3
#define TRIES 5

static pr_host H0;
#define S (H0.S)
#define say (H0.say)
static const pr_io *IO;
static _Atomic int g_off, g_dry, g_alive, g_down, g_rate_off, g_rate_dry, g_owes; /* g_down: we hold the button */
static _Atomic int g_hears; /* the landing that hear() follows, + 1; 0 none */
static _Atomic int g_ear; /* what we hold is an overview: it is let go where it is, whatever happens */
typedef struct { uint32_t gen; ns_tid tid; } pr_target; /* EJECT pins both, even without a picture */
static struct { pthread_mutex_t mu; pthread_cond_t go; int ask, deck, row[ROW], nrow, open; /* open: KEY steps for deck may still join */
    pr_target track; char title[128]; double len;
    pr_stars st; pr_win_ask win; uint64_t id, ids[ROW]; pr_req r; pr_deck d[4]; int64_t at, requested; uint64_t hear_id; br_ear_t hear_ear; unsigned hear_play; int hear, hear_d, hear_four; char hear_title[128]; double hear_len; int64_t hear_at; } Q = { .mu = PTHREAD_MUTEX_INITIALIZER };

static struct sm_tree T, T2;  /* the thread's own */
static int L_mode, L_side[2]; /* the layout at the last look: 0 2 DECK, 1 2/4, 2 4 DECK; the deck at each side */
static int R_mode = -1;       /* the layout of the request at work, -1 any */
static int R_side[2];
static pr_target R_track;
static char R_title[128];     /* its track, as it was when the DJ asked: one that came since is not his */
static double R_len;
static pr_stars R_st;
static struct im_info I;      /* the stock INFO panel at the last look */
static pr_win_ask R_win;
static uint64_t R_id; /* the picture that the finger of now touched (shared.h); 0 none: what we put away ourselves. The engine's thread only */
static int64_t R_requested;
static int offered(void)
{
    if (ns_blocked(S) || (__atomic_load_n(&S->msg_sample,__ATOMIC_ACQUIRE) && ns_message(S,IO->now()) == 2) ||
        (R_requested && !ns_live_contact(S,R_requested))) return 0;
#if BR_SOURCE
    if (ns_kind(R_id)==NS_LIST && ns_has(R_id,NS_LIST_SOURCE)) return ns_inner_ready(S,R_id,IO->now());
#endif
    return !R_id || ns_current(S, R_id);
}
static int g_br;              /* the presses of now are on a small window over our BROWSE, not in WAVEFORM */
static _Atomic int g_in;      /* the presses of now are on it: it must be open; else it must not */
static uint8_t g_mt_down; /* 3 short stroke, 4 deliberate Reset hold */
static int g_pressed, g_n;    /* push(): the button went down; how many so far */
static uint8_t g_beat;
/* what we opened and have to close: the question about a deck, key panels (the layout + 1), the tray (the same) */
static struct { int ask, key[4], tray, rate, tries; int64_t until, linger; } O = { .ask = -1 }; /* rate: the Edit Rating question */

static int64_t mono(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000LL + t.tv_nsec; }
static void sleep_us(int us) { usleep((useconds_t)us); }
static int64_t now(void) { return IO->now(); }
static int quits(void) { return __atomic_load_n(H0.quit, __ATOMIC_RELAXED); }
static void hold(int on)
{
    if (on && !++g_beat) g_beat = 1;
    __atomic_store_n(&S->pr_hold, on ? g_beat : 0, __ATOMIC_RELEASE);
}
static int g_calm; /* waiting only, no press to come: the screen's own touches are free */
static void rest(void) { hold(!g_calm), IO->nap(TURN_US); }
static void breathe(void) { hold(1), IO->nap(4000); }

/* n small reads in one call (stock_map.h); br_rd is brrun.c's */
#ifndef PR_TEST
int sm_rdv(const struct sm_vec *v, int n)
{
    struct iovec l[SM_VEC], r[SM_VEC];
    size_t all = 0;
    const int pid = __atomic_load_n(&S->br_pid, __ATOMIC_RELAXED);
    if (pid <= 1 || n > SM_VEC) return 0;
    for (int i = 0; i < n; i++) l[i] = (struct iovec){ v[i].to, v[i].n }, r[i] = (struct iovec){ (void *)(uintptr_t)v[i].at, v[i].n }, all += v[i].n;
    return process_vm_readv(pid, l, (unsigned long)n, r, (unsigned long)n, 0) == (ssize_t)all;
}
#endif

/* ---- the X server, over its socket: the deck has no libXtst ---- */
static struct { int fd, op; uint16_t seq; uint32_t root, pid_atom; } X = { .fd = -1 };
static const uint8_t LET_GO[36] = { 0, 2, 9, 0, 5, 1 }; /* FakeInput, ButtonRelease 1; [0] is XTEST's number */
static uint8_t g_let_go[4][72]; /* move away first: [1] INFO, [2] overview (release in place twice), [3] MY TAG */
static int x_shut(void) { if (X.fd >= 0) close(X.fd); X.fd = -1; return 0; }
static int x_rd(void *b, size_t n) { for (size_t k = 0; k < n;) { const ssize_t r = recv(X.fd, (char *)b + k, n - k, 0); if (r < 0 && errno == EINTR) continue; if (r <= 0) return 0; k += (size_t)r; } return 1; }
static int x_wr(const void *b, size_t n) { ssize_t r; do r = send(X.fd, b, n, MSG_NOSIGNAL); while (r < 0 && errno == EINTR); return r == (ssize_t)n; }
static int x_send(const void *q, size_t n)
{
    if (X.fd < 0) return 0;
    X.seq++;
    return x_wr(q, n) || x_shut();
}
/* a request with an answer: its 32 bytes, and what follows them */
static int x_ask(const void *q, size_t n, uint8_t a[32], void *more, size_t cap)
{
    if (!x_send(q, n)) return 0;
    for (;;) {
        if (!x_rd(a, 32)) return x_shut();
        uint32_t left = 0;
        uint16_t seq;
        if (a[0] == 1 || a[0] == 35) memcpy(&left, a + 4, 4), left *= 4;
        memcpy(&seq, a + 2, 2);
        const int mine = a[0] == 1 && seq == X.seq;
        for (uint32_t k = 0; k < left;) {
            uint8_t b[256];
            const uint32_t m = left - k < sizeof b ? left - k : (uint32_t)sizeof b;
            if (!x_rd(b, m)) return x_shut();
            for (uint32_t i = 0; mine && i < m && k + i < cap; i++) ((uint8_t *)more)[k + i] = b[i];
            k += m;
        }
        if (mine) return 1;
        if (a[0] == 0 && seq == X.seq) return 0; /* an error is its answer */
    }
}
static int x_fake(int type, int detail, int x, int y)
{
    uint8_t q[36];
    memcpy(q, LET_GO, sizeof q);
    q[0] = (uint8_t)X.op, q[4] = (uint8_t)type, q[5] = (uint8_t)detail;
    const int16_t px = (int16_t)x, py = (int16_t)y;
    memcpy(q + 24, &px, 2), memcpy(q + 26, &py, 2);
    return x_send(q, sizeof q);
}
static int x_where(int *x, int *y, int *down)
{
    uint8_t q[8] = { 38, 0, 2, 0 }, a[32], g[24] = { 20, 0, 6, 0 };
    memcpy(q + 4, &X.root, 4);
    if (!x_ask(q, 8, a, NULL, 0)) return -1;
    uint32_t child, card = 6, one = 1, pid = 0, n;
    int16_t px, py;
    uint16_t mask;
    memcpy(&child, a + 12, 4), memcpy(&px, a + 16, 2), memcpy(&py, a + 18, 2), memcpy(&mask, a + 24, 2);
    *x = px, *y = py, *down = (mask & 0x100) != 0;
    if (!child) return 0;
    memcpy(g + 4, &child, 4), memcpy(g + 8, &X.pid_atom, 4), memcpy(g + 12, &card, 4), memcpy(g + 20, &one, 4);
    if (!x_ask(g, 24, a, &pid, 4)) return X.fd < 0 ? -1 : 0; /* the window went away in between */
    memcpy(&n, a + 16, 4);
    return a[1] == 32 && n == 1 && (int32_t)pid == S->br_pid;
}
static void x_let_go_make(void) /* as bytes, for a crash */
{
    for (int in = 0; in < 4; in++) {
        uint8_t *q = g_let_go[in];
        const int y = in == 3 ? NS_MT_AWAY_Y : in ? AWAY_IN_Y : AWAY_Y;
        memcpy(q, LET_GO, 36), memcpy(q + 36, LET_GO, 36), q[0] = q[36] = (uint8_t)X.op;
        if (in == 2) continue;
        q[4] = 6, q[5] = 0, q[24] = AWAY_X & 255, q[25] = AWAY_X >> 8, q[26] = (uint8_t)(y & 255), q[27] = (uint8_t)(y >> 8);
    }
}
static int x_open(void)
{
    if (X.fd >= 0) return 1;
    struct sockaddr_un at = { .sun_family = AF_UNIX };
    const char *d = getenv("DISPLAY");
    snprintf(at.sun_path, sizeof at.sun_path, "/tmp/.X11-unix/X%d", d && d[0] == ':' ? atoi(d + 1) : 0);
    if ((X.fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0)) < 0) return 0;
    const struct timeval tv = { 0, 300000 }; /* no answer for so long: no presses */
    setsockopt(X.fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv), setsockopt(X.fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    const uint8_t h[12] = { 'l', 0, 11, 0 };
    uint8_t r[8], a[32];
    static uint8_t b[65536 * 4];
    uint16_t n, v;
    X.seq = 0;
    if (connect(X.fd, (void *)&at, sizeof at) || !x_wr(h, 12) || !x_rd(r, 8)) return x_shut();
    memcpy(&n, r + 6, 2);
    if (r[0] != 1 || n < 10 || !x_rd(b, n * 4u)) return x_shut();
    memcpy(&v, b + 16, 2);
    const size_t s = 32 + ((v + 3u) & ~3u) + 8u * b[21];
    if (s + 4 > n * 4u) return x_shut();
    memcpy(&X.root, b + s, 4);
    const uint8_t e[16] = { 98, 0, 4, 0, 5, 0, 0, 0, 'X', 'T', 'E', 'S', 'T' }, p[20] = { 16, 0, 5, 0, 11, 0, 0, 0, '_', 'N', 'E', 'T', '_', 'W', 'M', '_', 'P', 'I', 'D' };
    if (!x_ask(e, 16, a, NULL, 0) || !a[8]) return x_shut();
    X.op = a[9];
    if (!x_ask(p, 20, a, NULL, 0)) return x_shut();
    memcpy(&X.pid_atom, a + 8, 4);
    x_let_go_make();
    int x, y, down = 0;
    if (x_where(&x, &y, &down) < 0) return x_shut();
    if (down && __atomic_load_n(&S->pr_down,__ATOMIC_ACQUIRE)) { /* the X server's own button, not a finger (a finger comes as an event of the deck program's making): a program of ours that was killed left it */
        say("press: a button was left down: let go");
        const int kind = __atomic_load_n(&S->pr_down, __ATOMIC_ACQUIRE);
        if (!kind || (kind != 1 && kind != 5 && !x_fake(6, 0, AWAY_X, kind >= 3 ? NS_MT_AWAY_Y : AWAY_Y)) || !x_fake(5, 1, 0, 0) || x_where(&x, &y, &down) < 0 || down) return x_shut();
        __atomic_store_n(&S->pr_down, 0, __ATOMIC_RELEASE);
    }
    return 1;
}
static int x_move(int x, int y) { return x_fake(6, 0, x, y); }
/* Who may send a press: 0 nobody does now, else the thread that sends one; -1 the program is crashing, and no press goes out any more. Without it one could
 * slip in between the crash's own "let go" and the end of the line, and stay down (seen once, 2026-12-26; tests/press_crash.c) */
static _Atomic int g_wire;
static _Atomic int g_left; /* a button that is still down, and could not be let go */
static int x_button(int down)
{
    if (!down) return x_fake(5, 1, 0, 0);
    int none = 0;
    if (!atomic_compare_exchange_strong(&g_wire, &none, (int)syscall(SYS_gettid))) return 0;
    const int ok = x_fake(4, 1, 0, 0);
    atomic_store(&g_wire, 0);
    return ok;
}
/* the touch panel's own word, asked and not listened to: nothing of a finger is taken from anybody. Only while we follow one */
static int x_panel(void)
{
    static int fd = -1;
    uint8_t keys[96] = { 0 };
    if (fd < 0 && (fd = open("/dev/input/by-id/gt928", O_RDONLY | O_NONBLOCK | O_CLOEXEC)) < 0) return -1;
    const int n = ioctl(fd, _IOC(_IOC_READ, 'E', 0x18, sizeof keys), keys); /* EVIOCGKEY */
    if (n < 0x14a / 8 + 1 || !atomic_load(&g_ear)) close(fd), fd = -1;
    return n < 0x14a / 8 + 1 ? -1 : keys[0x14a / 8] >> (0x14a % 8) & 1; /* BTN_TOUCH */
}
static const pr_io X_IO = { mono, sleep_us, x_open, x_move, x_button, x_where, x_panel };
/* the last word on the line: a button that is down is let go, beside its place, and nothing after it gets out */
static void hang_up(void)
{
    const int fd = X.fd < 0 ? -1 : dup(X.fd), me = (int)syscall(SYS_gettid); /* our own: the engine closes the other when it can send no more */
    if (fd < 0) return;
    const struct timespec w = { 0, 200000 };
    for (int i = 0; i < 1000; i++) { /* a press on its way goes first; 0.2 s, if its thread does not get on */
        int by = 0;
        if (atomic_compare_exchange_strong(&g_wire, &by, -1) || by == me || by < 0) break;
        nanosleep(&w, NULL);
    }
    if (atomic_load(&g_down) || atomic_load(&g_left)) {
        const int kind = __atomic_load_n(&S->pr_down, __ATOMIC_ACQUIRE);
        int which = kind == 5 || atomic_load(&g_ear) ? 2 : kind >= 3 ? 3 : atomic_load(&g_in) != 0;
        if (kind) send(fd, g_let_go[which], sizeof g_let_go[0], MSG_NOSIGNAL);
    }
    shutdown(fd, SHUT_WR); /* the engine may still run for a moment: nothing it wants to press gets out */
    /* The X server throws away what it has not read yet from a program that is gone: so we stay until it has read all, and hangs up in its turn (found 2026-12-27: with a busy X server
     * one crash in twenty left the button down). It does not within 0.15 s: pr_down stays, and the mod lets go */
    for (int i = 0; i < 15; i++) {
        struct pollfd p = { fd, POLLIN, 0 };
        uint8_t b[256];
        if (poll(&p, 1, 10) <= 0) continue;
        if (recv(fd, b, sizeof b, MSG_DONTWAIT) == 0) break; /* EOF cannot confirm lift. Leave that to the watcher. */
    }
    close(fd);
}
/* only the button; the program dies as it would have */
static void on_crash(int sig) { hang_up(), signal(sig, SIG_DFL), raise(sig); }
static pthread_mutex_t g_last = PTHREAD_MUTEX_INITIALIZER; /* between the last "not switched off" and the button nothing comes: pr_stop() */
static int load_same(void);
static int still_here(int d, int n, int64_t asked);
static int hear_may(int d);
#if BR_SOURCE
static const ns_contact *src_landing;
static int src_final(const ns_contact *c);
#endif
static int press_down(int deck, int finger, int64_t asked)
{
    pthread_mutex_lock(&g_last);
    const int off = atomic_load(&g_off) || atomic_load(&g_dry) || !offered();
    if (!off) atomic_store(&g_down, 1);
    pthread_mutex_unlock(&g_last);
    if (off) return 0;
    /* the lock may have been waited for: the last look comes behind it, and the picture once more behind that */
#if BR_SOURCE
    if (src_landing && !src_final(src_landing)) { atomic_store(&g_down, 0); return 0; }
#endif
    if (((g_mt_down || ns_kind(R_id) == NS_KEYS) && now() - asked > FRESH_NS) || (g_br && !load_same()) || (deck >= 0 && (deck == HEAR_LIST ? hear_may(deck) != PW_OK : !still_here(deck, finger, asked))) || !offered() || atomic_load(&g_off)) {
        atomic_store(&g_down, 0);
        return 0;
    }
    uint16_t serial=__atomic_load_n(&S->pr_stroke,__ATOMIC_ACQUIRE);
    if ((serial&0x8000) || __atomic_load_n(&S->pr_down,__ATOMIC_ACQUIRE) ||
        !__atomic_compare_exchange_n(&S->pr_stroke,&serial,(serial+1)&0x7fff,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) {
        atomic_store(&g_down,0);
        return 0;
    }
    __atomic_store_n(&S->pr_down, g_mt_down ? g_mt_down : atomic_load(&g_ear) ? 1 : 2, __ATOMIC_RELEASE), hold(1); /* the mod lets go of it if we cannot any more */
    g_pressed = 1, g_n++;
    return IO->button(1); /* 0: sent or not is not sure */
}
/* beside: with the pointer away from the control first, so that it is no click. Without that move the button stays down. A release that does not get
 * through at once is of an old look: from then on it is one beside, too. 1 = let go where it was pressed */
static int let_go(int beside)
{
    int x, y, down;
    const int source = __atomic_load_n(&S->pr_down,__ATOMIC_ACQUIRE)==5 || (BR_SOURCE && ns_kind(R_id) == NS_LIST && ns_has(R_id, NS_LIST_SOURCE));
    /* A later recovery turn can outlive the job and its picture ID. */
    const int tag = source || (ns_kind(R_id) == NS_LIST && ns_has(R_id, NS_LIST_TAGS)) || __atomic_load_n(&S->pr_down, __ATOMIC_ACQUIRE) >= 3;
    for (int k = 0; k < 20; k++) {
        if ((!beside || source || atomic_load(&g_ear) || IO->move(AWAY_X, tag ? NS_MT_AWAY_Y : g_in ? AWAY_IN_Y : AWAY_Y)) &&
            IO->button(0) && IO->where(&x, &y, &down) >= 0 && (!tag || !down)) { /* the X server has it: hang_up() says why that matters */
            atomic_store(&g_left, 0); atomic_store(&g_down, 0); atomic_store(&g_ear, 0); __atomic_store_n(&S->pr_down, 0, __ATOMIC_RELEASE); return !beside; }
        beside = 1;
        IO->nap(tag ? 1500 : 50000), IO->open();
    }
    if (!g_left) say("press: the button could not be let go yet"); /* no way to the X server: turn() goes on trying */
    atomic_store(&g_left, 1);
    atomic_store(&g_down, 0);
    return 0;
}

/* ---- the deck program's own idea of the pointer. juce::MouseInputSourceInternal, read in EP147's code: handleEvent 0x262e850 counts at +0x68,
 * setScreenPos 0x267daa0 writes +0x18, setButtons 0x267d360 writes +0x28, setComponentUnderMouse 0x267d740 writes +0x48 (a holder, the Component at +0x10) */
typedef struct { float x, y; uint32_t buttons, count, others; ea under; } mouse; /* others: the buttons of its other sources, touches */
typedef struct { ea desk, list, array, src[16]; uint32_t n; } mouse_path;
static void mouse_source(mouse *m, const uint8_t *b, ea *holder)
{
    uint32_t type, buttons;
    memcpy(&type, b + 0x14, 4), memcpy(&buttons, b + 0x28, 4);
    if (type) { m->others |= buttons; return; }
    m->buttons = buttons;
    memcpy(&m->x, b + 0x18, 4), memcpy(&m->y, b + 0x1c, 4);
    memcpy(&m->count, b + 0x68, 4), memcpy(holder, b + 0x48, 8);
}
static int mouse_walk(mouse *m, mouse_path *path)
{
    uint64_t desk = 0, list = 0, a = 0, src = 0;
    uint32_t n = 0;
    uint8_t b[0x70];
    memset(m, 0, sizeof *m), m->x = m->y = -1; /* it makes the mouse with its first event: none yet is no fault */
    if (!br_u64(SM_G_DESKTOP, &desk) || !desk || !br_u64(desk + 0x30, &list) || !list || !br_u64(list + 0x18, &a) || !a || !br_u32(list + 0x28, &n) || n > 16) return 0;
    if (path) *path = (mouse_path){ .desk = desk, .list = list, .array = a, .n = n };
    for (uint32_t i = 0; i < n; i++) {
        if (!br_u64(a + 8 * i, &src) || !src || !br_rd(src, b, sizeof b)) return 0;
        if (path) path->src[i] = src;
        ea h = 0;
        mouse_source(m, b, &h);
        if (h) br_u64(h + 0x10, &m->under);
    }
    return 1;
}
static int look_mouse(mouse *m) { return mouse_walk(m, NULL); }
static int wait_buttons(int down)
{
    mouse m;
    for (const int64_t end = now() + SEEN_NS;;) {
        if (look_mouse(&m) && ((m.buttons & SM_FINGER) != 0) == down) return 1;
        if (now() > end) return 0;
        breathe();
    }
}

/* ---- may we? ---- */
static int gate(void)
{
    static uint8_t had;
    static int64_t at;
    static int primed;
    if (quits() || atomic_load(&g_off)) return PW_OFF;
    const uint8_t f = __atomic_load_n(&S->pr_finger, __ATOMIC_ACQUIRE), p = __atomic_load_n(&S->pr_pass, __ATOMIC_ACQUIRE);
    if (!f) return PW_UNKNOWN; /* an older mod, or a firmware we do not know */
    const int64_t t = now();
    if (p != had || !primed) { if (primed) at = t; had = p, primed = 1; }
    if (g_br ? !__atomic_load_n(&S->br_up, __ATOMIC_ACQUIRE) || !__atomic_load_n(&S->br_beat, __ATOMIC_ACQUIRE) || __atomic_load_n(&S->br_want, __ATOMIC_ACQUIRE) != 1 :
        !__atomic_load_n(&S->pr_up, __ATOMIC_ACQUIRE) || !__atomic_load_n(&S->visible, __ATOMIC_ACQUIRE) || (S->info_open != 0) != g_in) return PW_AWAY;
    if (t - __atomic_load_n(&S->beat_ns, __ATOMIC_ACQUIRE) > 1000 * MS) return PW_AWAY; /* the mod stands still: what it told is old */
    if (f != 1 || (at && t - at < PASS_NS)) return PW_FINGER;
    return PW_OK;
}
/* the stock screen into T */
static int see(void)
{
    if (atomic_load(&g_off)) return PW_OFF;
    if (g_br) return !sm_read(&T) || T.cut || !T.vname[0] ? PW_UNKNOWN : strcmp(T.vname, "BrowseView") && strcmp(T.vname, "PlaylistView") && strcmp(T.vname, "TagListView") && strcmp(T.vname, "SearchView") ? PW_AWAY : PW_OK;
    if (!sm_read(&T) || T.cut) return T.vname[0] && strcmp(T.vname, "WaveformView") ? PW_AWAY : PW_UNKNOWN;
    if (!sm_view_is(&T, "WaveformView")) return PW_AWAY;
    uint32_t lr[2];
    const ea sh = sm_ptr(T.view + WV_SHOWN);
    if ((L_mode = sm_mode(&T)) < 0 || !sh || !br_rd(sh + 0xf0, lr, 8) || lr[0] > 3 || lr[1] > 3) return PW_UNKNOWN;
    L_side[0] = (int)lr[0], L_side[1] = (int)lr[1];
    const int k = ns_kind(R_id);
    if (k && k != NS_LIST && k != NS_TOP && !(k == NS_TOOK && ns_has(R_id, NS_HEADER)) &&
        (L_mode + 2 != ns_decks(R_id) || (L_mode != 2 && (L_side[0] != ns_side(R_id, 0) || L_side[1] != ns_side(R_id, 1))))) return PW_LAYOUT;
    if (R_mode >= 0 && (L_mode != R_mode || (L_mode != 2 && (L_side[0] != R_side[0] || L_side[1] != R_side[1])))) return PW_LAYOUT;
    return PW_OK;
}
/* ... and what the INFO panel says, for the presses on it */
static int see_in(void)
{
    const int w = see();
    if (w || !g_in) return w;
    if (!im_read(T.view, &I)) return PW_UNKNOWN;
    return I.open ? I.link ? PW_LAYOUT : PW_OK : PW_AWAY;
}
static int here(int d) { return L_mode == 2 || L_side[0] == d || L_side[1] == d; }
/* a popup other than the question about deck q */
static int popup(int q)
{
    const int own = q >= 0 && sm_eject_asks(&T) == q ? sm_index(&T, sm_ptr(T.view + WV_EJECTQ)) : -1;
    const ea grid = sm_ptr(T.view + WV_GRID); /* GRID ADJUST shows as ours (stage.h), and what it covers is told by the place under the pointer */
    for (int i = -1; (i = sm_popup(&T, i)) >= 0;) if (T.a[i].c != grid && (own < 0 || !sm_under(&T, i, own))) return 1;
    return T.modal != 0;
}
/* it is the control we mean, by its class and by the name EP147 gave it, not only by its place in the panel */
static int is_it(const struct sm_ctl *c)
{
    static const struct { const char *cls, *name[2]; } N[SM_KINDS] = { /* the name in 2 DECK and 2/4 DECK, in 4 DECK */
        [SM_EJECT] = { "gui::ToggleImagesButton", { "eject", "ejectBtn" } }, [SM_KEYARROW] = { "gui::ToggleImagesButton", { "keyshift", "keyshift" } },
        [SM_KS_MINUS] = { "gui::performance::KeyShiftButtonWidget", { "minusButton", "minusButton" } },
        [SM_KS_PLUS] = { "gui::performance::KeyShiftButtonWidget", { "plusButton", "plusButton" } },
        [SM_KS_RESET] = { "gui::performance::KeyShiftResetButtonWidget", { "resetButton", "resetButton" } },
        [SM_EJECT_OK] = { "gui::ToggleImagesButton", { "Ok", "Ok" } }, [SM_EJECT_CANCEL] = { "gui::ToggleImagesButton", { "Cancel", "Cancel" } },
        [SM_TRAY] = { "gui::ToggleImagesButton", { "2deckKnob", "4deckKnob" } },
#define TOPB(k, n) [k] = { "gui::ToggleImagesButton", { n, n } }
        TOPB(SM_2DECK, "display2DeckButton"), TOPB(SM_24DECK, "display2_4DeckButton"), TOPB(SM_4DECK, "display4DeckButton"), TOPB(SM_PLAYMODE, "playModeButton"),
        TOPB(SM_SMARTCUE, "smartCueButton"), TOPB(SM_AHOTCUE, "autoHotCueButton"), TOPB(SM_ACUE, "autoCueButton"), TOPB(SM_FXHANDLE, "knob"), TOPB(SM_ZOOM, "zoomBtn"), TOPB(SM_GRID, "gridBtn") };
#undef TOPB
    if (c->kind == SM_REC) return c->i >= 0 && !strcmp(T.a[c->i].cls, "gui::status_area::RecordingStatusWidget"); /* it has no name */
    char name[24];
    if (c->kind >= SM_G0) return c->i >= 0 && !strcmp(T.a[c->i].cls, "gui::ToggleImagesButton") && br_str(T.a[c->i].c + JC_NAME, name, sizeof name) && !strcmp(name, SG_NAME[c->kind - SM_G0]);
    return c->i >= 0 && N[c->kind].cls && !strcmp(T.a[c->i].cls, N[c->kind].cls) && br_str(T.a[c->i].c + JC_NAME, name, sizeof name) && !strcmp(name, N[c->kind].name[L_mode == 2]);
}
/* the same for the stock INFO panel: I and T are of one look (see_in). Nothing may lie over it but its own question, and that only when it is to be answered */
static int may_in(int k, int d, struct sm_ctl *c)
{
    static const char *const TAB[4][2] = { { "player1", "" }, { "player2", "" }, { "player3", "linkPlayer3" }, { "player4", "linkPlayer4" } };
    const int li = sm_index(&T, I.li), asked = k == IN_STAR || k == IN_OK || k == IN_CANCEL;
    for (int i = -1; (i = sm_popup(&T, i)) >= 0;) if (!sm_under(&T, i, li)) return PW_POPUP;
    if (T.modal) return PW_POPUP;
    if (I.popup != asked) return asked ? PW_OTHER : PW_POPUP;
    const ea a = k == IN_TAB ? I.tab[d] : k == IN_CLOSE ? I.shut : k == IN_EDIT ? I.edit : k == IN_OK ? I.yes : k == IN_CANCEL ? I.no : I.pop;
    *c = (struct sm_ctl){ (enum sm_kind)k, d, sm_index(&T, a), -1, -1, -1 };
    if (c->i < 0 || !sm_under(&T, c->i, li)) return PW_LAYOUT;
    const struct sm_node *n = &T.a[c->i];
    char name[24];
    const char *want = k == IN_TAB ? TAB[d][I.link] : k == IN_CLOSE ? "closeButton" : k == IN_EDIT ? "editRatingButton" : k == IN_OK ? "okBtn" : "cancelBtn";
    if (strcmp(n->cls, k == IN_STAR ? "gui::EditRatingPopupWidget" : "gui::ToggleImagesButton") || (k != IN_STAR && (!br_str(n->c + JC_NAME, name, sizeof name) || strcmp(name, want)))) return PW_UNKNOWN;
    if (!n->shown || n->cx0 >= n->cx1 || n->cy0 >= n->cy1) return PW_COVERED;
    c->x = k == IN_STAR ? n->x + IM_STAR_X(d) : (n->cx0 + n->cx1) / 2, c->y = k == IN_STAR ? n->y + IM_STAR_Y : (n->cy0 + n->cy1) / 2;
    c->hit = sm_at(&T, 0, c->x, c->y);
    switch (sm_why_not(&T, c)) {
    case SM_OK: return PW_OK;
    case SM_BUSY: return PW_FINGER;
    case SM_DISABLED: return PW_DISABLED;
    default: return PW_COVERED;
    }
}
/* the message box of the request (R_st.media): it is there, on top, with the words our card had, and a touch closes it */
static uint32_t R_sum;
static uint32_t box_sum(void) { mb_box b; return sm_index(&T, R_st.media) >= 0 && mb_read(R_st.media, &b) == MB_OURS && b.touch ? mb_sum(&b) : 0; }
static int may_box(struct sm_ctl *c)
{
    *c = (struct sm_ctl){ (enum sm_kind)K_BOX, 0, sm_index(&T, R_st.media), AWAY_X, g_in ? AWAY_IN_Y : AWAY_Y, -1 };
    if (c->i < 0 || T.a[c->i].vt != MV_BOX || !R_sum || box_sum() != R_sum) return PW_LAYOUT; /* it has gone, or it is another */
    c->hit = sm_at(&T, 0, c->x, c->y);
    const enum sm_no w = sm_why_not(&T, c);
    return w == SM_OK ? PW_OK : w == SM_BUSY ? PW_FINGER : w == SM_MODALUP ? PW_POPUP : PW_COVERED;
}
/* ---- the small windows over BROWSE's list. What the stock one says is read by the same code that our picture is made with (brmodel.c); a test without it has none */
__attribute__((weak)) int br_read(br_model *o, char *why);
__attribute__((weak)) int br_offers(uint64_t id, const br_model *m);
__attribute__((weak)) int br_playing(int d);
__attribute__((weak)) int br_key_live(unsigned page);
static br_model B;
static int load_same(void)
{
    const int d = R_win.button - BT_DECK;
    if (d < 0 || d >= 4) return 1;
    const int64_t t = now();
    const int plays = R_win.deck == BD_PLAYS || R_win.deck == BD_LOCKED;
    if (ns_u32(&S->touch.play[d]) != R_win.plays) return 0; /* it started or stopped since, and be it back again */
    return br_playing && br_playing(d) == plays && now() - t < 2 * MS;
}
/* that very window, with the words, the row and the deck of the finger. 0: as it was */
static int as_shown(int d)
{
    char why[96];
    (void)d;
    const int r = br_read ? br_read(&B, why) : BR_NOTYET;
    if (r != BR_GOOD) return r == BR_STOCK ? PW_AWAY : PW_UNKNOWN;
    if (B.box) return PW_POPUP;
    if (R_id && (!br_offers || !br_offers(R_id, &B))) return PW_LAYOUT;
    if (B.win.at != R_win.at || bw_which(&B.win) != R_win.which) return PW_LAYOUT;
    const br_list *l = &B.l[0];
    const int k = l->sel - l->first, deck = R_win.button - BT_DECK;
    if ((k >= 0 && k < l->n ? l->row[k].id : 0) != R_win.row) return PW_CHANGED;
    if (deck >= 0 && deck < 4 && (bw_deck(&B.win, deck) != R_win.deck || B.win.off >> deck & 1)) return PW_CHANGED;
    return PW_OK;
}
static int may_win(struct sm_ctl *c)
{
    static const char *const DECK[4] = { "loadDeck1Button", "loadDeck2Button", "loadDeck3Button", "loadDeck4Button" };
    const int b = R_win.button, kind = (int)(R_win.which & 15);
    ea at = 0;
    const char *want = "closeButton";
    char name[24];
    if (kind == BW_LOAD) {
        const ea w = sm_ptr(R_win.at + CL_MENU);
        int i = 4;
        if (b != BT_SHUT) { if (b < BT_DECK || b >= BT_DECK + 4) return PW_UNKNOWN; for (i = 0; i < 3 && BW_DECK[i] != b - BT_DECK; i++) { } want = DECK[b - BT_DECK]; }
        at = br_is(R_win.at, VT_COVERLOAD) && br_is(w, VT_LOADW) ? sm_ptr(w + LM_BUTTONS + 8 * (unsigned)i) : 0;
    } else if (kind == BW_MENU && br_is(R_win.at, VT_BMENU)) {
        if (b == BT_STEMS) {
            if (!B.win.stems || (B.win.off & 4) || B.win.at != R_win.at) return PW_LAYOUT;
            at = B.win.stem_at;
            want = BW_STEM_NAME;
        } else {
            const int i = b == BT_ITEM1 ? 0 : b == BT_ITEM2 ? 1 : 2;
            if (i < 2) want = i ? "menuItem2Button" : "menuItem1Button"; else if (b != BT_SHUT) return PW_UNKNOWN;
            at = sm_ptr(R_win.at + BM_BUTTONS + 8 * (unsigned)i);
        }
    } else if (kind == BW_ASK && br_is(R_win.at, VT_OKCANCEL) && (b == BT_OK || b == BT_CANCEL)) want = b == BT_OK ? "Ok" : "Cancel", at = sm_ptr(R_win.at + OC_BUTTONS + (b == BT_OK ? 0 : 8));
    *c = (struct sm_ctl){ (enum sm_kind)K_WIN, b, sm_index(&T, at), -1, -1, -1 };
    if (c->i < 0) return PW_LAYOUT;
    const struct sm_node *n = &T.a[c->i];
    if (strcmp(n->cls, "gui::ToggleImagesButton") || !br_str(n->c + JC_NAME, name, sizeof name) || strcmp(name, want)) return PW_UNKNOWN;
    if (!n->shown || n->cx0 >= n->cx1 || n->cy0 >= n->cy1) return PW_COVERED;
    c->x = (n->cx0 + n->cx1) / 2, c->y = (n->cy0 + n->cy1) / 2, c->hit = sm_at(&T, 0, c->x, c->y);
    const enum sm_no w = sm_why_not(&T, c);
    return w == SM_OK ? PW_OK : w == SM_BUSY ? PW_FINGER : w == SM_DISABLED ? PW_DISABLED : w == SM_MODALUP ? PW_POPUP : PW_COVERED;
}
/* the control and all that holds it are as in the picture before. In BROWSE the rows and the decks' strips change by themselves, and are not asked */
static int same_way(int i, int was)
{
    for (; i >= 0 && was >= 0; i = T.a[i].up, was = T2.a[was].up) {
        const struct sm_node *a = &T.a[i], *b = &T2.a[was];
        if (a->c != b->c || a->x != b->x || a->y != b->y || a->w != b->w || a->h != b->h || a->flags != b->flags || a->nkid != b->nkid) return 0;
    }
    return i < 0 && was < 0 && T.mods == T2.mods;
}
/* the control k of deck d in the picture T: may it be pressed? */
static int may(int kind, int d, struct sm_ctl *c)
{
    if (kind == K_WIN) return may_win(c);
    if (kind == K_BOX) return may_box(c);
    if (kind >= IN_TAB) return may_in(kind, d, c);
    const enum sm_kind k = (enum sm_kind)kind;
    const int asked = k == SM_EJECT_OK || k == SM_EJECT_CANCEL;
    if (popup(asked ? d : -1)) return PW_POPUP;
    if (asked && sm_eject_asks(&T) != d) return PW_OTHER;
    *c = sm_find(&T, k, d);
    if (c->i < 0) return PW_LAYOUT;
    if (!is_it(c)) return PW_UNKNOWN;
    switch (sm_why_not(&T, c)) {
    case SM_OK: return PW_OK;
    case SM_BUSY: return PW_FINGER;
    case SM_DISABLED: return PW_DISABLED;
    case SM_MODALUP: return PW_POPUP;
    default: return PW_COVERED;
    }
}

/* ---- the deck, as the picture T's program and the core say now ---- */
static int core_deck(int i, ns_deck *o)
{
    for (int k = 0; k < 100; k++) {
        const uint32_t a = __atomic_load_n(&S->deck[i].seq, __ATOMIC_ACQUIRE);
        if (a & 1) continue;
        memcpy(o, &S->deck[i], sizeof *o);
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (__atomic_load_n(&S->deck[i].seq, __ATOMIC_RELAXED) == a) return o->title[sizeof o->title - 1] = 0, 1;
    }
    return 0;
}
/* by the mod's word alone: nothing is read, so nothing comes in between */
static int same_track(int d)
{
    const uint64_t gate = ns_gate(S, d);
    if (R_track.gen != (uint32_t)(gate >> 32) || ns_uncertain(S, d)) return 0;
    if (R_track.gen) return (ns_confirmed(gate) || (uint32_t)gate == (ID_NAME | NS_SOUND)) && offered();
    ns_deck c;
    return core_deck(d, &c) && c.loaded == 1 && !strcmp(R_title, c.title) && R_len == c.len_s;
}
/* A generation starts at the loading edge. Several unfinished loads
 * can share it. Never let a later TrackID supply a missing one at ask().
 * Read just the identity under the feeder's sequence, even without a tap. */
static int eject_target(int d, pr_target *out)
{
    const ns_load *l = &S->load[d];
    const uint32_t seq = ns_u32(&l->seq);
    if ((seq & 1) || ns_uncertain(S, d)) return PW_CHANGED;
    const uint64_t gate = ns_gate(S, d);
    out->gen = (uint32_t)(gate >> 32);
    out->tid = l->order.tid;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if (ns_uncertain(S, d) || seq != ns_u32(&l->seq)) return PW_CHANGED;
    if (!gate) return PW_OK; /* legacy: the SDK title and length */
    if ((uint32_t)gate == ID_EMPTY) return PW_EMPTY;
    if (!out->gen) return PW_CHANGED;
    if ((uint32_t)gate == (ID_NAME | NS_SOUND) && !out->tid.id) return PW_OK; /* generation only */
    return ns_confirmed(gate) && out->tid.media && out->tid.id ? PW_OK : PW_CHANGED;
}
static int same_eject(int d)
{
    pr_target t;
    if (eject_target(d, &t) || t.gen != R_track.gen) return 0;
    return t.gen ? same_id(t.tid, R_track.tid) : same_track(d);
}
/* a track is on it, the one the request was made for */
static int loaded(int d)
{
    if (R_track.gen != ns_generation(S, d) || ns_uncertain(S, d)) return PW_CHANGED;
    const struct sm_deck m = sm_deck_state(&T, d);
    ns_deck c;
    if (!m.ok) return PW_UNKNOWN;
    if (m.load == 0) return PW_EMPTY;
    if (m.pc) return PW_COMPUTER;
    if (m.load != 1) return PW_UNKNOWN;
    /* KEY and EJECT belong to the native load, even before the SDK
     * names it. INFO ratings still check the library and SDK together. */
    if (R_track.gen && !g_in) return same_track(d) ? PW_OK : PW_CHANGED;
    if (!core_deck(d, &c) || c.loaded != 1 || !(c.pos_s >= 0)) return PW_UNKNOWN; /* on its way, or the core's slip (settle.h) */
    return !strcmp(R_title, c.title) && R_len == c.len_s ? PW_OK : PW_CHANGED;
}
/* ... and it stands: the only state in which it may be unloaded */
static int stands(int d)
{
    if (R_track.gen && !same_eject(d)) return PW_CHANGED;
    const int w = loaded(d);
    ns_deck c;
    if (w) return w;
    if (!core_deck(d, &c) || !(c.pos_s >= 0) || c.playing < 0) return PW_UNKNOWN;
    if (c.playing) return PW_PLAYING;
    if (now() - c.pos_ns < STAND_NS) return PW_MOVING;
    if (pr_lock_only) { const struct sm_deck m = sm_deck_state(&T, d); if (!m.ok || !m.locked) return PW_NOLOCK; }
    /* the program's own word last, and nothing read after it: it is the first to know */
    const ea p = sm_dsi(&T, d, DS_PLAY);
    uint8_t on = 1;
    return !p || !br_u8(p + 0xa9, &on) ? PW_UNKNOWN : on ? PW_PLAYING : PW_OK;
}
static int semi(int d) { const struct sm_deck m = sm_deck_state(&T, d); return m.ok ? m.semi : 99; }

/* what juce has under the pointer is this control or a part of it. The parts of one whose inside moves by itself (the recording's time) are not in the picture: by their parent then */
static int inside(ea u, int i)
{
    if (sm_under(&T, sm_index(&T, u), i)) return 1;
    for (int k = 0; T.a[i].moving && k < 2 && u; k++) if ((u = sm_ptr(u + JC_PARENT)) == T.a[i].c) return 1;
    return 0;
}
/* the button is down: the pointer goes a pixel further on the control, and juce has to count it, soon. When it did; 0: it hangs, or is too slow to be trusted with a press now */
static int64_t answers(int x, int y)
{
    mouse m;
    if (!look_mouse(&m)) return 0;
    const uint32_t was = m.count;
    if (!IO->move(x, y)) return 0;
    for (const int64_t end = now() + ANSWERS_NS; now() < end;) {
        hold(1), IO->nap(500);
        const int64_t t = now();
        if (look_mouse(&m) && m.count != was && m.x == (float)x && m.y == (float)y) return t;
    }
    return 0;
}
/* The rest of the panel read and the pointer checks take time. Check
 * the target and both star values again in one call just before release.
 * This cannot recall an OK that is already in EP's event queue. */
static int64_t rating_ok_at;
static int same_rating(int d)
{
    uint64_t tr, ti, media;
    uint32_t tab, deck, id;
    uint8_t stars[2], mark[2];
    const struct sm_vec v[] = {
        {I.tab[d]+0x1e0, &tab, 4}, {I.track-0xc0+0x38, &deck, 4},
        {I.track+0x28, &media, 8}, {I.track+0x30, &id, 4},
        {I.ti+TI_STARS, stars, 2}, {I.track+0x70, &ti, 8},
        {I.pop+IP_MARK, mark, 2}, {I.pop+IP_TRACK, &tr, 8}
    };
    return sm_rdv(v, sizeof v / sizeof *v) && !tab && deck == (uint32_t)d &&
        media == R_st.media && id == R_st.id && tr == I.track && ti == I.ti &&
        stars[1] && stars[0] == R_st.from && mark[1] == R_st.from && mark[0] == R_st.to;
}
/* ---- one press. guard(gd): the deck as it must be. 0 = pressed and let go, the deck program has both; else why not, and g_pressed says whether
 * the button went down all the same ---- */
static int push(int k, int d, int (*guard)(int), int gd)
{
    struct sm_ctl c, c2;
    mouse m;
    int w, x, y, down;
    g_pressed = 0;
    for (const int64_t end = now() + STEP_NS;; rest()) {
        const int late = now() > end;
        if (!(w = gate()) && !(w = see_in()) && !(w = may(k, d, &c)) && guard) w = guard(gd);
        if (w == PW_OFF || w == PW_AWAY || w == PW_LAYOUT || w == PW_PLAYING || w == PW_EMPTY || w == PW_CHANGED || w == PW_NOLOCK || w == PW_CANNOT) return w;
        if (w) { if (late) return w; continue; }
        /* the pointer: beside it first, so that there is a movement whatever happened before */
        if (!IO->open()) { if (late) return PW_NOX; continue; }
        if (!look_mouse(&m)) { if (late) return PW_UNKNOWN; continue; }
        const uint32_t was = m.count;
        if (!IO->move(c.x - 1, c.y) || !IO->move(c.x, c.y)) { if (late) return PW_NOX; continue; }
        const int over = IO->where(&x, &y, &down);
        if (over != 1 || x != c.x || y != c.y || down) { if (late) return over < 0 ? PW_NOX : down ? PW_FINGER : PW_COVERED; continue; }
        int seen = 0;
        for (const int64_t e = now() + SEEN_NS; !(seen = look_mouse(&m) && m.count != was && m.x == (float)c.x && m.y == (float)c.y) && now() < e;) breathe();
        if (!seen) { if (late) return PW_SLOW; continue; }
        /* all of it again. The screen itself last: a control that is another by now is the worst this press can meet; OK looks at the deck
         * once more before it lets go */
        T2 = T;
        if (!look_mouse(&m) || ((m.buttons | m.others) & SM_FINGER) || m.x != (float)c.x || m.y != (float)c.y || !inside(m.under, c.i) ||
            (guard && (w = guard(gd))) || (w = see_in()) || (w = may(k, d, &c2)) || (g_br ? !same_way(c2.i, c.i) : !sm_same(&T, &T2) || c2.i != c.i) || c2.x != c.x || c2.y != c.y || (w = gate())) {
            if (late || (guard == stands && w == PW_CHANGED)) return w ? w : PW_COVERED;
            continue;
        }
        break;
    }
    if (!offered() || (guard == stands && !same_eject(gd))) return PW_CHANGED;
    if (atomic_load(&g_dry)) return say("press: dry run: %s of deck %d at %d,%d would be pressed", name_of(k), d + 1, c.x, c.y), PW_DRY;
    if (!press_down(-1, 0, 0)) return g_pressed ? let_go(1), PW_NOX : PW_OFF;
    const int64_t t = now();
    int got = wait_buttons(1);
    w = got ? PW_OK : PW_SLOW;
    while (now() - t < HOLD_NS) breathe();
    /* nothing has happened yet: these act when they are let go, and what lies in the queue of a program that hangs cannot be taken back: it would do it to whatever is there when it wakes.
     * So first it has to answer once more, then all is looked at again, and the button is let go only while that answer is fresh */
    const int stage = k == SM_ZOOM || k == SM_GRID || (k >= SM_G0 && k < SM_G0 + SG_BTNS); /* these too: the menu may be about another deck by now, or gone. (The handle of the panel acts at the touch already) */
    const int on_release = k == SM_EJECT_OK || k == IN_OK || k == K_WIN || stage;
    for (int n = 0; !w && on_release; n++) {
        const int64_t heard = answers(c.x + !(n & 1), c.y);
        if (!heard) { w = PW_SLOW; break; }
        for (int i = 0; !w && (w = see_in()) == PW_UNKNOWN && i < 8; i++) w = PW_OK, breathe(); /* a look that caught a change half way */
        if (!w && stage) { w = may(k, d, &c2); if (w == PW_FINGER) w = c2.x != c.x || c2.y != c.y || !look_mouse(&m) || !inside(m.under, c2.i) ? PW_LAYOUT : PW_OK; } /* the finger is ours */
        if (!w && k != K_WIN && !stage && (k == IN_OK ? !I.popup : sm_eject_asks(&T) != d)) w = PW_OTHER;
        if (!w && guard) w = guard(gd);
        for (int i = 0; (k == K_WIN || (stage && guard)) && w == PW_UNKNOWN && i < 8; i++) breathe(), w = guard(gd);
        if (!w && (w = gate()) == PW_FINGER) w = stage || __atomic_load_n(&S->pr_finger, __ATOMIC_ACQUIRE) == 1 ? PW_OK : PW_FINGER; /* stage: a quick DJ's next finger is on our picture already */
        const int64_t age = now() - heard;
        if (w || age <= FRESH_NS || (n >= 5 && age <= 4 * FRESH_NS)) break; /* a computer that is that busy: a little older will do */
        if (n >= 12) w = PW_SLOW;
    }
    /* beside it, when anything is not so: no click. In order, so it holds even if the program hangs now */
    if (!w && on_release && ((k == K_WIN && !load_same()) || !offered() || (k == SM_EJECT_OK && !same_eject(d)))) w = PW_CHANGED;
    if (!w && k == IN_OK) {
        const int64_t at = now();
        if (!same_rating(gd)) w = PW_CHANGED;
        else if (atomic_load(&g_rate_off) || atomic_load(&g_rate_dry)) w = PW_OFF;
        else if (now() - at > FRESH_NS) w = PW_SLOW;
        else rating_ok_at = now();
    }
    if (!let_go(w != PW_OK) && !w) w = PW_NOX;
    if (!wait_buttons(0) && !w) w = PW_SLOW;
    return w;
}
/* until f(d) holds in the picture */
static int await(int (*f)(int), int d, int64_t ns)
{
    for (const int64_t end = now() + ns;; rest()) {
        const int w = see_in();
        if (!w && f(d)) return PW_OK;
        if (w == PW_OFF || w == PW_AWAY || w == PW_LAYOUT) return w;
        if (now() > end) return w ? w : PW_NOEFFECT;
    }
}
static int f_asks(int d) { (void)d; return sm_eject_asks(&T) >= 0; }
static int f_silent(int d) { (void)d; return sm_eject_asks(&T) < 0; }
static int f_gone(int d) { return sm_eject_asks(&T) < 0 && sm_loadstate(sm_dsi(&T, d, DS_LOAD)) == 0; }
static int f_open(int d) { return sm_keypanel_open(&T, d); }
static int f_shut(int d) { return !sm_keypanel_open(&T, d); }
static int f_tray(int d) { return sm_tray_open(&T) == d; }
static int f_free(int d) { (void)d; return gate() == PW_OK && !(T.mods & SM_FINGER) && T.mods != ~0u; }
static int g_target;
static int f_semi(int d) { return semi(d) == g_target; }
static int f_tab(int d) { return I.deck == d; }
static int f_question(int d) { (void)d; return I.popup; }
static int f_no_question(int d) { (void)d; return !I.popup; }
static int f_marked(int d) { (void)d; return I.popup && I.mark == g_target; }
static int f_saved(int d) { return I.deck == d && I.loaded && I.media == R_st.media && I.id == R_st.id && I.stars == g_target && I.info_stars == g_target; }

/* ---- what we opened goes back. 1 = nothing is left to do ---- */
static int owing(void) { return O.ask >= 0 || O.rate || O.tray || O.key[0] || O.key[1] || O.key[2] || O.key[3]; }
static void drop(const char *why)
{
    say("press: left as it is on the stock screen (%s):%s%s%s%s", why, O.ask >= 0 ? " the EJECT question" : "", O.rate ? " Edit Rating" : "", O.key[0] || O.key[1] || O.key[2] || O.key[3] ? " a key panel" : "", O.tray ? " the tray" : "");
    memset(&O, 0, sizeof O), O.ask = -1;
}
/* Edit Rating: CANCEL. 1 = it is not there any more, or it was given up */
static int put_away(void)
{
    if (atomic_load(&g_off)) return 1;
    if (!S->info_open) return 1; /* the panel is closed: its question goes with it (0x1eba8b8) */
    int w = gate();
    if (w || (w = see_in())) return 0; /* our picture is away: the DJ sees the question himself; or a finger is down: at another time */
    if (!I.popup) return now() > O.until;
    w = push(IN_CANCEL, 0, NULL, 0);
    if (!w) w = await(f_no_question, 0, ANSWER_NS);
    if (!w) return 1;
    if (w != PW_AWAY && (w != PW_FINGER || g_pressed) && (g_pressed || ++O.tries > TRIES)) return say("press: Edit Rating is left open on the stock screen (%s)", PR_WHY[w]), 1;
    return 0;
}
static int tidy(void)
{
    if (!owing()) return 1;
    R_mode = -1;
    if (O.rate) {
        g_in = 1;
        const int r = put_away();
        g_in = 0;
        if (!r) return 0;
        O.rate = O.tries = 0;
        if (!owing()) return 1;
    }
    int w = gate();
    if (w == PW_OFF) return drop("switched off"), 1;
    if (w || (w = see())) return 0; /* our picture is away, or a finger is down: at another time */
    const int late = now() > O.until;
#define TRIED(k, d, ok) do { w = push(k, d, NULL, 0); if (!w) w = ok; if (w == PW_AWAY || (w == PW_FINGER && !g_pressed)) return 0; \
        if (w && (g_pressed || ++O.tries > TRIES)) return drop(PR_WHY[w]), 1; if (w) return 0; } while (0) /* pressed without an effect: never once more */
    if (O.ask >= 0) {
        const int q = sm_eject_asks(&T); /* about whichever deck: under our picture nobody else can have opened it */
        if (q >= 0) {
            if (popup(q)) return 0;
            TRIED(SM_EJECT_CANCEL, q, await(f_silent, 0, ANSWER_NS));
        } else if (!late) return 0; /* it may still come */
        O.ask = -1;
        if (see()) return 0;
    }
    if (popup(-1)) return 0;
    for (int d = 0; d < 4; d++) {
        if (O.key[d] != L_mode + 1) continue; /* another layout has panels of its own: when that one is back */
        if (sm_keypanel_open(&T, d) && here(d)) TRIED(SM_KEYARROW, d, await(f_shut, d, ANSWER_NS));
        else if (!late) return 0;
        O.key[d] = 0;
        if (see()) return 0;
    }
    if (O.tray == (L_mode == 2) + 1) {
        const int o = sm_tray_open(&T);
        if (o == 1) TRIED(SM_TRAY, 0, await(f_tray, 0, ANSWER_NS));
        else if (o < 0 || !late) return 0;
        O.tray = 0;
    }
#undef TRIED
    O.tries = 0;
    return !owing();
}

/* ---- the requests ---- */
/* why, before anything was pressed: something the DJ can see (refused), or something that should not be (failed) */
static int no(int w, int *why)
{
    *why = w;
    return w == PW_UNKNOWN || w == PW_NOX || w == PW_SLOW || w == PW_NOEFFECT || w == PW_OTHER || w == PW_COVERED ? PR_FAILED : PR_REFUSED;
}
/* the picture is there, the deck as it must be, no popup, and then no finger */
static int first(int d, int (*guard)(int))
{
    int w;
    R_mode = -1;
    for (const int64_t end = now() + STEP_NS;; rest()) {
        if (!(w = gate()) || w == PW_FINGER) w = see();
        if (!w && !here(d)) w = PW_LAYOUT;
        if (!w && popup(-1)) w = PW_POPUP;
        if (!w) w = guard(d);
        if (!w) break;
        /* what may be over in a moment is waited for: a look that caught a change half way, a deck just stopped, the core's slower word for it */
        const int soon = w == PW_UNKNOWN || w == PW_MOVING || (w == PW_PLAYING && !sm_deck_state(&T, d).playing);
        if (!soon || now() > end) return w;
    }
    R_mode = L_mode, R_side[0] = L_side[0], R_side[1] = L_side[1];
    if ((w = await(f_free, 0, FINGER_NS))) return w == PW_NOEFFECT ? (w = gate()) ? w : PW_FINGER : w;
    return PW_OK;
}
static int tray(int d, int (*guard)(int))
{
    int w = see();
    if (!w && sm_tray_open(&T) == 1) return PW_OK;
    if (w == PW_AWAY || w == PW_LAYOUT) return w;
    for (const int64_t end = now() + STEP_NS; (w = see()) || sm_tray_open(&T) < 0; rest()) if (now() > end) return w ? w : PW_SLOW; /* it slides */
    if (sm_tray_open(&T) == 1) return PW_OK;
    w = push(SM_TRAY, 0, guard, d);
    if (g_pressed) O.tray = (R_mode == 2) + 1, O.until = now() + LATE_NS;
    if (!w && !(w = await(f_tray, 1, ANSWER_NS))) O.until = 0;
    return w;
}
static int eject(int d, int *why)
{
    int w = first(d, stands), pressed = 0;
    if (w) return no(w, why);
    if ((w = tray(d, stands))) return *why = w, g_pressed ? PR_FAILED : no(w, why);
    w = push(SM_EJECT, d, stands, d);
    if (g_pressed) O.ask = d, O.until = now() + LATE_NS, pressed = 1;
    if (!w) w = await(f_asks, d, ANSWER_NS);
    if (w) return pressed ? *why = w, PR_FAILED : no(w, why);
    const int q = sm_eject_asks(&T);
    if (q != d) return O.ask = q, *why = PW_OTHER, PR_FAILED; /* another deck's: tidy() cancels it */
    O.until = 0;
    w = push(SM_EJECT_OK, d, stands, d);
    if (w) { /* not pressed, or let go beside it: the question is still open and tidy() cancels it */
        *why = w;
        return w == PW_CHANGED || w == PW_PLAYING || w == PW_MOVING || w == PW_FINGER || w == PW_AWAY || w == PW_OFF || w == PW_DRY || w == PW_NOLOCK ? PR_REFUSED : PR_FAILED;
    }
    hold(0), g_calm = 1;
    w = await(f_gone, d, UNLOAD_NS);
    g_calm = 0;
    ns_deck c;
    if (w && w != PW_OFF && see() != PW_OK &&
        (R_track.gen ? (uint32_t)ns_gate(S, d) == ID_EMPTY : core_deck(d, &c) && c.loaded != 1)) w = PW_OK; /* another screen came, and the track is gone */
    if (!w) O.ask = -1;
    return *why = w, w ? PR_FAILED : PR_DONE;
}
static int key(int d, int step, int *why)
{
    int w = first(d, loaded), pressed = 0;
    if (w) return no(w, why);
    struct sm_deck m = sm_deck_state(&T, d);
    if (!m.ok || m.semi == 99) return no(PW_UNKNOWN, why);
    if (step == 0 && m.semi == 0) return *why = PW_OK, PR_DONE;
    if (step > 0 ? !m.up : step < 0 && !m.down) return no(PW_LIMIT, why);
    if ((w = tray(d, loaded))) return *why = w, g_pressed ? PR_FAILED : no(w, why);
    if ((w = see())) return no(w, why);
    if (!sm_keypanel_open(&T, d)) {
        w = push(SM_KEYARROW, d, loaded, d);
        if (g_pressed) O.key[d] = R_mode + 1, O.until = now() + LATE_NS, pressed = 1;
        if (!w && !(w = await(f_open, d, ANSWER_NS))) O.until = 0;
        if (w) return pressed ? *why = w, PR_FAILED : no(w, why);
    }
    if ((w = see())) return no(w, why);
    const int s = semi(d);
    if (s == 99) return no(PW_UNKNOWN, why);
    g_target = step ? s + step : 0;
    w = push(step > 0 ? SM_KS_PLUS : step < 0 ? SM_KS_MINUS : SM_KS_RESET, d, loaded, d);
    pressed = g_pressed;
    if (!w && (w = await(f_semi, d, ANSWER_NS)) == PW_NOEFFECT && semi(d) != s) w = PW_OTHER;
    if (w) return pressed ? *why = w, PR_FAILED : no(w, why);
    return *why = PW_OK, PR_DONE;
}

/* ---- the stock INFO panel ---- */
/* it is there, as it must be, and the finger that asked has lifted */
static int first_in(int (*guard)(int), int d)
{
    int w;
    R_mode = -1;
    for (const int64_t end = now() + STEP_NS;; rest()) {
        if (!(w = gate()) || w == PW_FINGER) w = see_in();
        if (!w && I.popup) w = PW_POPUP;
        if (!w && guard) w = guard(d);
        if (!w) break;
        if (w != PW_UNKNOWN || now() > end) return w;
    }
    R_mode = L_mode, R_side[0] = L_side[0], R_side[1] = L_side[1];
    if ((w = await(f_free, 0, FINGER_NS))) return w == PW_NOEFFECT ? (w = gate()) ? w : PW_FINGER : w;
    return PW_OK;
}
/* the chosen deck's track is the one the DJ gave stars, and it still has the old ones */
static int rated(int d)
{
    const int w = loaded(d);
    if (w) return w;
    if (I.deck != d || !I.loaded) return PW_CHANGED;
    if (I.media != R_st.media || I.id != R_st.id || strncmp(I.title, R_title, 120)) return PW_CHANGED;
    if (!im_rateable(I.media)) return PW_CANNOT;
    return I.stars == R_st.from && I.info_stars == R_st.from ? PW_OK : PW_CHANGED;
}
static int rated_as_asked(int d) { const int w = rated(d); return w ? w : I.mark == R_st.to ? PW_OK : PW_OTHER; }
static int rate(int d, int *why)
{
    int w = first_in(rated, d);
    if (w) return no(w, why);
    if (!I.can) return no(PW_CANNOT, why);
    w = push(IN_EDIT, 0, rated, d);
    if (!g_pressed) return no(w, why);
    O.rate = 1, O.until = now() + LATE_NS; /* from here on it goes through CANCEL whatever happens */
    if (!w) w = await(f_question, 0, ANSWER_NS);
    if (!w && I.mark != R_st.from) w = PW_OTHER;
    if (!w) {
        O.until = 0, g_target = R_st.to;
        w = push(IN_STAR, R_st.to, rated, d);
        if (!w) w = await(f_marked, 0, ANSWER_NS);
    }
    if (!w && atomic_load(&g_rate_dry)) say("press: dry run: %d stars are marked on the stock question, OK would be pressed: CANCEL", R_st.to), w = PW_DRY;
    rating_ok_at = 0;
    if (!w) w = push(IN_OK, 0, rated_as_asked, d);
    if (w) {
        if (rating_ok_at) say("rating unconfirmed after %d ms", (int)((now()-rating_ok_at)/MS));
        *why = w;
        return w == PW_FINGER || w == PW_AWAY || w == PW_OFF || w == PW_DRY || w == PW_CHANGED || w == PW_EMPTY || w == PW_LAYOUT ? PR_REFUSED : PR_FAILED;
    }
    if (!(w = await(f_no_question, 0, ANSWER_NS))) O.rate = 0;
    hold(0), g_calm = 1;
    if (!w) w = await(f_saved, d, SAVED_NS);
    say(w ? "rating unconfirmed after %d ms" : "rating saved in %d ms", (int)((now()-rating_ok_at)/MS));
    g_calm = 0;
    return *why = w, w ? PR_FAILED : PR_DONE;
}
static int tab(int d, int *why)
{
    int w = first_in(NULL, 0);
    if (w) return no(w, why);
    if (I.deck == d) return *why = PW_OK, PR_DONE;
    w = push(IN_TAB, d, NULL, 0);
    if (!w) w = await(f_tab, d, ANSWER_NS);
    return w ? g_pressed ? *why = w, PR_FAILED : no(w, why) : (*why = PW_OK, PR_DONE);
}
/* the stock header: its buttons are always there in WAVEFORM, in every layout */
static int g_top; /* which control */
static int top_state(void)
{
    const struct sm_ctl c = sm_find(&T, (enum sm_kind)g_top, 0);
    uint32_t v = 9;
    return c.i >= 0 && br_u32(T.a[c.i].c + TB_IMAGE, &v) && v < 2 ? (int)v : -1;
}
static int top(int k, int *why)
{
    static const uint8_t KIND[TK_N] = { SM_2DECK, SM_24DECK, SM_4DECK, SM_SMARTCUE, SM_AHOTCUE, SM_ACUE, SM_PLAYMODE, SM_REC };
    int w, was = -1;
    g_top = KIND[k], R_mode = -1;
    for (const int64_t end = now() + STEP_NS;; rest()) {
        if (!(w = gate()) || w == PW_FINGER) w = see();
        if (!w && popup(-1)) w = PW_POPUP;
        if (!w && k != TK_REC && (was = top_state()) < 0) w = PW_UNKNOWN;
        if (!w) break;
        if (w != PW_UNKNOWN || now() > end) return no(w, why);
    }
    R_mode = L_mode, R_side[0] = L_side[0], R_side[1] = L_side[1];
    if (k <= TK_4 && was == 1 && L_mode == k) return *why = PW_OK, PR_DONE; /* it is so already */
    if ((w = await(f_free, 0, FINGER_NS))) return no(w == PW_NOEFFECT ? (w = gate()) ? w : PW_FINGER : w, why);
    w = push(KIND[k], 0, NULL, 0);
    if (!g_pressed) return no(w, why);
    R_mode = -1; /* the layout may change now: it is what was asked for */
    g_calm = 1, hold(0);
    int v = PW_OK, done = 0;
    for (const int64_t end = now() + ANSWER_NS; !done && now() < end; rest()) {
        v = see();
        if (k == TK_REC) done = v == PW_AWAY;
        else if (!v) done = k <= TK_4 ? L_mode == k && top_state() == 1 : top_state() == !was;
        if (v == PW_OFF || (v == PW_AWAY && !done)) break;
    }
    g_calm = 0;
    if (done) return *why = PW_OK, PR_DONE;
    return *why = w ? w : v ? v : PW_NOEFFECT, PR_FAILED;
}
/* ---- the BEAT FX panel and GRID ADJUST ---- */
static int g_step;
static int f_door(int d) { (void)d; return sm_fx_open(&T) == (g_step == PF_OPEN); }
static int f_menu(int d) { (void)d; const int i = sm_index(&T, sm_ptr(T.view + WV_GRID)); return (i >= 0 && T.a[i].shown) == (g_step == PF_GRID); }
static int fx(int step, int *why)
{
    static const uint8_t KIND[PF_N] = { SM_FXHANDLE, SM_FXHANDLE, SM_ZOOM, SM_GRID };
    int (*const f)(int) = step <= PF_OPEN ? f_door : f_menu;
    int w;
    g_step = step, R_mode = -1;
    for (const int64_t end = now() + STEP_NS;; rest()) {
        if (!(w = gate()) || w == PW_FINGER) w = see();
        if (!w && popup(-1)) w = PW_POPUP;
        if (!w && sm_fx_open(&T) < 0) w = PW_UNKNOWN; /* it slides */
        if (!w) break;
        if (w != PW_UNKNOWN || now() > end) return no(w, why);
    }
    R_mode = L_mode, R_side[0] = L_side[0], R_side[1] = L_side[1];
    if (f(0)) return *why = PW_OK, PR_DONE; /* it is so already */
    if ((w = await(f_free, 0, FINGER_NS))) return no(w == PW_NOEFFECT ? (w = gate()) ? w : PW_FINGER : w, why);
    w = push(KIND[step], 0, NULL, 0);
    if (!w || g_pressed) { const int v = await(f, 0, ANSWER_NS); w = v ? w ? w : v : PW_OK; }
    return w ? g_pressed ? *why = w, PR_FAILED : no(w, why) : (*why = PW_OK, PR_DONE);
}
static int grid_deck(void) /* whom the menu is about, -1 not known, -2 it is shut */
{
    sg_at_ a;
    sg_now n;
    if (!sg_find(T.view, &a)) return -1;
    for (int k = 0; k < 3; k++) { const int r = sg_look(&a, &n); if (r < 0) return -1; if (r) return n.grid == 1 ? n.deck : -2; }
    return -1;
}
static int as_told(int d) { const int is = grid_deck(); return is == d ? PW_OK : is == -1 ? PW_UNKNOWN : is == -2 ? PW_LAYOUT : PW_CHANGED; }
static int f_deck(int d) { return grid_deck() == d; }
static int grid(int d, int b, int *why)
{
    int w;
    g_step = PF_ZOOM, R_mode = -1; /* f_menu: that it is shut */
    for (const int64_t end = now() + STEP_NS;; rest()) {
        if (!(w = gate()) || w == PW_FINGER) w = see();
        if (!w && popup(-1)) w = PW_POPUP;
        if (!w) w = as_told(d);
        if (!w) break;
        if (w != PW_UNKNOWN || now() > end) return b == SG_CLOSE && w == PW_LAYOUT && L_mode >= 0 && f_menu(0) ? (*why = PW_OK, PR_DONE) : no(w, why);
    }
    R_mode = L_mode, R_side[0] = L_side[0], R_side[1] = L_side[1];
    const int to = b == SG_LEFT ? L_side[0] : b == SG_RIGHT ? L_side[1] : b >= SG_D1 && b <= SG_D4 ? b - SG_D1 : -1;
    if (to == d) return *why = PW_OK, PR_DONE;
    if ((w = await(f_free, 0, FINGER_NS))) return no(w == PW_NOEFFECT ? (w = gate()) ? w : PW_FINGER : w, why);
    w = push(SM_G0 + b, 0, as_told, d);
    if (!w && b == SG_CLOSE) w = await(f_menu, 0, ANSWER_NS);
    if (!w && to >= 0) w = await(f_deck, to, ANSWER_NS);
    return w ? g_pressed ? *why = w, PR_FAILED : no(w, why) : (*why = PW_OK, PR_DONE);
}
static int shut(int *why)
{
    int w = first_in(NULL, 0);
    if (w == PW_AWAY && !S->info_open) return *why = PW_OK, PR_DONE;
    if (w) return no(w, why);
    w = push(IN_CLOSE, 0, NULL, 0);
    const int pressed = g_pressed;
    for (const int64_t end = now() + ANSWER_NS; pressed && (S->info_open || (im_read(T.view, &I) && I.open)) && now() < end;) rest();
    if (pressed && !S->info_open) w = PW_OK;
    else if (!w) w = PW_NOEFFECT;
    return w ? pressed ? *why = w, PR_FAILED : no(w, why) : (*why = PW_OK, PR_DONE);
}

static int f_no_box(int d) { (void)d; return box_sum() != R_sum; }
static int close_box(int *why)
{
    int w;
    R_mode = -1, R_sum = 0;
    for (const int64_t end = now() + STEP_NS;; rest()) {
        if (!(w = gate()) || w == PW_FINGER) w = see_in();
        if (!w && (R_sum = box_sum())) break;
        if ((w && w != PW_UNKNOWN) || now() > end) return w ? no(w, why) : (*why = PW_OK, PR_DONE); /* it has gone by itself */
    }
    R_mode = L_mode, R_side[0] = L_side[0], R_side[1] = L_side[1];
    if ((w = await(f_free, 0, FINGER_NS))) return no(w == PW_NOEFFECT ? PW_FINGER : w, why);
    w = push(K_BOX, 0, NULL, 0);
    if (!w) w = await(f_no_box, 0, ANSWER_NS);
    else if (!g_pressed && w == PW_LAYOUT && !see_in() && f_no_box(0)) w = PW_OK;
    return w ? g_pressed ? *why = w, PR_FAILED : no(w, why) : (*why = PW_OK, PR_DONE);
}

/* ---- a small window over BROWSE's list: one press */
static int window(int *why)
{
    int w;
    R_mode = -1;
    for (const int64_t end = now() + STEP_NS;; rest()) {
        if (!(w = gate()) || w == PW_FINGER) w = see();
        if (!w) w = as_shown(0);
        if (!w) break;
        if (w != PW_UNKNOWN || now() > end) return no(w, why);
    }
    if ((w = await(f_free, 0, FINGER_NS))) return no(w == PW_NOEFFECT ? (w = gate()) ? w : PW_FINGER : w, why);
    w = push(K_WIN, 0, as_shown, 0);
    if (!g_pressed) return no(w, why);
    if (w) return *why = w, w == PW_CHANGED || w == PW_LAYOUT || w == PW_FINGER || w == PW_AWAY || w == PW_OFF || w == PW_POPUP ? PR_REFUSED : PR_FAILED; /* let go beside it: no click */
    /* until something else is there: another window, a message, the bare list, another view. No finger goes through meanwhile: what it would meet is not to be seen yet */
    for (const int64_t end = now() + ANSWER_NS;; rest()) {
        w = as_shown(0);
        if (w && w != PW_UNKNOWN && w != PW_CHANGED) break;
        if (now() > end) return *why = PW_NOEFFECT, PR_FAILED;
    }
    if (w == PW_LAYOUT && B.win.kind == BW_ASK) for (const int64_t end = now() + 300 * MS; now() < end && !ns_win_takes(__atomic_load_n(&S->br_win, __ATOMIC_ACQUIRE), AWAY_Y);) rest(); /* until our picture of the question has the fingers */
    return *why = PW_OK, PR_DONE;
}

/* ---- what the drawing side sees ---- */
/* our WAVEFORM shows, or is about to (the mod says so before it puts the window up): only then the stock screen is read at all */
static int watching(void)
{
    return !quits() && !atomic_load(&g_off) && __atomic_load_n(&S->pr_finger, __ATOMIC_ACQUIRE) && __atomic_load_n(&S->visible, __ATOMIC_ACQUIRE) && (!S->info_open || __atomic_load_n(&S->pr_up, __ATOMIC_ACQUIRE)) &&
           now() - __atomic_load_n(&S->beat_ns, __ATOMIC_ACQUIRE) < 1000 * MS;
}
static void look(void)
{
    static int64_t good;
    pr_deck v[4];
    int up = 0, w = PW_AWAY;
    memset(v, 0, sizeof v);
    R_mode = -1;
    if (watching())
        for (int k = 0; (w = see()) == PW_UNKNOWN && k < 3; k++) IO->nap(4000); /* caught half way through a change */
    if (w == PW_UNKNOWN && now() - good < 4 * LOOK_NS) { /* again and again: what was known holds for 2 s, so that nothing blinks */
        pthread_mutex_lock(&Q.mu), Q.at = now(), pthread_mutex_unlock(&Q.mu);
        return;
    }
    const int ok = w == PW_OK;
    if (ok) good = now();
    for (int d = 0; ok && d < 4; d++) {
        const struct sm_deck m = sm_deck_state(&T, d);
        pr_deck *o = &v[d];
        if (!m.ok || m.semi == 99) continue;
        o->known = 1, o->here = (int8_t)here(d), o->loaded = m.load == 1, o->playing = (int8_t)m.playing, o->locked = (int8_t)m.locked, o->semi = (int8_t)m.semi;
        o->can_key = o->here && o->loaded && !m.pc, o->up = o->can_key && m.up, o->down = o->can_key && m.down;
        o->why_eject = !o->here ? PW_LAYOUT : m.load == 0 ? PW_EMPTY : m.pc ? PW_COMPUTER : m.load != 1 ? PW_UNKNOWN : m.playing ? PW_PLAYING : pr_lock_only && !m.locked ? PW_NOLOCK : PW_OK;
        o->can_eject = o->why_eject == PW_OK;
    }
    if (ok) up = popup(-1);
    pthread_mutex_lock(&Q.mu);
    memcpy(Q.d, v, sizeof v), Q.at = now(), Q.r.popup = (int8_t)up;
    pthread_mutex_unlock(&Q.mu);
}
static void told(pr_deck d[4], pr_req *r) /* with Q.mu held; it lets it go */
{
    if (r) *r = Q.r, r->waiting = (int8_t)Q.nrow;
    if (d) memcpy(d, Q.d, sizeof Q.d);
    const int old = !IO || !atomic_load(&g_alive) || atomic_load(&g_off) || now() - Q.at > 5 * LOOK_NS + UNLOAD_NS;
    pthread_mutex_unlock(&Q.mu);
    if (d && old) memset(d, 0, sizeof Q.d);
    for (int i = 0; d && i < 4; i++) { /* the core's word is newer */
        ns_deck c;
        if (!d[i].known || !d[i].can_eject || !core_deck(i, &c)) continue;
        if (c.playing == 1) d[i].playing = 1, d[i].can_eject = 0, d[i].why_eject = PW_PLAYING;
    }
}
void pr_get(pr_deck d[4], pr_req *r) { pthread_mutex_lock(&Q.mu), told(d, r); }
int pr_try(pr_deck d[4], pr_req *r) { return pthread_mutex_trylock(&Q.mu) ? 0 : (told(d, r), 1); }
/* a finger is still on a small wave, and the engine is with it */
static int hearing(void) { const int n = atomic_load(&g_hears) - 1; const fg_now f = fg_get(S); return n >= 0 && f.n == n && f.down; }
static pr_win_ask g_asked; /* pr_window()'s, under Q.mu */
static uint32_t ask(int what, int deck, int step, const pr_stars *st)
{
    uint32_t n = 0;
    int why = PW_OK;
    if (deck < 0 || deck > 3) return 0;
    pthread_mutex_lock(&Q.mu);
    if (!atomic_load(&g_alive) || atomic_load(&g_off)) why = PW_OFF;
    else if (ns_blocked(S) || (pr_from && !ns_current(S, pr_from)) || hearing()) n = 0; /* the finger may stay for minutes, and what was asked for now is not meant for then */
    else if (what == PR_KEY && Q.open && Q.deck == deck && Q.r.what == PR_KEY && Q.r.state == PR_WORKING) {
        if (Q.nrow < ROW && Q.track.gen == ns_generation(S, deck)) Q.ids[Q.nrow] = pr_from, Q.row[Q.nrow++] = step, n = Q.r.n;
    } else if (!Q.ask && Q.r.state != PR_WORKING) {
        n = ++Q.r.n ? Q.r.n : ++Q.r.n;
        /* Pin the target before reading the clock. A later load must
         * invalidate this request, even during its first clock read. */
        const int64_t guard = ns_guard(S), revoked = __atomic_load_n(&S->revoked,__ATOMIC_ACQUIRE);
        Q.id = pr_from, Q.ask = what, Q.deck = deck, Q.nrow = 0, Q.open = what == PR_KEY;
        if (st) Q.st = *st;
        if (what == PR_WINDOW) Q.win = g_asked;
        Q.r.what = (int8_t)what, Q.r.deck = (int8_t)deck, Q.r.step = (int8_t)step, Q.r.state = PR_WORKING, Q.r.why = PW_OK, Q.r.done = 0;
        ns_deck c;
        if (what == PR_EJECT) why = eject_target(deck, &Q.track);
        else Q.track = (pr_target){ .gen = ns_generation(S, deck) };
        Q.requested = now();
        if (guard != ns_guard(S) || revoked != __atomic_load_n(&S->revoked,__ATOMIC_ACQUIRE)) why = PW_CHANGED;
        if (why) {
            Q.ask = 0, Q.r.state = PR_REFUSED, Q.r.why = (int8_t)why;
        } else {
            memset(Q.title, 0, sizeof Q.title), Q.len = -2;
            if ((!Q.track.gen || what == PR_RATE) && core_deck(deck, &c) && c.loaded == 1) memcpy(Q.title, c.title, sizeof Q.title), Q.len = c.len_s;
            pthread_cond_signal(&Q.go);
        }
    }
    if (why == PW_OFF && Q.r.state != PR_WORKING) Q.r.n++, Q.r.what = (int8_t)what, Q.r.deck = (int8_t)deck, Q.r.step = (int8_t)step, Q.r.state = PR_REFUSED, Q.r.why = PW_OFF;
    pthread_mutex_unlock(&Q.mu);
    return n;
}
uint32_t pr_eject(int deck) { return ask(PR_EJECT, deck, 0, NULL); }
uint32_t pr_key(int deck, int step) { return step < -1 || step > 1 ? 0 : ask(PR_KEY, deck, step, NULL); }
uint32_t pr_tab(int deck) { return ask(PR_TAB, deck, 0, NULL); }
uint32_t pr_shut(void) { return ask(PR_SHUT, 0, 0, NULL); }
uint32_t pr_top(int k) { return k < 0 || k >= TK_N ? 0 : ask(PR_TOP, 0, k, NULL); }
uint32_t pr_fx(int what) { return what < 0 || what >= PF_N ? 0 : ask(PR_FX, 0, what, NULL); }
uint32_t pr_grid(int deck, int button) { return button < 0 || button >= SG_BTNS ? 0 : ask(PR_GRID, deck, button, NULL); }
uint32_t pr_box(uint64_t box) { const pr_stars q = { .media = box }; return ask(PR_BOX, 0, 0, &q); }
uint32_t pr_window(const pr_win_ask *q) /* the one thread that asks is brrun.c's reader */
{
    pthread_mutex_lock(&Q.mu), g_asked = *q, pthread_mutex_unlock(&Q.mu);
    return ask(PR_WINDOW, 0, q->button, NULL);
}
uint32_t pr_rate(const pr_stars *q)
{
    if (q->from < 0 || q->from > 5 || q->to < 0 || q->to > 5 || q->from == q->to || atomic_load(&g_rate_off)) return 0;
    return ask(PR_RATE, q->deck, q->to, q);
}
void pr_rate_opt(int off, int dry) { atomic_store(&g_rate_off, off), atomic_store(&g_rate_dry, dry); }
int pr_owes(void) { return atomic_load(&g_owes); }
static _Atomic int g_anew;
void pr_anew(void) { atomic_store(&g_anew, 1), pthread_mutex_lock(&Q.mu), pthread_cond_signal(&Q.go), pthread_mutex_unlock(&Q.mu); }
void pr_opt(int off, int dry)
{
    atomic_store(&g_dry, dry);
    if (atomic_exchange(&g_off, off) != off && S) say("press: %s", off ? "switched off" : "on again");
}
static void work(int what, int d, int step, uint64_t id)
{
    const int64_t t0 = now();
    const int n0 = g_n;
    int st = PR_FAILED, why = PW_OK, done = 0;
    hold(1);
    /* a question of ours that may still come, or that waits to be cancelled, is over first */
    for (const int64_t end = now() + 2 * STEP_NS; O.ask >= 0 && !tidy() && now() < end;) rest();
    R_id = id;
    if (!offered()) st = PR_REFUSED, why = PW_CHANGED;
    else if (O.ask >= 0) st = PR_REFUSED, why = PW_BUSY;
    else if (what == PR_EJECT) st = eject(d, &why);
    else if (what == PR_TOP) st = top(step, &why);
    else if (what == PR_WINDOW) g_br = 1, st = window(&why), g_br = 0;
    else if (what == PR_FX) st = fx(step, &why);
    else if (what == PR_GRID) st = grid(d, step, &why);
    else if (what == PR_TAB || what == PR_RATE || what == PR_SHUT) {
        g_in = 1;
        st = what == PR_TAB ? tab(d, &why) : what == PR_SHUT ? shut(&why) : rate(d, &why);
        g_in = 0;
    }
    else if (what == PR_BOX) { g_in = S->info_open != 0; st = close_box(&why); g_in = 0; }
    else
        for (;;) {
            st = key(d, step, &why);
            pthread_mutex_lock(&Q.mu);
            int more = 0;
            if (st == PR_DONE) Q.r.done = (int8_t)++done;
            if (st == PR_DONE && Q.nrow) more = 1, R_id = Q.ids[0], memmove(Q.ids, Q.ids + 1, (ROW - 1) * sizeof Q.ids[0]), step = Q.row[0], memmove(Q.row, Q.row + 1, (ROW - 1) * sizeof Q.row[0]), Q.nrow--, Q.r.step = (int8_t)step;
            else Q.nrow = 0, Q.open = 0; /* decided under the lock: a step that comes now is a request of its own */
            pthread_mutex_unlock(&Q.mu);
            if (!more) break;
            look(); /* the DJ sees each step */
        }
    R_id = 0;
    /* a question that is open and not to be answered goes away before the answer */
    for (const int64_t end = now() + 2 * STEP_NS; O.ask >= 0 && O.until <= now() && !tidy() && now() < end;) rest();
    for (const int64_t end = now() + 2 * STEP_NS; O.rate && !tidy() && now() < end;) rest();
    look(); /* first what it is now, then that it is over */
    char by[24] = "";
    if (what == PR_KEY) snprintf(by, sizeof by, step ? " %+d" : " reset", step);
    if (what == PR_RATE) snprintf(by, sizeof by, " %d to %d stars", R_st.from, R_st.to);
    char whose[12] = " deck 1";
    static const char *const W_[5] = { "a window", "Select Deck To Load", "a window", "the menu", "the question" }, *const BT_NAME[BT_N] = { "?", "deck 1", "deck 2", "deck 3", "deck 4", "X", "the first", "the second", "OK", "Cancel", "stems" };
    if (what == PR_WINDOW) snprintf(by, sizeof by, ", %s", BT_NAME[step > 0 && step < BT_N ? step : 0]);
    if (what != PR_TOP && what != PR_WINDOW && what != PR_FX) whose[6] = (char)('1' + d); else whose[0] = 0;
    say("press: %s%s%s: %s%s%s, %d presses, %lld ms", what == PR_WINDOW ? W_[(R_win.which & 15) % 5] : what == PR_EJECT ? "eject" : what == PR_KEY ? "key" : what == PR_TAB ? "INFO tab" : what == PR_SHUT ? "INFO X" : what == PR_BOX ? "a message closed," : what == PR_TOP ? name_of(g_top) : what == PR_FX ? (step == PF_OPEN ? "BEAT FX opened" : step == PF_SHUT ? "BEAT FX shut" : step == PF_GRID ? "GRID" : "ZOOM") : what == PR_GRID ? name_of(SM_G0 + step) : "rating", whose, by,
        st == PR_DONE ? "done" : st == PR_REFUSED ? "refused" : "FAILED", why ? ": " : "", why ? PR_WHY[why] : "", g_n - n0, (long long)((now() - t0) / MS));
    if (st == PR_DONE && what == PR_KEY) O.linger = now() + LINGER_NS;
    else O.linger = 0, O.tries = 0;
    if (st == PR_FAILED && owing() && O.until < now()) O.until = now() + LATE_NS;
    pthread_mutex_lock(&Q.mu);
    Q.r.state = (int8_t)st, Q.r.why = (int8_t)why, Q.nrow = 0, Q.open = 0;
    pthread_mutex_unlock(&Q.mu);
    hold(0);
}
/* ---- LINK CUE: a finger on our small wave is a pointer on the stock overview under it, for as long as it stays ---- */
#define HEAR_NS (600 * MS)  /* a finger that could not be followed for so long is let be: a tap that was meant for then must not move a track now */
#define PANEL_NS (100 * MS)
#define BEAT_NS (300 * MS)
static hm_at H;      /* the overviews, for this thread */
static char R_htitle[128];
static double R_hlen;
static int R_hfour;
static unsigned R_hplay;
static uint32_t R_hgen;
static br_ear_t R_ear;       /* HEAR_LIST: the wave that the finger landed on */
static lm_at HL;            /* the chosen row's small wave */
/* before the button goes down for a finger. By the deck program's own word, for it decides by that one: on a deck that plays it listens, on one that stands it searches. So a finger that landed on a
 * deck that played, and stands now, moves nothing; nor does one that has lifted from a deck that plays; and one that started or stopped since the landing (the mod's count) is no longer what the
 * finger was put on. A tap on a deck that stands may have lifted by now */
static int still_here(int d, int n, int64_t asked)
{
    if (R_hgen != ns_generation(S, d) || !ns_overview(S, d)) return 0;
    if (!R_id && !R_hgen) return 1;
    const ea mgr = sm_ptr(H.view + WV_MGR), ds = sm_ptr(mgr + 16u * (unsigned)d), p = sm_ptr(ds + DS_PLAY);
    uint8_t state[2];
    if (!mgr || !ds || !p || !br_rd(p + 0xa8, state, 2)) return 0;
    const int on = state[1];
    if (R_hgen) {
        if (state[0] != 1 || on != (int)(R_hplay & 1)) return 0;
    } else if (on > 1 || (!on && (R_hplay & 1))) return 0;
    const fg_now f = fg_get(S);
    return f.n == n && (f.down || (R_id && !on)) && (!R_id || now() - asked < HEAR_NS) &&
        (__atomic_load_n(&S->touch.play[d], __ATOMIC_ACQUIRE) & 0x3ffff) == R_hplay && offered();
}
static _Atomic uint32_t g_heard;
static _Atomic int g_heard_us;
void pr_heard(uint32_t *n, int *us) { *n = atomic_load(&g_heard), *us = atomic_load(&g_heard_us); }
/* n: the finger's word. Until it moves, us at most */
static void await_finger(uint32_t n, int us)
{
    if (IO != &X_IO) { IO->nap(us); return; }
    const struct timespec t = { 0, us * 1000L };
    syscall(SYS_futex, &S->finger_n, FUTEX_WAIT, n, &t, NULL, 0);
}
/* our picture, the deck and its track as they were when it landed */
static int hear_may(int d)
{
    ns_deck c;
    if (quits() || atomic_load(&g_off)) return PW_OFF;
    if (d == HEAR_LIST) {
        br_ear_t e;
        if (!__atomic_load_n(&S->pr_finger, __ATOMIC_ACQUIRE) || S->info_open || !__atomic_load_n(&S->br_up, __ATOMIC_ACQUIRE) || !__atomic_load_n(&S->br_beat, __ATOMIC_ACQUIRE) ||
            now() - __atomic_load_n(&S->beat_ns, __ATOMIC_ACQUIRE) > 1000 * MS) return PW_AWAY;
        const uint32_t ib = __atomic_load_n(&S->br_ib, __ATOMIC_ACQUIRE); /* gone, a message over it, the keyboard, a small window */
        if (!ib || ib & (NS_IB_PASS | NS_IB_KEYS) || __atomic_load_n(&S->br_win, __ATOMIC_ACQUIRE) || !br_ear || !br_ear(&e)) return PW_AWAY;
        return e.n != R_ear.n ? PW_CHANGED : PW_OK;
    }
    if (R_hgen != ns_generation(S, d) || !ns_wave_current(S, d)) return PW_CHANGED;
    if (R_id && (!offered() || !ns_overview(S, d))) return PW_CHANGED;
    if (d >= 2 && (__atomic_load_n(&S->sheet, __ATOMIC_ACQUIRE) & 2)) return PW_CHANGED;
    if (ns_covered(S) || ns_u32(&S->touch.over)) return PW_CHANGED;
    if (!__atomic_load_n(&S->pr_finger, __ATOMIC_ACQUIRE) || !__atomic_load_n(&S->pr_up, __ATOMIC_ACQUIRE) || !__atomic_load_n(&S->visible, __ATOMIC_ACQUIRE) || S->info_open || S->whole != 1 || now() - __atomic_load_n(&S->beat_ns, __ATOMIC_ACQUIRE) > 1000 * MS) return PW_AWAY;
    if (__atomic_load_n(&S->msg, __ATOMIC_ACQUIRE) > 1 || ms_card()) return PW_POPUP; /* 1, a warning in the header's strip, is far from here. A card of ours: its box lies over the whole stock
                                                                                       * screen, the overview too, and would take the next press */
    if (__atomic_load_n(&S->ctl_open, __ATOMIC_ACQUIRE)) return PW_BUSY;
    if (__atomic_load_n(&S->decks, __ATOMIC_ACQUIRE) != R_hfour || fg_place(S, d, 0) < 0) return PW_LAYOUT;
    if (R_hgen) {
        const unsigned play = __atomic_load_n(&S->touch.play[d], __ATOMIC_ACQUIRE);
        if (!(play & 2) || (R_id && (play & 0x3ffff) != R_hplay)) return PW_CHANGED;
        return (hr_mode() & HR_PLAYS) && !(play & 1) ? PW_MOVING : PW_OK;
    }
    if (!core_deck(d, &c)) return PW_UNKNOWN;
    if (c.loaded != 1) return PW_EMPTY;
    if (strcmp(R_htitle, c.title) || R_hlen != c.len_s) return PW_CHANGED;
    return (hr_mode() & HR_PLAYS) && c.playing != 1 ? PW_MOVING : PW_OK;
}
/* the stock overview of that deck, where it lies now */
static int hear_box(int d, hm_box *b, ea *comp)
{
    char name[32];
    ea view;
    if (!br_view(name, sizeof name, &view)) return PW_UNKNOWN;
    if (d == HEAR_LIST) {
        int row;
        uint32_t id;
        uint64_t media = 0;
        const ea m = br_registered(MAP_BROWSER);
        if (!br_is(view, VT_BROWSEVIEW) && !br_is(view, VT_PLAYLISTVIEW) && !br_is(view, VT_TAGLISTVIEW)) return PW_AWAY;
        if (!m || !br_u64(m + M_MEDIA, &media) || !lm_chosen(&row, &id)) return PW_UNKNOWN;
        if (id != R_ear.id || (media & 0xffffffffffffull) != R_ear.media) return PW_CHANGED; /* the knob, a finger on another row, another list or stick: not one move more for the wave that lies there now */
        for (int turn = 0; turn < 2; turn++) {
            if (HL.view == view && HL.row == row && lm_where(&HL, b)) { *comp = HL.c; return b->w > 60 ? PW_OK : PW_UNKNOWN; }
            if (!turn) lm_find(view, row, &HL);
        }
        return PW_LAYOUT;
    }
    if (strcmp(name, "WaveformView") || !br_is(view, VT_WAVEVIEW)) return PW_AWAY;
    for (int turn = 0; turn < 2; turn++) {
        if (H.view == view) for (int i = 0; i < H.n; i++) if (H.w[i].deck == d && hm_where(&H, i, b)) { *comp = H.w[i].c; return b->wave > 100 && b->h > 10 ? PW_OK : PW_UNKNOWN; }
        if (!turn) hm_find(view, &H);
    }
    return PW_LAYOUT;
}
static int hear_x(int d, const hm_box *b, int x)
{
    const double p = fg_place(S, d, x);
    const int at = p < 0 ? -1 : b->x0 + (int)(p * b->wave + .5);
    return d == HEAR_LIST && at >= b->x0 + b->wave ? b->x0 + b->wave - 1 : at; /* past its last pixel lies the next column */
}
/* the mod still has the finger, and there is one: a finger that lies still brings no word at all, for minutes, so its silence says nothing. The mod's threads must turn, and the panel itself is
 * asked. It is believed only if it saw the finger when it had just landed */
typedef struct { uint32_t beat; int64_t moved, asked; int sees, none; } vigil;
static int hear_alive(vigil *v)
{
    const int64_t t = now();
    const uint32_t b = __atomic_load_n(&S->finger_beat, __ATOMIC_ACQUIRE);
    if (b != v->beat || !v->moved) v->beat = b, v->moved = t;
    if (t - v->moved > BEAT_NS) return 0;
    if (IO->panel && t - v->asked >= PANEL_NS) {
        const int is = IO->panel();
        if (!v->asked) v->sees = is == 1;
        v->asked = t;
        v->none = v->sees && is == 0 ? v->none + 1 : 0;
        if (v->none >= 2) return 0;
    }
    return 1;
}
static const char *hear_who(int d) { static const char *const N[HEAR_LIST + 1] = { "deck 1", "deck 2", "deck 3", "deck 4", "INFO in BROWSE" }; return N[d]; }
/* it lies as it did when it was pressed */
static int hear_same(int d, const hm_box *b, ea comp)
{
    hm_box b2;
    ea comp2;
    int w = hear_may(d);
    if (!w && !(w = hear_box(d, &b2, &comp2)) && (comp2 != comp || memcmp(b, &b2, sizeof b2))) w = PW_LAYOUT;
    return w;
}
static void hear(int d, int n, int64_t asked)
{
    static int lines;
    hm_box b, b2;
    mouse m;
    ea comp = 0, comp2;
    int w = PW_OK, sent = -1, moves = 0, again = 0, y = 0;
    fg_now f = { 0, 0, 0, 0 };
    vigil v;
    memset(&v, 0, sizeof v);
    const int64_t end = asked + HEAR_NS;
    R_hgen = d == HEAR_LIST ? 0 : ns_generation(S, d);
    hold(1);
press:
    for (;; breathe()) { /* until the deck program itself names this overview under the pointer */
        const int late = now() > end && !again;
        f = fg_get(S);
        if (f.n != n) { w = PW_OK; goto over; } /* another landed: that one is asked for by itself */
        if (late || ((again || d == HEAR_LIST) && !f.down)) goto over; /* (a tap that is over moves a deck that stands; in the list it would leave nothing behind) */
        if ((w = hear_may(d)) || (w = hear_box(d, &b, &comp))) { if (w == PW_UNKNOWN || w == PW_LAYOUT || w == PW_BUSY) continue; goto over; }
        if (!IO->open()) { w = PW_NOX; continue; }
        if (!look_mouse(&m)) { w = PW_UNKNOWN; continue; }
        if ((m.buttons | m.others) & SM_FINGER) { w = PW_FINGER; continue; }
        const int x = hear_x(d, &b, f.x);
        y = b.y + b.h / 2;
        if (x < 0) { w = PW_LAYOUT; continue; }
        const uint32_t was = m.count;
        if (!IO->move(x - 1, y) || !IO->move(x, y)) { w = PW_NOX; continue; }
        int px, py, down;
        const int over = IO->where(&px, &py, &down);
        if (over != 1 || px != x || py != y || down) { w = over < 0 ? PW_NOX : down ? PW_FINGER : PW_COVERED; continue; }
        int seen = 0;
        for (const int64_t e = now() + 100 * MS; !(seen = look_mouse(&m) && m.count != was && m.x == (float)x && m.y == (float)y) && now() < e;) hold(1), IO->nap(1000);
        if (!seen) { w = PW_SLOW; continue; }
        if (m.under != comp || ((m.buttons | m.others) & SM_FINGER)) { w = PW_COVERED; continue; }
        if ((w = hear_may(d)) || (w = hear_box(d, &b2, &comp2))) continue;
        if (comp2 != comp || memcmp(&b, &b2, sizeof b)) { w = PW_LAYOUT; continue; }
        sent = x;
        break;
    }
    if (atomic_load(&g_dry)) { say("link cue: dry run: the overview of %s at %d,%d", hear_who(d), sent, y); goto over; }
    atomic_store(&g_ear, 1);
    if (!press_down(d, n, asked)) { if (atomic_load(&g_down)) let_go(0); else atomic_store(&g_ear, 0); w = PW_NOX; goto over; }
    const int64_t t0 = now();
    R_id = 0; /* it is this finger's from here on, as long as hear_may() lets it: nothing that is drawn anew meanwhile takes it off the wave */
    if (!again) atomic_fetch_add(&g_heard, 1), atomic_store(&g_heard_us, (int)((t0 - asked) / 1000));
    int64_t looked = t0, knew = t0;
    for (w = PW_OK;;) {
        const uint32_t word = __atomic_load_n(&S->finger_n, __ATOMIC_ACQUIRE);
        const int64_t t = now();
        f = fg_get(S);
        const int gone = f.n != n || !f.down;
        if (R_hgen && (w = hear_may(d))) break; /* even its last move belongs to this deck */
        /* on the list first the look: the knob may have brought another row under the pointer, and the next move would begin that one's track */
        const int first = d == HEAR_LIST ? hear_same(d, &b, comp) : PW_OK;
        /* During a torn look retain the hold, but send no seek. */
        if (f.n == n && (d == HEAR_LIST ? !first : ns_overview(S, d))) { /* its last place too */
            const int x = hear_x(d, &b, f.x);
            /* EP147 compares the new x on the widget with the old one on the wave (0x1d790ec), so it misses a step of just the wave's margin to the left: that one is made of two */
            if (x >= 0 && x != sent) { if ((x != sent - (b.x0 - b.x) || IO->move(x + 1, y)) && IO->move(x, y)) sent = x, moves++; else { w = PW_NOX; break; } }
        }
        if (gone && t - t0 >= HOLD_NS) break;
        if (d == HEAR_LIST) w = first;
        else if ((R_hgen || !(w = hear_may(d))) && !(w = hear_box(d, &b2, &comp2)) && (comp2 != comp || memcmp(&b, &b2, sizeof b))) w = PW_LAYOUT;
        if (!w) knew = t;
        else if (w == PW_UNKNOWN && t - knew < (d == HEAR_LIST ? 70 : 1000) * MS) w = PW_OK; /* a look that failed says nothing: a load holds the memory, or the mod is just writing. In the list, briefly: a stick that is pulled looks so too */
        if (w) break;
        if (!gone && !hear_alive(&v)) { w = PW_LOST; break; }
        if (__atomic_load_n(&S->pr_down, __ATOMIC_ACQUIRE) != 1) { w = PW_SLOW; break; } /* the mod took us for dead and let it go */
        if (t - looked > LOOK_NS) { looked = t; if (look_mouse(&m) && t - t0 > SEEN_NS && !(m.buttons & SM_FINGER)) { w = PW_SLOW; break; } look(); }
        hold(1), await_finger(word, 6000);
    }
    let_go(0); /* not gone out yet: g_ear stays, for turn() */
    if (IO->panel) IO->panel(); /* closes it */
    if (w == PW_SLOW && again < 3 && fg_get(S).n == n && fg_get(S).down) { again++; wait_buttons(0); goto press; } /* it is up while the finger is there: down once more */
    if (lines++ < 60) say("link cue: %s: %lld ms to the overview at %d,%d, held %lld ms, %d moves%s%s", hear_who(d), (long long)((t0 - asked) / MS), sent, y, (long long)((now() - t0) / MS), moves, w ? ": " : "", w ? PR_WHY[w] : "");
    hold(0);
    return;
over:
    hold(0);
    if (w && lines++ < 60) say("link cue: %s: not taken: %s", hear_who(d), PR_WHY[w]);
}
void pr_hear(int deck, int n)
{
    ns_deck c;
    br_ear_t e = { 0 };
    if (deck < 0 || deck > HEAR_LIST || !atomic_load(&g_alive)) return;
    if (deck == HEAR_LIST && (!br_ear || !br_ear(&e))) return;
    pthread_mutex_lock(&Q.mu);
    const ns_contact c0 = ns_landing(S);
    const int paired = __atomic_load_n(&S->touch.ready, __ATOMIC_ACQUIRE);
    /* INFO's: the finger is for the wave that was seen when it landed, on the list's picture of now */
    if (deck == HEAR_LIST ? !paired || fg_of(c0.word).n != n || ns_kind(c0.id) != NS_LIST || !ns_current(S, c0.id) || e.since > c0.at :
        paired && (fg_of(c0.word).n != n || ns_kind(c0.id) != NS_WAVE + deck || !ns_current(S, c0.id) || !(c0.word >> 30 & 1))) {
        pthread_mutex_unlock(&Q.mu);
        return;
    }
    Q.hear_id = paired ? c0.id : 0;
    Q.hear_ear = e;
    Q.hear_play = (unsigned)(c0.word >> 48) << 2 | (unsigned)(c0.word >> 29 & 3);
    Q.hear = n | 1 << 16, Q.hear_d = deck, Q.hear_four = __atomic_load_n(&S->decks, __ATOMIC_ACQUIRE), Q.hear_at = paired ? c0.at : now();
    memset(Q.hear_title, 0, sizeof Q.hear_title), Q.hear_len = -2;
    if (deck < 4 && !ns_generation(S, deck) && core_deck(deck, &c) && c.loaded == 1) memcpy(Q.hear_title, c.title, sizeof Q.hear_title), Q.hear_len = c.len_s;
    pthread_cond_signal(&Q.go);
    pthread_mutex_unlock(&Q.mu);
}
#include "mtpress.h"
#include "srcpress.h"
/* ---- a finger on what our picture shows of the stock screen itself: the list, the header. It does not go through by itself, for the stock screen may have another button there by then that the
 * DJ does not see (the knob opened LOAD under it): so it is ours, and is given on, down, along and up, once EP147 has the pointer there and its screen is still the one of the picture. Down
 * once, it is the component's that it met: the list may scroll and choose under it */
#define STOCK_NS (400 * MS)
static int waiting(ns_queue *q) { return __atomic_load_n(&q->in, __ATOMIC_ACQUIRE) != __atomic_load_n(&q->out, __ATOMIC_ACQUIRE); }
static int stock_waiting(void) { return waiting(&S->touch.stock) || waiting(&S->thumbs); }
/* the stock screen has under this finger what our picture showed. PW_UNKNOWN: it is just being changed, ask again */
static int stock_here(const ns_contact *c)
{
    char why[96];
    if (atomic_load(&g_off) || quits()) return PW_OFF;
    if (!ns_current(S, c->id)) return PW_CHANGED;
    if (ns_kind(c->id) == NS_KEYS) {
        const fg_now l = fg_of(c->word);
        if (l.y < NS_IB_KEYS_Y || !ns_u32(&S->touch.relay) || ns_win_takes(ns_u32(&S->br_win), l.y)) return PW_COVERED;
        const int r = br_key_live ? br_key_live(ns_key_page(c->id)) : BR_STOCK;
        if (r != BR_GOOD) return r == BR_NOTYET ? PW_UNKNOWN : PW_AWAY;
    } else if (ns_kind(c->id) == NS_LIST) { /* under our window. The header is not: it shows what it has */
        const fg_now l = fg_of(c->word);
        const int r = br_read && br_offers ? br_read(&B, why) : BR_STOCK;
        if (r != BR_GOOD) return r == BR_NOTYET ? PW_UNKNOWN : PW_AWAY;
        if (ns_has(c->id, NS_LIST_TAGS) || (B.view == BV_FILTER && B.f.page) || !br_offers(c->id, &B)) return PW_CHANGED;
        if (!B.box && (ns_win_takes(bw_takes(&B.win), l.y) || ns_ib_takes(__atomic_load_n(&S->br_ib, __ATOMIC_ACQUIRE), l.x, l.y))) return PW_COVERED;
    }
    return ns_current(S, c->id) ? PW_OK : PW_CHANGED;
}
static void stock_finger(const ns_contact *c)
{
    static int lines;
    const fg_now l = fg_of(c->word);
    int x = 0, y = 0, down, w;
    int64_t checked;
    mouse m;
    hold(1);
    for (;; hold(1), IO->nap(1000)) {
        if (now() - c->at >= STOCK_NS) { w = PW_SLOW; goto over; }
        if ((w = stock_here(c))) { if (w == PW_UNKNOWN) continue; goto over; }
        if (!IO->open() || !look_mouse(&m) || ((m.buttons | m.others) & SM_FINGER)) continue;
        const uint32_t was = m.count;
        if (!IO->move(l.x ? l.x - 1 : 1, l.y) || !IO->move(l.x, l.y) || IO->where(&x, &y, &down) != 1 || down || x != l.x || y != l.y) continue;
        /* what EP147 had to do before is done when it has our pointer: only then the second look says anything */
        int seen = 0;
        while (!(seen = look_mouse(&m) && m.count != was && m.x == (float)x && m.y == (float)y) && now() - c->at < STOCK_NS && ns_current(S, c->id)) hold(1), IO->nap(1000);
        if (!seen || ((m.buttons | m.others) & SM_FINGER)) continue;
        checked = now();
        if ((w = stock_here(c))) { if (w == PW_UNKNOWN) continue; goto over; }
        if (ns_kind(c->id) == NS_KEYS && now() - checked > FRESH_NS) continue;
        break;
    }
    R_id = c->id;
    atomic_store(&g_ear, 1); /* it is let go where it is, as on an overview */
    g_pressed = 0;
    if (press_down(-1, 0, checked)) {
        vigil v = { 0 };
        while (!quits() && !atomic_load(&g_off) && __atomic_load_n(&S->pr_down, __ATOMIC_ACQUIRE) == 1) {
            const uint32_t word = __atomic_load_n(&S->finger_n, __ATOMIC_ACQUIRE);
            const fg_now f = fg_get(S);
            if (f.n != l.n || !ns_live_contact(S,c->at) || !hear_alive(&v)) break;
            if (ns_kind(c->id) == NS_KEYS && waiting(&S->thumbs)) break; /* the other thumb is on the next key: this one is done */
            if ((f.x != x || f.y != y) && !IO->move(x = f.x, y = f.y)) break;
            if (!f.down) break;
            hold(1), await_finger(word, 6000);
        }
    } else w = PW_CHANGED;
    if (g_pressed) let_go(0);
    else atomic_store(&g_ear, 0);
    if (IO->panel) IO->panel();
over:
    R_id = 0;
    hold(0);
    if (w && lines++ < 60) say("a finger at %d,%d for the stock screen: not given on: %s", l.x, l.y, PR_WHY[w]);
}
/* its own thread sleeps on the mod's word, so that a finger is not found a picture later */
static void finger_look(void)
{
    static int had = -1;
    if (stock_waiting()) {
        pthread_mutex_lock(&Q.mu);
        pthread_cond_signal(&Q.go);
        pthread_mutex_unlock(&Q.mu);
    }
    const uint64_t word = ns_landing(S).word;
    const fg_now f = fg_of(word);
    if (had < 0) { had = f.n; return; } /* one that landed before our time */
    if (f.n == had) return;
    had = f.n;
    const int d = (int)(word >> 24 & 7) - 1;
    if (d == HEAR_LIST) { pr_hear(d, f.n); return; } /* it landed on INFO's wave over BROWSE */
    if (d < 0 || d > 3 || hr_mode() & HR_THROUGH || __atomic_load_n(&S->ctl_open, __ATOMIC_ACQUIRE) || S->info_open || S->whole != 1) return;
    const int small = ns_small(S->decks);
    if (small == (int)(word >> 27 & 1) && (small || S->shown[d & 1] == d)) pr_hear(d, f.n);
}
#ifndef PR_TEST
static void *fingers(void *u)
{
    (void)u;
    setpriority(PRIO_PROCESS, 0, 0);
    while (!quits()) {
        const uint32_t n = __atomic_load_n(&S->finger_n, __ATOMIC_ACQUIRE);
        finger_look();
        const struct timespec t = { 0, 200000000 };
        syscall(SYS_futex, &S->finger_n, FUTEX_WAIT, n, &t, NULL, 0);
    }
    return NULL;
}
#endif

#ifndef NS_RELEASE
/* test days: a request from a file that our own user put there; it is gone before it is done */
static void ask_file(void)
{
    char b[64] = "", w[16] = "";
    int d = 0, s = 0;
    struct stat st;
    const int fd = open(NS_ASK, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) return;
    const int ours = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_uid == geteuid() && !(st.st_mode & 022);
    const ssize_t n = ours ? read(fd, b, sizeof b - 1) : -1;
    close(fd);
    if (unlink(NS_ASK) || n <= 0) return; /* what cannot be removed would be read again and again */
    if (sscanf(b, "%15s %d %d", w, &d, &s) >= 1 && !strcmp(w, "look")) {
        struct timespec a, e;
        clock_gettime(CLOCK_THREAD_CPUTIME_ID, &a);
        look();
        clock_gettime(CLOCK_THREAD_CPUTIME_ID, &e);
        pr_deck v[4];
        pr_req r;
        pr_get(v, &r);
        say("press: look: %.2f ms of processor, gate: %s, screen: %s, popup %d", (double)(e.tv_sec - a.tv_sec) * 1e3 + (double)(e.tv_nsec - a.tv_nsec) * 1e-6, PR_WHY[gate()], PR_WHY[see()], r.popup);
        for (int i = 0; i < 4; i++)
            say("press: deck %d: known %d here %d loaded %d playing %d lock %d semi %+d up %d down %d eject: %s", i + 1, v[i].known, v[i].here, v[i].loaded, v[i].playing, v[i].locked, v[i].semi, v[i].up, v[i].down,
                v[i].known ? PR_WHY[(int)v[i].why_eject] : "not known");
    } else if (!strcmp(w, "eject")) say("press: asked by file: eject %d: %s", d, pr_eject(d - 1) ? "taken" : "not taken");
    else if (!strcmp(w, "top")) say("press: asked by file: top %d: %s", d, pr_top(d) ? "taken" : "not taken");
    else if (!strcmp(w, "key")) say("press: asked by file: key %d %+d: %s", d, s, pr_key(d - 1, s) ? "taken" : "not taken");
}
#endif
/* one turn: a request, or what has to go back, or a look. How long there is nothing to do, ns */
static int64_t turn(void)
{
    static int anew; /* pr_anew(): kept until a look has been made for it */
    if (atomic_exchange(&g_anew, 0)) anew = 1;
    if (g_left && IO->open()) let_go(1);
    pthread_mutex_lock(&Q.mu);
    const uint64_t id = Q.id;
    const int what = Q.ask, d = Q.deck, step = Q.r.step;
    Q.ask = 0;
    if (what) R_requested = Q.requested, R_track = Q.track, memcpy(R_title, Q.title, sizeof R_title), R_len = Q.len, R_st = Q.st, R_win = Q.win;
    const int64_t at = Q.at, hat = Q.hear_at;
    const int hn = what ? 0 : Q.hear, hd = Q.hear_d; /* what a finger lifted for goes first */
    if (hn) R_id = Q.hear_id, R_ear = Q.hear_ear, R_hplay = Q.hear_play, Q.hear = 0, memcpy(R_htitle, Q.hear_title, sizeof R_htitle), R_hlen = Q.hear_len, R_hfour = Q.hear_four;
    pthread_mutex_unlock(&Q.mu);
    if (hn) return R_requested = hat, atomic_store(&g_hears, (hn & 0xffff) + 1), hear(hd, hn & 0xffff, hat), R_requested = 0, R_id = 0, atomic_store(&g_hears, 0), 0;
    if (what) return work(what, d, step, id), R_requested = 0, atomic_store(&g_owes, O.rate), 0;
    if (g_left) return 50 * MS; /* and again */
    static ns_turns turns;
    ns_contact c;
    if (ns_either(&S->touch.stock, &S->thumbs, &turns, &c) == 1) {
        if (!ns_live_contact(S,c.at)) return 0;
        R_requested = c.at;
#if BR_SOURCE
        if (ns_kind(c.id)==NS_LIST && ns_has(c.id,NS_LIST_SOURCE)) {
            hold(1);
            src_press(&c);
            R_requested = 0;
            hold(0);
            return 0;
        }
#endif
        stock_finger(&c);
        R_requested = 0;
        return 0;
    }
    if (atomic_load(&mt_first)) { mt_work(); return 0; }
    if (owing() && now() >= O.linger) {
        const int left = !tidy();
        hold(0), atomic_store(&g_owes, O.rate);
        if (left && O.until > now()) return 100 * MS;
    }
    static int was;
    const int on = watching(), new = on != was;
    const int64_t to = at + LOOK_NS - now(), li = O.linger - now();
    if (at && to > 0 && !new && !(on && anew)) return !on ? 30 * MS : owing() && li > 0 && li < to ? li + MS : to;
    was = on, anew = 0;
    look(); /* at once when our screen comes; away: only the forgetting */
#ifndef NS_RELEASE
    ask_file();
#endif
    return on ? LOOK_NS : 30 * MS;
}
static void *run(void *u)
{
    (void)u;
    setpriority(PRIO_PROCESS, 0, 0); /* this thread only: the program's first one is at -10 */
    if (!IO->open()) say("press: no way to the X server yet");
    while (!quits()) {
        __atomic_store_n(&S->touch.relay, !atomic_load(&g_off) && br_read && br_offers && IO->open(), __ATOMIC_RELEASE);
        const int64_t ns = turn();
        if (ns <= 0) continue;
        struct timespec t;
        clock_gettime(CLOCK_MONOTONIC, &t);
        t.tv_nsec += ns % 1000000000LL, t.tv_sec += ns / 1000000000LL + t.tv_nsec / 1000000000L, t.tv_nsec %= 1000000000L;
        pthread_mutex_lock(&Q.mu);
        if (!Q.ask && !Q.hear && !atomic_load(&mt_first) && !stock_waiting() && !atomic_load(&g_anew)) pthread_cond_timedwait(&Q.go, &Q.mu, &t);
        pthread_mutex_unlock(&Q.mu);
    }
    hold(0);
    __atomic_store_n(&S->touch.relay, 0, __ATOMIC_RELEASE);
    atomic_store(&g_alive, 0);
    return NULL;
}
static void set_up(const pr_host *h)
{
    H0 = *h, IO = h->io ? h->io : &X_IO;
    pthread_condattr_t a;
    pthread_condattr_init(&a), pthread_condattr_setclock(&a, CLOCK_MONOTONIC);
    pthread_cond_init(&Q.go, &a);
    atomic_store(&g_alive, 1);
}
int pr_start(const pr_host *h)
{
    set_up(h);
    static const int sig[] = { SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT };
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_crash, sa.sa_flags = (int)SA_RESETHAND;
    for (unsigned i = 0; i < sizeof sig / sizeof *sig; i++) sigaction(sig[i], &sa, NULL);
    pthread_t t;
    if (pthread_create(&t, NULL, run, NULL)) { atomic_store(&g_alive, 0); return -1; }
    pthread_detach(t);
#ifndef PR_TEST
    if (!pthread_create(&t, NULL, fingers, NULL)) pthread_detach(t);
#endif
    return 0;
}
void pr_stop(void)
{
    if (!S) return;
    pthread_mutex_lock(&g_last), atomic_store(&g_off, 1), pthread_mutex_unlock(&g_last); /* no new press; one that is under way lets go */
    pthread_mutex_lock(&Q.mu), pthread_cond_signal(&Q.go), pthread_mutex_unlock(&Q.mu);
    for (int i = 0; i < 120 && (atomic_load(&g_down) || g_left); i++) usleep(5000);
    hang_up(); /* a button that is still down: the deck program or the X server stands, a press can last 1.5 s then, and we may not */
    __atomic_store_n(&S->pr_hold, 0, __ATOMIC_RELEASE);
}
#endif
