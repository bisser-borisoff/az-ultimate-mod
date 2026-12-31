/* SPDX-License-Identifier: GPL-3.0-only
 * The one English BrowseView without a medium. No inventory or touch
 * actions. Reuse the page reader to watch it at startup in two vectors. */
#ifndef NS_BRBEFORE_H
#define NS_BRBEFORE_H
#include "brpages.h"
#if BR_SOURCE
static inline int before_children(bp_scan *s,ea view,ea header,const uint8_t *p,int depth)
{
    unsigned n=bp_u(p+0x50);
    if (!n) return BR_GOOD;
    if (n>64) return BR_STOCK;
    const uint8_t *kids=bp_get(s,bp_q(p+0x40),8*n);
    if (!kids) return BR_NOTYET;
    int ready=1;
    for (unsigned i=0;i<n;i++) {
        ea at=bp_q(kids+8*i);
        if (at==header) continue;
        int holder=at==view+VIEW_KIDS0 || at==view+VIEW_KIDS1;
        if (!holder && at>view && at<view+VIEW_SIZE) continue;
        const uint8_t *c=bp_get(s,at,0xc2);
        if (!c) { ready=0; continue; }
        if (!bp_visible(c)) continue;
        if (holder && depth) {
            int r=before_children(s,view,header,c,depth-1);
            if (r==BR_STOCK) return r;
            if (r!=BR_GOOD) ready=0;
        } else if (bp_q(c)!=VT_STRIPS || bp_u(c+0x24)<690) return BR_STOCK;
    }
    return ready ? BR_GOOD : BR_NOTYET;
}
typedef struct { uint64_t gen; char title[BP_NAME]; } br_before;
static inline int before_decode(bp_scan *s,ea view,void *out)
{
    br_before *o=out;
    int r=bp_type(s,view,VT_BROWSEVIEW);
    if (r!=BR_GOOD) return r;
    const uint8_t *v=bp_get(s,view,0xc2), *sa=bp_get(s,view+VIEW_STATUS,8);
    ea m=bp_registered(s,MAP_BROWSER), b=bp_registered(s,MAP_DISPDATA);
    const uint8_t *chk=bp_get(s,G_CHECKER,8);
    if (!m || !b || !chk || !v || !sa) return BR_NOTYET;
    if (!bp_visible(v) || bp_disabled(v)) return BR_STOCK;
    const uint8_t *status=bp_get(s,bp_q(sa)+SA_BUTTONS,8);
    const uint8_t *d=bp_get(s,b,BDD_GEN+8), *c=bp_get(s,bp_q(chk),0x50);
    const uint8_t *model=bp_get(s,m+0x1b8,M_MEDIA+8-0x1b8);
    r=bp_above(s,view,v);
    if (r!=BR_GOOD) return r;
    r=before_children(s,view,bp_q(sa),v,2);
    if (r!=BR_GOOD) return r;
    s->plan->body=1;
    if (!model || !d || !c || !status) return BR_NOTYET;
    if (bp_q(d)!=VT_BDD || bp_q(c)!=VT_CHECKER || bp_q(c+0x48)!=b ||
        !bp_u(d+BDD_NLISTS) || bp_u(d+BDD_NLISTS)>8 || model[M_BUSY-0x1b8] ||
        model[M_TAB-0x1b8] || (bp_q(model+M_MEDIA-0x1b8)&0xffffffffffffull)) return BR_STOCK;
    const uint8_t *w=bp_get(s,bp_q(status)+0x28,4);
    const uint8_t *l=bp_get(s,bp_q(d+BDD_LISTS),L_SEL+4);
    const uint8_t *menu=bp_get(s,bp_q(d+BDD_MENU),9), *load=bp_get(s,bp_q(d+BDD_LOADMENU),9);
    const uint8_t *st=bp_get(s,bp_q(d+BDD_STATUS),ST_LOADING+1);
    if (!l || !w || !menu || !load || !st) return BR_NOTYET;
    if ((bp_u(w)!=228 && bp_u(w)!=346) || bp_q(l)!=VT_LIST || bp_u(l+L_TOTAL) ||
        bp_q(menu)!=VT_MENU || menu[8] || bp_q(load)!=VT_LOADMENU || load[8] ||
        bp_q(st)!=VT_STATUS || st[8] || st[ST_LOADING]) return BR_STOCK;
    o->gen=bp_q(d+BDD_GEN);
    return bp_name(s,bp_q(l+L_TITLE),o->title) ? BR_GOOD : BR_STOCK;
}
#endif
#endif
