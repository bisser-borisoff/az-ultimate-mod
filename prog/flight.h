/* SPDX-License-Identifier: GPL-3.0-only
 * The flight recorder: for every picture when its steps ended, what the decks said and where the waves were put. The long recording is off by default; bit 4096
 * of /dev/shm/next-screen.opt (4127 = all the usual parts and this) turns it on, taking it away ends it and writes FL_FILE. While
 * it runs it is one copy of 288 bytes a picture into memory, no file, no lock, no wait; at the end a thread of its own writes it out in small
 * pieces. The last 20 minutes are kept: 20.5 MB. tests/fly_judge.py reads it.
 * Independently keep 256 visible pictures (72 KiB). Write this short ring
 * only during a drain, to a different file on tmpfs, without a new thread. */
#ifndef NS_FLIGHT_H
#define NS_FLIGHT_H
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>
#include "view.h"
#define FL_FILE "/dev/shm/next-screen.fly"
#define FL_STALL_FILE "/dev/shm/next-screen.stutter.fly"
#define FL_RECENT 256
#define FL_OPT 4096
#define FL_CAP 71200 /* 20 minutes */
enum { FL_CAME, FL_WOKE, FL_SWAP, FL_SWAPPED, FL_TRACKS, FL_VIEW, FL_DRAWN, FL_SENT, FL_STEPS }; /* the loop came round, woke, called the swap, had it done, took tracks, worked the picture out, drew it, sent it */
enum { FL_ON = 1, FL_LOADED = 2, FL_PLAYS = 4, FL_MOVES = 8, FL_HAND = 16, FL_HELD = 32, FL_LOOP = 64, FL_WRAP = 128 };
typedef struct {
    double pos_s; int64_t pos_ns;  /* the deck's report the picture was made from */
    double k;                      /* columns (1/150 s) a pixel */
    float bpm, own;                /* the deck's tempo, the grid's */
    float est;                     /* the smooth place less pos_s, s */
    int32_t x0;                    /* the track's pixel at the playhead */
    float lp_in, lp_out;           /* the loop, s */
    float slow;                    /* the error watched slowly, px */
    uint8_t part, deck, how, why;  /* den-ths of a pixel beyond x0; which deck; FL_ON..; FW_* (view.h) */
} fl_lane;
typedef struct {
    int64_t vt;                    /* the panel's stamp the picture is counted from */
    double period;
    int32_t at[FL_STEPS];          /* ns after vt */
    uint32_t n;                    /* the picture's number since the program began */
    uint8_t frames, told, zoom, lanes, panel, late_word, opt, direct; /* told: 1 the panel's own stamp, 0 counted; direct: a bit a lane, its place was read in the deck program's memory */
    /* Formerly padding. Time from FL_SWAP to EGL entry, drawing thread CPU
     * from swap return to send, wall time inside glClear. Saturate at max. */
    uint16_t egl_catch;           /* low 15 bits in 2 us, top bit pc_late took the turn */
    uint8_t cpu_50us, clear_250us;
    fl_lane l[4];                  /* from the top */
} fl_rec;
typedef struct { char magic[8]; uint32_t head, rec, cap, count; int32_t lag_ms, zooms; int64_t ahead_ns, frame_ns; uint8_t num[8], den[8]; } fl_head;
_Static_assert(sizeof(fl_lane) == 56 && sizeof(fl_rec) == 64 + 4 * 56 && sizeof(fl_head) == 64, "the judge reads these");
static struct { fl_rec *r; uint32_t n; int lag; } FL;
static fl_rec fl_recent[FL_RECENT];
static uint32_t fl_count;
static _Atomic int fl_writes, fl_lost; /* a recording is on its way to the file; it could not be written */
typedef struct { fl_rec *r; uint32_t n; int lag, slowly; char path[96]; } fl_job;
static int fl_all(int fd, const void *p, size_t n)
{
    for (const char *c = p; n;) {
        const ssize_t k = write(fd, c, n);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) return -1;
        c += k, n -= (size_t)k;
    }
    return 0;
}
static int fl_write_ring(const fl_job *j, uint32_t cap)
{
    char tmp[104];
    const uint32_t count = j->n < cap ? j->n : cap, from = j->n < cap ? 0 : j->n % cap;
    fl_head h = { "NSFLY1\n", sizeof h, sizeof(fl_rec), cap, count, j->lag, NS_ZOOMS, VIEW_AHEAD_NS, 16880000LL, { 0 }, { 0 } };
    memcpy(h.num, NS_ZOOM_NUM, sizeof NS_ZOOM_NUM), memcpy(h.den, NS_ZOOM_DEN, sizeof NS_ZOOM_DEN);
    snprintf(tmp, sizeof tmp, "%s.new", j->path);
    unlink(tmp);
    const int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644);
    int bad = fd < 0 || fl_all(fd, &h, sizeof h);
    for (uint32_t i = 0; i < count && !bad;) { /* the oldest first */
        const uint32_t at = (from + i) % cap;
        uint32_t m = count - i < 256 ? count - i : 256;
        if (m > cap - at) m = cap - at;
        bad = fl_all(fd, j->r + at, m * sizeof(fl_rec)), i += m;
        if (j->slowly) nanosleep(&(struct timespec){ 0, 2000000 }, NULL); /* the memory is the waves' too */
    }
    if (fd >= 0) bad |= close(fd) != 0;
    if (bad || rename(tmp, j->path)) { unlink(tmp); return -1; }
    return 0;
}
static int fl_write(const fl_job *j) { return fl_write_ring(j, FL_CAP); }
static int fl_dump(void)
{
    const fl_job j = { fl_recent, fl_count, FL.lag, 0, FL_STALL_FILE };
    return fl_write_ring(&j, FL_RECENT);
}
static void *fl_run(void *a)
{
    fl_job *j = a;
    setpriority(PRIO_PROCESS, 0, 10); /* this thread alone */
    if (fl_write(j)) atomic_store(&fl_lost, 1);
    munmap(j->r, sizeof(fl_rec) * FL_CAP), free(j);
    atomic_store(&fl_writes, 0);
    return NULL;
}
/* by the drawing thread, twice a second; 1: it began now, 2: it ended now and is being written, -1: no memory (tried again at the next change),
 * -2: the last one could not be written */
