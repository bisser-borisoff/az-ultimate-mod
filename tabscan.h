/* SPDX-License-Identifier: GPL-3.0-only
 *
 * tabscan: finds and reads four kinds of objects of the deck program by its own memory: the left deck tab
 * widget (gui::waveform::DeckInfo2DeckFieldWidget: expanded or collapsed), the four per-deck BEAT JUMP
 * blocks (the control block of input_devices::DeckInputDeviceState: the jump size), the four per-deck ON AIR
 * states (usecase::onair::DeckState, the flag the stock red ON AIR plate is drawn from; research
 * docs/phrase-countdown/phrase-meter/q-onair-research.md) and the four per-deck loops (indicator_control::deck::Loop:
 * the loop the deck runs, what its stock loop sign shows; research docs/phrase-countdown/ring/loop-mem/report.md).
 * One read-only heap walk (the walker of unitscan.c) finds them all; every per-tick read goes through the read function and
 * re-validates the object, so a stale address reads as "invalid", never as a value. Firmware 2.00 only;
 * the caller gates on the firmware tag. It never writes memory and never dereferences a scanned address.
 */
#ifndef PJ_TABSCAN_H
#define PJ_TABSCAN_H

#include <stddef.h>
#include <stdint.h>

#include "unitscan.h"

#define FW_TAB_VT   0x309f8c0u     /* DeckInfo2DeckFieldWidget vtable word, firmware 2.00 */
#define FW_BJ_VT    0x31df538u     /* DeckInputDeviceState control block vtable word */
#define FW_OA_VT    0x2a15750u     /* usecase::onair::DeckState: its vtable words at +0x00, ... */
#define FW_OA_VT2   0x2a15798u     /* ... +0x08 ... */
#define FW_OA_VT3   0x2a157c0u     /* ... and +0x10 */
#define FW_LOOP_VT  0x31c37e8u     /* indicator_control::deck::Loop vtable word */
#define FW_TEMPO_VT  0x31df5a8u    /* a deck's playing state (its shared block): the word at its start ... */
#define FW_TEMPO_VT2 0x31df228u    /* ... and at +0x10 (docs/az-mods-2/tempo-range) */
#define FW_TSTATE_VT 0x31a13c8u    /* the shared block of a gui::TempoState, 0x10 before it */
#define FW_DIDS_VT  0x31dcf70u     /* input_devices::DeckInputDeviceState: the object a Loop's +0x68 points to */
/* The loops lie about 2.6 GiB into the walk (the emulator's whole walk was about 2.65 GiB, 250 ms): the walk goes this far */
#define TS_TOTAL_CAP ((uint64_t)4 << 30)
typedef struct {
    uintptr_t tab; uintptr_t bj[4];   /* 0 = not found (a block only when all four ids were found exactly once) */
    uintptr_t oa[4];                  /* the ON AIR states, as the blocks: all four or none */
    uintptr_t lp[4];                  /* the loops: all four, each id exactly once, in one array (0x280 apart), or none */
    int seen_tab, seen_bj[4];         /* valid widgets / valid blocks per deck id the scan saw (0 absent, over 1 ambiguous) */
    int seen_oa[4];
    int seen_lp[4];
    uintptr_t tr[4];                  /* next-screen: the decks' tempo ranges: all four or none */
    int seen_tr[4];
    uintptr_t te[4];                  /* the same ranges as the stock screen has them (gui::TempoState), from the fixed way only (direct.h) */
} ts_found;
/* A deck's loop as its Loop object holds it. num/den: the length in beats as the deck gives it ((den << 16) | num); num 0
 * = no musical size (a manual loop made with QUANTIZE off: its length is its in and out). in_ms / out_ms: track ms. */
typedef struct {
    int active, slip;                 /* slip: a SLIP LOOP pad is held (the SLIP button is not in this object) */
    int num, den;
    double in_ms, out_ms;             /* while active */
} ts_loop_state;
/* One read-only heap walk for the four kinds of object; fills f, returns the number of items found (0..13). */
int  ts_scan(us_read_fn rd, void *ctx, const us_range *r, int nr, ts_found *f, us_stats *st);
/* The same with the total cap given (ts_scan uses TS_TOTAL_CAP), as us_scan_cap. */
int  ts_scan_cap(us_read_fn rd, void *ctx, const us_range *r, int nr, ts_found *f, us_stats *st,
                 uint64_t cap);
/* Per-tick reads through rd, each re-validating the object. */
int  ts_tab_expanded(us_read_fn rd, void *ctx, uintptr_t tab);              /* 1 expanded, 0 collapsed, -1 invalid */
int  ts_beatjump(us_read_fn rd, void *ctx, uintptr_t blk, int deck, int *num, int *den);  /* 1 ok, 0 invalid */
int  ts_range(us_read_fn rd, void *ctx, uintptr_t obj, int deck);           /* the tempo fader's range: 6, 10, 16, 100 (WIDE); -1 invalid */
int  ts_tempo(us_read_fn rd, void *ctx, uintptr_t obj, int deck);           /* the same from a TempoState */
int  ts_on_air(us_read_fn rd, void *ctx, uintptr_t obj, int deck);          /* 1 the plate shows, 0 not, -1 invalid */
/* 1 ok (out filled); 0 the deck's object, but its fields are not a loop this read (a read across a change, a state not
 * known); -1 not the deck's live Loop object */
int  ts_loop(us_read_fn rd, void *ctx, uintptr_t obj, int deck, ts_loop_state *out);
/* The real-process wrappers used by the mod (open /proc/self/maps and /proc/self/mem read-only). */
/* stacks 0: without the ranges that look like thread stacks (3.1 of the 5.1 GiB on b.sr's deck, 2026-12-25: with them every walk
 * ran into the cap; the objects are the heap's). */
int  tab_scan(ts_found *f, us_stats *st, int stacks);
int  tab_mem_read(void *ctx, uintptr_t addr, void *buf, size_t n);          /* us_read_fn over a cached fd */

#endif
