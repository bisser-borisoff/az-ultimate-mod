/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef NS_LIVE_CUES_H
#define NS_LIVE_CUES_H
#include <stddef.h>
#include "../shared.h"
/* An independent snapshot of the playable pads. No foreign pointers. */
typedef struct { int32_t ms; uint32_t rgb:24, loop:1, on:1; } ns_pad;
typedef struct { ns_pad pad[8]; int checked; int32_t end_ms[8]; } ns_bank;
_Static_assert(sizeof(ns_pad) == 8, "one atomic word per cue");

static inline int ns_bank_matches(const ns_bank *bank, const ns_pilot_view *v)
{
    if (!v->pad || !bank->checked) return 1;
    if (v->pad > 8) return 0;
    const ns_pad p = bank->pad[v->pad-1];
    return p.on && p.ms >= 0 && (unsigned)p.ms + 1 == v->target_ms;
}

static inline void ns_bank_put(ns_bank_slot *p, const ns_bank *bank, uint64_t gate, uint32_t order, int64_t at)
{
    uint32_t next = (ns_u32(&p->seq) | 1) + 1;
    if (!next) next = 2;
    __atomic_store_n(&p->seq, next-1, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    __atomic_store_n(&p->order, order, __ATOMIC_RELAXED);
    __atomic_store_n(&p->gate, gate, __ATOMIC_RELAXED);
    __atomic_store_n(&p->at_ms, at, __ATOMIC_RELAXED);
    for (int i=0; i<8; i++) {
        uint64_t word;
        __builtin_memcpy(&word, &bank->pad[i], sizeof word);
        __atomic_store_n(&p->pad[i], word, __ATOMIC_RELAXED);
        __atomic_store_n(&p->end_ms[i], bank->end_ms[i], __ATOMIC_RELAXED);
    }
    __atomic_store_n(&p->seq, next, __ATOMIC_RELEASE);
}

/* Only painters may bridge an interrupted publication. Each reader
 * owns its copy. Never use a held picture to authorize a jump. */
typedef struct { ns_bank bank; uint64_t gate; uint32_t order; int64_t at; } ns_bank_hold;
static inline int ns_bank_sample(const ns_shared *s, int d, int64_t now, int64_t since,
                                 ns_bank *out, ns_bank_hold *paint)
{
    const ns_bank_slot *p = &s->bank[d];
    const uint32_t seq = ns_u32(&p->seq);
    *out = (ns_bank){.checked=1};
    if (!seq) return 0;
    const int64_t at = __atomic_load_n(&p->at_ms, __ATOMIC_RELAXED);
    const uint64_t gate = __atomic_load_n(&p->gate, __ATOMIC_RELAXED);
    const uint32_t order = __atomic_load_n(&p->order, __ATOMIC_RELAXED);
    if ((seq | order) & 1 || at <= 0 || now<0 || at < since || at-now > (paint ? 10 : 0) || now-at > 300) return -1;
    ns_bank bank = {.checked=1};
    for (int i=0; i<8; i++) {
        uint64_t word = __atomic_load_n(&p->pad[i], __ATOMIC_RELAXED);
        __builtin_memcpy(&bank.pad[i], &word, sizeof word);
        bank.end_ms[i] = __atomic_load_n(&p->end_ms[i], __ATOMIC_RELAXED);
    }
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if (seq != ns_u32(&p->seq) || gate != ns_gate(s,d) ||
        order != ns_u32(&s->load[d].seq) || ns_uncertain(s,d)) return -1;
    *out = bank;
    if (paint) *paint = (ns_bank_hold){bank,gate,order,at};
    return 1;
}
/* 0 before the companion supplies a bank, -1 if a published bank is
 * uncertain. An observed empty bank is a successful, authoritative read. */
static inline int ns_bank_read(const ns_shared *s, int d, int64_t now, int64_t since, ns_bank *out)
{
    return ns_bank_sample(s,d,now,since,out,NULL);
}
static inline int ns_bank_paint(const ns_shared *s, int d, int64_t now, int64_t since,
                                ns_bank *out, ns_bank_hold *h)
{
    int status=ns_bank_sample(s,d,now,since,out,h);
    if (status==1) return 1;
    /* One missed 60 ms gather, including the lane's presentation lead.
     * Age the publication itself. A miss never extends its lifetime. */
    if (status<0 && h->at && h->at>=since && now>=h->at && now-h->at<=180 &&
        ns_confirmed(h->gate) && ns_gate(s,d)==h->gate &&
        ns_u32(&s->load[d].seq)==h->order && !ns_uncertain(s,d)) {
        *out=h->bank;
        return 1;
    }
    h->at=0;
    return status;
}

typedef struct { ns_pilot_view v; uint32_t order; int64_t at; } ns_pilot_hold;
static inline int ns_pilot_paint(const ns_shared *s, int d, int64_t now, ns_pilot_view *v,
                                 ns_pilot_hold *h)
{
    const unsigned seq=ns_u32(&s->pilot[d].seq), order=ns_u32(&s->load[d].seq);
    if (ns_pilot_get(s,d,v)) {
        *h=(ns_pilot_hold){*v,order,now};
        return 1;
    }
    /* Only a writer in flight. A completed clear or refusal wins now. */
    const unsigned end=ns_u32(&s->pilot[d].seq);
    if (end && ((end&1) || end!=seq) && h->at && now>=h->at && now-h->at<=40000000 &&
        !(order&1) && order==h->order && order==ns_u32(&s->load[d].seq) &&
        ns_gate(s,d)==((uint64_t)h->v.gen<<32 | ID_TRACK | NS_SOUND) && !ns_uncertain(s,d)) {
        *v=h->v;
        return 1;
    }
    h->at=0;
    return 0;
}
#endif
