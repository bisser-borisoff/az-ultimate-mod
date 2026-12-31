/* SPDX-License-Identifier: GPL-3.0-only
 * See tabscan.h. */
#include "tabscan.h"

#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define TAB_BOUNDS   0x20      /* int32 x, y, w, h */
#define TAB_FLAGS    0xc0      /* u32; bit 1 = visible */
#define TAB_LEN      0xd0
#define TAB_W_OPEN   584
#define TAB_H        400
#define BJ_LEN       0x80
#define BJ_ONE       0x08      /* u64 == 0x100000001 */
#define BJ_SIZE      0x40      /* u32 = (den << 16) | num */
#define BJ_ID        0x70      /* u64: low byte = deck id, the rest = BJ_TAG */
#define BJ_REFS      0x100000001ull
#define BJ_TAG       0x801514425307a2ull
#define OA_LEN       0x50
#define OA_DECK      0x24      /* u32 deck 0..3 */
#define OA_ON        0x48      /* u8 the channel is on air (OnAirManager) */
#define OA_INPUT     0x49      /* u8 the channel plays the deck (not LINE / PHONO / MIC) */
#define OA_PLATE     0x4a      /* u8 = both: what the plate is drawn from (IDeckOnAirStateGettable) */
#define LP_LEN       0x220     /* the Loop object up to its slip flag */
#define LP_DIDS      0x68      /* u64 -> the deck's DeckInputDeviceState; its control block (a BEAT JUMP block) is 0x10 before */
#define LP_SELF      0x70      /* u64 == the object's own address + 8 (a stale copy of the object fails it) */
#define LP_ACTIVE    0x90      /* u64 1 while a loop runs */
#define LP_IN_SMP    0x150     /* s64 in point, samples at 44.1 kHz */
#define LP_IN_US     0x178     /* s64 in point, microseconds (INT64_MAX = unset) */
#define LP_OUT_SMP   0x1a8     /* s64 out point, samples */
#define LP_LEN_SMP   0x1e0     /* s64 out - in, samples */
#define LP_OUT_US    0x1d0     /* s64 out point, microseconds */
#define LP_SIZE      0x1e8     /* u32 (den << 16) | num; 0x10000 = no musical size */
#define LP_SLIP      0x208     /* u64 1 while a SLIP LOOP pad is held */
#define LP_STRIDE    0x280     /* the four sit in one array, deck 0 first */

#define TR_LEN       0xb8
#define TR_DECK      0x40      /* u64 deck 0..3 */
#define TR_RATE      0x48      /* u64 44100 */
#define TR_RANGE     0xb4      /* u32 0 = 6 %, 1 = 10 %, 2 = 16 %, 3 = WIDE (a second set of these objects holds 4: not in use) */

#define TE_LEN       0xb8      /* gui::TempoState with the 0x10 of its shared block before it */
#define TE_ID        0x08      /* u64: its number, the last byte the deck */
#define TE_ID0       0xbdca16bfcc73b700ull
#define TE_RANGE     0xa0      /* u32 as TR_RANGE */
#define TE_SLIDER    0xa4      /* f32 the fader */

static int read_obj(us_read_fn rd, void *ctx, uintptr_t a, void *buf, size_t n)
{
    if (!a || a > UINTPTR_MAX - n) return -1;
    return rd(ctx, a, buf, n);
}

static uint64_t u64_at(const unsigned char *b, size_t off) { uint64_t v; memcpy(&v, b + off, 8); return v; }
static uint32_t u32_at(const unsigned char *b, size_t off) { uint32_t v; memcpy(&v, b + off, 4); return v; }

/* Zeroes a buffer in a way the compiler cannot drop (a volatile byte loop: explicit_bzero is not in every libc of the
 * deck toolchain). The buffers below hold a copy of an object with its vtable word; left on the stack, a later walk over
 * a stack range would see that copy as a second widget or block. */
static void wipe(void *p, size_t n)
{
    volatile unsigned char *v = p;
    while (n--) *v++ = 0;
}

static int tab_verdict(const unsigned char *b)
{
    if (u64_at(b, 0) != FW_TAB_VT) return -1;
    int32_t x = (int32_t)u32_at(b, TAB_BOUNDS), y = (int32_t)u32_at(b, TAB_BOUNDS + 4);
    int32_t w = (int32_t)u32_at(b, TAB_BOUNDS + 8), h = (int32_t)u32_at(b, TAB_BOUNDS + 12);
    int vis = (u32_at(b, TAB_FLAGS) & 2) != 0;
    if (x != 0 || y != 0 || h != TAB_H) return -1;
    if (w == TAB_W_OPEN && vis) return 1;
    if (w == 0 && !vis) return 0;
    return -1;
}

