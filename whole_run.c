/* SPDX-License-Identifier: GPL-3.0-only */
#include "whole_run.h"
#pragma GCC diagnostic ignored "-Wunused-function" /* the headers have more than is needed here */
#include <time.h>
#include "deckplace.h"
#include "tabscan.h"
#include "tempo_ep.h"

#define WB_FW "ep147-9e9454e357389ece"
static const char *MOD_ID = "";

static const az_core_v1 *C;
static wb_engine g_tempo;
static _Atomic int g_tempo_ready;

static void tempo_recompute(void *self) { wb_run(&g_tempo, self); }
int wr_ready(void) { return g_tempo_ready; }

static int64_t now_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000000LL + t.tv_nsec;
}

unsigned wr_land(void)
{
    unsigned on = 0;
    for (int i = 0; i < 4 && g_tempo.mode; i++) on |= (unsigned)(g_tempo.deck[i].tc && g_tempo.deck[i].bpm_bits) << i;
    return on;
}
void wr_deck(int deck) { if ((unsigned)deck < 4) atomic_fetch_add(&g_tempo.deck[deck].load, 1); }

/* Only the worker touches these. A successful search finds all four.
 * Keep using the other three when one unit has to be found again. */
static uintptr_t g_unit[4];

static void units_step(us_read_fn rd, long t)
{
    static long at = -100000;
    uintptr_t u[4];
    if (t - at < 500) return;
    at = t;
    if (dp_find(rd, NULL, u)) memcpy(g_unit, u, sizeof u);
}

/* A failed system read is different from reading a changed object. */
static int observe(void *ctx, uintptr_t a, void *buf, size_t n)
{
    if (!tab_mem_read(NULL, a, buf, n)) return 0;
    *(int *)ctx = 1;
    return -1;
}

void wr_watch(void)
{
    if (!g_tempo_ready) return;
    static unsigned turn;
    static wb_source seen[4];
    static int missed[4];
    const unsigned i = turn++ % 4;
    wb_deck *d = &g_tempo.deck[i];
    const unsigned load = d->load;
    if (!g_tempo.mode && !d->last) {
        /* Off may arrive between the first setter and recording last.
         * Withdraw the curve without erasing an in-flight handback.
         * With no pair the hook passes through without reading EP. */
        seen[i] = (wb_source){0};
        missed[i] = 0;
        if (d->bpm_bits) d->bpm_bits = 0;
        return;
    }
    if (!g_unit[i]) units_step(tab_mem_read, now_ns() / 1000000);
    int failed = !g_unit[i];
    wb_source s = failed ? (wb_source){0} : wb_probe(observe, &failed, g_unit[i], i);
#ifdef NS_TEST
    { static unsigned n; if (n++ % 100 < 4) C->log(MOD_ID, "wr deck %u mode %d unit %lx failed %d tc %lx track %lx bpm %.6f load %u/%u", i + 1, (int)g_tempo.mode, (unsigned long)g_unit[i], failed, (unsigned long)s.tc, (unsigned long)s.track, s.bpm, load, (unsigned)d->observed); }
#endif
    s.load = load;
    if (d->load != load || (d->tc && d->observed != load))
        wb_publish(d, (wb_source){0});
    if (d->load != load) {
        seen[i] = (wb_source){0};
        return;
    }
    if (failed) {
        /* One missed turn costs no hold. The hook still checks load,
         * current track, manual state and both sinks on every call. */
        seen[i] = (wb_source){0};
        if (!missed[i]) { missed[i] = 1; return; }
        d->bpm_bits = 0;
        g_unit[i] = 0;
        return;
    }
    missed[i] = 0;
    const wb_source prev = seen[i];
    seen[i] = s;
    if (!s.track || (d->tc && !wb_current(d, s))) {
        wb_publish(d, (wb_source){0});
        if (!s.tc) g_unit[i] = 0; /* an empty player still has a valid unit */
        return;
    }
    if (wb_current(d, s) && d->bpm_bits == wb_bits(s.bpm)) return;
    /* A changed or invalid grid stops capture immediately. Wait for
     * two complete agreeing observations before (re)enabling it. */
    if (!s.bpm || prev.load != load || prev.tc != s.tc || prev.track != s.track ||
        prev.bpm != s.bpm || prev.core != s.core || prev.adjust != s.adjust || prev.state != s.state) {
        d->bpm_bits = 0;
        return;
    }
    wb_publish(d, s);
    C->log(MOD_ID, "Whole BPM: deck %d, constant grid %.5f", i + 1, s.bpm);
}

/* UI thread. One check per deck and load after a non-stock whole has
 * settled. The SDK's live double updates on a slower clock (~250 ms).
 * A diagnostic only, never feedback into the fader. */
void wr_tick(int mode, int64_t t)
{
    if (!g_tempo_ready) return;
    static int64_t since[4];
    static int held[4], reported[4];
    static unsigned seen[4];
    static uint64_t grid[4];
    const int was = g_tempo.mode;
    g_tempo.mode = mode; /* off while a whole tempo is held: it stays until the fader moves, so that the sound does not step */
    for (int i = 0; i < 4; ++i) {
        wb_deck *d = &g_tempo.deck[i];
        const unsigned seq = d->seq;
        const uint64_t pair = d->last, bits = d->bpm_bits;
        if (mode != was || seq != seen[i] || grid[i] != bits) {
            reported[i] = held[i] = 0;
            seen[i] = seq;
            grid[i] = bits;
        }
        if (!mode) continue;
        if (reported[i] || !AZ_HAS(C, deck_bpm)) continue;
        float sample[2];
        double bpm;
        memcpy(sample, &pair, 8);
        memcpy(&bpm, &bits, 8);
        int n = 0;
        if (pair && !(seq & 1) && seq == d->seq && d->observed == d->load && bpm >= 60 && bpm <= 200) {
            n = (int)(bpm * (1. + sample[1]) + .5);
            if (sample[1] != (float)((n - bpm) / bpm)) n = 0;
        }
        if (held[i] != n) held[i] = n, since[i] = t;
        if (!n || t - since[i] < 1000000000LL) continue;
        const double live = C->deck_bpm(i);
        if (wb_hundredths(live) < 0) continue;
        C->log(MOD_ID, "Whole BPM: deck %d, target %d, live %.6f (%d hundredths)", i+1, n, live, wb_hundredths(live));
        reported[i] = 1;
    }
}

int wr_init(const az_core_v1 *core, const char *id)
{
    C = core, MOD_ID = id;
    const char *tag = AZ_HAS(C, fw_tag) ? C->fw_tag() : NULL;
    if (!tag || strcmp(tag, WB_FW) || !AZ_HAS(C, claim_hook) || !wb_code_ok(tab_mem_read, NULL)) {
        C->log(MOD_ID, "Whole BPM: not here (another firmware, or the tempo code was changed, by tempo-range for one)");
        return 0;
    }
    g_tempo.adjust = (wb_sink_fn)(uintptr_t)WB_ADJUST;
    g_tempo.set = (wb_sink_fn)(uintptr_t)WB_SET;
    if (C->claim_hook(MOD_ID, WB_RECOMPUTE, (void *)tempo_recompute, (void **)&g_tempo.original) != 0) {
        C->log(MOD_ID, "Whole BPM: the hook was refused or is another mod's (tempo-range?)");
        return 0;
    }
    g_tempo_ready = 1;
    C->log(MOD_ID, "Whole BPM: ready, with two decimals");
    return 1;
}
