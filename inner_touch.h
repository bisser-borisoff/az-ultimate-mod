/* SPDX-License-Identifier: GPL-3.0-only
 * The SOURCE tabs and both LOAD controls require a checked dispatch.
 * The callback never reads EP, waits for a lock, or queues a row gesture.
 * Used by next-screen.c and the companion. */
#ifndef NS_INNER_TOUCH_H
#define NS_INNER_TOUCH_H
#include "shared.h"
#include "inner_flags.h"
#define NS_LIST_SHORT (1u<<6)
#define NS_LIST_SOURCE (1u<<7)
#define NS_LIST_BEFORE (1u<<8)
#define NS_LIST_INNER (NS_LIST_SHORT|NS_LIST_SOURCE|NS_LIST_BEFORE)
#define NS_LIST_PANE 9
#define NS_LIST_BLANK (1u<<11)
#define NS_LIST_HOLE (1u<<12) /* beside the list the deck itself is to be seen */
#if BR_INNER
/* Index zero is never a face. Keep the shared ABI: the reader stamps
 * since[0] with generation and last good millisecond, the mod writes
 * face[0] only for SHORTCUT feedback. A delayed painter cannot renew it. */
static inline void ns_inner_live(ns_shared *s, uint32_t generation, int64_t at)
{
    uint64_t stamp = (uint64_t)generation<<32 | (uint32_t)(at/1000000);
    __atomic_store_n(&s->touch.since[0], generation ? (int64_t)stamp : 0, __ATOMIC_RELEASE);
}
static inline int ns_inner_fresh(const ns_shared *s, uint32_t generation, int64_t at)
{
    uint64_t stamp = (uint64_t)__atomic_load_n(&s->touch.since[0], __ATOMIC_ACQUIRE);
    return stamp && (stamp>>32)==generation && (uint32_t)(at/1000000)-(uint32_t)stamp<50 &&
        __atomic_load_n(&s->br_want,__ATOMIC_ACQUIRE)==1;
}
static inline int ns_inner_ready(const ns_shared *s, uint64_t id, int64_t at)
{
    return ns_inner_fresh(s,(uint32_t)(id>>32),at) && ns_seen(s,id,at) && ns_face(s,NS_LIST)==id;
}
enum { INNER_PASS=-1, INNER_BLOCK=1, INNER_TAB=4, INNER_PILOT=7, INNER_BPM=8 };
/* 1 Track, 2 Phrase, 3 Scan, 4 Repeat / Skip. */
static inline int inner_switch(int x,int y)
{
    if (y<SH_PILOT_Y || y>=SH_PILOT_Y+SH_PILOT_H) return 0;
    int second=x>=SH_SEARCH_X, at=x-(second?SH_SEARCH_X:SH_TRACK_X);
    if (at<0 || at>=SH_PILOT_W) return 0;
    return 1+2*second+(at>=SH_PILOT_W/2);
}
/* The painted pill is slightly smaller than the stock hit rectangle. */
static inline int inner_load(int pane, int x, int y)
{
    return (!pane && x>=1016 && x<1258 && y>=82 && y<130) ||
           (pane==2 && x>=671 && x<1249 && y>=613 && y<673);
}
static inline int inner_tab(int pane, int x, int y)
{
    if (y<82 || y>=130) return -1;
    if (x>=655 && x<952) return (x-655)/99;
    if (pane && x>=960 && x<1258) {
        return pane==2 && x>=1109 ? 5 : 3;
    }
    return -1;
}
static inline int ns_inner_route(const ns_shared *s, uint64_t id, int x, int y, int64_t at)
{
    if (!ns_inner_ready(s,id,at)) return INNER_BLOCK;
    if (y<70 || (ns_has(id,NS_LIST_SHORT) && ns_has(id,NS_LIST_HOLE))) return INNER_PASS;
    /* The complete stock Waveform group stays covered even when
     * Pilot is disabled or the finger lands between the switches. */
    if (ns_has(id,NS_LIST_SHORT) && x>=624 && y<238)
        return (ns_said(id)&SH_PILOT_LIVE) && inner_switch(x,y) ? INNER_PILOT : INNER_BLOCK;
    /* The stock time widget ends at 607. Its five buttons and the
     * whole visible Vinyl card are above this cut, including Fine Vinyl. */
    if (ns_has(id,NS_LIST_SHORT) && x>=SH_CARD_X && x<SH_CARD_X+SH_CARD_W &&
        y>=SH_CARD_Y && y<SH_CARD_Y+SH_CARD_H)
        return x>=SH_BPM_X && x<SH_BPM_X+SH_BPM_W && y>=SH_BPM_Y && y<SH_BPM_Y+SH_BPM_H ?
            INNER_BPM : INNER_BLOCK;
    if (ns_has(id,NS_LIST_BEFORE)) return INNER_BLOCK;
    if (ns_has(id,NS_LIST_SOURCE)) {
        /* The low ten bits are the clipped left slot's exclusive bottom,
         * relative to y=70. The right table has at most six 93px slots,
         * so cannot scroll in 563px. Zero means absent in either field. */
        const unsigned skip=ns_said(id);
        const int end=70+(int)(skip&1023), row=(int)(skip>>10);
        if (x<640 && y<703 && y>=end-90 && y<end) return INNER_BLOCK;
        if (x>=640 && row && y>=140+93*(row-1) && y<140+93*row) return INNER_BLOCK;
    }
    if (ns_has(id,NS_LIST_SOURCE) && x>=640) {
        if (ns_has(id,NS_LIST_HOLE)) return INNER_PASS;
        if (ns_has(id,NS_LIST_BLANK)) return INNER_BLOCK;
        int pane=(int)(id>>(4+NS_LIST_PANE))&3;
        if (inner_load(pane,x,y))
            return ns_u32(&s->touch.relay) && __atomic_load_n(&s->pr_finger,__ATOMIC_ACQUIRE) ? INNER_TAB : INNER_BLOCK;
        if (pane==2 && x>=671 && x<1250 && y>=613 && y<673) return INNER_BLOCK;
        if (y<140) {
            int tab=inner_tab(pane,x,y);
            if (tab<0 || tab==pane || tab==3 || !ns_u32(&s->touch.relay) ||
                !__atomic_load_n(&s->pr_finger,__ATOMIC_ACQUIRE)) return INNER_BLOCK;
            return INNER_TAB;
        }
    }
    return INNER_PASS;
}
#endif
#endif