/* 1 expanded, 0 collapsed, -1 not a valid widget at a */
static int check_tab(us_read_fn rd, void *ctx, uintptr_t a)
{
    unsigned char b[TAB_LEN];
    int r = -1;
    if (read_obj(rd, ctx, a, b, sizeof b) == 0) r = tab_verdict(b);
    wipe(b, sizeof b);
    return r;
}

/* the jump size is one of 1/2, 1, 2, 4, 8, 16, 32, 64 */
static int size_ok(uint32_t v)
{
    uint32_t num = v & 0xffff, den = v >> 16;
    if (den == 2) return num == 1;
    return den == 1 && num >= 1 && num <= 64 && (num & (num - 1)) == 0;
}

static int bj_verdict(const unsigned char *b, int *num, int *den)
{
    if (u64_at(b, 0) != FW_BJ_VT) return -1;
    if (u64_at(b, BJ_ONE) != BJ_REFS) return -1;
    uint64_t tag = u64_at(b, BJ_ID);
    if ((tag >> 8) != BJ_TAG || (tag & 0xff) > 3) return -1;
    uint32_t v = u32_at(b, BJ_SIZE);
    if (!size_ok(v)) return -1;
    if (num) *num = (int)(v & 0xffff);
    if (den) *den = (int)(v >> 16);
    return (int)(tag & 0xff);
}

/* a valid block at a: its deck id 0..3, else -1; num/den get the size when not NULL */
static int check_bj(us_read_fn rd, void *ctx, uintptr_t a, int *num, int *den)
{
    unsigned char b[BJ_LEN];
    int r = -1;
    if (read_obj(rd, ctx, a, b, sizeof b) == 0) r = bj_verdict(b, num, den);
    wipe(b, sizeof b);
    return r;
}

/* a valid ON AIR state at a: its deck 0..3, else -1; *on gets the plate's flag when not NULL. The flag must agree with
 * its two causes (the program computes it from them), so a stale or foreign object does not read as a value. */
static int oa_verdict(const unsigned char *b, int *on)
{
    if (u64_at(b, 0) != FW_OA_VT || u64_at(b, 0x08) != FW_OA_VT2 || u64_at(b, 0x10) != FW_OA_VT3) return -1;
    uint32_t id = u32_at(b, OA_DECK);
    if (id > 3) return -1;
    if (b[OA_ON] > 1 || b[OA_INPUT] > 1 || b[OA_PLATE] != (b[OA_ON] & b[OA_INPUT])) return -1;
    if (on) *on = b[OA_PLATE];
    return (int)id;
}
static int check_oa(us_read_fn rd, void *ctx, uintptr_t a, int *on)
{
    unsigned char b[OA_LEN];
    int r = -1;
    if (read_obj(rd, ctx, a, b, sizeof b) == 0) r = oa_verdict(b, on);
    wipe(b, sizeof b);
    return r;
}

static int check_tr(us_read_fn rd, void *ctx, uintptr_t a, int *range)
{
    static const int PCT[4] = { 6, 10, 16, 100 };
    unsigned char b[TR_LEN];
    int r = -1;
    if (read_obj(rd, ctx, a, b, sizeof b) == 0 && u64_at(b, 0) == FW_TEMPO_VT && u64_at(b, 0x10) == FW_TEMPO_VT2 && u64_at(b, TR_DECK) <= 3 && u64_at(b, TR_RATE) == 44100 && u32_at(b, TR_RANGE) <= 3) {
        r = (int)u64_at(b, TR_DECK);
        if (range) *range = PCT[u32_at(b, TR_RANGE)];
    }
    wipe(b, sizeof b);
    return r;
}
int ts_tempo(us_read_fn rd, void *ctx, uintptr_t obj, int deck)
{
    static const int PCT[4] = { 6, 10, 16, 100 };
    unsigned char b[TE_LEN];
    float at;
    if (deck < 0 || deck > 3 || obj < 0x10010 || read_obj(rd, ctx, obj - 0x10, b, sizeof b) != 0) return -1;
    memcpy(&at, b + 0x10 + TE_SLIDER, 4);
    return u64_at(b, 0) == FW_TSTATE_VT && u64_at(b, 0x10 + TE_ID) == TE_ID0 + (unsigned)deck && u32_at(b, 0x10 + TE_RANGE) <= 3 && at >= -1.01f && at <= 1.01f ? PCT[u32_at(b, 0x10 + TE_RANGE)] : -1;
}
int ts_range(us_read_fn rd, void *ctx, uintptr_t obj, int deck)
{
    int v = 0;
    return deck >= 0 && deck <= 3 && check_tr(rd, ctx, obj, &v) == deck ? v : -1;
}

