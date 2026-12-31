/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef NS_STEMS_H
#define NS_STEMS_H
#include "view.h"
#include <math.h>
#include <string.h>

/* The producer stores watt_gain_q, including boosts. Keep zero energy
 * and the unpublished tail unchanged. The vertex shader uses the same
 * rounded, capped quotient (wave_att.h, watt_value). */
typedef struct {
    uint64_t mix;
    uint32_t seq, load, track, count, pads;
} stem_view;
static inline int stem_current(const ns_shared *s, int d, const stem_view *v)
{
    const ns_stems *p = s->stems+d;
    const ns_load *l = s->load+d;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    /* A new pad or knob value can wait for the next snapshot. A
     * revoked source or different set of buckets cannot. */
    return __atomic_load_n(&p->mix,__ATOMIC_ACQUIRE) && ns_u32(&p->seq) == v->seq &&
           ns_u32(&p->load)==v->load && ns_u32(&p->track)==v->track &&
           ns_gate(s,d) == ((uint64_t)v->load<<32 | ID_TRACK | NS_SOUND) && !ns_uncertain(s,d) &&
           !(ns_u32(&l->seq)&1) && ns_u32(&l->retry) != v->load &&
           ns_u32(&l->conflict) != v->load && ns_u32(&l->failed) != v->load;
}
/* A checked publication already IS the last confirmed mix. Never renew
 * its timestamp on the draw side or cache it past a producer revoke. */
#define STEM_WAVE_NS 1000000000LL
static inline stem_view stem_sample(const ns_shared *s, int d, unsigned load, int64_t now, int wave)
{
    const ns_stems *p = s->stems+d;
    stem_view v = {.seq=ns_u32(&p->seq)};
    if (!v.seq || (v.seq&1) || !(load & NS_NATIVE)) return (stem_view){0};
    const int64_t at = __atomic_load_n(&p->checked,__ATOMIC_ACQUIRE);
    /* The feeder can finish a new sample after the caller took now. */
    if (at <= 0 || now<0 || at-now > (wave ? 5000000 : 2000000) || now-at > (wave ? STEM_WAVE_NS : 50000000)) return (stem_view){0};
    v.mix = __atomic_load_n(&p->mix,__ATOMIC_ACQUIRE);
    /* One sample with the toggles, separate from the wave cache key. */
    v.pads = v.mix >> 48;
    v.mix &= (1ull<<48)-1;
    v.load = ns_u32(&p->load);
    v.track = ns_u32(&p->track);
    v.count = ns_u32(&p->count);
    const unsigned known = NS_SP_ON | NS_SP_PAGE2 | NS_SP_FX | 15 | (15 << NS_SP_PRESENT_SHIFT);
    if (v.pads && (!(v.pads & NS_SP_ON) || (v.pads & ~known))) return (stem_view){0};
    if ((v.mix & 0xf0) != 128 || load != v.load || !v.track ||
        !v.count || v.count > NS_PEAKS || !stem_current(s,d,&v)) return (stem_view){0};
    for (int k=0;k<4;k++) if ((v.mix>>(8+10*k)&1023) > 512) return (stem_view){0};
    return v;
}
/* Pad labels and other controls retain the short freshness test. */
static inline stem_view stem_get(const ns_shared *s,int d,unsigned load,int64_t now)
{
    return stem_sample(s,d,load,now,0);
}
static inline stem_view stem_wave_get(const ns_shared *s,int d,unsigned load,int64_t now)
{
    stem_view v=stem_sample(s,d,load,now,1);
    v.pads=0;
    return v;
}
static inline unsigned stem_q(stem_view v,int k) { return (unsigned)(v.mix>>(8+10*k)&1023); }
static inline unsigned stem_lit(stem_view v)
{
    if (!v.mix) return 0;
    unsigned tag = 16;
    for (int k=0;k<4;k++) if ((v.mix>>k&1) && stem_q(v,k)) tag |= 1u<<k;
    return tag;
}
static inline unsigned stem_value(uint32_t p, const unsigned gain[4])
{
    unsigned v=p&255, m=p>>8&255, b=p>>16&255, d=p>>24, all=v+m+b+d;
    if (!all) return 256;
    unsigned a=(v*gain[0]+m*gain[1]+b*gain[2]+d*gain[3]+all/2)/all;
    return a < 256 ? a : 256;
}

/* Pad movement is independent of gain. On an edge start at the last
 * displayed weight with a one-refresh head start, even on a reversal.
 * All subsequent samples use presentation time, including missed swaps. */
