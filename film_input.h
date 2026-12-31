/* SPDX-License-Identifier: GPL-3.0-only
 * Optional extension of the mod's RAM page. The prefix, including its
 * advertised size, still works with the ordinary nextscreen launcher.
 * One producer per queue. No syscall, wake, decode or retry on a bus. */
#ifndef FILM_INPUT_H
#define FILM_INPUT_H
#include "shared.h"
#include <stdatomic.h>
#include <string.h>
#include <pthread.h>
#include <time.h>

enum { HI_LED, HI_ERP, HI_MIX, HI_A, HI_B, HI_TOUCH, HI_LOST, HI_COUNT };
enum { HI_CAP=256, HI_BYTES=0x51-0x0a };
static const unsigned char hi_size[HI_COUNT]={36,15,HI_BYTES,9,9,6,4};
typedef struct { int64_t stamp; unsigned char data[HI_BYTES]; } hi_sample;
typedef struct {
    _Alignas(64) _Atomic unsigned in,out,lost;
    unsigned session;
    unsigned char last[HI_BYTES];
    hi_sample q[HI_CAP];
} hi_queue;
typedef struct {
    _Atomic unsigned active;
    _Atomic uintptr_t reader[2];
    hi_queue bus[HI_TOUCH];
} hi_page;
typedef struct { ns_shared base; hi_page input; } hi_shared;

static inline int64_t hi_now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return t.tv_sec*1000000000LL+t.tv_nsec;
}
static inline void hi_put(hi_queue *q,unsigned session,const unsigned char *src,unsigned n,int64_t stamp)
{
    if (q->session==session && !memcmp(q->last,src,n)) return;
    unsigned i=atomic_load_explicit(&q->in,memory_order_relaxed);
    if (i-atomic_load_explicit(&q->out,memory_order_acquire)>=HI_CAP) {
        atomic_store_explicit(&q->lost,atomic_load_explicit(&q->lost,memory_order_relaxed)+1,memory_order_release);
        q->session=0; /* next good report must refresh the baseline */
        return;
    }
    hi_sample *s=&q->q[i%HI_CAP];
    s->stamp=stamp?stamp:hi_now();
    memcpy(s->data,src,n);
    memcpy(q->last,src,n);
    q->session=session;
    atomic_store_explicit(&q->in,i+1,memory_order_release);
}
static inline void hi_frame(hi_page *p,int bus,const unsigned char *f,int len,int64_t stamp)
{
    unsigned session=atomic_load_explicit(&p->active,memory_order_acquire);
    if (!session || !f) return;
    if (bus==HI_LED && len>=0x38+0x1e) {
        unsigned char led[36];
        memcpy(led,f+12,18); memcpy(led+18,f+12+0x38,18);
        hi_put(&p->bus[bus],session,led,sizeof led,stamp);
    } else if (bus==HI_ERP && len>=23) hi_put(&p->bus[bus],session,f+8,15,stamp);
    else if (bus==HI_MIX && len>=0x51) hi_put(&p->bus[bus],session,f+10,HI_BYTES,stamp);
    else if (bus==HI_A && len>=18) {
        /* sdk_filter_view merges SPI2 and SPI5 without an fd. Keep the two
         * reader threads separate. Neither arrival order nor byte 6 names
         * a side. Calibrate on the Mac from a deliberate first left touch. */
        const uintptr_t me=(uintptr_t)pthread_self();
        for (int i=0;i<2;i++) {
            uintptr_t owner=atomic_load_explicit(&p->reader[i],memory_order_relaxed);
            if (owner==me || (!owner && atomic_compare_exchange_strong(&p->reader[i],&owner,me))) {
                hi_put(&p->bus[HI_A+i],session,f+9,9,stamp);
                break;
            }
        }
    }
}
#endif
