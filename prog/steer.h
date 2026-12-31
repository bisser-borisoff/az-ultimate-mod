/* steer.h: the drawing thread must not stand in a queue while another core is free.
 * While the deck loads a track its own real-time threads take whole cores for tens of milliseconds, and the kernel (4.4) leaves a waiting
 * thread where it stands. Measured on b.sr's deck (2026-12-26, docs/log.md): a slow picture was 4 ms of work and 14 ms of queue; a wider mask alone changed
 * nothing. So a thread of ours looks, and puts the drawing thread, or the graphics driver's that hands the pictures to the chip, on another core when it is
 * ready to run and does not run.
 * The drawing thread lives on core 5 (the fast one, where the deck program's painting and lamp threads come only with the 60 FPS extras; measured 2026-12-27:
 * 18.1 % of a core for the whole program with it pinned there against 22.2 %, and evener pictures). It is pinned there, not merely allowed: 4.4 has no
 * preference that holds, a thread with a wide mask wanders to where it was woken. When it has to wait there it is put on another core and left free on all
 * of them, moved as before (core 5 first); after a while it is pinned there again, and the while doubles (up to 4 s) as long as each return is thrown out at
 * once. While it is at home the driver's thread stays on 0-3: it runs while the drawing thread does, on one core they would stand in each other's way; while
 * it is out, the driver's is free too. With the painting on core 5 alone, or a machine without it, or one that refuses: no home, looks and moves only.
 * The looking costs nothing while there is no picture: the thread sleeps on a timer that the drawing thread sets 2.5 ms ahead as a picture begins (1 ms after
 * trouble) and 2 ms ahead as it ends (for the driver's thread). A picture in time pulls the timer away before it rings, or is looked at once. The drawing
 * thread notes how long it and the driver's had run, so the first ring can judge: a thread stuck from the start is found at 2.5 ms and moved at 3, if it has not run in that half millisecond (the old way: 2 to 4).
 * While a picture lasts the looks go on every 2 ms, every 1 ms for 300 ms after a move; after a picture one look more comes 3 ms after the next one is due,
 * for a drawing thread that was woken and never got to run. Before (.opt bit 16384 brings it back): 500 to 1000 looks a second, 7 % of a core.
 * Nobody's priority changes, no thread but our own is touched, and core 4, the audio's, is never used. */
