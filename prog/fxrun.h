/* SPDX-License-Identifier: GPL-3.0-only
 * The looks at what the mixer and the pads told EP147 (fx_map.h), in the thread of msgrun.c: 60 a second, two calls of the kernel each. The drawing thread takes the
 * word from here (fxr_word) and the cards' thread the pads. EP147's memory is only read. */
#ifndef NS_FXRUN_H
#define NS_FXRUN_H
#include "fx_map.h"
#include "fx_src.h"
#include "msgrun.h"
#include <stdatomic.h>
#include <time.h>
#include <unistd.h>
static _Atomic uint64_t g_fxr_word;    /* 0: not known */
static _Atomic int64_t g_fxr_at;       /* when it was last read */
static _Atomic int64_t g_fxr_pads_at;
static _Atomic uint8_t g_fxr_pads[2], g_fxr_n[2][8]; /* down now; how often each went down */
static int64_t fxr_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000LL + t.tv_nsec; }
#ifndef FXR_PAUSE
#define FXR_PAUSE() usleep(1500)
#endif
static void fxr_look(void (*say)(const char *f, ...))
{
    static fm_at at;
    static int64_t tried;
    static int found, lost, had;
    static uint8_t was[2];
    const int64_t t = fxr_ns();
    if (!at.ok) {
        if (tried && t - tried < 500000000LL) return;
        tried = t;
        if (!fm_find(&at)) { if (lost++ == 20) say("fx: not found in the deck program's memory: the tab goes by the mixer's frames alone"); return; }
        if (found++ < 5) say("fx: found in the deck program's memory: mixer %llx, X-PAD %llx, pads %llx", (unsigned long long)at.mixer, (unsigned long long)at.touch, (unsigned long long)at.pad[0][0]);
        had = 0;
    }
    fm_now n;
    int rc = 0;
    for (int k = 0; k < 4 && rc == 0; k++) rc = fm_look(&at, &n);
    if (rc < 0) { at.ok = 0; return; }
    if (!rc) return; /* the last word holds for a while (FXS_OLD) */
    /* EP147 writes a frame's values one after the other and tells its listeners in between: a new BPM can stand beside the old TIME for a moment. So what is new is looked at twice */
    if (n.fx != atomic_load_explicit(&g_fxr_word, memory_order_relaxed)) for (int k = 0; k < 3; k++) {
        fm_now m;
        FXR_PAUSE();
        rc = fm_look(&at, &m);
        if (rc < 0) { at.ok = 0; return; }
        if (!rc) continue;
        const int same = m.fx == n.fx;
        m.pads[0] |= n.pads[0] & (uint8_t)~was[0], m.pads[1] |= n.pads[1] & (uint8_t)~was[1]; /* a press seen by the first only */
        n = m;
        if (same) break;
    }
    const int64_t read = fxr_ns();
    atomic_store_explicit(&g_fxr_word, n.fx, memory_order_relaxed), atomic_store_explicit(&g_fxr_at, read, memory_order_release);
    for (int s = 0; s < 2; s++) {
        const uint8_t up = n.pads[s] & (uint8_t)~was[s];
        for (int k = 0; k < 8 && had; k++) if (up >> k & 1) atomic_fetch_add_explicit(&g_fxr_n[s][k], 1, memory_order_relaxed);
        was[s] = n.pads[s], atomic_store_explicit(&g_fxr_pads[s], n.pads[s], memory_order_relaxed);
    }
    had = 1, atomic_store_explicit(&g_fxr_pads_at, read, memory_order_release);
}
/* the drawing thread's: the word for the tab now */
uint64_t fxr_word(const ns_shared *S)
{
    static fxs s;
    static int was = -1, lines, apart;
    int from;
    const int64_t at = atomic_load_explicit(&g_fxr_at, memory_order_acquire), now = fxr_ns();
    const uint64_t mem = atomic_load_explicit(&g_fxr_word, memory_order_relaxed), filt = __atomic_load_n(&S->fx, __ATOMIC_ACQUIRE);
    const uint64_t w = fxs_pick(&s, now, mem, at, filt, __atomic_load_n(&S->fx_n, __ATOMIC_ACQUIRE), &from);
    if (from == FXS_DOUBT && !apart++ && H0.say) H0.say("fx: the memory says %016llx, the mixer's frames %016llx: the frames' goes while they come (told once)", (unsigned long long)mem, (unsigned long long)filt);
    if (from != was && lines < 40 && H0.say) lines++, H0.say("fx: the tab goes by %s", from == FXS_MEMORY ? "the deck program's memory" : from == FXS_FILTER ? "the mixer's frames" : from == FXS_DOUBT ? "the mixer's frames, which say another thing" : "nothing: neither is known");
    was = from;
    return w;
}
/* the cards' thread's: the pads that are down on a side, by the memory; n: how often each went down so far. What the mod's filter tells comes beside it: a pad that the
 * core or another mod keeps from EP147 is only there */
uint8_t fxr_pads(int side, uint8_t n[8])
{
    for (int k = 0; k < 8; k++) n[k] = atomic_load_explicit(&g_fxr_n[side][k], memory_order_relaxed);
    return fxr_ns() - atomic_load_explicit(&g_fxr_pads_at, memory_order_acquire) < FXS_OLD ? atomic_load_explicit(&g_fxr_pads[side], memory_order_relaxed) : 0;
}
#endif
