/* SPDX-License-Identifier: GPL-3.0-only
 *
 * deckplace: where each deck is, straight from the deck program's memory (pos_map.h), and at which moment. The mod's feeder looks every 2 ms and writes what it saw into the page (ns_place).
 *
 * EP147 works out its sound in blocks of 64 samples. After each it makes a picture of the deck: it takes the older of two, locks it (-1), fills it, counts it, tells which one is the last,
 * unlocks it. Nobody waits for anybody. So a look reads the count, both pictures and the count again, in this order. The last picture is whole when it bears the count told before it, is not
 * locked, and the count is the same after it; then it cannot have been its turn meanwhile. Else: again, three times. A picture that is not whole is never used.
 * (b.sr's deck, 2026-12-27: 0.63 % of the looks were not whole, when one look took all four decks and lasted 0.2 ms.)
 *
 * The count is the clock: block n was made at a + n * 64 / 44100 s. It is never seen before it is made, so the earliest sightings tell a (dp_clock). When our thread was kept off, only the look is late,
 * not what it says.
 *
 * The addresses lead to objects that live as long as EP147, but nothing is taken on trust: memory is read by the kernel for us (process_vm_readv on ourselves), so an address that is gone is
 * an answer and no crash, and each look sees the object's own type word and deck number. It never writes, never takes EP147's locks, never calls it (its own reader would hold a picture,
 * and the sound's thread may then leave one out). */
#ifndef NS_DECKPLACE_H
#define NS_DECKPLACE_H
#include <math.h>
#include <string.h>
#include <sys/uio.h>
#include "direct.h"
#include "pos_map.h"
#include "shared.h"
#define DP_BLOCK_NS (64e9 / 44100)
/* what the old way's stamps are late by: the core's place is that of one picture of the two, seen when the feeder came round. The picture was set by them (Waveform delay), so the new one
 * keeps to it. Measured on the recording of b.sr's deck (tests/place.sh): with it the waves stand where they stood */
#define DP_LATE_NS 1900000.0
#define DP_MOST_S 36000.0
enum { DP_OK, DP_NONE, DP_TORN, DP_GONE, DP_OTHER, DP_STANDS, DP_OUT, DP_APART, DP_WHYS };
static const char *const DP_WHY[DP_WHYS] = { "", "", "never whole", "its memory cannot be read", "another object is there", "its count stands still", "a place outside the track", "not where the core has it" };
typedef int (*dp_readv_fn)(void *ctx, const struct iovec *to, const struct iovec *from, int n); /* 0: all of it, in this order */
typedef struct { uint64_t n; int64_t pos, before; float v, v_before, tempo; int has_before; } dp_seen; /* samples; before: the block before's */