static inline int fl_opt(int on)
{
    static int refused;
    if (atomic_exchange(&fl_lost, 0)) return -2;
    if (!on) refused = 0;
    if (on && !FL.r && !refused && !atomic_load(&fl_writes)) {
        void *m = mmap(NULL, sizeof(fl_rec) * FL_CAP, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); /* each page is taken when it is first written to: one in 14 pictures */
        if (m == MAP_FAILED) { refused = 1; return -1; }
        FL.r = m, FL.n = 0;
        return 1;
    }
    if (on || !FL.r) return 0;
    fl_job *j = calloc(1, sizeof *j);
    pthread_t t;
    if (j) *j = (fl_job){ FL.r, FL.n, FL.lag, 1, FL_FILE };
    atomic_store(&fl_writes, 1);
    if (!j || pthread_create(&t, NULL, fl_run, j)) munmap(FL.r, sizeof(fl_rec) * FL_CAP), free(j), atomic_store(&fl_writes, 0);
    else pthread_detach(t);
    FL.r = NULL;
    return 2;
}
/* the program ends or starts itself anew: at once. 0: nothing to write, 1: written, -1: not */
static int fl_end(void)
{
    if (!FL.r) {
        for (int i = 0; i < 500 && atomic_load(&fl_writes); i++) nanosleep(&(struct timespec){ 0, 10000000 }, NULL);
        return 0;
    }
    const fl_job j = { FL.r, FL.n, FL.lag, 0, FL_FILE };
    const int bad = fl_write(&j);
    munmap(FL.r, sizeof(fl_rec) * FL_CAP), FL.r = NULL;
    return bad ? -1 : 1;
}
static inline fl_rec *fl_next(void) { return FL.r ? &FL.r[FL.n % FL_CAP] : NULL; }
static inline void fl_times(fl_rec *r, int caught, int64_t egl, int64_t cpu, int64_t clear)
{
    r->egl_catch = (caught ? 0x8000 : 0) | (egl < 0 || egl >= 65534000 ? 0x7fff : (uint16_t)(egl / 2000));
    r->cpu_50us = cpu < 0 || cpu >= 12750000 ? UINT8_MAX : (uint8_t)(cpu / 50000);
    r->clear_250us = clear < 0 || clear >= 63750000 ? UINT8_MAX : (uint8_t)(clear / 250000);
}
static inline void fl_keep(void)
{
    fl_rec *r = fl_next();
    if (r) *r = fl_recent[fl_count % FL_RECENT], FL.n++;
    fl_count++;
}
static void fl_lanes(fl_rec *r, const ns_shared *s, const ns_lane *L, const scene *sc)
{
    memset(r->l, 0, sizeof r->l), r->direct = 0;
    FL.lag = s->lag_ms;
    r->zoom = (uint8_t)s->zoom, r->lanes = (uint8_t)GE->lanes, r->panel = (uint8_t)s->panel;
    for (int i = 0; i < GE->lanes; i++) {
        const sc_lane *q = &sc->l[i];
        const ns_lane *a = &L[q->deck];
        const ns_deck *d = &a->d;
        fl_lane *o = &r->l[i];
        *o = (fl_lane){ d->pos_s, d->pos_ns, a->k, (float)d->bpm, a->t ? (float)a->own : 0, (float)(a->c.est - d->pos_s), q->x0, (float)(d->lp_in_ms * 1e-3), (float)(d->lp_out_ms * 1e-3), (float)a->lk.slow,
            (uint8_t)a->lk.part, (uint8_t)q->deck, 0, (uint8_t)a->why };
#ifndef NS_OLD /* tests/flysim.c with the files of 0.10.0 */
        r->direct |= (uint8_t)(a->direct << i);
#endif
        o->how = (uint8_t)((q->on ? FL_ON : 0) | (q->loaded ? FL_LOADED : 0) | (d->playing == 1 ? FL_PLAYS : 0) | (q->playing ? FL_MOVES : 0) | (a->hand ? FL_HAND : 0) | (a->held ? FL_HELD : 0) | (d->lp_ok && d->lp_active ? FL_LOOP : 0) | (a->wrap ? FL_WRAP : 0));
    }
}
#endif