typedef struct {
    unsigned load, track, mask;
    int64_t at[4];
    float from[4], weight[4];
} stem_motion;
typedef struct { stem_view view; float gain[4]; int active; } stem_frame;
static inline stem_frame stem_move(stem_motion *m, stem_view v, int64_t now, int64_t period, int jump)
{
    stem_frame f = {.view=v};
    if (!v.mix) { *m = (stem_motion){0}; return f; }
    const int snap = jump || m->load != v.load || m->track != v.track;
    int centre=1;
    for (int k=0;k<4;k++) {
        const float to = (float)(v.mix>>k&1);
        if (snap) m->at[k]=0, m->weight[k]=to;
        else if ((m->mask ^ v.mix)>>k&1) {
            m->from[k]=m->weight[k];
            m->at[k]=now-(period > 0 && period <= 25000000 ? period : 16880000);
        }
        if (m->at[k]) {
            float u = 1.f-(float)(now-m->at[k])/150000000.f;
            if (u<=0 || u>1) m->at[k]=0, m->weight[k]=to;
            else m->weight[k]=to+(m->from[k]-to)*u*u*u;
        }
        f.gain[k] = m->weight[k]*stem_q(v,k);
        f.active |= f.gain[k] != 256.f;
        centre &= m->weight[k]==1.f && f.gain[k]>=249.f && f.gain[k]<=256.f;
    }
    /* All pads on, gains 249..256 including a resting knob at 973.
     * A deeper cut keeps all four original ratios. */
    if (centre && f.active) {
        f.active=0;
        for (int k=0;k<4;k++) f.gain[k]=256.f;
    }
    m->load=v.load, m->track=v.track, m->mask=(unsigned)v.mix&15;
    return f;
}

/* One RGBA byte tuple per visible track pixel, adjacent tuples overlap
 * for the two/four interpolation taps. Roll with the unmodified colour
 * strip. Weights and time are deliberately absent from the cache key. */
typedef struct {
    unsigned seq, count;
    int x, width, n, kind;
    float k;
    uint32_t p[NS_W+3];
} stem_strip;
/* nt_far samples one 3-band column. RGB and Blue keep the first
 * tallest sample of an interval (view.c, color_pixel). Use the
 * peaks at the source of that height, even at the widest zoom. */
static inline unsigned stem_bucket(nt_wave w, int x, float k)
{
    const double a=nt_column_at(x,k,w.kind ? k<=1 : w.resident);
    if (!(a>=0 && a<w.n)) return NS_PEAKS;
    int at=(int)a;
    if (w.kind && k>1) {
        int end=(int)fmin(w.n,floor((x+1.)*k));
        int high=nt_point(w,at).h;
        for (int j=at+1;j<end;j++) {
            int h=nt_point(w,j).h;
            if (h>high) high=h, at=j;
        }
    }
    return (unsigned)((uint64_t)at*NS_PEAKS/(unsigned)w.n);
}
static inline int stem_roll(stem_strip *r, const ns_stems *s, stem_view v,
                            nt_wave w, int x, int width, float k)
{
    const int kind=w.kind | w.resident<<2;
    int dx = r->seq == v.seq && r->count == v.count && r->width == width && r->n == w.n && r->kind == kind && r->k == k ? x-r->x : width;
    if (!dx) return 0;
    int first=0, end=width;
    if (dx > 0 && dx < width) {
        first=width-dx;
        memmove(r->p,r->p+dx,(size_t)first*4);
    } else if (dx < 0 && dx > -width) {
        end=-dx;
        memmove(r->p+end,r->p,(size_t)(width-end)*4);
    }
    for (int i=first;i<end;i++) {
        const unsigned j=stem_bucket(w,x+i,k);
        r->p[i]=j<v.count ? __atomic_load_n(s->peak+j,__ATOMIC_RELAXED) : 0;
    }
    r->x=x, r->width=width, r->n=w.n, r->kind=kind, r->k=k, r->seq=v.seq, r->count=v.count;
    return 1;
}

typedef struct {
    unsigned tag, scaled;
    uint16_t scale[CD_MAPW];
} stem_map;
typedef struct { stem_view key; stem_map map; } stem_cache;
/* Cards and BROWSE have their own threads. Average watt_value over each
 * column, not the ratio of two averages. Cache through playhead redraws. */
static inline void stem_overview(stem_cache *c, const ns_shared *s, int d, stem_view v, stem_map *out)
{
    if (!v.mix) { c->key=(stem_view){0}; out->tag=out->scaled=0; return; }
    if (c->key.mix != v.mix || c->key.seq != v.seq || c->key.load != v.load || c->key.count != v.count) {
        unsigned gain[4];
        c->map.tag=stem_lit(v);
        c->map.scaled=0;
        for (int k=0;k<4;k++) {
            gain[k]=v.mix>>k&1 ? stem_q(v,k) : 0;
            c->map.scaled |= gain[k]!=256;
        }
        if (c->map.scaled) for (int x=0;x<CD_MAPW;x++) {
            unsigned a=x*NS_PEAKS/CD_MAPW, e=(x+1)*NS_PEAKS/CD_MAPW, sum=0;
            for (unsigned j=a;j<e;j++)
                sum+=j<v.count ? stem_value(__atomic_load_n(s->stems[d].peak+j,__ATOMIC_RELAXED),gain) : 256;
            c->map.scale[x]=(uint16_t)((sum+(e-a)/2)/(e-a));
        }
        c->key=v;
    }
    if (!stem_current(s,d,&v)) { c->key=(stem_view){0}; out->tag=out->scaled=0; return; }
    *out=c->map;
}
#endif
