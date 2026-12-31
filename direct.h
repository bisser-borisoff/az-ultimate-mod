/* SPDX-License-Identifier: GPL-3.0-only
 *
 * direct: the way to what tabscan reads, and to what the stock WAVEFORM screen shows, from fixed addresses of the deck program. No walk through its memory.
 *
 * EP147 keeps tables of its objects at fixed places (meow::ObjectMap: a hash table from a 64 bit number to the object; a class's four decks have numbers that differ in
 * their last byte). The objects are the very ones that the walk finds (seen on the running EP147 in the emulator, 2026-12-27: the same twelve addresses), so tabscan's own checks go for
 * them at every read. The tempo range is read from what the stock screen shows it from (gui::TempoState), where the walk took the object behind the button.
 *
 *   ON AIR      map 0x3fb7000, number 8f80bd07e8270d00 + deck -> usecase::onair::DeckState
 *   BEAT JUMP   map 0x40010c0, number 4cad256eefcf4f00 + deck -> input_devices::DeckInputDeviceState; its shared block is 0x10 before
 *   loops       map 0x401d0d8 -> indicator_control::IndicatorControl, +0x320 the four decks' IndicatorControllers, in each +0x28 its lights: the one that is a deck::Loop
 *   the screen  map 0x3fe9680 -> ViewObjectManager +0x18 ViewTransitionManager, +0x138 (count +0x148) all views, made once: the WaveformView among them, on the screen or not.
 *               In it: +0x3a8 the layout, +0x410 the BEAT FX panel (stock_map.h), +0x220 the decks' states: +0x10e0 TempoState
 *
 * Read only, every read through the caller's function, as tabscan. Firmware 2.00 / 2.01 only (the caller gates on the tag). */
#ifndef NS_DIRECT_H
#define NS_DIRECT_H
#include <string.h>
#include "tabscan.h"
#define DM_ONAIR    0x3fb7000u
#define DM_ONAIR_ID 0x8f80bd07e8270d00ull
#define DM_DECKIN   0x40010c0u
#define DM_DECKIN_ID 0x4cad256eefcf4f00ull
#define DM_LIGHTS   0x401d0d8u
#define DM_LIGHTS_ID 0x00ee7bfcad638525ull
#define DM_VIEWS    0x3fe9680u
#define DV_LIGHTS   0x31c73f8u  /* indicator_control::IndicatorControl */
#define DV_DECKLT   0x31c3aa8u  /* indicator_control::deck::IndicatorController: +0x20 u8 deck 1..4 */
#define DV_VIEWOBJ  0x2d436e0u
#define DV_VTM      0x2d45460u
#define DV_WAVE     0x2d61ae0u
#define DV_FX       0x312d190u  /* gui::waveform::FxWidget: +0x148 its body, +0xd8 / +0xdc s32 the body's x while closed / open */
#define DV_FXBODY   0x312be20u
#define DV_DECKSTATE 0x31a3270u /* the shared block of gui::PlayerInfoState, 0x10 before it; it begins with u32 the deck */

typedef struct { uintptr_t view, fx, body; } dm_screen;
typedef struct { int decks, fx; } dm_seen; /* decks: 2, 3 (2/4 DECK: shared.h, NS_24), 4, 0 not known; fx: the stock BEAT FX panel 1 open, 0 closed, 2 it slides, -1 not known */

static inline int dm_u64(us_read_fn rd, void *c, uintptr_t a, uint64_t *v) { return a >= 0x10000 && !(a & 7) && rd(c, a, v, 8) == 0; }
static inline int dm_u32(us_read_fn rd, void *c, uintptr_t a, uint32_t *v) { return a >= 0x10000 && !(a & 3) && rd(c, a, v, 4) == 0; }
static inline int dm_is(us_read_fn rd, void *c, uintptr_t o, uint64_t vt) { uint64_t v = 0; return dm_u64(rd, c, o, &v) && v == vt; }
static inline uintptr_t dm_ptr(us_read_fn rd, void *c, uintptr_t a) { uint64_t v = 0; return dm_u64(rd, c, a, &v) && v >= 0x10000 && !(v & 7) && v < 1ull << 48 ? (uintptr_t)v : 0; }
/* PadState's zero-based enum (tests/emu_direct.c). Publish one-based so
 * missing, torn and zero-filled samples all leave the lights in charge. */