#ifndef STEER_H
#define STEER_H
#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#ifdef __linux__
#include <sys/timerfd.h> /* else the test harness brings its own */
#endif
#include <time.h>
#include <unistd.h>
#ifndef ST_CORES
#define ST_CORES 0x2f /* 0-3 and 5 */
#define ST_FIRST 5
#endif
#define ST_ALARM 2500000LL    /* ns from a picture's beginning to the first look at it */
#define ST_STEP 2000000LL     /* between looks while it lasts */
#define ST_QUICK 1000000LL    /* both, after trouble */
#define ST_SURE 500000LL      /* a thread found waiting is moved if it still waits so much later: one only just woken is not */
#define ST_TAIL 2000000LL     /* from its end to the look at the driver's thread */
#define ST_TROUBLE 300000000LL /* quick so long after the last move */
#define ST_HOLD 100000000LL   /* off core 5 at least so long, doubled while it is thrown out again within a second */
#define ST_HOLD_MAX 4000000000LL
static _Atomic int st_on = 1, st_old, st_busy, st_stop;
static _Atomic int st_moves, st_leaves, st_looks, st_drv, st_tid; /* counted for the log; the driver's thread; ours */
static _Atomic int64_t st_due, st_stamp, st_base[2], st_quick;    /* told by the drawing thread: when the next picture is due; when it noted how long the two had run */
static int st_draw, st_deck, st_fd = -1; /* the drawing thread; the deck program's process; the timer */
static pthread_t st_thread;
static int st_running;
static int64_t st_now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000LL + t.tv_nsec; }
static int64_t st_ran(int tid) /* how long it has run so far, exact also while it runs; -1 not known */
{
    struct timespec t;
    return clock_gettime((clockid_t)((~(unsigned)tid << 3) | 6u), &t) ? -1 : t.tv_sec * 1000000000LL + t.tv_nsec; /* the kernel's own clock of one thread */
}
/* the core in whose queue it stands (or runs), from a line of /proc/.../stat; -1: it sleeps, or the line is no such line */
static int st_core(const char *b)
{
    const char *s = strrchr(b, ')');
    if (!s || s[1] != ' ' || s[2] != 'R') return -1;
    s += 2;
    for (int i = 3; i < 39; i++) if (!(s = strchr(s + 1, ' '))) return -1; /* field 39 */
    return s[1] >= '0' && s[1] <= '9' ? atoi(s + 1) : -1;
}
static int st_small(const char *p, char *b, int n) /* a small file of /proc, whole */
{
    const int f = open(p, O_RDONLY | O_CLOEXEC);
    if (f < 0) return -1;
    const ssize_t k = read(f, b, (size_t)n - 1);
    close(f);
    b[k > 0 ? k : 0] = 0;
    return k > 0 ? 0 : -1;
}
static int st_stat(int tid) /* its line in /proc, kept open: a fifth of the price of opening it each time, and it never becomes another thread's */
{
    char p[48];
    snprintf(p, sizeof p, "/proc/self/task/%d/stat", tid);
    return open(p, O_RDONLY | O_CLOEXEC);
}
/* is it the driver's thread, and one of this program? A number is given to another thread once its own is gone */
static int st_is_driver(int tid)
{
    char p[48], c[32];
    snprintf(p, sizeof p, "/proc/self/task/%d/comm", tid);
    return !st_small(p, c, sizeof c) && !strncmp(c, "mali-cmar", 9);
}
static int st_driver(void)
{
    DIR *d = opendir("/proc/self/task");
    int r = 0;
    for (struct dirent *e; d && !r && (e = readdir(d));) if (e->d_name[0] != '.' && st_is_driver(atoi(e->d_name))) r = atoi(e->d_name);
    if (d) closedir(d);
    return r;
}
static void st_mask(cpu_set_t *m, unsigned bits) { CPU_ZERO(m); for (int i = 0; i < 32; i++) if (bits >> i & 1) CPU_SET(i, m); }
/* the 60 FPS extras keep the deck program's painting on core 5 alone: then it is not for us */
static unsigned st_cores(void)
{
    cpu_set_t m;
    const int own = st_deck > 0 && !sched_getaffinity(st_deck, sizeof m, &m) && CPU_COUNT(&m) == 1 && CPU_ISSET(ST_FIRST, &m);
    return own ? ST_CORES & ~(1u << ST_FIRST) : ST_CORES;
}
static void st_ring(int64_t at) /* the thread wakes at this time, whatever was set before; 1: at once */
{
    const struct itimerspec i = { { 0, 0 }, { (time_t)(at / 1000000000LL), (long)(at % 1000000000LL) } };
    timerfd_settime(st_fd, TFD_TIMER_ABSTIME, &i, NULL);
}
static int st_armed(void) { return st_fd >= 0 && atomic_load_explicit(&st_on, memory_order_relaxed) && !atomic_load_explicit(&st_old, memory_order_relaxed); }
static void st_note(int64_t after, int64_t quick)
{
    const int64_t n = st_now();
    const int d = atomic_load_explicit(&st_drv, memory_order_relaxed);
    atomic_store(&st_base[0], st_ran(st_draw)), atomic_store(&st_base[1], d ? st_ran(d) : -1), atomic_store(&st_stamp, n);
    st_ring(n + (n < atomic_load_explicit(&st_quick, memory_order_relaxed) ? quick : after));
}
static void st_begin(void) /* by the drawing thread: a picture begins */
{
    atomic_store(&st_busy, 1);
    if (st_armed()) st_note(ST_ALARM, ST_QUICK);
}
static void st_end(int64_t due) /* it is sent; the next one is due then */
{
    atomic_store(&st_due, due), atomic_store(&st_busy, 0);
    if (st_armed()) st_note(ST_TAIL, ST_QUICK);
}
static void st_set(int on, int old)
{
    if (on == atomic_load(&st_on) && old == atomic_load(&st_old)) return;
    atomic_store(&st_on, on), atomic_store(&st_old, old);
    if (st_fd >= 0) st_ring(1);
}

