/* SPDX-License-Identifier: GPL-3.0-only
 * EP147 2.00/2.01. The tempo-range study by johnnycoombes pointed
 * to recompute, its sinks and the player id. Independent implementation.
 * See docs/whole-bpm.md for the two clocks and the limits of this test.
 */
#ifndef NS_TEMPO_EP_H
#define NS_TEMPO_EP_H
#include <stdatomic.h>
#include <stdint.h>
#include <string.h>
#include "direct.h"
#include "pos_map.h"
#include "whole_bpm.h"

#define WB_RECOMPUTE 0x149afe8u
#define WB_ADJUST    0x152cfc8u
#define WB_SET       0x1525c80u
#define WB_OWNER     0x2bdfac0u
#define WB_TAKEOVER  0x2bdfbe8u
#define WB_PBU       0x2bf2268u
#define WB_ADAPTER   0x2b04fa0u
#define WB_CORE      0x2bc63a0u
#define WB_PID       0xe44e4090dae47d00ull

typedef void (*wb_orig_fn)(void *);
typedef void (*wb_sink_fn)(void *, float);
typedef struct {
    uintptr_t tc, core, track, adjust, state;
    double bpm;
    unsigned load;
} wb_source;
typedef struct {
    _Atomic unsigned seq, load, observed, last_slot;
    _Atomic uintptr_t tc, core, track, adjust, state;
    _Atomic uint64_t bpm_bits, last;
} wb_deck;
typedef struct {
    wb_deck deck[4];
    _Atomic int mode;
    wb_orig_fn original;
    wb_sink_fn adjust, set;
} wb_engine;
_Static_assert(ATOMIC_LLONG_LOCK_FREE == 2 && ATOMIC_LONG_LOCK_FREE == 2 && ATOMIC_POINTER_LOCK_FREE == 2 &&
               ATOMIC_INT_LOCK_FREE == 2, "tempo hook needs inline atomics");

static inline uint64_t wb_bits(double x) { uint64_t n; memcpy(&n, &x, 8); return n; }

/* Watcher only. A change of grid on the same player is one atomic
 * word. Zero withdraws permission to capture, but keeps the last pair
 * so that a verified manual pitch can rejoin stock as it does on Off.
 * Only a change of identity needs to invalidate a concurrent reader. */
static inline int wb_current(const wb_deck *d, wb_source s)
{
    return d->tc == s.tc && d->core == s.core && d->track == s.track &&
           d->adjust == s.adjust && d->state == s.state && d->observed == s.load;
}
static inline void wb_publish(wb_deck *d, wb_source s)
{
    if (wb_current(d, s)) {
        if (d->bpm_bits != wb_bits(s.bpm)) d->bpm_bits = wb_bits(s.bpm);
        return;
    }
    unsigned n = d->seq;
    d->seq = n + 1;
    d->tc = s.tc;
    d->core = s.core;
    d->track = s.track;
    d->adjust = s.adjust;
    d->state = s.state;
    d->bpm_bits = wb_bits(s.bpm);
    d->observed = s.load;
    d->last = 0;
    d->seq = n + 2;
}

/* Worker only. EP's getter at 0xc98e98 can take references, free them,
 * and log. Read the grid through the kernel instead. Prove the tempo is
 * independent of play position, even on a seek, before publishing it. */
static inline double wb_grid(us_read_fn rd, void *ctx, uintptr_t track)
{
    const uintptr_t ref = dm_ptr(rd, ctx, track + 0x68);
    const uintptr_t grid = ref ? dm_ptr(rd, ctx, ref + 0x28) : 0;
    const uintptr_t cells = grid ? dm_ptr(rd, ctx, grid + 0x28) : 0;
    uint32_t count, again;
    if (!cells || !dm_u32(rd, ctx, grid + 0x30, &count) || count < 2 || count > 16384) return 0.;
    struct { int64_t pos; double bpm; } buf[128];
    double bpm = 0.;
    int64_t pos = INT64_MIN;
    for (unsigned i = 0; i < count; ) {
        const unsigned n = count - i < 128 ? count - i : 128;
        if (rd(ctx, cells + i * sizeof *buf, buf, n * sizeof *buf)) return 0.;
        if (!i) bpm = buf[0].bpm;
        if (!(bpm >= 60. && bpm <= 200.)) return 0.;
        for (unsigned j = 0; j < n; ++j) {
            if (buf[j].pos <= pos || buf[j].pos == INT64_MAX || buf[j].bpm != bpm) return 0.;
            pos = buf[j].pos;
        }
        i += n;
    }
    return dm_u32(rd, ctx, grid + 0x30, &again) && again == count &&
           cells == dm_ptr(rd, ctx, grid + 0x28) && grid == dm_ptr(rd, ctx, ref + 0x28) &&
           ref == dm_ptr(rd, ctx, track + 0x68) ? bpm : 0.;
}

/* The four UnitStateServers and their function objects live for EP's
 * lifetime. Resolve them in this direction so the hook never has to
 * follow an unverified pointer from an unfamiliar caller. */