/* The deck id of a valid Loop object at a (its fields in b, LP_LEN bytes), else -1. The id comes from the deck object it
 * points to: that object's vtable, and its control block's (a BEAT JUMP block's) id. */
static int loop_verdict(us_read_fn rd, void *ctx, uintptr_t a, const unsigned char *b)
{
    if (u64_at(b, 0) != FW_LOOP_VT || u64_at(b, LP_SELF) != a + 8) return -1;
    uint64_t d = u64_at(b, LP_DIDS), vt = 0;
    if (d < 0x10 || read_obj(rd, ctx, (uintptr_t)d, &vt, sizeof vt) != 0 || vt != FW_DIDS_VT) return -1;
    return check_bj(rd, ctx, (uintptr_t)d - 0x10, NULL, NULL);
}
/* The loop's fields: 0 when they are not a loop's (flags that are not 0 / 1, an active loop without its ends) */
static int loop_fields(const unsigned char *b, ts_loop_state *out)
{
    const uint64_t act = u64_at(b, LP_ACTIVE), slip = u64_at(b, LP_SLIP);
    if (act > 1 || slip > 1) return 0;
    ts_loop_state s;
    memset(&s, 0, sizeof s);
    s.active = (int)act;
    s.slip = (int)slip;
    if (act) {
        int64_t in, outp;
        memcpy(&in, b + LP_IN_US, 8);
        memcpy(&outp, b + LP_OUT_US, 8);
        if (in < 0 || in == INT64_MAX || outp == INT64_MAX || outp <= in) return 0;
        /* review M1: the deck writes the fields one by one; a read across a change can pair one loop's length with
         * another's ends. Its samples agree with each other only within one loop. */
        int64_t si, so, sl;
        memcpy(&si, b + LP_IN_SMP, 8);
        memcpy(&so, b + LP_OUT_SMP, 8);
        memcpy(&sl, b + LP_LEN_SMP, 8);
        if (si < 0 || so <= si || so == INT64_MAX || so - si != sl) return 0;
        const uint32_t v = u32_at(b, LP_SIZE), num = v & 0xffff, den = v >> 16;
        if (den == 0 || den > 64 || num > 512) return 0;
        s.num = (int)num;
        s.den = num ? (int)den : 0;
        s.in_ms = (double)in / 1000.0;
        s.out_ms = (double)outp / 1000.0;
    }
    if (out) *out = s;
    return 1;
}
/* The deck id of a valid Loop object at a, else -1; with st, *fields says whether its fields are a loop's (st filled) */
static int check_loop(us_read_fn rd, void *ctx, uintptr_t a, ts_loop_state *st, int *fields)
{
    unsigned char b[LP_LEN];
    int r = -1;
    if (read_obj(rd, ctx, a, b, sizeof b) == 0) {
        r = loop_verdict(rd, ctx, a, b);
        if (r >= 0 && st && fields) *fields = loop_fields(b, st);
    }
    wipe(b, sizeof b);
    return r;
}

typedef struct {
    us_read_fn rd;
    void *ctx;
    uintptr_t tab;
    int ntab;
    uintptr_t bj[4];
    int nbj[4];
    uintptr_t oa[4];
    int noa[4];
    uintptr_t lp[4];
    int nlp[4];
    uintptr_t tr[4];
    int ntr[4];
} ts_acc;

static void ts_hit(void *user, uintptr_t addr, uint64_t word)
{
    ts_acc *s = user;
    if (word == FW_TAB_VT) {
        if (check_tab(s->rd, s->ctx, addr) >= 0) {
            s->tab = addr;
            s->ntab++;
        }
    } else if (word == FW_BJ_VT) {
        int id = check_bj(s->rd, s->ctx, addr, NULL, NULL);
        if (id >= 0) {
            s->bj[id] = addr;
            s->nbj[id]++;
        }
    } else if (word == FW_OA_VT) {
        int id = check_oa(s->rd, s->ctx, addr, NULL);
        if (id >= 0) {
            s->oa[id] = addr;
            s->noa[id]++;
        }
    } else if (word == FW_TEMPO_VT) {
        int id = check_tr(s->rd, s->ctx, addr, NULL);
        if (id >= 0) s->tr[id] = addr, s->ntr[id]++;
    } else if (word == FW_LOOP_VT) {
        int id = check_loop(s->rd, s->ctx, addr, NULL, NULL);
        if (id >= 0) {
            s->lp[id] = addr;
            s->nlp[id]++;
        }
    }
}

