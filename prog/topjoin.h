/* SPDX-License-Identifier: GPL-3.0-only
 * A fixed SOURCE strip leaves the ordinary pixmap free for the next
 * checked BrowseView. The list painter switches backgrounds on its own
 * X connection, inside the same server grab as the body. Take mu BEFORE
 * grabbing X. Never wait for the other connection inside that grab. */
#ifndef NS_TOPJOIN_H
#define NS_TOPJOIN_H
#include <pthread.h>
#include <X11/Xlib.h>
#include "topsm.h"

typedef struct tp_pair {
    pthread_mutex_t mu;
    Window window;
    Pixmap normal, fixed;
    int source, bound, usb;  /* body on glass, fixed caption on glass, staged port */
    int64_t since, ready;    /* SOURCE arrival and completed BrowseView upload */
    int64_t hold;            /* reader's deadline for the outgoing TRACK */
} tp_pair;

static inline int tp_allowed(const ns_shared *s)
{
    return __atomic_load_n(&s->top_up,__ATOMIC_ACQUIRE) &&
           !__atomic_load_n(&s->msg,__ATOMIC_ACQUIRE) &&
           __atomic_load_n(&s->top_show,__ATOMIC_ACQUIRE)!=TP_BANNER;
}

typedef void (*tp_shape)(Display *,Window,int,int,int,XRectangle *,int,int,int);
static inline void tp_bind(tp_pair *p,ns_shared *s,Display *d,tp_shape shape,int fixed,int show)
{
    XRectangle all={0,0,TOP_W,TOP_H};
    XSetWindowBackgroundPixmap(d,p->window,fixed ? p->fixed : p->normal);
    if (show) XClearWindow(d,p->window);
    shape(d,p->window,0,0,0,&all,show,0,0);
    __atomic_store_n(&p->bound,fixed,__ATOMIC_RELEASE);
    __atomic_store_n(&s->top_show,show ? TP_BROWSE : 0,__ATOMIC_RELEASE);
}

/* Only the painter changes source. No read, upload or touch grant here. */
static inline void tp_cross(tp_pair *p,ns_shared *s,Display *d,tp_shape shape,
                            int source,int browse,uint64_t media,int64_t now)
{
    p->source=source;
    __atomic_store_n(&p->hold,0,__ATOMIC_RELEASE);
    if (source) {
        p->since=now;
        if (p->fixed && tp_allowed(s) && !__atomic_load_n(&s->msg_gap,__ATOMIC_ACQUIRE)) {
            ns_publish(s,NS_TOP,0);
            tp_bind(p,s,d,shape,1,1);
        }
    } else if (p->bound || (!browse && p->window && __atomic_load_n(&s->top_show,__ATOMIC_ACQUIRE)==TP_BROWSE)) {
        /* A late or unknown title leaves the deck's real header in view.
         * Never delay the rows, or revive the previous stick's title. */
        int port=(uint8_t)media==1 && ((media>>32)&31)==2 ? 1+(int)((media>>37)&7) : 0;
        int fresh=p->ready>p->since && now-p->ready<=TOP_OLD && (!port || port==p->usb);
        int show=browse && fresh && tp_allowed(s) && !__atomic_load_n(&s->msg_gap,__ATOMIC_ACQUIRE);
        if (!show) p->since=now; /* discard the old sample on the strip thread too */
        tp_bind(p,s,d,shape,0,show);
    }
    p->ready=0;
}
#endif