static inline wb_source wb_probe(us_read_fn rd, void *ctx, uintptr_t unit, unsigned deck)
{
    wb_source none = {0};
    uint32_t id;
    if (deck > 3 || !dm_is(rd, ctx, unit, PM_VT_ST) ||
        !dm_u32(rd, ctx, unit + PM_ST_DECK, &id) || id != deck) return none;
    const uintptr_t functions = dm_ptr(rd, ctx, unit + 0x1f48);
    const uintptr_t owner = functions ? dm_ptr(rd, ctx, functions + 0x78) : 0;
    if (!dm_is(rd, ctx, owner, WB_OWNER) || !dm_is(rd, ctx, owner + 8, WB_TAKEOVER) ||
        dm_ptr(rd, ctx, owner + 0x10) != owner) return none;
    const uintptr_t pbu = dm_ptr(rd, ctx, owner + 0x38);
    if (!dm_is(rd, ctx, pbu, WB_PBU)) return none;
    const uintptr_t adapter = dm_ptr(rd, ctx, pbu + 0x28);
    uint64_t pid;
    if (!dm_is(rd, ctx, adapter, WB_ADAPTER) || !dm_u64(rd, ctx, adapter + 0x10, &pid) ||
        pid != (WB_PID | deck)) return none;
    const uintptr_t core = dm_ptr(rd, ctx, pbu + 0x30);
    const uintptr_t adjust = dm_ptr(rd, ctx, owner + 0x50), state = dm_ptr(rd, ctx, owner + 0x68);
    if (!dm_is(rd, ctx, core, WB_CORE) || dm_ptr(rd, ctx, owner + 0x48) != core ||
        !adjust || !state || adjust != dm_ptr(rd, ctx, functions + 0x28) ||
        state != dm_ptr(rd, ctx, functions + 0x30)) return none;
    const uintptr_t track = dm_ptr(rd, ctx, core + 0x40);
    const double bpm = track ? wb_grid(rd, ctx, track) : 0.;
    if (track != dm_ptr(rd, ctx, core + 0x40)) return none;
    return (wb_source){ owner + 8, core, track, adjust, state, bpm, 0 };
}

/* The model and EP tests bind only fully proven sources. */
static inline wb_source wb_find(us_read_fn rd, void *ctx, uintptr_t unit, unsigned deck)
{
    wb_source s = wb_probe(rd, ctx, unit, deck);
    return s.bpm ? s : (wb_source){0};
}

/* All reads below are inside verified, long-lived objects. No grid,
 * SDK call, file, allocation, logging, clock or spin on this path. */
#define WB_FIELD(type, name) static inline type name(uintptr_t p, unsigned off) \
    { type v; memcpy(&v, (const void *)(p + off), sizeof v); return v; }
WB_FIELD(uintptr_t, wb_ptr)
WB_FIELD(uint32_t, wb_word)
WB_FIELD(uint8_t, wb_byte)
WB_FIELD(float, wb_float)
#undef WB_FIELD

static inline uint64_t wb_pair(float x, float p)
{
    const float v[2] = {x, p};
    uint64_t n;
    memcpy(&n, v, sizeof n);
    return n;
}

/* EP147 uses FRINTM, including on the negative half. Only needed to
 * recognise a clean handover. Stock calls always use the trampoline. */
static inline float wb_stock(float x, unsigned slot)
{
    const float u = x * (slot == 0 ? 300.f : slot == 1 ? 200.f : 320.f);
    const int n = (int)u;
    return (n - (u < n)) * (slot == 0 ? .0002f : .0005f);
}

/* Never let a change of mapping make a move of its own. Catch the new
 * curve only in the direction of travel, at most twice normal speed.
 * The true stock staircase is available again when the two meet. */
static inline float wb_join(float old, float target, float dx, float speed)
{
    const float limit = old + dx * speed;
    if (dx > 0) return target < old ? old : target > limit ? limit : target;
    if (dx < 0) return target > old ? old : target < limit ? limit : target;
    return old;
}

static inline int wb_manual(uintptr_t t, const wb_source *s, unsigned slot)
{
    const uintptr_t o = t - 8;
    return slot < 3 && wb_ptr(t, 0) == WB_TAKEOVER && wb_ptr(t, 8) == o &&
           wb_ptr(o, 0) == WB_OWNER && wb_ptr(o, 0x48) == s->core &&
           wb_ptr(o, 0x50) == s->adjust && wb_ptr(o, 0x68) == s->state &&
           !wb_byte(t, 0x20) && wb_byte(t, 0x28) == 1 && /* reset, slider enabled */
           !wb_byte(o, 0xb8) && wb_byte(o, 0xba) == 1 && wb_word(o, 0xbc) <= 1 &&
           !wb_word(o, 0x170) && !wb_byte(o, 0xc4) && !wb_byte(o, 0xc5) && !wb_byte(o, 0xc6) &&
           !wb_byte(s->adjust, 0x38) && !wb_byte(s->state, 0x18) &&
           wb_ptr(s->core, 0) == WB_CORE &&
           __atomic_load_n((const int64_t *)(s->core + 0x28), __ATOMIC_RELAXED) != INT64_MAX &&
           __atomic_load_n((const uintptr_t *)(s->core + 0x40), __ATOMIC_ACQUIRE) == s->track;
}

