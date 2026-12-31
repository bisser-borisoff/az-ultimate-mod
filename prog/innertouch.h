/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef NS_INNERTOUCH_H
#define NS_INNERTOUCH_H
#include "../inner_touch.h"
#include "brmodel.h"
#if BR_SHORT
#include "brshort.h"
static inline int sh_hit(const br_short *p,int x,int y)
{
    for (int i=0;i<SH_COUNT;i++) {
        if (i==SH_POSITION || i==SH_DIVISIONS) continue;
        const sh_control *a=sh_controls+i;
        const sh_part *g=sh_groups+a->group;
        int dx=x-g->x-a->part.x-a->first, dy=y-g->y-a->part.y-(i>=SH_MAIN?4:22);
        if (dx<0 || dy<0 || dy>=(i>=SH_MAIN?50:58)) continue;
        int j=dx/a->step;
        if (j<a->count && dx%a->step<a->width &&
            !(p->item[i].disabled & (1u<<j))) return 1+i*5+j;
    }
    return 0;
}
#endif
#if BR_SOURCE
typedef struct { int x,y; uint64_t button; } src_point;
static inline src_point src_destination(const br_source *p,int x,int y)
{
    const src_point none={0};
    if (!p->root || p->hole || p->message || p->chooser || p->dragging || p->lib_dragging) return none;
    if (inner_load(p->pane,x,y)) {
        if (p->load_off || p->cursor<0 || p->cursor>=p->n || !p->row[p->cursor].media) return none;
        return (src_point){x,y,p->load_button};
    }
    int tab=inner_tab(p->pane,x,y);
    if (tab<0 || tab==p->pane || tab==3) return none;
    if (tab<3) {
        /* Library closes the visible toggle. Clicking another toggle
         * already switches panes in EP, so never queue a second press. */
        int gear=(tab?tab:p->pane)==SRC_SETTINGS;
        if (gear?p->gear_off:p->info_off) return none;
        return (src_point){gear?735:685,108,p->target[gear]};
    }
    /* A2 fits the secondary tabs beside the three main ones. In settings
     * stock Local begins at 800, under our Info, so consume the whole bar. */
    int k=tab-3;
    if (!(p->tab_visible & ~p->tab_off & (1u<<k)) || k==1) return none;
    return (src_point){872+160*(k+(p->pane==SRC_INFO)),111,p->target[k+2]};
}
#endif
#if BR_INNER
static inline unsigned inner_places(const br_model *m)
{
#if BR_SOURCE
    if (m->view==BV_SOURCE) {
        const br_source *p=&m->source;
        unsigned skip=0;
        if (!p->message && !p->chooser) {
            for (int i=0;i<p->n;i++) if (p->row[i].kind==SRC_SKIP) {
                int end=90*(i+1)-p->top;
                if (end>0 && end<723) skip=(unsigned)end;
            }
            for (int i=0;i<p->libraries;i++) if (p->lib[i].type==SL_SKIP)
                skip|=(unsigned)(i+1)<<10;
        }
        return NS_LIST_SOURCE | ((unsigned)p->pane<<NS_LIST_PANE) | (skip<<13)
            | (p->hole || p->message || p->chooser ? NS_LIST_HOLE : p->root ? 0 : NS_LIST_BLANK);
    }
    if (m->view==BV_BEFORE) return NS_LIST_BEFORE;
#endif
#if BR_SHORT
    if (m->shortcut.message) return NS_LIST_SHORT | NS_LIST_HOLE;
    if (m->view==BV_SHORT) return NS_LIST_SHORT | ((unsigned)m->shortcut.pilot<<13);
#endif
    return NS_LIST_SHORT;
}
#endif
#endif