static inline int dm_pad(us_read_fn rd, void *c, uintptr_t view, unsigned d)
{
    if (!view || d >= 4) return 0;
    const uintptr_t mgr = dm_ptr(rd, c, view + 0x220), ds = mgr ? dm_ptr(rd, c, mgr + d * 16) : 0;
    uint32_t deck, m, again;
    if (!ds || !dm_is(rd, c, ds - 16, DV_DECKSTATE) || !dm_u32(rd, c, ds, &deck) || deck != d) return 0;
    const uintptr_t pad = dm_ptr(rd, c, ds + 0x10b0);
    if (!pad || !dm_u32(rd, c, pad + 0xac, &m) || m >= 8 ||
        !dm_u32(rd, c, pad + 0xac, &again) || m != again || dm_ptr(rd, c, ds + 0x10b0) != pad) return 0;
    return (int)m + 1;
}
/* the object with that number; 0: not there (yet) */
static uintptr_t dm_by_id(us_read_fn rd, void *c, uintptr_t map, uint64_t id)
{
    uint32_t n = 0;
    uint64_t nd[3];
    const uintptr_t b = dm_ptr(rd, c, map + 8);
    if (!b || !dm_u32(rd, c, map + 0x18, &n) || !n || n > 1u << 20) return 0;
    uintptr_t e = dm_ptr(rd, c, b + 8 * (uintptr_t)(id % n));
    for (int k = 0; e && k < 64; k++, e = nd[2] < 1ull << 48 && !(nd[2] & 7) ? (uintptr_t)nd[2] : 0) {
        if (rd(c, e, nd, sizeof nd) != 0) return 0;
        if (nd[0] == id) return nd[1] < 1ull << 48 && !(nd[1] & 7) ? (uintptr_t)nd[1] : 0;
    }
    return 0;
}
/* the first object of a table that has one */
static uintptr_t dm_only(us_read_fn rd, void *c, uintptr_t map)
{
    uint32_t n = 0;
    uint64_t t[128], nd[3];
    const uintptr_t b = dm_ptr(rd, c, map + 8);
    if (!b || !dm_u32(rd, c, map + 0x18, &n) || !n || n > 4096) return 0;
    for (uint32_t i = 0; i < n; i += 128) {
        const uint32_t m = n - i < 128 ? n - i : 128;
        if (rd(c, b + 8 * (uintptr_t)i, t, 8 * m) != 0) return 0;
        for (uint32_t j = 0; j < m; j++) if (t[j]) return t[j] < 1ull << 48 && !(t[j] & 7) && rd(c, (uintptr_t)t[j], nd, sizeof nd) == 0 && nd[1] < 1ull << 48 ? (uintptr_t)nd[1] : 0;
    }
    return 0;
}
/* the WAVEFORM view and its BEAT FX panel, on the screen or not */
static inline int dm_find_screen(us_read_fn rd, void *c, dm_screen *s)
{
    memset(s, 0, sizeof *s);
    const uintptr_t o = dm_only(rd, c, DM_VIEWS);
    if (!o || !dm_is(rd, c, o, DV_VIEWOBJ)) return 0;
    const uintptr_t m = dm_ptr(rd, c, o + 0x18), l = m && dm_is(rd, c, m, DV_VTM) ? dm_ptr(rd, c, m + 0x138) : 0;
    uint32_t n = 0;
    if (!l || !dm_u32(rd, c, m + 0x148, &n) || n > 64) return 0;
    for (uint32_t i = 0; i < n && !s->view; i++) { const uintptr_t v = dm_ptr(rd, c, l + 8 * (uintptr_t)i); if (v && dm_is(rd, c, v, DV_WAVE)) s->view = v; }
    if (!s->view) return 0;
    s->fx = dm_ptr(rd, c, s->view + 0x410), s->body = s->fx && dm_is(rd, c, s->fx, DV_FX) ? dm_ptr(rd, c, s->fx + 0x148) : 0;
    if (!s->body || !dm_is(rd, c, s->body, DV_FXBODY)) s->fx = s->body = 0;
    return 1;
}
/* what it shows now; each value read twice */
static inline void dm_look(us_read_fn rd, void *c, const dm_screen *s, dm_seen *o)
{
    uint32_t m = 9, again = 8;
    int32_t x[2] = { 0, 1 }, at[2] = { 0, 0 }; /* at: the body's x while closed, open */
    o->decks = 0, o->fx = -1;
    if (!s->view || !dm_is(rd, c, s->view, DV_WAVE)) return;
    if (dm_u32(rd, c, s->view + 0x3a8, &m) && dm_u32(rd, c, s->view + 0x3a8, &again) && m == again && m <= 2) o->decks = 2 + (int)m;
    if (!s->body || !dm_is(rd, c, s->fx, DV_FX) || !dm_is(rd, c, s->body, DV_FXBODY) || rd(c, s->fx + 0xd8, at, 8) != 0 || at[0] <= at[1]) return;
    for (int i = 0; i < 2; i++) if (rd(c, s->body + 0x20, &x[i], 4) != 0) return;
    if (x[0] >= at[1] && x[0] <= at[0]) o->fx = x[0] != x[1] ? 2 : x[0] == at[1] ? 1 : x[0] == at[0] ? 0 : 2;
}
/* tabscan's objects: 1 all of them, each checked as tabscan checks what it finds. f stays empty else */
static inline int dm_find(us_read_fn rd, void *c, const dm_screen *s, ts_found *f)
{
    ts_found n;
    memset(&n, 0, sizeof n), memset(f, 0, sizeof *f);
    const uintptr_t ic = dm_by_id(rd, c, DM_LIGHTS, DM_LIGHTS_ID), l = ic && dm_is(rd, c, ic, DV_LIGHTS) ? dm_ptr(rd, c, ic + 0x320) : 0;
    const uintptr_t st = s->view ? dm_ptr(rd, c, s->view + 0x220) : 0;
    if (!l || !st || dm_ptr(rd, c, ic + 0x328) != l + 4 * 8) return 0;
    for (int d = 0; d < 4; d++) {
        int a, b;
        ts_loop_state lp;
        uint32_t deck = 9;
        uint8_t no = 0;
        n.oa[d] = dm_by_id(rd, c, DM_ONAIR, DM_ONAIR_ID + (unsigned)d);
        const uintptr_t in = dm_by_id(rd, c, DM_DECKIN, DM_DECKIN_ID + (unsigned)d);
        if (!in || ts_on_air(rd, c, n.oa[d], d) < 0) return 0;
        n.bj[d] = in - 0x10;
        if (!ts_beatjump(rd, c, n.bj[d], d, &a, &b)) return 0;
        const uintptr_t k = dm_ptr(rd, c, l + 8 * (uintptr_t)d), u = k ? dm_ptr(rd, c, k + 0x28) : 0, e = k ? dm_ptr(rd, c, k + 0x30) : 0;
        if (!u || !dm_is(rd, c, k, DV_DECKLT) || rd(c, k + 0x20, &no, 1) != 0 || no != d + 1 || e <= u || e - u > 64 * 8) return 0;
        for (uintptr_t i = u; i < e && !n.lp[d]; i += 8) { const uintptr_t o = dm_ptr(rd, c, i); if (o && dm_is(rd, c, o, FW_LOOP_VT)) n.lp[d] = o; }
        if (ts_loop(rd, c, n.lp[d], d, &lp) < 0) return 0;
        const uintptr_t ds = dm_ptr(rd, c, st + 16 * (uintptr_t)d);
        if (!ds || !dm_is(rd, c, ds - 0x10, DV_DECKSTATE) || !dm_u32(rd, c, ds, &deck) || deck != (uint32_t)d) return 0;
        n.te[d] = dm_ptr(rd, c, ds + 0x10e0);
        if (ts_tempo(rd, c, n.te[d], d) < 0) return 0;
    }
    *f = n;
    return 1;
}
#endif
