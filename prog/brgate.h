/* SPDX-License-Identifier: GPL-3.0-only
 * One clock across all the reader's doubts. Only G_NEW authorizes a
 * gesture. A frame is just the ground of the new page, never cached data. */
#ifndef NS_BRGATE_H
#define NS_BRGATE_H
#include <stdint.h>
#include "brmodel.h"
#define GATE_MS 400     /* list settling and the separate WAVEFORM handoff */
#define SOURCE_HOLD_MS 600
#define SOURCE_GAP_MS 150
#define SETTLE_MS 100
#define GATE_ALL_MS 5000
enum { G_STOCK, G_NEW, G_KEEP, G_WAIT, G_FRAME };
enum { G_SAME, G_CHANGED, G_PROBE }; /* unverified inner boundary cannot open a window */
enum { G_NO_BRIDGE, G_FROM_BROWSE, G_VIA_SOURCE };
enum { G_SOURCE_GAP=-2 }; /* rejected SOURCE sample, eligible for a short hold */
enum { G_VIEW_VETO=1, G_GAP_VETO };
typedef struct {
    int up, is, wait, bridge; /* only complete SOURCE and BROWSE can start one */
    int64_t came, since, hollow, source_until;
    int spent, veto, frame, pending, settling;
} br_gate;
static inline int gate_menu(unsigned flags)
{
    return flags & BR_FOREIGN_MENU ? BR_STOCK : BR_NOTYET;
}
static inline int gate_letters(int rc,int missing)
{
    return missing && rc==BR_GOOD ? BR_NOTYET : rc;
}
static inline void gate_shut(br_gate *g) { *g=(br_gate){0}; }
static inline int gate_step(br_gate *g,int64_t now,int screen,int rc,int hollow,int change,int wave)
{
    const int prior=g->is;
    const int moved=screen!=BS_NONE && screen!=prior;
    if (moved) {
        if (screen!=BS_BROWSE && screen!=BS_SOURCE && !g->source_until) g->bridge=G_NO_BRIDGE;
        else if (screen==BS_SOURCE && g->bridge==G_FROM_BROWSE) g->bridge=G_VIA_SOURCE;
        g->is=screen;
        g->came=now;
        g->hollow=0;
        if (g->veto==G_VIEW_VETO) g->veto=0;
        g->wait=!g->up && BS_OURS(screen) && (prior==BS_WAVE || g->wait) && wave>=2;
        g->pending=screen==BS_SHORT || screen==BS_SOURCE || prior==BS_SHORT || prior==BS_SOURCE ? 2 : 1;
        g->frame=0;
    }
    /* A single deadline survives rediscovery, a reversal and either
     * fault replacing the other. Never start it on a frame or a hole. */
    if (rc==G_SOURCE_GAP) {
        if (screen!=BS_SOURCE || !g->up || g->bridge!=G_VIA_SOURCE) rc=BR_STOCK;
        else if (!g->source_until) {
            g->source_until=now+SOURCE_GAP_MS;
            int64_t end=(g->since<0 ? 0 : g->since)+SOURCE_HOLD_MS;
            if (g->pending==2 && g->since && end<g->source_until) g->source_until=end;
        }
    }
    if (screen==BS_OTHER || (BS_OURS(screen) && rc==BR_STOCK) ||
        (g->source_until && now>=g->source_until && !(BS_OURS(screen) && rc==BR_GOOD && !hollow))) {
        /* Only a veto ending this hold follows us across list changes.
         * Otherwise the next view can show its own ground as before. */
        int veto=g->source_until || g->veto==G_GAP_VETO ? G_GAP_VETO : G_VIEW_VETO;
        *g=(br_gate){.is=screen,.came=g->came,.veto=veto};
        return G_STOCK;
    }
    if (screen==BS_WAVE) {
        if (moved) g->since=now;
        if (g->up && wave!=0 && wave!=3 && now-g->since<GATE_MS) return G_KEEP;
        *g=(br_gate){.is=BS_WAVE,.came=g->came};
        return G_STOCK;
    }
    if (!BS_OURS(g->is)) {
        if (g->up && now-g->since<GATE_MS) return G_KEEP;
        g->up=g->bridge=0;
        return G_STOCK;
    }

    /* Only an actual zero count or a real list with the cursor still
     * moving can settle. A previous tab or missing text never matures. */
    if (BS_OURS(screen) && rc==BR_GOOD) {
        if (g->settling!=hollow) g->hollow=0;
        g->settling=hollow;
        if (hollow!=BH_EMPTY && hollow!=BH_MOVES) g->hollow=0;
        else if (!g->hollow) g->hollow=now ? now : -1;
        if (!hollow || (g->hollow && now-(g->hollow<0 ? 0 : g->hollow)>=(hollow==BH_MOVES ? SETTLE_MS : GATE_MS))) {
            g->up=1;
            g->bridge=screen==BS_SOURCE ? G_VIA_SOURCE : screen==BS_BROWSE ? G_FROM_BROWSE : G_NO_BRIDGE;
            g->wait=g->spent=g->veto=g->frame=g->pending=0;
            g->since=g->source_until=0;
            return G_NEW;
        }
    } else g->hollow=0;
    /* Never re-cover a modal during rediscovery. */
    if (g->veto || g->spent) return G_STOCK;
    if (!g->since) g->since=now ? now : -1;
    int64_t age=now-(g->since<0 ? 0 : g->since);
    if (age>GATE_ALL_MS) {
        g->up=g->bridge=g->wait=g->frame=g->pending=0;
        g->since=g->source_until=0;
        g->spent=1;
        return G_STOCK;
    }
    if (screen!=BS_NONE && change==G_CHANGED && !g->frame) g->pending=2;
    if (g->source_until) return G_KEEP;
    /* A USB rebuild can redirect to BROWSE before the first list read.
     * Keep only a complete predecessor, on the original doubt clock.
     * Even a probe can retire these pixels, never open a window. */
    if (g->up && g->pending==2 && g->bridge==G_VIA_SOURCE) {
        if (age<SOURCE_HOLD_MS) return G_KEEP;
    } else if (change==G_PROBE || screen==BS_NONE) return g->up ? G_KEEP : G_WAIT;
    /* Ordinary list tabs can take several publications to settle.
     * Keep the last complete picture through that short transition. */
    if (g->pending!=2 && age<GATE_MS && (g->wait || g->up))
        return g->up ? G_KEEP : G_WAIT;
    if (!g->up || g->pending) {
        g->up=g->frame=1;
        g->bridge=g->wait=g->pending=0;
        return G_FRAME;
    }
    return G_KEEP;
}
#endif