/* the four decks' UnitStateServers: 1 all of them */
static int dp_find_units(us_read_fn rd, void *c, uintptr_t u[4], uintptr_t units[4])
{
    const uintptr_t app = dm_ptr(rd, c, PM_APP), combo = app && dm_is(rd, c, app, PM_VT_APP) ? dm_ptr(rd, c, app + PM_APP_COMBO) : 0;
    const uintptr_t as = combo && dm_is(rd, c, combo, PM_VT_COMBO) ? dm_ptr(rd, c, combo + PM_COMBO_AS) : 0, l = as && dm_is(rd, c, as, PM_VT_AS) ? dm_ptr(rd, c, as + PM_AS_NODES) : 0;
    uint32_t n = 0;
    int got = 0;
    memset(u, 0, 4 * sizeof *u);
    if (!l || !dm_u32(rd, c, as + PM_AS_NNODES, &n) || n < 4 || n > 64) return 0;
    for (uint32_t i = 0; i < n; i++) {
        const uintptr_t node = dm_ptr(rd, c, l + 8 * (uintptr_t)i), unit = node && dm_is(rd, c, node, PM_VT_NODE) ? dm_ptr(rd, c, node + PM_NODE_PROC) : 0;
        const uintptr_t st = unit && dm_is(rd, c, unit, PM_VT_UNIT) ? dm_ptr(rd, c, unit + PM_UNIT_ST) : 0;
        uint32_t k = 9;
        if (!st) continue;
        if (!dm_is(rd, c, st, PM_VT_ST) || !dm_u32(rd, c, st + PM_ST_DECK, &k) || k > 3 || got >> k & 1) return 0;
        if (units) units[k] = unit;
        u[k] = st, got |= 1 << k;
    }
    return got == 15;
}
static inline int dp_find(us_read_fn rd, void *c, uintptr_t u[4])
{
    return dp_find_units(rd, c, u, NULL);
}
/* one look at one deck: DP_OK, DP_TORN, or it is not there. Three pieces of its object, the last one before the others too; each piece is taken under a lock of the kernel's, so in this order */
#define DP_A 0xb8               /* from the object's start: its type word, and of picture 0 what we need */
#define DP_B (PM_SLOT(0) + SL_LOCK) /* picture 0's lock, and picture 1 up to there */
#define DP_BN (PM_SLOT(1) + 0xa0 - DP_B)
#define DP_C (PM_SLOT(1) + SL_LOCK) /* picture 1's lock, which one is the last, the count, the deck */
#define DP_CN (PM_ST_DECK + 4 - DP_C)
_Static_assert(DP_A == PM_SLOT(0) + 0xa0 && SL_STATE + PS_SPEED + 4 <= 0xa0 && PM_ST_INDEX > DP_C && PM_ST_COUNT + 8 <= PM_ST_DECK, "the pieces hold what is read out of them");
static int dp_look1(dp_readv_fn rv, void *c, uintptr_t u, int deck, dp_seen *o)
{
    uint8_t c0[DP_CN], a[DP_A], b[DP_BN], c1[DP_CN];
    const struct iovec to[4] = { { c0, DP_CN }, { a, DP_A }, { b, DP_BN }, { c1, DP_CN } }, from[4] = { { (void *)(u + DP_C), DP_CN }, { (void *)u, DP_A }, { (void *)(u + DP_B), DP_BN }, { (void *)(u + DP_C), DP_CN } };
    uint64_t vt, n, n1, k[2];
    uint32_t last, dk;
    int32_t lock[2], lock1;
    float v[2], fader;
    int64_t pos[2];
    if (u < 0x10000 || (u & 7) || rv(c, to, from, 4) != 0) return DP_GONE;
    memcpy(&vt, a, 8), memcpy(&dk, c1 + (PM_ST_DECK - DP_C), 4);
    if (vt != PM_VT_ST || dk != (uint32_t)deck) return DP_OTHER;
    memcpy(&n, c0 + (PM_ST_COUNT - DP_C), 8), memcpy(&n1, c1 + (PM_ST_COUNT - DP_C), 8), memcpy(&last, c0 + (PM_ST_INDEX - DP_C), 4);
    memcpy(&lock1, c0, 4), memcpy(&lock[0], b, 4), memcpy(&lock[1], c1, 4);
    if (last > 1 || n != n1) return DP_TORN;
    const uint8_t *s[2] = { a + PM_SLOT(0), b + (PM_SLOT(1) - DP_B) };
    for (int i = 0; i < 2; i++) memcpy(&k[i], s[i] + SL_COUNT, 8), memcpy(&pos[i], s[i] + SL_STATE + PS_POS, 8), memcpy(&v[i], s[i] + SL_STATE + PS_SPEED, 4);
    if (k[last] != n || lock[last] < 0 || (last && lock1 < 0)) return DP_TORN;
    memcpy(&fader, s[last] + SL_STATE + PS_FADER, 4);
    o->n = n, o->pos = pos[last], o->v = v[last], o->tempo = 1 + fader;
    /* the other one is the block before, unless it is being filled anew */
    o->has_before = k[!last] + 1 == n && lock[!last] >= 0 && (!last ? lock1 >= 0 : 1), o->before = pos[!last], o->v_before = v[!last];
    return DP_OK;
}
#define DP_TRIES 3
static int dp_look(dp_readv_fn rv, void *c, uintptr_t u, int deck, dp_seen *o)
{
    int r = DP_TORN;
    for (int i = 0; i < DP_TRIES && r == DP_TORN; i++) r = dp_look1(rv, c, u, deck, o);
    return r;
}
/* ---- the clock, one a deck ---- */
/* a: when block 0 was made, ns, as it is used; low: as the earliest sightings of the last half second to a second have it (two buckets). It is a line for minutes, then moves on by a whole block:
 * when EP147's own readers hold both pictures, it leaves one out and does not count it (b.sr's deck: four times in 330 s, a deck's count against the other's) */