int ts_scan_cap(us_read_fn rd, void *ctx, const us_range *r, int nr, ts_found *f, us_stats *st,
                uint64_t cap)
{
    ts_acc s;
    memset(&s, 0, sizeof s);
    s.rd = rd;
    s.ctx = ctx;
    memset(f, 0, sizeof *f);
    static const uint64_t words[5] = { FW_TAB_VT, FW_BJ_VT, FW_OA_VT, FW_LOOP_VT, FW_TEMPO_VT };
    us_walk(rd, ctx, r, nr, cap, words, 5, ts_hit, &s, st);
    int found = 0;
    f->seen_tab = s.ntab;
    for (int id = 0; id < 4; id++) {
        f->seen_bj[id] = s.nbj[id];
        f->seen_oa[id] = s.noa[id];
        f->seen_lp[id] = s.nlp[id];
        f->seen_tr[id] = s.ntr[id];
    }
    if (s.ntab == 1) {
        f->tab = s.tab;
        found++;
    }
    /* trust none of the jump blocks until all four ids have exactly one block */
    int all = 1;
    for (int id = 0; id < 4; id++) all = all && s.nbj[id] == 1;
    if (all) {
        for (int id = 0; id < 4; id++) f->bj[id] = s.bj[id];
        found += 4;
    }
    all = 1;
    for (int id = 0; id < 4; id++) all = all && s.noa[id] == 1;
    if (all) {
        for (int id = 0; id < 4; id++) f->oa[id] = s.oa[id];
        found += 4;
    }
    all = 1;
    for (int id = 0; id < 4; id++) all = all && s.ntr[id] == 1;
    if (all) {
        for (int id = 0; id < 4; id++) f->tr[id] = s.tr[id];
        found += 4;
    }
    /* the loops: each id once, and the four in the one array the deck program keeps them in */
    all = 1;
    for (int id = 0; id < 4; id++) all = all && s.nlp[id] == 1 && s.lp[id] == s.lp[0] + (uintptr_t)id * LP_STRIDE;
    if (all) {
        for (int id = 0; id < 4; id++) f->lp[id] = s.lp[id];
        found += 4;
    }
    return found;
}

int ts_scan(us_read_fn rd, void *ctx, const us_range *r, int nr, ts_found *f, us_stats *st)
{
    return ts_scan_cap(rd, ctx, r, nr, f, st, TS_TOTAL_CAP);
}

int ts_tab_expanded(us_read_fn rd, void *ctx, uintptr_t tab)
{
    return check_tab(rd, ctx, tab);
}

int ts_beatjump(us_read_fn rd, void *ctx, uintptr_t blk, int deck, int *num, int *den)
{
    int n, d;
    if (deck < 0 || deck > 3) return 0;
    if (check_bj(rd, ctx, blk, &n, &d) != deck) return 0;
    *num = n;
    *den = d;
    return 1;
}

int ts_on_air(us_read_fn rd, void *ctx, uintptr_t obj, int deck)
{
    int on = 0;
    if (deck < 0 || deck > 3 || check_oa(rd, ctx, obj, &on) != deck) return -1;
    return on;
}

int ts_loop(us_read_fn rd, void *ctx, uintptr_t obj, int deck, ts_loop_state *out)
{
    ts_loop_state s;
    int fields = 0;
    if (deck < 0 || deck > 3 || check_loop(rd, ctx, obj, &s, &fields) != deck) return -1;
    if (!fields) return 0;
    if (out) *out = s;
    return 1;
}

int tab_scan(ts_found *f, us_stats *st, int stacks)
{
    memset(f, 0, sizeof *f);
    if (st) memset(st, 0, sizeof *st);
    us_range *rg = malloc(8192 * sizeof *rg);
    if (!rg) return 0;
    int nr = us_real_ranges(rg, 8192), k = 0;
    for (int i = 0; i < nr; i++)
        if (stacks || !rg[i].stack) rg[k++] = rg[i];
    nr = k;
    int fd = open("/proc/self/mem", O_RDONLY | O_CLOEXEC);
    int found = 0;
    if (nr > 0 && fd >= 0) found = ts_scan(us_mem_read, &fd, rg, nr, f, st);
    if (fd >= 0) close(fd);
    free(rg);
    return found;
}

/* The per-tick read: one /proc/self/mem descriptor, opened on first use and kept (the worker thread's
 * scan and the tick's reads may race to open it: the loser closes its own). */
static int g_mem_fd = -1;
int tab_mem_read(void *ctx, uintptr_t addr, void *buf, size_t n)
{
    (void)ctx;
    int fd = __atomic_load_n(&g_mem_fd, __ATOMIC_ACQUIRE);
    if (fd < 0) {
        int nfd = open("/proc/self/mem", O_RDONLY | O_CLOEXEC);
        if (nfd < 0) return -1;
        int expect = -1;
        if (__atomic_compare_exchange_n(&g_mem_fd, &expect, nfd, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
            fd = nfd;
        else {
            close(nfd);
            fd = expect;
        }
    }
    return us_mem_read(&fd, addr, buf, n);
}
