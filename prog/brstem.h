/* SPDX-License-Identifier: GPL-3.0-only
 * The released 1.2.9 worker's answers. No remote pointers to follow,
 * no work submitted and no stick access. See core_image for the ID. */
#ifndef NS_BRSTEM_H
#define NS_BRSTEM_H
#include "brmodel.h"
#if BR_STEM_MARKS
typedef struct {
    uint32_t id, hash;
    uint8_t status, stale, queued, busy;
    int32_t count;
} bm_entry;
typedef struct { uint32_t id, hash; int32_t pct, phase; } bm_job;
_Static_assert(sizeof(bm_entry)==16 && sizeof(bm_job)==16,"1.2.9 stem marks");
typedef struct {
    uint32_t before, installed, stems, remote, enabled, mono, n;
    bm_job jobs[32];
    bm_entry probe[2*BR_ROWS][8];
    uint32_t after;
} bm_sample;
typedef struct { br_row *row; uint32_t id, hash; } bm_key;

/* sm_ent at 349b8 probes at most eight consecutive entries, wrapping
 * at 2048. Gather only these runs and the small pending queue. Check
 * the lock word on both sides without ever taking the core's lock. */
static int bm_read(uint64_t base, bm_sample *s, const bm_key *keys, int n)
{
    br_vec v[BR_VECS];
    _Static_assert(9+4*BR_ROWS<=BR_VECS,"mark vectors");
    int k=0;
#define BM_FIELD(off,field) v[k++]=(br_vec){base+(off),&s->field,sizeof s->field}
    BM_FIELD(0x1f14c8,before);
    BM_FIELD(0x1f3a48,installed);
    BM_FIELD(0x623878,stems);
    BM_FIELD(0x1f2984,remote);
    BM_FIELD(0x623890,enabled);
    BM_FIELD(0x623894,mono);
    BM_FIELD(0x1fa02c,n);
    BM_FIELD(0x1fa030,jobs);
    for (int i=0;i<n;i++) {
        unsigned pos=(keys[i].id*2654435761u ^ keys[i].hash)&2047u;
        unsigned len=pos>2040 ? 2048-pos : 8;
        v[k++]=(br_vec){base+0x554320+16*pos,s->probe[i],16*len};
        if (len<8) v[k++]=(br_vec){base+0x554320,s->probe[i]+len,16*(8-len)};
    }
    BM_FIELD(0x1f14c8,after);
#undef BM_FIELD
    return br_rdv(v,k)==k && !s->before && !s->after && s->installed==1 &&
        s->stems==1 && s->enabled<=1 && s->mono<=1 && s->remote<=1 && s->n<=32;
}
/* Bit 4 means a mark exists, bit 5 selects white. Low bits are the
 * four lit tiles. Waiting and uploading stay dim throughout. */
static unsigned bm_phase(int phase, int step)
{
    if (phase<0 || phase>3) return 0;
    if (phase==1) return 16u | ((1u<<step)-1);
    if (phase==2 && step) return 16u | (1u<<(step-1));
    return 16;
}
static unsigned bm_status(const bm_sample *s, const bm_key *key, int i, int step)
{
    int pl=!!(key->id & 0x80000000u);
    if (!pl && s->remote) for (unsigned j=0;j<s->n;j++) {
        const bm_job *job=s->jobs+j;
        if (job->id==key->id && job->hash==key->hash)
            return job->pct>=-1 && job->pct<=100 ? bm_phase(job->phase,step) : 0;
    }
    if (!s->enabled) return 0;
    for (int j=0;j<8;j++) {
        const bm_entry *e=&s->probe[i][j];
        if (!e->status) break;
        if (e->id!=key->id || e->hash!=key->hash) continue;
        if (e->stale || e->queued || e->status>5 || e->busy>2) return 0;
        if (pl && e->busy && s->remote) return bm_phase(e->busy==2,step);
        return e->status==3 || (pl && e->status==5) ? 31 : 0;
    }
    return 0;
}
static int bm_update(br_model *m, uint64_t base, int64_t now_ms)
{
    if (m->view!=BV_LIST && m->view!=BV_PANES) return 0;
    static bm_sample a,b; /* reader only */
    bm_key keys[2*BR_ROWS];
    int n=0, changed=0;
    unsigned media=(m->media>>32)&65535;
    for (int p=0;p<=(m->view==BV_PANES);p++) {
        br_list *l=m->l+p;
        for (int i=0;i<l->n;i++) {
            br_row *r=l->row+i;
            int pl=!l->tracks && r->rec_kind==8;
            if (!base || (m->media&255)!=1 || (media&31)!=2 || !r->held || !r->id ||
                r->id>=0x80000000u || !r->ep_hash || !*r->title || strlen(r->title)>=159 ||
                (!pl && !(l->tracks && r->rec_kind==4))) {
                changed |= !!r->stem;
                r->stem=0;
                continue;
            }
            keys[n++]=(bm_key){r,r->id | (pl ? 0x80000000u : 0),
                r->ep_hash ^ (pl ? media*2654435761u : 0)};
        }
    }
    if (!n) return changed;
    int ok=bm_read(base,&a,keys,n) && bm_read(base,&b,keys,n) &&
        !memcmp(&a,&b,offsetof(bm_sample,probe)+n*sizeof a.probe[0]);
    for (int i=0;i<n;i++) {
        unsigned mark=ok ? bm_status(&a,&keys[i],i,(int)(now_ms/300%5)) : 0;
        if (mark && a.mono) mark|=32;
        changed |= keys[i].row->stem!=mark;
        keys[i].row->stem=(uint8_t)mark;
    }
    return changed;
}
#endif
#endif