typedef struct { double a, low[2]; int64_t last, since; int n, off; } dp_clock; /* n: sightings, up to DP_LEARN */
#define DP_LEARN 200
#define DP_HALF_NS 500000000LL
#define DP_SLEW 1e-3    /* the picture is not to feel it when it is put right: a third of a pixel in a second */
#define DP_FAR_NS 6e6
static inline void dp_tick(dp_clock *k, uint64_t n, int64_t seen) /* seen: the look was over by then */
{
    const double e = (double)seen - (double)n * DP_BLOCK_NS, dt = k->last && seen > k->last ? (double)(seen - k->last) : 0;
    k->last = seen;
    k->off = k->n && e > k->a + DP_FAR_NS ? k->off + 1 : 0;
    if (!k->n || k->off >= 8) { k->a = k->low[0] = k->low[1] = e, k->since = seen, k->n = 1, k->off = 0; return; } /* the sound stood, and went on later */
    if (seen - k->since >= DP_HALF_NS) k->low[1] = seen - k->since < 2 * DP_HALF_NS ? k->low[0] : e, k->low[0] = e, k->since = seen;
    if (e < k->low[0]) k->low[0] = e;
    const double low = k->low[0] < k->low[1] ? k->low[0] : k->low[1];
    if (k->n < DP_LEARN) { k->n++, k->a = low; return; }
    const double by = low - k->a, most = dt * DP_SLEW;
    k->a += by > most ? most : by < -most ? -most : by;
}
static inline int64_t dp_when(const dp_clock *k, uint64_t n) { return (int64_t)(k->a + (double)n * DP_BLOCK_NS + DP_LATE_NS); }
/* ---- a deck: is it to be believed ---- */
typedef struct {
    ns_place out;          /* the page's, but for seq */
    dp_clock k;
    uint64_t n;            /* the last block seen */
    int64_t moved;         /* when it was another one than before */
    int bad, good, beyond; /* looks in a row: not whole; as they should be; behind the track's end */
    int why;               /* the last word's reason (DP_*), for the log */
    double core; int64_t core_ns; /* the core's place, when it last changed */
} dp_deck;
#define DP_TORN_MOST 5     /* so many looks in a row (each three tries), some 12 ms: the core's place */
#define DP_BACK 40         /* so many good ones: 100 ms */
#define DP_STOOD_NS 40000000LL
#define DP_BEYOND 400
static inline void dp_spot(dp_deck *d, int64_t ns, int64_t pos, float v, float tempo)
{
    const double p = (double)pos / 44100;
    ns_place *o = &d->out;
    if (!o->n || p != o->pos_s) o->pos_s = p, o->pos_ns = ns;
    o->at[o->n % NS_SPOTS] = (ns_spot){ ns, p, v, tempo };
    if (++o->n >= 1u << 31) o->n = NS_SPOTS * 2 + o->n % NS_SPOTS;
}
static inline int dp_track(int64_t pos) { return pos != INT64_MAX; }
/* one look's answer r, taken between t0 and t1; core_s: the core's place, below 0 not known; len_s: the track's length, below 0 not known. 1: d->out is news for the page */
static int dp_step(dp_deck *d, int r, const dp_seen *s, int64_t t0, int64_t t1, double core_s, double len_s)
{
    int why = r;
    if (core_s >= 0 && core_s != d->core) d->core = core_s, d->core_ns = t1;
    if (r == DP_OK) {
        d->bad = 0;
        if (s->n != d->n || !d->moved) d->moved = t1;
        else if (t0 - d->moved > DP_STOOD_NS) why = DP_STANDS;
        if (why == DP_OK && !dp_track(s->pos)) { /* an empty deck: nothing to say, and nothing wrong */
            const int news = d->out.n != 0;
            d->n = s->n, d->out.n = 0, d->beyond = 0;
            dp_tick(&d->k, s->n, t1);
            return news;
        }
        const double p = (double)s->pos / 44100;
        if (why == DP_OK && !(p >= -NS_LEAD_S && p < DP_MOST_S)) why = DP_OUT;
        d->beyond = why == DP_OK && len_s > 0 && p > len_s + 10 ? d->beyond + 1 : 0; /* its length comes later than the track (a load) */
        if (d->beyond > DP_BEYOND) d->beyond = DP_BEYOND, why = DP_OUT;
        if (isnan(s->v) || isnan(s->tempo) || fabsf(s->v) > 100) why = DP_OUT;
    }
    if (why == DP_OK) {
        int news = 0;
        if (s->n < d->n) { d->out.n = 0, d->n = s->n; return 1; } /* it counts anew: nothing old stays */
        if (s->n != d->n) {
            dp_tick(&d->k, s->n, t1);
            const int64_t ns = dp_when(&d->k, s->n), had = d->out.n ? d->out.at[(d->out.n - 1) % NS_SPOTS].ns : INT64_MIN;
            const int64_t ns1 = dp_when(&d->k, s->n - 1);
            if (s->has_before && s->n - 1 > d->n && ns1 > had && s->before >= -NS_LEAD_S * 44100LL && s->before < DP_MOST_S * 44100 && isfinite(s->v_before) && fabsf(s->v_before) <= 100) dp_spot(d, ns1, s->before, s->v_before, s->tempo);
            if (!d->out.n || ns > d->out.at[(d->out.n - 1) % NS_SPOTS].ns) dp_spot(d, ns, s->pos, s->v, s->tempo); /* the clock may be learned anew and go back: then nothing for a moment */
            d->n = s->n, news = 1;
        }
        if (!d->out.way) {
            /* the first time, and each time after a fault: only when the core, if it is alive, has the deck at the same place */
            const double p = (double)s->pos / 44100;
            const int apart = core_s >= 0 && fabs(core_s - p) > .05 && t1 - d->core_ns < 100000000;
            if (apart) d->good = 0, d->why = d->why ? d->why : DP_APART;
            else if (d->k.n >= DP_LEARN / 2 && ++d->good >= DP_BACK) d->out.way = 1, d->why = DP_OK, news = 1;
        }
        return news;
    }
    if (why == DP_TORN && ++d->bad < DP_TORN_MOST) return 0; /* the last whole ones hold for so long */
    d->good = 0;
    if (!d->out.way) return 0;
    d->out.way = 0, d->why = why;
    return 1;
}
#endif
