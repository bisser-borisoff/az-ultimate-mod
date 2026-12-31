/* SPDX-License-Identifier: GPL-3.0-only
 * The recorder's only input worker. Independent of swap and the sender.
 * Reports in FT_HAND are [monotonic ns:8, bus:1, hi_size[bus] bytes].
 * For mixer repeats bit 7 signals a nine-byte changed-byte mask followed
 * by literals. Every batch starts from a full snapshot for each bus.
 * No network, file I/O or drawing on the mod's input threads. */
#define _GNU_SOURCE
#include "film.h"
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#ifdef __linux__
#include <linux/input.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#endif

static unsigned char hand_bytes[32768];
static size_t used;
static unsigned char prior[HI_BYTES];
static int have_mix;
static void flush_hands(void)
{
    film_hand_batch(hand_bytes,used);
    used=0; have_mix=0;
}
static void sample(int bus,int64_t stamp,const void *data)
{
    if (used+9+HI_BYTES+9>sizeof hand_bytes) flush_hands();
    memcpy(hand_bytes+used,&stamp,8);
    used+=8;
    hand_bytes[used++]=bus;
    if (bus==HI_MIX) {
        const unsigned char *p=data;
        if (have_mix) {
            unsigned char *mask=hand_bytes+used;
            memset(mask,0,9);
            unsigned k=9;
            for (int i=0;i<HI_BYTES;i++) if (p[i]!=prior[i]) {
                mask[i/8]|=1u<<(i%8);
                mask[k++]=p[i];
            }
            if (k<HI_BYTES) {
                hand_bytes[used-1]|=128;
                used+=k;
                memcpy(prior,p,HI_BYTES);
                return;
            }
        }
        memcpy(prior,p,HI_BYTES);
        have_mix=1;
    }
    memcpy(hand_bytes+used,data,hi_size[bus]);
    used+=hi_size[bus];
}

/* The core only follows owned slot 0. Read another non-grabbing descriptor
 * like thumbs.h, with kernel CLOCK_MONOTONIC timestamps even across stalls. */
enum { SLOTS=10 };
typedef struct {
    int slot;
    unsigned down,changed;
    int16_t x[SLOTS],y[SLOTS];
} glass;
static void panel_event(glass *g,int64_t stamp,int type,int code,int v)
{
    if (type==3) { /* EV_ABS */
        if (code==0x2f) { g->slot=v; return; }
        int i=g->slot;
        if ((unsigned)i>=SLOTS) return;
        if (code==0x39) {
            if (v<0) g->down&=~(1u<<i);
            else g->down|=1u<<i;
        } else if (code==0x35 && g->x[i]!=v) g->x[i]=v;
        else if (code==0x36 && g->y[i]!=v) g->y[i]=v;
        else return;
        if (code==0x39 || (g->down>>i&1)) g->changed|=1u<<i;
    } else if (type==0 && !code) { /* SYN_REPORT */
        for (int i=0;i<SLOTS;i++) if (g->changed>>i&1) {
            int16_t xy[3]={i | ((g->down>>i&1)<<8),g->x[i],g->y[i]};
            sample(HI_TOUCH,stamp,xy);
        }
        g->changed=0;
    }
}
static void collect(hi_page *p)
{
    static unsigned seen[HI_TOUCH];
    for (int b=0;b<HI_TOUCH;b++) {
        hi_queue *q=p->bus+b;
        unsigned i=atomic_load_explicit(&q->out,memory_order_relaxed);
        unsigned end=atomic_load_explicit(&q->in,memory_order_acquire);
        for (;i!=end;i++) {
            const hi_sample *s=&q->q[i%HI_CAP];
            sample(b,s->stamp,s->data);
        }
        atomic_store_explicit(&q->out,end,memory_order_release);
        unsigned total=atomic_load(&q->lost),lost=total-seen[b];
        if (lost) sample(HI_LOST,hi_now(),&lost);
        seen[b]=total;
    }
    flush_hands();
}
#ifdef __linux__
static hi_page *page;
static pthread_t worker;
static int panel_open(glass *g)
{
    int fd=open("/dev/input/by-id/gt928",O_RDONLY|O_NONBLOCK|O_CLOEXEC);
    int clk=CLOCK_MONOTONIC;
    if (fd<0) return -1;
    if (ioctl(fd,EVIOCSCLOCKID,&clk)<0) { close(fd); return -1; }
    struct input_absinfo a;
    struct { unsigned code; int v[SLOTS]; } x={ABS_MT_POSITION_X},y={ABS_MT_POSITION_Y},id={ABS_MT_TRACKING_ID};
    *g=(glass){0};
    if (ioctl(fd,EVIOCGABS(ABS_MT_SLOT),&a)>=0) g->slot=a.value;
    if (ioctl(fd,EVIOCGMTSLOTS(sizeof id),&id)>=0 && ioctl(fd,EVIOCGMTSLOTS(sizeof x),&x)>=0 &&
        ioctl(fd,EVIOCGMTSLOTS(sizeof y),&y)>=0) {
        for (int i=0;i<SLOTS;i++) {
            g->x[i]=x.v[i]; g->y[i]=y.v[i];
            if (id.v[i]>=0) g->down|=1u<<i;
        }
        g->changed=g->down;
        panel_event(g,hi_now(),0,0,0);
    }
    return fd;
}
static void *listen_inputs(void *arg)
{
    (void)arg;
    setpriority(PRIO_PROCESS,0,10);
    glass g;
    int fd=panel_open(&g);
    unsigned lost=0;
    if (fd<0) sample(HI_LOST,hi_now(),&lost);
    while (atomic_load(&page->active)) {
        struct input_event ev[128];
        ssize_t n=fd<0?0:read(fd,ev,sizeof ev);
        if (fd>=0 && (!n || (n<0 && errno!=EAGAIN && errno!=EINTR))) {
            sample(HI_LOST,hi_now(),&lost);
            close(fd); fd=-1;
        }
        for (int i=0;i<n/(ssize_t)sizeof *ev;i++) {
            const struct input_event *e=ev+i;
            if (e->type==EV_SYN && e->code==SYN_DROPPED) {
                sample(HI_LOST,hi_now(),&lost);
                close(fd); fd=panel_open(&g); break;
            }
            panel_event(&g,e->time.tv_sec*1000000000LL+e->time.tv_usec*1000LL,e->type,e->code,e->value);
        }
        collect(page);
        usleep(16000);
    }
    if (fd>=0) close(fd);
    return NULL;
}
void film_listen(hi_page *p)
{
    for (int b=0;b<HI_TOUCH;b++) {
        hi_queue *q=p->bus+b;
        atomic_store(&q->out,atomic_load(&q->in));
        atomic_store(&q->lost,0);
    }
    page=p;
    atomic_store(&p->active,(unsigned)hi_now()|1u);
    if (pthread_create(&worker,NULL,listen_inputs,NULL)) atomic_store(&p->active,0),page=NULL;
}
void film_quiet(void)
{
    if (!page) return;
    atomic_store(&page->active,0);
    pthread_join(worker,NULL);
    page=NULL;
}
#endif