static inline int wb_choose(wb_engine *e, wb_deck *d, uintptr_t t, int mode)
{
    const unsigned seq = d->seq;
    if (seq & 1) return 0;
    const uint64_t bits = d->bpm_bits;
    wb_source s = { d->tc, d->core, d->track, d->adjust, d->state, 0., d->observed };
    memcpy(&s.bpm, &bits, 8);
    if (d->seq != seq || d->load != s.load || t != s.tc || !s.track) return 0;
    if (!bits) {
        if (!d->last) return 0;
        mode = WB_OFF; /* only a recognised pair can now move */
    } else if (!(s.bpm >= 60. && s.bpm <= 200.)) return 0;
    const unsigned slot = wb_word(t, 0x24);
    if (!wb_manual(t, &s, slot)) return 0;
    const float x = wb_float(t, 0x10), before = wb_float(t, 0x1c), old = wb_float(t, 0x18);
    if (!(x >= -1 && x <= 1 && before >= -1 && before <= 1 && old >= -.161f && old <= .161f)) return 0;
    if (old != wb_float(s.adjust, 0x28) || old != wb_float(s.state, 0x1c)) return 0;
    /* EP changes the slot before recompute (0x149b288), leaving the
     * previous analog pitch intact. Give that call to EP even during
     * handback. At zero all ranges give the same analog pitch, so
     * remember the slot of a non-stock pair as well. */
    const float range = (float)wb_range(slot);
    const uint64_t last = d->last;
    if (wb_float(t, 0x14) != before * range || (last && d->last_slot != slot)) return 0;
    const int ours = last && last == wb_pair(before, old);
    if (!ours && (!mode || x == before || old != wb_stock(before, slot))) return 0;
    const float analog = x * range;
    const float stock = wb_stock(x, slot);
    const float target = mode ? (float)wb_pitch(x, slot, s.bpm, mode) : stock;
    float p = wb_join(old, target, x - before, 2 * range);
    /* A continuous curve near the flat already suppresses small tremble.
     * Retain an acquired integer for a further 0.003 BPM on either side. */
    if (mode && ours && x != 0 && x > -1 && x < 1 && wb_fraction(50. / (s.bpm * range), mode) > 0) {
        const int n = (int)(s.bpm * (1. + old) + .5);
        if (old == (float)((n - s.bpm) / s.bpm) && __builtin_fabs((target - old) * s.bpm) < .003)
            p = old;
    }
    /* The grid may have been withdrawn while computing the curve.
     * Retire only on movement if the manual pitch is still ours. */
    if (d->bpm_bits != bits) {
        if (!ours) return 0;
        p = wb_join(old, stock, x - before, 2 * range);
    }
    if (p == stock || d->seq != seq || d->load != s.load || wb_word(t, 0x24) != slot ||
        wb_float(t, 0x10) != x || wb_float(t, 0x18) != old || !wb_manual(t, &s, slot) ||
        !(p >= wb_float(s.adjust, 0x3c) && p <= wb_float(s.adjust, 0x40) &&
        p >= wb_float(s.state, 0xc) && p <= wb_float(s.state, 0x10))) return 0;
    /* No transient stock write. These two leaf setters are the entire
     * tail of recompute. Leave the physical, unquantised pitch intact. */
    memcpy((void *)(t + 0x14), &analog, 4);
    memcpy((void *)(t + 0x18), &p, 4);
    e->adjust((void *)(s.adjust + 0x20), p);
    e->set((void *)s.state, p);
    d->last_slot = slot;
    d->last = wb_pair(x, p);
    return 1;
}

static inline void wb_run(wb_engine *e, void *self)
{
    const int mode = e->mode;
    for (int i = 0; self && i < 4; ++i) {
        wb_deck *d = e->deck + i;
        if (d->tc != (uintptr_t)self) continue;
        if (mode >= 0 && mode <= WB_STRONG && (mode || d->last) &&
            wb_choose(e, d, (uintptr_t)self, mode)) return;
        d->last = 0;
        break;
    }
    e->original(self);
}

static inline int wb_code_ok(us_read_fn rd, void *ctx)
{
    static const struct { uintptr_t address; uint32_t words[4]; } sites[] = {
        { WB_RECOMPUTE, { 0xa9be7bfd, 0x910003fd, 0xf9000bf3, 0xaa0003f3 } },
        { WB_ADJUST, { 0x2d438801, 0x1e202030, 0x1e207842, 0x1e219c41 } },
        { WB_SET, { 0x2d418801, 0x1e202030, 0x1e207842, 0x1e219c41 } },
    };
    for (unsigned i = 0; i < sizeof sites / sizeof sites[0]; i++) {
        uint32_t bytes[4];
        if (rd(ctx, sites[i].address, bytes, sizeof bytes) || memcmp(bytes, sites[i].words, sizeof bytes)) return 0;
    }
    return 1;
}
#endif
