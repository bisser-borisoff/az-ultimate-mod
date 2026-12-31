/* SPDX-License-Identifier: GPL-3.0-only
 * EP147 2.00 ShortcutView. Reader. Hidden steps belong to Fine Vinyl. */
#ifndef NS_BRSHORT_H
#define NS_BRSHORT_H
#include "../inner_flags.h"
#if BR_SHORT
#include "brpages.h"

typedef struct { ea vt; int x, y, w, h; } sh_part;
typedef struct {
    sh_part part;
    ea controller, setting_vt, update;
    int group, slot, count, first, step, width;
    uint8_t offset[5]; /* pointers on the widget, in screen order */
} sh_control;
/* 1b27ad8. The controller holders start at view+130, components at +158. */
static const sh_part sh_groups[] = {
    {0x2e1f748,20,73,604,161}, {0x2e281b0,20,257,604,403}, {0x2e2dd18,656,73,604,161},
    {0x2e12010,656,258,604,160}, {0x2e15a28,656,441,604,339}, {0x3003958,0,0,1280,70}
};
static const sh_control sh_controls[SH_COUNT] = {
    {{0x2e1cee0,38,44,488,80}, 0x2e1e938,0x2994748,0x1c65af0, 0,0,4,2,122,120,{0xd0,0xd8,0xc8,0xe0}},
    {{0x2e24f28,38,44,366,80}, 0x2e273b8,0x29947a8,0x1c6ef70, 1,0,3,2,122,120,{0xc8,0xd0,0xd8}},
    {{0x2e20228,38,171,525,179},0x2e24090,0x2994808,0x1c6abf0,1,1,5,2,105,103,{0xc8,0xd0,0xd8,0xe0,0xe8}},
    {{0x2e29360,38,44,244,80}, 0x2e2a708,0x2994988,0x1c726e8, 2,0,2,2,122,120,{0xc8,0xd0}},
    {{0x2e2b540,320,44,244,80},0x2e2cf48,0x29949e8,0x1c75a98, 2,1,2,0,124,121,{0xc8,0xd0}},
    {{0x2e12ac8,39,43,243,80}, 0x2e14c58,0x2994aa8,0x1c53870, 3,0,2,1,122,120,{0xc8,0xd0}},
    {{0x2e1af88,321,43,243,80},0x2e1c0e8,0x2994b68,0x1c61170, 3,1,2,0,123,120,{0xc8,0xd0}},
    {{0x2e17c68,38,70,525,73}, 0x2e18720,0x2994bc8,0x1c591c8, 4,0,5,35,90,88,{0xc8,0xd0,0xd8,0xe0,0xe8}},
    {{0x2e10790,38,144,525,73},0x2e11210,0x2994c28,0x1c500e0, 4,1,5,35,90,88,{0xc8,0xd0,0xe0,0xd8,0xe8}}
};
static inline int sh_part_ok(const uint8_t *c, ea parent, const sh_part *part)
{
    return bp_rect(c, part->vt, parent, part->x, part->y, part->w, part->h) && bp_visible(c);
}
static inline int sh_decode(bp_scan *s, ea view, void *out)
{
    br_short *o = out;
    int type = bp_type(s,view,0x2d59258);
    if (type != BR_GOOD) return type;
    const uint8_t *v = bp_get(s, view, 0x188);
    if (!v) return BR_NOTYET;
    if (!bp_rect(v, 0x2d59258, 0, 0,0,1280,800) || !bp_visible(v) || bp_disabled(v)) return BR_STOCK;
    int above=bp_above(s,view,v);
    if (above!=BR_GOOD) return above;
    o->view = view;
    const uint8_t *g[6], *holder[5], *w[SH_COUNT], *c[SH_COUNT];
    ea group[6], widget[SH_COUNT];
    for (int i=0;i<6;i++) group[i]=bp_q(v+0x158+8*i);
    int clear=bp_children(s,v,group,6,6,&o->message);
    if (o->message || (clear==BR_NOTYET && bp_u(v+0x50)>6)) s->plan->uncovered=1;
    if (clear==BR_STOCK) return bp_fail(s,clear,"shortcut children");
    if (clear==BR_GOOD && o->message) {
        const uint8_t *front=bp_get(s,o->message,8);
        if (front && bp_q(front)==MV_STRIP) {
            const uint8_t *bar=bp_get(s,o->message,0xc2);
            if (!bar) clear=BR_NOTYET;
            else if (!bp_rect(bar,MV_STRIP,view,0,0,1280,70) || bp_q(bar+0x38) ||
                     !bp_visible(bar) || bp_u(bar+0x50)!=1) return bp_fail(s,BR_STOCK,"header layout");
            else o->message=0; /* above the page, no modal touch owner */
        } else clear=bp_box(s,view,o->message,&o->native);
        /* During discovery the group headers may already be in this
         * vector. Consume them while the panel is still being read. */
        if (clear==BR_STOCK) return bp_fail(s,clear,"message layout");
    }
    if (clear==BR_GOOD && !o->message) s->plan->body=1, s->plan->uncovered=0;
    int ready=clear==BR_GOOD;
    for (int i = 0; i < 6; i++) {
        g[i] = bp_get(s, group[i], i == 5 ? 0xf8 : i == 0 ? 0xd8 : 0xe0);
        if (!sh_part_ok(g[i], view, sh_groups+i)) ready = 0;
        if (i < 5) {
            holder[i] = bp_get(s, bp_q(v + 0x130 + 8*i), i ? 24 : 16);
            if (!holder[i] || bp_q(holder[i]) != group[i]) ready = 0;
        }
    }
    if (!ready) return BR_NOTYET;
    const uint8_t *gear = bp_get(s, bp_q(g[5]+0xf0), 0x204);
    const uint8_t *pad = bp_get(s, bp_q(g[4]+0xd8), 0xc8);
    for (int i = 0; i < SH_COUNT; i++) {
        const sh_control *a = sh_controls+i;
        widget[i] = bp_q(g[a->group] + 0xc8 + 8*a->slot);
        w[i] = bp_get(s, widget[i], (uint32_t)(0xc8 + 8*a->count + (i == SH_TIME ? 8 : 0)));
        c[i] = bp_get(s, bp_q(holder[a->group] + 8 + 8*a->slot), 0x40);
        if (!sh_part_ok(w[i], group[a->group], &a->part) || !c[i] ||
            bp_q(c[i]) != a->controller || bp_q(c[i]+0x38) != widget[i]) ready = 0;
    }
    if (!ready || !gear || !pad) return BR_NOTYET;
    if (!bp_rect(gear, 0x2cd9780, group[5],1234,21,28,28) || !bp_visible(gear) ||
        gear[0x200]!=1 || gear[0x202] || bp_u(gear+0x1f8)!=1 || bp_u(gear+0x1e0) ||
        !bp_rect(pad, 0x2e19540, group[4],38,253,525,80) || bp_visible(pad)) return bp_fail(s,BR_STOCK,"gear or pad layout");
    o->gear_off = (uint8_t)(bp_disabled(g[5]) || bp_disabled(gear));
    const uint8_t *knob = bp_get(s, bp_q(w[SH_TIME]+0xf0), 0xe8);
    if (!knob) ready = 0;
    else {
        if (!bp_rect(knob, 0x2d61890, widget[SH_TIME],12,125,92,54) || !bp_visible(knob) ||
            bp_u(knob+0xe0) != 5 || bp_u(knob+0xc8) > 4) return bp_fail(s,BR_STOCK,"knob value or layout");
        o->knob = (uint8_t)bp_u(knob+0xc8);
    }
    for (int i = 0; i < SH_COUNT; i++) {
        const sh_control *a = sh_controls+i;
        br_short_value *r = o->item+i;
        /* The setting is shared. Its concrete type differs even for
         * settings with the same range. +28 is the registration/default
         * value. Vtable +10 writes the acknowledged value at +60. Compare
         * that with the independently notified widget. */
        const uint8_t *setting = bp_get(s, bp_q(c[i]+0x28), 0x64);
        if (!setting) ready = 0;
        else {
            ea vt = bp_q(setting);
            if (vt != a->setting_vt ||
                !bp_ptr(bp_q(setting+0x10)) || bp_u(setting+0x60) >= (unsigned)a->count) return bp_fail(s,BR_STOCK,"setting value or type");
            r->raw = (uint8_t)bp_u(setting+0x60);
            r->choice = i == SH_MODE ? (uint8_t)((r->raw+2)%3) :
                        i == SH_POSITION ? (uint8_t)(1-r->raw) : r->raw;
        }
        int hidden = 0;
        for (int j = 0; i == SH_TIME && j < a->count; j++) {
            const uint8_t *b = bp_get(s, bp_q(w[i]+a->offset[j]), 0x204);
            hidden += b && !bp_visible(b);
        }
        if (i == SH_TIME && hidden == a->count) o->fine = 1;
        for (int j = 0; j < a->count; j++) {
            const uint8_t *b = bp_get(s, bp_q(w[i]+a->offset[j]), 0x204);
            if (!b) { ready = 0; continue; }
            int bar = i == SH_MAIN || i == SH_JOG;
            int width = i == SH_DIVISIONS && j == 1 ? 120 : a->width;
            if (!bp_rect(b, 0x2cd9780, widget[i], a->first + j*a->step, bar ? 4 : 22,
                         width, bar ? 50 : 58) || (!bp_visible(b) && !(i == SH_TIME && o->fine))) return bp_fail(s,BR_STOCK,"button layout");
            if (bp_u(b+0x1f8) != 2 || bp_u(b+0x1e0) != (unsigned)(bar ? j <= r->choice : j == r->choice))
                ready = 0;
            if ((i == SH_TIME && o->fine) || bp_disabled(g[a->group]) || bp_disabled(w[i]) || bp_disabled(b)) r->disabled |= (uint8_t)(1u << j);
        }
    }
    return ready && o->knob == o->item[SH_TIME].raw ? BR_GOOD : BR_NOTYET;
}
static inline int sh_present(br_model *m, int (*show)(const br_model *))
{
    br_short *p=&m->shortcut;
    int rc=bp_present(m,p->message,&p->native,show);
    /* A second native cut could obscure the Fine Vinyl strip. */
    return p->fine && p->native.w ? BR_STOCK : rc;
}
static inline int br_short_read(br_page_cache *cache, br_short *out)
{
    int rc=bp_read(cache, sh_decode, out, sizeof *out);
    return rc==BR_NOTYET && !cache->building && cache->uncovered ? BR_STOCK : rc;
}
#endif
#endif