/* ---- the thread ---- */
typedef struct {
    unsigned cores;               /* what may be used now */
    int drv, fd[2];               /* the driver's thread; the two's lines in /proc */
    int nohome, away, lent;       /* core 5 refused us; the drawing thread was thrown off it; the driver's was let out of 0-3 */
    int64_t ran[2], when[2];      /* the last look at each */
    int64_t sus[2];               /* how long it had run when it was found waiting; -1: it was not */
    int64_t checked, left, back, hold;
    int on, old;                  /* what the threads were last told for */
} st_state;
static int st_home(const st_state *s) { return s->cores >> ST_FIRST & 1 && !s->nohome && s->on && !s->old; }
static int st_put(int tid, unsigned bits) { cpu_set_t m; st_mask(&m, bits); return sched_setaffinity(tid, sizeof m, &m); }
static void st_put_drv(st_state *s, unsigned bits)
{
    if (s->drv && !st_is_driver(s->drv)) s->drv = 0; /* gone, its number maybe another's: looked for again in a while */
    if (s->drv) st_put(s->drv, bits);
}
/* where each of the two belongs while nothing is wrong */
static void st_settle(st_state *s)
{
    const unsigned others = s->cores & ~(1u << ST_FIRST), steered = s->on ? s->cores : others;
    const int home = st_home(s);
    if (home && !s->away && st_put(st_draw, 1u << ST_FIRST)) s->nohome = 1;
    if (!st_home(s)) s->away = 0, st_put(st_draw, steered);
    else if (s->away) st_put(st_draw, s->cores);
    st_put_drv(s, st_home(s) && !s->away ? others : steered), s->lent = 0;
}
static void st_check(st_state *s, int64_t now) /* every second: the deck program's cores, the driver's thread */
{
    s->checked = now, s->nohome = 0;
    s->cores = s->on ? st_cores() : ST_CORES & ~(1u << ST_FIRST);
    if (!s->drv || !st_is_driver(s->drv)) {
        s->drv = st_driver(), s->when[1] = 0;
        if (s->fd[1] >= 0) close(s->fd[1]);
        s->fd[1] = s->drv ? st_stat(s->drv) : -1;
    }
    atomic_store(&st_drv, s->drv);
    st_settle(s);
}
/* one look at one of the two: 0, nothing to watch; 1, keep looking; 2, it seems to wait, look again soon. It is moved if it stands in a queue at two looks */
static int st_look(st_state *s, int i, int64_t now)
{
    const int tid = i ? s->drv : st_draw;
    if (!tid) return 0;
    const int64_t stamp = atomic_load(&st_stamp);
    if (stamp > s->when[i]) s->when[i] = stamp, s->ran[i] = atomic_load(&st_base[i]), s->sus[i] = -1; /* the drawing thread's own note is newer than our last look */
    const int64_t over = now - s->when[i];
    if (over < ST_SURE - 100000) return 1; /* too short to tell anything */
    const int64_t was = s->when[i] ? s->ran[i] : -1, r = st_ran(tid), sus = s->sus[i];
    s->sus[i] = -1;
    s->ran[i] = r, s->when[i] = now;
    if (r < 0) { if (i) s->drv = 0, atomic_store(&st_drv, 0); return 0; } /* it ended */
    if (was < 0) return 1;
    if (r - was > (over < ST_STEP ? over : ST_STEP) / 8) return st_ran(tid) != r; /* it has run; does it still */
    char b[512];
    const ssize_t k = pread(s->fd[i], b, sizeof b - 1, 0);
    b[k > 0 ? k : 0] = 0;
    const int at = st_core(b);
    if (at < 0) return 0;            /* it sleeps: the chip's turn, or the panel's */
    if (st_ran(tid) != r) return 1;  /* it stands in no queue, it has just begun to run */
    if (sus < 0 || r - sus > 20000) { s->sus[i] = r; return 2; }
    const int me = sched_getcpu(), home = st_home(s);
    int to = me;
    if (home && !s->away) { if (i && (me == at || me < 0 || !(s->cores >> me & 1))) to = ST_FIRST; } /* at home it stands on core 5, the driver's thread on 0-3 */
    else if (s->cores >> ST_FIRST & 1 && at != ST_FIRST) to = ST_FIRST; /* core 5 first, as measured on the deck */
    if (to < 0 || to > 31 || to == at || !(s->cores >> to & 1) || (i && !st_is_driver(tid))) return 1;
    if (st_put(tid, 1u << to)) { /* there is no such core, or it is off: not asked for again until the next look at them */
        s->cores &= ~(1u << to);
        return 1;
    }
    atomic_fetch_add(&st_moves, 1);
    atomic_store(&st_quick, now + ST_TROUBLE);
    s->ran[i] = st_ran(tid), s->when[i] = now;
    const unsigned others = s->cores & ~(1u << ST_FIRST);
    /* free to go on; it stays until the kernel, or we, move it */
    if (i) st_put(tid, home && !s->away ? others | 1u << to : s->cores), s->lent = home && !s->away;
    else if (!home) st_put(tid, s->cores);
    else if (to == ST_FIRST && now - s->left > s->hold) s->away = 0, s->back = now; /* it stays there: home */
    else {
        st_put(tid, s->cores);
        if (!s->away) {
            s->away = 1;
            s->hold = now - s->back < 1000000000LL && s->hold ? (s->hold * 2 < ST_HOLD_MAX ? s->hold * 2 : ST_HOLD_MAX) : ST_HOLD;
            s->left = now, atomic_fetch_add(&st_leaves, 1);
            st_put_drv(s, s->cores), s->lent = 0; /* while it is out, both go where there is room */
        }
    }
    return 1;
}
/* the way it was until 0.11.3, for a comparison on the deck: a look every 2 ms, every 1 ms for 5 s after a move, core 5 first, no home */
static void st_old_way(st_state *s, unsigned *fast)
{
    const struct timespec z = { 0, *fast ? 1000000 : 2000000 };
    nanosleep(&z, NULL);
    if (*fast) --*fast;
    if (!s->on) return;
    int64_t ran[2];
    for (int i = 0; i < 2; i++) {
        const int tid = i ? s->drv : st_draw;
        ran[i] = s->ran[i];
        if (!tid || (!i && !atomic_load_explicit(&st_busy, memory_order_relaxed))) { s->ran[i] = -1; continue; }
        const int64_t r = s->ran[i] = st_ran(tid);
        if (r < 0 && i) s->drv = 0;
        if (r < 0 || ran[i] < 0 || r - ran[i] > (*fast ? 120000 : 250000)) continue;
        char b[512];
        const ssize_t k = pread(s->fd[i], b, sizeof b - 1, 0);
        b[k > 0 ? k : 0] = 0;
        const int at = st_core(b);
        if (at < 0) continue;
        const int to = s->cores >> ST_FIRST & 1 && at != ST_FIRST ? ST_FIRST : sched_getcpu();
        if (to < 0 || to > 31 || to == at || !(s->cores >> to & 1) || (i && !st_is_driver(tid))) continue;
        if (st_put(tid, 1u << to)) { s->cores &= ~(1u << to); continue; }
        atomic_fetch_add(&st_moves, 1);
        st_put(tid, s->cores);
        s->ran[i] = -1, *fast = 5000;
        break;
    }
}
static void *st_run(void *a)
{
    (void)a;
    st_state s = { .fd = { st_stat(st_draw), -1 }, .on = -1, .sus = { -1, -1 } };
    unsigned fast = 0;
    atomic_store(&st_tid, (int)syscall(SYS_gettid));
    st_put(0, ST_CORES); /* born with the drawing thread's mask */
    while (!atomic_load_explicit(&st_stop, memory_order_relaxed)) {
        const int on = atomic_load(&st_on), old = atomic_load(&st_old);
        const int64_t now = st_now();
        if (on != s.on || old != s.old) {
            s.on = on, s.old = old, s.away = 0, s.hold = s.left = s.back = 0, s.when[0] = s.when[1] = 0, s.ran[0] = s.ran[1] = -1;
            st_check(&s, now), st_put(0, s.cores);
        } else if (now - s.checked > 1000000000LL) {
            const unsigned was = s.cores;
            st_check(&s, now);
            if (was != s.cores) st_put(0, s.cores);
        }
        if (old) { st_old_way(&s, &fast), atomic_fetch_add(&st_looks, 1); continue; }
        if (on) {
            const int busy = atomic_load(&st_busy);
            const int a0 = st_look(&s, 0, now), a1 = st_look(&s, 1, now), more = a0 || a1;
            const int64_t due = atomic_load(&st_due) + ST_ALARM;
            if (a0 == 2 || a1 == 2) st_ring(now + ST_SURE);
            else if (busy || more) st_ring(now + (now < atomic_load(&st_quick) ? ST_QUICK : ST_STEP));
            else {
                if (s.away && st_home(&s) && now - s.left > s.hold) s.away = 0, s.back = now, st_settle(&s); /* home again: between two pictures */
                else if (s.lent) st_put_drv(&s, st_home(&s) && !s.away ? s.cores & ~(1u << ST_FIRST) : s.cores), s.lent = 0;
                if (due > now) st_ring(due); /* woken for the next picture, it may stand in a queue before it can say so */
            }
        }
        uint64_t n;
        if (read(st_fd, &n, sizeof n) == sizeof n) atomic_fetch_add(&st_looks, 1);
    }
    st_put(st_draw, s.cores), st_put_drv(&s, s.cores); /* as it was before there was any steering */
    for (int i = 0; i < 2; i++) if (s.fd[i] >= 0) close(s.fd[i]);
    return NULL;
}
static int st_start(int deck) /* by the drawing thread itself */
{
    st_draw = (int)syscall(SYS_gettid), st_deck = deck;
    if (st_fd < 0) st_fd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC);
    atomic_store(&st_stop, 0);
    if (st_fd < 0 || pthread_create(&st_thread, NULL, st_run, NULL)) return -1;
    st_running = 1;
    return 0;
}
static void st_finish(void) /* the thread ends and both are free again: before another program is started in our place, which would be born on core 5 alone */
{
    if (!st_running) return;
    atomic_store(&st_stop, 1), st_ring(1);
    pthread_join(st_thread, NULL);
    st_running = 0;
}
#endif
