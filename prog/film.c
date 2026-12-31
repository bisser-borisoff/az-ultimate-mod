/* SPDX-License-Identifier: GPL-3.0-only */
#define _GNU_SOURCE
#include "film_ring.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/vfs.h>
#include <linux/magic.h>
#endif
film_ring *film_ram;
int film_on;

void film_start(int64_t epoch)
{
    /* New inode on each launch. Never truncate a mapping under the sender.
     * Reserve and fault in the RAM before any picture thread starts. */
#ifdef __linux__
    struct statfs fs;
    if (statfs("/dev/shm",&fs) || fs.f_type!=TMPFS_MAGIC) return;
#endif
    char path[]=FILM_PATH ".XXXXXX";
    int fd=mkstemp(path);
    if (fd<0) return;
    size_t size=film_bytes();
#ifdef __linux__
    if (posix_fallocate(fd,0,size)) goto out;
#else
    if (ftruncate(fd,size)) goto out;
#endif
    film_ring *r=mmap(NULL,size,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
    if (r==MAP_FAILED) goto out;
    memset(r,0,size);
    r->epoch=epoch;
    r->bytes=size;
    r->magic=FILM_MAGIC;
    if (rename(path,FILM_PATH)) munmap(r,size);
    else film_ram=r, film_on=1;
out:
    close(fd);
    if (!film_on) unlink(path);
}
void film_stop(void) { if (film_on) atomic_store(&film_ram->done,1); }

/* Reserve before overwriting, publish only after the last byte. Each writer
 * owns its lane. No allocation, retry, clock, file, lock or reader cursor.
 * The cards and list writers can publish a group with a single release. */
static uint64_t written[FL_CHANNELS];
static unsigned char *begin(int lane, int kind, size_t n)
{
    film_log *l=&film_ram->log[lane];
    size_t cap=film_mb[lane]<<20;
    uint64_t pos=atomic_load_explicit(&l->reserved,memory_order_relaxed);
    if (pos%cap+n>cap) pos+=cap-pos%cap;
    uint64_t seq=++written[lane];
    film_entry *e=&l->index[seq%FILM_INDEX];
    atomic_store_explicit(&e->seq,0,memory_order_relaxed);
    atomic_store_explicit(&l->reserved,pos+((n+7)&~(size_t)7),memory_order_relaxed);
    atomic_thread_fence(memory_order_seq_cst);
    atomic_store_explicit(&e->start,pos,memory_order_relaxed);
    atomic_store_explicit(&e->kind,kind,memory_order_relaxed);
    atomic_store_explicit(&e->size,n,memory_order_relaxed);
    return film_ram->data+film_offset(lane)+pos%cap;
}
static void finish(int lane)
{
    uint64_t seq=written[lane];
    atomic_store_explicit(&film_ram->log[lane].index[seq%FILM_INDEX].seq,seq,memory_order_release);
}
static void publish(int lane) { atomic_store_explicit(&film_ram->log[lane].end,written[lane],memory_order_release); }
static void add(int lane,int kind,const void *p,size_t n)
{
    memcpy(begin(lane,kind,n),p,n);
    finish(lane);
}
static void event(int lane,int kind,const void *p,size_t n) { add(lane,kind,p,n); publish(lane); }
void film_hand_batch(const void *p,size_t n)
{
    if (n && n<=(film_mb[FL_HANDS]<<20)) event(FL_HANDS,FT_HAND,p,n);
}
static unsigned char *append(unsigned char *dst,const void *src,size_t n)
{
    if (n) memcpy(dst,src,n);
    return dst+n;
}
void film_picture(film_frame *f, const scene *s)
{
    /* Acquire the dependent producers first (a card may be about a new load). */
    for (int i=FL_FRAME-1;i>=0;i--) f->through[i]=atomic_load_explicit(&film_ram->log[i].end,memory_order_acquire);
    const int lanes=f->screen==FILM_WAVE ? (f->decks==4 ? 4 : 2) : 0;
    size_t n=sizeof *f;
    if (lanes) {
        memcpy(f->tail,&s->shown,sizeof f->tail);
        memset(f->tail+offsetof(scene,fx.beat)-offsetof(scene,shown),0,sizeof s->fx.beat);
        if (s->fx.beat) {
            unsigned i=0;
            while (i+1<sizeof f->beat && s->fx.beat[i]) f->beat[i]=s->fx.beat[i],i++;
            f->beat[i]=0;
        } else f->beat[0]=0;
    }
    for (int i=0;i<lanes;i++) {
        const sc_lane *a=s->l+i;
        n+=offsetof(sc_lane,beat)+a->nbeat*sizeof(sc_beat)+offsetof(sc_lane,voc)-offsetof(sc_lane,ncue)+a->nvoc*sizeof(sc_voc);
    }
    unsigned char *o=append(begin(FL_FRAME,FT_FRAME,n),f,sizeof *f);
    for (int i=0;i<lanes;i++) {
        const sc_lane *a=s->l+i;
        o=append(o,a,offsetof(sc_lane,beat)+a->nbeat*sizeof(sc_beat));
        o=append(o,&a->ncue,offsetof(sc_lane,voc)-offsetof(sc_lane,ncue)+a->nvoc*sizeof(sc_voc));
    }
    finish(FL_FRAME);
    publish(FL_FRAME);
}
void film_columns(int deck,unsigned gen,ns_track *t)
{
    static unsigned serial;
    film_track x={deck,t->n,t->rgb!=NULL,t->pwv5!=NULL,t->pwv3!=NULL,gen,0,0};
    if (t->n<1 || t->n>GT_MAX_COLS) return;
    if (t->stream_ms) {
        /* Same generation can grow, switch provider/colour, and finally
         * become a file. Only the reader writes the owner's cursor. */
        ns_track *owner=t->owner;
        if (!owner->film_series) owner->film_series=++serial;
        t->film_series=x.series=owner->film_series;
        x.first=owner->film_sent;
        if (x.first>=x.n) return;
        owner->film_sent=x.n;
    }
    size_t n=x.n-x.first;
    size_t a=x.bands*n*3,b=x.rgb*n*2,c=x.blue*n;
    unsigned char *o=begin(FL_TRACK,x.series?FT_STREAM:FT_TRACK,sizeof x+a+b+c);
    o=append(o,&x,sizeof x);
    if (a) o=append(o,t->rgb+3*x.first,a);
    if (b) o=append(o,t->pwv5+2*x.first,b);
    if (c) append(o,t->pwv3+x.first,c);
    finish(FL_TRACK);
    publish(FL_TRACK);
}
void film_panel(unsigned id,const in_model *m,const uint32_t *cover,int w,int h)
{
    if (!cover || w<1 || h<1 || w>IN_COVER || h>IN_COVER) w=h=0;
    film_info x={*m,id,w,h};
    unsigned char *o=begin(FL_INFO,FT_INFO,sizeof x+w*h*4);
    append(append(o,&x,sizeof x),cover,w*h*4);
    finish(FL_INFO);
    publish(FL_INFO);
}
void film_effect(int ticket,const sg_model *m)
{
    film_fx x={ticket,*m};
    event(FL_FX,FT_FX,&x,sizeof x);
}
void film_sheet(const sg_sheet *m) { event(FL_FX,FT_SHEET,m,sizeof *m); }
void film_message(int browse,unsigned id,int n,const char lines[][208],int error,int deck)
{
    film_msg x={.n=n,.error=error,.deck=deck,.id=id};
    memcpy(x.lines,lines,n*sizeof x.lines[0]);
    event(browse?FL_BMSG:FL_MSG,browse?FT_BMSG:FT_MSG,&x,sizeof x);
}
void film_top(const tp_model *m) { event(FL_TOP,FT_TOP,m,sizeof *m); }
void film_recording(int64_t stamp,int on)
{
    static int prev=-1;
    if (prev==on) return;
    film_rec r={stamp,on};
    event(FL_TOP,FT_REC,&r,sizeof r);
    prev=on;
}
static film_card *last_card;
void film_step(int form,int slot,const cd_in *in,const cd_track *t,int most,int reset)
{
    static cd_track cached[4];
    static int valid[4];
    int d=in->deck;
    if (t && (!valid[d] || memcmp(&cached[d],t,sizeof *t))) {
        cached[d]=*t;
        valid[d]=1;
        film_map x={d,*t};
        x.map.mark=NULL; /* the 48px artwork belongs to the live process */
        add(FL_CARDS,FT_MAP,&x,sizeof x);
    }
    last_card=(film_card *)begin(FL_CARDS,FT_CARD,sizeof *last_card);
    *last_card=(film_card){*in,form,slot,most,t!=NULL,reset,0};
    finish(FL_CARDS);
}
void film_hold(int hold) { last_card->hold=hold; }
void film_cards_done(void) { publish(FL_CARDS); }
void film_list_info(const ib_model *m,const ib_wave *g,const uint32_t *cover)
{
    film_ib x={.m=*m,.cover=cover!=NULL};
    if (g) {
        x.g=*g;
        x.g.h=NULL; x.g.rgb=NULL; x.g.row=NULL;
        x.heights=g->h ? 3*g->cols : 0;
        x.rgb=g->rgb ? NT_PWV4*sizeof(nt_preview) : 0;
        x.row=g->row ? sizeof(nt_raster) : 0;
    }
    size_t size=x.cover*BR_COVER*BR_COVER*4;
    unsigned char *o=begin(FL_LIST,FT_IB,sizeof x+x.heights+x.rgb+x.row+size);
    o=append(o,&x,sizeof x);
    if (g) {
        o=append(o,g->h,x.heights);
        o=append(o,g->rgb,x.rgb);
        o=append(o,g->row,x.row);
    }
    append(o,cover,size);
    finish(FL_LIST);
}
/* Never persist a SOURCE model (brinner.h). Its visible raster includes
 * the service marks. Store only damaged rectangles. A 24-bit colour and
 * the repeat count minus one fit in one word, even noise fits FILM_MAX. */
static void source_rect(const br_screen *p,br_rect r,int hole)
{
    static uint32_t runs[BR_W*BR_H];
    size_t n=0;
    for (int y=r.y;y<r.y+r.h;y++) {
        const uint32_t *row=p->px[y];
        for (int x=r.x;x<r.x+r.w;x++) {
            uint32_t v=hole && x>=640 && y<703-BR_Y ? SC_BG : row[x]&0xffffff;
            if (n && (runs[n-1]&0xffffff)==v && runs[n-1]<0xff000000) runs[n-1]+=1u<<24;
            else runs[n++]=v;
        }
    }
    unsigned char *o=begin(FL_LIST,FT_SOURCE,sizeof r+4*n);
    append(append(o,&r,sizeof r),runs,4*n);
    finish(FL_LIST);
}
void film_browse(const br_screen *p,const br_model *m,const br_look look[2][BR_ROWS],const br_deck deck[2],const br_big *big,const br_rect *damage,int n)
{
    static film_list x;
    if (m->view==BV_SOURCE) {
        for (int i=0;i<n;i++) source_rect(p,damage[i],m->source.hole);
        publish(FL_LIST);
        return;
    }
    static uint32_t popup,large;
    x.model=*m;
    memset(&x.model.source,0,sizeof x.model.source);
    if (m->view==BV_SHORT) x.model.shortcut=m->shortcut,x.model.shortcut.view=0;
    x.tags=p->tags;
    br_mytag *mt=&x.model.f.mytag;
    mt->view=mt->page=mt->bar=mt->reset=0;
    for (int i=0;i<BR_MT_GROUPS;i++) {
        br_mt_group *g=mt->group+i;
        g->state=g->heading=g->rule[0]=g->rule[1]=g->viewport=g->items=0;
    }
    x.model.box=!!m->box; x.model.info.cover=!!m->info.cover; x.model.pop.img=0; x.model.win.at=0;
    x.held=p->held; x.now=p->now;
    x.card=p->card; x.card.px=NULL;
    x.ib=p->ib; x.ib.px=NULL;
    memcpy(x.who,p->who,sizeof x.who);
    x.pop=p->pop!=NULL; x.big=big!=NULL;
    if (big && large!=big->n) add(FL_LIST,FT_BIG,big,sizeof *big),large=big->n;
    if (p->pop && popup!=p->pop->n) add(FL_LIST,FT_POP,p->pop,sizeof *p->pop),popup=p->pop->n;
    int changed[2];
    for (int j=0;j<2;j++) {
        changed[j]=deck[j].t && (!x.maps[j] || x.deck[j].n!=deck[j].n || x.deck[j].deck!=deck[j].deck);
        x.deck[j]=deck[j]; x.deck[j].t=NULL;
        x.maps[j]=deck[j].t!=NULL;
        for (int i=0;i<BR_ROWS;i++) {
            const br_look *a=&look[j][i];
            x.model.l[j].row[i].wave=x.model.l[j].row[i].art=0;
            if (a->wave_n!=x.look[j][i].wave || a->art_n!=x.look[j][i].art) {
                film_row r={j,i,a->rgb!=NULL,a->wave!=NULL,a->art!=NULL};
                size_t w=r.wave*BR_WAVE*3,rgb=r.rgb*sizeof(nt_raster),art=r.art*BR_ART*BR_ART*4;
                unsigned char *o=begin(FL_LIST,FT_ROW,sizeof r+w+rgb+art);
                o=append(o,&r,sizeof r);
                o=append(o,a->wave,w);
                o=append(o,a->rgb,rgb);
                append(o,a->art,art);
                finish(FL_LIST);
            }
            x.look[j][i].wave=a->wave_n; x.look[j][i].art=a->art_n; x.look[j][i].color=a->color;
        }
    }
    for (int j=0;j<2;j++) if (changed[j]) x.maps[j]=2;
    unsigned char *o=begin(FL_LIST,FT_LIST,sizeof x+(changed[0]+changed[1])*sizeof(cd_track));
    o=append(o,&x,sizeof x);
    for (int j=0;j<2;j++) if (changed[j]) {
        unsigned char *map=o;
        o=append(o,deck[j].t,sizeof(cd_track));
        memset(map+offsetof(cd_track,mark),0,sizeof deck[j].t->mark);
    }
    finish(FL_LIST);
    publish(FL_LIST);
}
