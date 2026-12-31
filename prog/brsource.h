/* SPDX-License-Identifier: GPL-3.0-only
 * SourceSelectView, EP147 2.00. USB panes and the initial left list.
 * Never enumerate login descendants or follow service account strings. */
#ifndef NS_BRSOURCE_H
#define NS_BRSOURCE_H
#include "../inner_flags.h"
#if BR_SOURCE
#include "brpages.h"
#include "title_text.h"
static inline uint64_t src_media(const uint8_t *p) { return bp_q(p) & 0xffffffffffffull; }
static inline int src_key(const uint8_t *p, uint64_t media)
{
    return bp_u(p) == 1 && src_media(p+4) == media;
}
/* Still reject the sample, including for every press check. Never soften
 * a previous failure (notably a torn confirmation) or a known overlay. */
static inline int src_gap(bp_scan *s,const char *why)
{
    br_page_cache *p=s->plan;
    p->uncovered=p->reason || s->bad || p->uncovered ? 1 : BP_SOURCE_GAP;
    return bp_fail(s,BR_STOCK,why);
}
/* Only JUCE visibility at the two parent boundaries. 1b2d5a0 places
 * +2f0 over the whole view. 1b2d54c places +2f8 at the bar's origin.
 * Never walk either subtree, including when a modal is present. */
static inline int src_clear(bp_scan *s, const uint8_t *v, int *beside, ea *front)
{
    ea login[] = {bp_q(v+0x2f0), bp_q(v+0x2f8)};
    if (login[0]==login[1]) return bp_fail(s,BR_STOCK,"duplicate panel roots");
    int ok = 1;
    for (int i = 0; i < 2; i++) {
        if (!bp_ptr(login[i])) return bp_fail(s,BR_STOCK,"panel pointer");
        const uint8_t *flags = bp_get(s, login[i]+0xc0, 2);
        if (!flags) ok = 0;
        else if (*flags & 2) {
            if (!i) return bp_fail(s,BR_STOCK,"foreground panel");
            *beside=1;
        }
    }
    ea allowed[] = {bp_q(v+0x138),bp_q(v+0x140)+0x190,bp_q(v+0x148),bp_q(v+0x150),
                    bp_q(v+0x158),bp_q(v+0x160),bp_q(v+0x168)+0x180,login[1],bp_q(v+0x2c0)};
    if (allowed[8]) {
        const uint8_t *strip=bp_get(s,allowed[8],0xc2);
        if (!strip) ok=0;
        else if (bp_q(strip)!=VT_STRIPS || bp_u(strip+0x24)<690) return bp_fail(s,BR_STOCK,"footer layout");
    }
    int clear=bp_children(s,v,allowed,*beside ? 8 : 7,9,front);
    if (*front && (*beside || *front==bp_q(v+0x338) || *front==bp_q(v+0x2e0)+0x90)) return bp_fail(s,BR_STOCK,"foreground conflict");
    if (!ok) return bp_fail(s,BR_NOTYET,"panel or footer read");
    if (clear==BR_STOCK) return src_gap(s,"view children");
    return clear==BR_GOOD ? clear : bp_fail(s,clear,"view children");
}
/* Insertion (1c338d0) resizes before restoring the range. Cursor
 * (1c30844) and focus (1c32adc) are separate passes over the rows.
 * Rebuild from the checked shell, never publish an intermediate row. */
static inline int src_settling(bp_scan *s, const char *why)
{
    s->settling=1;
    return bp_fail(s,BR_NOTYET,why);
}
/* Both tables have a virtual Component base, and a TableListBox at +30. */
static inline int src_table(bp_scan *s, ea widget, ea view, ea model, int rows,
                            int left, int *top, int *drag, int *cursor)
{
    const int base = left ? 0x190 : 0x180, height = left ? 633 : 563;
    const int rh = left ? 90 : 93, width = left ? 640 : 639;
    int h = rows * rh;
    if (h > height) h = height;
    const uint8_t *w = bp_get(s, widget, (uint32_t)base+0xc8);
    if (!w) return bp_fail(s,0,left ? "device table read" : "provider table read");
    const uint8_t *box = w+0x30;
    if (bp_q(w) != (left ? 0x2e0ad68 : 0x2df7020) ||
        !bp_rect(w+base, left ? 0x2e0aef8 : 0x2df71b0,view,left?0:640,left?70:140,640,height) ||
        !bp_visible(w+base) || bp_disabled(w+base))
        return bp_fail(s,0,left ? "device widget" : "provider widget");
    if (!bp_rect(box,0x3213e98,widget+base,0,0,width,h) || !bp_visible(box) || bp_disabled(box))
        return bp_fail(s,0,left ? "device table layout" : "provider table layout");
    if (bp_q(box+0x140) != model || bp_q(box+0xd8) != widget+0x158)
        return bp_fail(s,0,left ? "device table owner" : "provider table owner");
    if (bp_u(box+0xf8) != (uint32_t)rows || bp_u(box+0xfc) != (uint32_t)rh)
        return bp_fail(s,0,left ? "device row count or height" : "provider row count or height");
    const uint8_t *vp = bp_get(s, bp_q(box+0xe0), 0x280);
    if (cursor && left && !bp_u(box+0x120)) *cursor=-1;
    else if (cursor) {
        if (bp_u(box+0x120) != 1 || !bp_u(box+0x118)) return bp_fail(s,0,left ? "device table selection" : "provider table selection");
        const uint8_t *range = bp_get(s, bp_q(box+0x110), 8);
        if (!range || bp_u(range+4) != bp_u(range)+1 || (left && bp_u(range)>=SRC_MAX))
            return bp_fail(s,0,left ? "device table range" : "provider table range");
        if (bp_u(range) >= (uint32_t)rows)
            return left ? src_settling(s,"device table range") : bp_fail(s,0,"provider table range");
        *cursor = (int)bp_u(range);
    }
    if (!vp || bp_q(vp) != 0x32135b0 || bp_q(vp+0x18) != widget+0x30 ||
        bp_q(vp+0x278) != widget+0x30 || vp[0x111] > 1 || bp_u(vp+0x124) > (unsigned)(rows*rh-h)) return bp_fail(s,0,left ? "device table scroll" : "provider table scroll");
    *top = (int)bp_u(vp+0x124);
    *drag = vp[0x111];
    return 1;
}
static inline int src_left(bp_scan *s, ea view, const uint8_t *v, br_source *o)
{
    ea ctrl = bp_q(v+0x308), list = bp_q(v+0x140);
    const uint8_t *c = bp_get(s, ctrl, 0xa8);
    if (!c || bp_q(c) != 0x2e0b3e8 || bp_q(c+0x38) != list || bp_q(c+0x80) != 0x2e0b900 ||
        bp_q(c+0xa0) != ctrl+8 || bp_u(c+0x98) > bp_u(c+0x90) || bp_u(c+0x90) > 4096) return bp_fail(s,BR_NOTYET,"device controller");
    unsigned n = bp_u(c+0x98);
    if (n > SRC_MAX) return bp_fail(s,BR_STOCK,"device count");
    o->n = (int)n;
    o->table=bp_q(c+0x88);
    const uint8_t *rows = n ? bp_get(s, o->table, n*40) : NULL;
    if (!src_table(s,list,view,ctrl+0x80,o->n,1,&o->top,&o->dragging,&o->cursor) || (n && !rows)) return bp_fail(s,BR_NOTYET,"device rows");
    o->chosen = o->blue = -1;
    int last_rank = -1;
    for (int i = 0; i < o->n; i++) {
        const uint8_t *p = rows + 40*i;
        br_source_row *r = o->row+i;
        unsigned kind = bp_u(p+4), type = p[8+4]&31;
        r->media = src_media(p+8);
        if (p[0] != 1 || p[1] != 1) return bp_fail(s,BR_STOCK,"row not selectable"); /* not selectable, e.g. changing medium */
        r->enabled = 1;
        if (kind == 1 && p[8] == 1 && type == 2 && (p[12]>>5) < 2) {
            r->kind = SRC_USB;
            if (!bp_name(s,bp_q(p+0x10),r->label)) return bp_fail(s,BR_NOTYET,"USB name pointer");
        } else if (kind == 1 && p[8] == 1 && type == 3) r->kind = SRC_SD;
        else if (kind == 1 && p[8] == 1 && type == 9) r->kind = SRC_INTERNAL;
        else if (kind == 1 && p[8] == 2 && (type == 2 || type == 3)) r->kind = SRC_LINK;
        else if (kind == 2 && !r->media) r->kind = SRC_DJ_APP;
        else if (kind == 3 && !r->media) r->kind = SRC_SKIP;
        else if (!kind && !r->media && i == o->n-1) {
            r->kind = SRC_MOD;
            if (!bp_name(s,bp_q(p+0x10),r->label)) return bp_fail(s,BR_NOTYET,"MOD name pointer");
        } else return bp_fail(s,BR_STOCK,"row type");
        static const uint8_t rank[] = {0,2,8,7,9,3,4,6};
        int order = r->kind==SRC_LINK && type==3 ? 5 : rank[r->kind];
        if (order < last_rank) return bp_fail(s,BR_NOTYET,"row order");
        last_rank = order;
        if (kind==1) {
            r->icon = type==2 ? 6 : type==3 ? 7 : 18;
            r->port = (p[12]>>5)+1;
        } else r->icon = kind==2 ? 12 : 0;
        if (i && r->kind==SRC_USB && o->row[i-1].kind==SRC_USB && r->port<=o->row[i-1].port)
            return bp_fail(s,BR_STOCK,"USB port order");
        for (int j = 0; j < i; j++) if (o->row[j].kind == r->kind &&
            (o->row[j].media == r->media || (r->kind == SRC_USB && o->row[j].port == r->port))) return bp_fail(s,BR_NOTYET,"duplicate device");
        memcpy(r->flags,p+0x20,5);
        for (int j = 0; j < 5; j++) if (r->flags[j] > 1) return bp_fail(s,BR_NOTYET,"row flags");
        if (r->flags[2]) return bp_fail(s,BR_STOCK,"row flag +22");
        r->checked = r->flags[0];
        if (r->checked) {
            if (o->chosen >= 0) return bp_fail(s,BR_NOTYET,"multiple checked devices");
            o->chosen = i;
        }
        if (r->flags[3] != (i == o->cursor)) return src_settling(s,"cursor flag");
        if (r->flags[4]) {
            if (o->blue >= 0) return bp_fail(s,BR_NOTYET,"multiple blue rows");
            o->blue = i;
        }
    }
    if (o->cursor>=0 && o->row[o->cursor].kind!=SRC_USB) o->hole = 1;
    if (bp_u(v+0x1e8) > 1) return bp_fail(s,BR_NOTYET,"focus side");
    o->right = (int)bp_u(v+0x1e8);
    return o->blue == (o->right ? -1 : o->cursor) ? BR_GOOD : src_settling(s,"focus mismatch");
}
/* RootSourceDataSet::get, 1c192f8. Match all six bytes of MediaID
 * even though the tree comparison does not use the last one. */
static inline const uint8_t *src_root(bp_scan *s, const uint8_t *v, uint64_t media)
{
    const uint8_t *weak = bp_get(s,0x3ff0060,16);
    if (!weak || !bp_ptr(bp_q(weak+8)) || bp_q(weak+8)+16 != bp_q(weak) ||
        memcmp(weak,v+0x1c8,16)) { bp_fail(s,0,"source set link"); return NULL; }
    const uint8_t *set = bp_get(s,bp_q(weak),0x108);
    if (!set || bp_q(set) != 0x2e09098) { bp_fail(s,0,"source set type"); return NULL; }
    ea at = bp_q(set+0xf0), parent = bp_q(weak)+0xe8;
    for (int d = 0; d < 10 && at; d++) {
        const uint8_t *node = bp_get(s,at,0x30);
        if (!node || bp_q(node+8) != parent) { bp_fail(s,0,"tree parent"); return NULL; }
        const uint8_t *key = node+0x20;
        if (src_key(key,media)) {
            /* Only local identity, service tree, local wave and storage.
             * Never include the intervening account or state in either vector. */
            ea base=at+0x30;
            const uint8_t *r=bp_get(s,base,0x20), *services=bp_get(s,base+0x48,8);
            const uint8_t *wave=bp_get(s,base+0x68,4), *storage=bp_get(s,base+0x80,0x40);
            if (r && services && wave && storage && bp_q(r)==0x2e00d08 && src_key(r+8,media)) {
                s->local_at=base;
                memcpy(s->local,r,0x20);
                memcpy(s->local+0x48,services,8);
                memcpy(s->local+0x68,wave,4);
                memcpy(s->local+0x80,storage,0x40);
                return s->local;
            }
            bp_fail(s,0,"root identity");
            return NULL;
        }
        int less = bp_u(key) < 1 || (bp_u(key) == 1 && (bp_u(key+4) < (uint32_t)media ||
            (bp_u(key+4) == (uint32_t)media && key[8] < (uint8_t)(media>>32))));
        parent = at;
        at = bp_q(node + (less ? 0x18 : 0x10));
    }
    bp_fail(s,0,"no matching media");
    return NULL;
}
/* Only numeric service IDs and connection state, never node+30 (the account). */
static inline int src_session(bp_scan *s, const uint8_t *r, int id)
{
    ea at = bp_q(r+0x48);
    for (int d = 0; d < 6 && at; d++) {
        const uint8_t *node = bp_get(s,at,0x28);
        if (!node || bp_u(node+0x20) > 3) return bp_fail(s,-1,"service tree");
        int key = (int)bp_u(node+0x20);
        if (id == key) {
            const uint8_t *status = bp_get(s,at+0x38,5);
            if (!status || bp_u(status)>3) return bp_fail(s,-1,"service status");
            if (status[4]) return SS_BLOCKED; /* additional gate at 1c0c830 */
            return (int)bp_u(status);
        }
        at = bp_q(node + (key < id ? 0x18 : 0x10));
    }
    return at ? bp_fail(s,-1,"service tree depth") : SS_OFFLINE;
}
static inline int src_libraries(bp_scan *s, ea view, const uint8_t *v, const uint8_t *root, br_source *o)
{
    ea owner = bp_q(v+0x318), widget = bp_q(v+0x168);
    const uint8_t *c = bp_get(s,owner,0xa0);
    uint64_t media = o->row[o->cursor].media;
    if (!c || bp_q(c)!=0x2dc82e0 || bp_q(c+0x40)!=widget) return bp_fail(s,BR_NOTYET,"provider controller");
    if (!src_key(c+0x78,media)) return bp_fail(s,BR_NOTYET,"provider media");
    ea b = bp_q(c+0x88), e = bp_q(c+0x90), cap = bp_q(c+0x98);
    if (!bp_ptr(b) || !bp_ptr(cap) || e<=b || cap<e || (e-b)%32 || (cap-b)%32 || cap-b>4096) return bp_fail(s,BR_NOTYET,"provider vector");
    if ((e-b)/32 > SRC_LIBS) return bp_fail(s,BR_STOCK,"provider count");
    o->providers = b;
    o->libraries = (int)((e-b)/32);
    const uint8_t *rows = bp_get(s,b,(uint32_t)(e-b));
    int cursor=-1;
    if (!src_table(s,widget,view,owner,o->libraries,0,&o->lib_top,&o->lib_dragging,o->right?&cursor:NULL) ||
        !rows) return bp_fail(s,BR_NOTYET,"provider rows");
    unsigned seen = 0, selected = 0, active = 0;
    for (int i = 0; i < o->libraries; i++) {
        const uint8_t *p = rows + 32*i;
        unsigned type = bp_u(p+0x14);
        if (type >= SRC_LIBS || type == SL_SD) return bp_fail(s,BR_STOCK,"provider type");
        if (bp_q(p) != 0x2dc8288 || !src_key(p+8,media)) return bp_fail(s,BR_NOTYET,"provider row identity");
        if (seen & (1u<<type)) return bp_fail(s,BR_NOTYET,"duplicate provider");
        if (p[0x18]>1 || p[0x19]>1) return bp_fail(s,BR_NOTYET,"provider flags");
        seen |= 1u<<type;
        br_library *lib = o->lib+i;
        lib->type = (uint8_t)type;
        lib->selected = p[0x18];
        lib->active = p[0x19];
        selected += lib->selected;
        active += lib->active;
        if (o->right && lib->selected!=(i==cursor)) return bp_fail(s,BR_NOTYET,"provider cursor");
        if (type >= SL_APPLE) {
            int state = src_session(s,root,(int)type-SL_APPLE);
            if (state < 0) return bp_fail(s,BR_NOTYET,"service lookup");
            if (state != SS_OFFLINE && state != SS_CONNECTED) return bp_fail(s,BR_STOCK,"service changing");
            lib->status = (uint8_t)state;
        }
    }
    if (!(seen & 1)) return bp_fail(s,BR_NOTYET,"no local provider");
    if (active != (unsigned)(o->cursor==o->chosen)) return bp_fail(s,BR_NOTYET,"active provider mismatch");
    if (selected > 1) return bp_fail(s,BR_NOTYET,"multiple selected providers");
    return BR_GOOD;
}
static inline const uint8_t *src_button(bp_scan *s, ea parent, ea at, int x, int y, int w, int h)
{
    const uint8_t *b = bp_get(s,at,0x200);
    if (!bp_rect(b,0x2cd9780,parent,x,y,w,h)) return NULL;
    unsigned count = bp_u(b+0x1f8);
    return count && count <= 16 && bp_u(b+0x1e0) < count ? b : NULL;
}
static inline void src_load(br_source *o, ea button, const uint8_t *b)
{
    o->load_button=button;
    o->load_image=bp_u(b+0x1e0);
    o->load_images=bp_u(b+0x1f8);
    o->load_off=(uint8_t)bp_disabled(b);
}
static inline int src_header(bp_scan *s, const uint8_t *v, const uint8_t *bar, br_source *o)
{
    ea at = bp_q(v+0x148);
    const uint8_t *info = src_button(s,at,bp_q(bar+0xf8),22,15,46,46);
    const uint8_t *gear = src_button(s,at,bp_q(bar+0xf0),72,15,46,46);
    const uint8_t *load = src_button(s,at,bp_q(bar+0x108),376,7,248,56);
    /* 1bf75c0 moves Local even when hiding the strip. */
    const int dx = o->pane == SRC_SETTINGS ? 0 : 160;
    const uint8_t *tab[3];
    for (int i = 0; i < 3; i+=2) {
        ea button = bp_q(bar+(i == 2 ? 0x100 : 0xe0+i*8));
        tab[i] = src_button(s,at,button,160+160*i+(i<2?dx:0),12,144,58);
        if (!tab[i] && i<2 && o->pane==SRC_LIST)
            tab[i] = src_button(s,at,button,160+160*i,12,144,58);
    }
    if (!info || !bp_visible(info) || bp_u(info+0x1e0)!=(unsigned)(o->pane==SRC_INFO))
        return bp_fail(s,BR_NOTYET,"Info button");
    if (!gear || !bp_visible(gear) || bp_u(gear+0x1e0)!=(unsigned)(o->pane==SRC_SETTINGS))
        return bp_fail(s,BR_NOTYET,"Settings button");
    if (!load || bp_visible(load)!=(o->pane==SRC_LIST)) return bp_fail(s,BR_NOTYET,"LOAD button");
    o->target[0]=bp_q(bar+0xf8);
    o->target[1]=bp_q(bar+0xf0);
    o->info_off = (uint8_t)bp_disabled(info);
    o->gear_off = (uint8_t)bp_disabled(gear);
    if (o->pane == SRC_LIST) src_load(o,bp_q(bar+0x108),load);
    for (int i = 0; i < 3; i+=2) {
        if (!tab[i]) return bp_fail(s,BR_NOTYET,"tab geometry");
        if (!bp_visible(tab[i])) continue;
        if (bp_u(tab[i]+0x1e0) != (unsigned)(i==0)) return bp_fail(s,BR_STOCK,"tab image");
        o->target[i+2]=bp_q(bar+(i==2 ? 0x100 : 0xe0+i*8));
        o->tab_visible |= (uint8_t)(1u<<i);
        if (bp_disabled(tab[i])) o->tab_off |= (uint8_t)(1u<<i);
    }
    return o->tab_visible == (o->pane == SRC_LIST ? 0 : o->pane == SRC_INFO ? 1 : 5) ? BR_GOOD : bp_fail(s,BR_NOTYET,"visible tabs");
}
static inline int src_info(bp_scan *s, const uint8_t *v, const uint8_t *info, br_source *o)
{
    const uint8_t *c = bp_get(s,bp_q(v+0x320),0x30);
    ea at = bp_q(v+0x150);
    int ok = c && bp_q(c) == 0x2df6c00 && bp_q(c+0x18) == at &&
             src_key(c+0x20,o->row[o->cursor].media) && bp_u(c+0x2c) == 1;
    for (int i = 0; i < 5; i++) {
        const uint8_t *label = bp_get(s,bp_q(info+0xf0+8*i),0x178);
        if (!bp_rect(label,VT_LABEL,at,i<3?397:367,20+70*i-(i>=3?2:0),215,42) ||
            (!bp_visible(label) && !(i<3 && o->no_library)) ||
            !bp_name(s,bp_q(label+0x170),o->info[i])) {
            static const char *const why[]={"song label","playlist label","date label","size label","free label"};
            bp_fail(s,0,why[i]);
            ok = 0;
        }
    }
    return ok ? BR_GOOD : bp_fail(s,BR_NOTYET,"info controller");
}
static inline int src_settings(bp_scan *s, const uint8_t *v, const uint8_t *page, const uint8_t *r, br_source *o)
{
    if (bp_u(page+0xd8)!=1) { s->plan->uncovered=1; return bp_fail(s,BR_STOCK,"settings mode"); }
    const int hidden[]={0x100,0x108,0x118};
    for (int i=0;i<3;i++) {
        ea child=bp_q(page+hidden[i]);
        if (!bp_ptr(child)) return bp_fail(s,BR_STOCK,"settings child");
        const uint8_t *flags=bp_get(s,child+0xc0,2);
        if (flags && (*flags & 2)) { s->plan->uncovered=1; return bp_fail(s,BR_STOCK,"extra settings panel"); }
    }
    const uint8_t *c = bp_get(s,bp_q(v+0x328),0x90);
    ea at = bp_q(v+0x160);
    const uint8_t *load = src_button(s,at,bp_q(page+0xe0),31,473,579,60);
    const uint8_t *bg = src_button(s,at,bp_q(page+0x110),384,188,222,74);
    const uint8_t *wave[3];
    for (int i = 0; i < 3; i++) wave[i] = src_button(s,at,bp_q(page+0xe8+8*i),31+194*i,65,191,87);
    if (!c || bp_q(c)!=0x2de4458 || bp_q(c+0x30)!=at || !src_key(c+0x80,o->row[o->cursor].media) ||
        bp_u(c+0x8c)!=1) return bp_fail(s,BR_NOTYET,"settings controller");
    if (!load || !bp_visible(load)) return bp_fail(s,BR_NOTYET,"settings LOAD button");
    if (!bg || !bp_visible(bg)) return bp_fail(s,BR_NOTYET,"background button");
    unsigned color = bp_u(r+0x68);
    if ((color!=1 && color!=3 && color!=4) || r[0xa5]>8) return bp_fail(s,BR_STOCK,"colour value");
    o->wave = (uint8_t)color;
    o->background = r[0xa5];
    if (bp_u(bg+0x1e0)!=o->background || bp_u(bg+0x1f8)!=9) return bp_fail(s,BR_NOTYET,"background image");
    o->background_off = (uint8_t)bp_disabled(bg);
    src_load(o,bp_q(page+0xe0),load);
    static const unsigned value[] = {1,3,4};
    for (int i = 0; i < 3; i++) {
        /* 1bf352c receives !protected in w2. Only the background
         * (1bf35e0) also requires RekordboxDB, in w22. */
        if (!wave[i] || !bp_visible(wave[i]) || bp_u(wave[i]+0x1e0)!=(color==value[i])) return bp_fail(s,BR_NOTYET,"wave image");
        if (bp_disabled(wave[i])) o->wave_off |= (uint8_t)(1u<<i);
    }
    return BR_GOOD;
}
/* what stands beside the list: Library, Info or Settings of the stick under the knob */
static inline int src_beside(bp_scan *s, ea view, const uint8_t *v, const uint8_t *bar, const uint8_t *info, const uint8_t *gear, const uint8_t *status, br_source *o)
{
    o->pane = bp_visible(info) ? SRC_INFO : bp_visible(gear) ? SRC_SETTINGS : SRC_LIST;
    if (o->cursor<0) {
        /* At boot there can be no rows. */
        if (o->right || o->chosen>=0 || o->pane!=SRC_LIST) return bp_fail(s,BR_STOCK,"empty selection");
        const uint8_t *w=bp_get(s,bp_q(v+0x168),0x248);
        if (!w) return bp_fail(s,BR_NOTYET,"empty table read");
        if (bp_q(w)!=0x2df7020 || !bp_rect(w+0x180,0x2df71b0,view,640,140,640,563) ||
            (bp_visible(w+0x180) && bp_u(w+0x30+0xf8))) return bp_fail(s,BR_STOCK,"empty table layout");
        if (bp_visible(bar) && !bp_disabled(bar)) {
            const int off[]={0xe0,0xf0,0xf8,0x100,0x108};
            for (int i=0;i<5;i++) {
                const uint8_t *f=bp_get(s,bp_q(bar+off[i])+0xc0,2);
                if (!f) return bp_fail(s,BR_NOTYET,"empty header read");
                if ((f[0]&2) && !(f[1]&16)) return bp_fail(s,BR_STOCK,"live empty header");
            }
        }
        return BR_GOOD;
    }
    if (!bp_visible(bar) || bp_disabled(bar)) return bp_fail(s,BR_NOTYET,"status bar");
    if (!src_key(status+0x60,o->row[o->cursor].media)) return bp_fail(s,BR_NOTYET,"status media");
    const uint8_t *root = src_root(s,v,o->row[o->cursor].media);
    int header = src_header(s,v,bar,o);
    if (header != BR_GOOD) return header;
    /* A new branch may need another vector. A complete walk with no
     * matching node is an eject, or an inconsistent tree. */
    if (!root && s->have==s->plan->n) s->plan->changed=1;
    if (!root) return bp_fail(s,s->have!=s->plan->n ? BR_NOTYET : BR_STOCK,"missing USB root");
    /* A retained tree key need not still have a mounted Local provider.
     * 1c1aff0 and 1c1f684..94 copy the full local USB ID on mount.
     * Never pair another port's data with this row, even on Settings. */
    if (root[0x14]!=1 || src_media(root+0x18)!=o->row[o->cursor].media || root[0x80]!=1)
        s->plan->changed=1;
    if (root[0x14]!=1) return bp_fail(s,BR_STOCK,"local mount +14");
    if (src_media(root+0x18)!=o->row[o->cursor].media) return bp_fail(s,BR_STOCK,"local media +18");
    o->root=s->local_at;
    if (root[0x80]!=1) return bp_fail(s,BR_STOCK,"no storage record +80");
    if (root[0x98]) return bp_fail(s,BR_STOCK,"protected +98");
    if (root[0x99]>1) return bp_fail(s,BR_STOCK,"settings flag +99");
    /* ManagementSystemType: 79a67c/79a8f4 names 0 Invalid (also the
     * constructor default), 1 RekordboxDB, 2 FileSystem. On a confirmed
     * local mount 1c04e70 only consumes counts/date for RekordboxDB.
     * Available space is independent (1be569c). */
    switch (root[0xa4]) {
        case 0: case 2: o->no_library=1; break;
        case 1: o->no_library=0; break;
        default: return bp_fail(s,BR_STOCK,"management type +a4");
    }
    if (!o->no_library) {
        o->songs = bp_u(root+0x9c);
        o->playlists = bp_u(root+0xa0);
        if (o->songs>INT32_MAX || o->playlists>INT32_MAX) return bp_fail(s,BR_STOCK,"library counts");
    }
    o->free_bytes = bp_q(root+0xb0);
    o->total = bp_q(root+0xb8);
    /* 1be569c formats free space independently of total. A confirmed
     * FileSystem mount can display 0.0 GB. Never accept free > total. */
    if (!o->total && root[0xa4]!=2) return bp_fail(s,BR_STOCK,"zero size +b8");
    if (o->free_bytes>o->total) return bp_fail(s,BR_STOCK,"free exceeds size");
    if (o->pane != SRC_INFO) {
        int rc = o->pane==SRC_LIST ? src_libraries(s,view,v,root,o) : src_settings(s,v,gear,root,o);
        if (rc!=BR_GOOD) return rc;
        if (o->no_library && !root[0x99] && !o->load_off) return bp_fail(s,BR_STOCK,"LOAD without settings");
        if (o->no_library && o->pane==SRC_SETTINGS) {
            if (!o->background_off) return bp_fail(s,BR_STOCK,"live file background");
            if (o->wave_off!=(root[0xa4]==2 ? 0 : 7)) return bp_fail(s,BR_STOCK,"file wave controls");
        }
        return BR_GOOD; /* whether LOAD can be pressed is the button's own word: a reckoning of ours disagreed on b.sr's deck and kept the page stock (2026-12-28) */
    }
    if (!o->no_library && !bp_name(s,bp_q(root+0x88),o->date)) return bp_fail(s,BR_NOTYET,"date pointer");
    return src_info(s,v,info,o);
}
/* 1bcdc10 binds the two IDs and selected colour. 1bce148 fixes the
 * order. 1d927e0 sizes the table. Only the unscrolled, nine-row layout
 * with the same live selection can be painted. EP owns every gesture. */
static inline int src_chooser(bp_scan *s,const uint8_t *v,br_source *o)
{
    ea popup=bp_q(v+0x2d0), ctrl=bp_q(v+0x2d8);
    uint64_t media=o->row[o->cursor].media;
    if (o->pane!=SRC_SETTINGS || o->background_off || !bp_ptr(ctrl) || !bp_ptr(popup)) return bp_fail(s,BR_STOCK,"chooser context");
    const uint8_t *c=bp_get(s,ctrl,0x50);
    if (!c) return bp_fail(s,BR_NOTYET,"chooser link");
    if (bp_q(c)!=0x2dc3e78 || bp_q(c+0x10)!=popup || src_media(c+0x38)!=media ||
        !src_key(c+0x40,media) || bp_u(c+0x4c)!=o->background) return bp_fail(s,BR_STOCK,"chooser media or index");
    const uint8_t *p=bp_get(s,popup,0x152);
    if (!p) return bp_fail(s,BR_NOTYET,"chooser read");
    const unsigned h=SRC_COLORS*SRC_COLOR_H;
    if (bp_q(p)!=0x2f76ca8 || bp_q(p+0x30)!=0x2f76d10 ||
        !bp_rect(p+0x90,0x2f76f50,o->view,0,0,1280,800) || !bp_visible(p+0x90) ||
        bp_disabled(p+0x90) || bp_q(p+0x90+0x38) || bp_u(p+0x38)!=SRC_COLOR_X ||
        bp_u(p+0x3c)!=SRC_COLOR_Y || bp_u(p+0x40)!=SRC_COLOR_W || bp_u(p+0x44)!=h ||
        bp_u(p+0x70)!=SRC_COLORS || bp_u(p+0x68)<SRC_COLORS || bp_u(p+0x68)>64) return bp_fail(s,BR_STOCK,"chooser layout");
    ea table=bp_q(p+0x58);
    int only=bp_children(s,p+0x90,&table,1,1,NULL);
    if (only!=BR_GOOD) return bp_fail(s,only,"chooser children");
    const uint8_t *box=bp_get(s,table,0x148);
    const uint8_t *rows=bp_get(s,bp_q(p+0x60),8*SRC_COLORS);
    if (!box || !rows) return bp_fail(s,BR_NOTYET,"chooser rows");
    if (!bp_rect(box,0x3213e98,popup+0x90,SRC_COLOR_X,SRC_COLOR_Y,SRC_COLOR_W,h) ||
        bp_q(box+0x38) || !bp_visible(box) || bp_disabled(box) || bp_q(box+0xd8)!=table+0x128 ||
        bp_q(box+0x140)!=popup+0x30 ||
        bp_u(box+0xf8)!=SRC_COLORS || bp_u(box+0xfc)!=SRC_COLOR_H ||
        bp_u(box+0x120)!=1 || !bp_u(box+0x118)) return bp_fail(s,BR_STOCK,"chooser table");
    const uint8_t *vp=bp_get(s,bp_q(box+0xe0),0x280);
    const uint8_t *range=bp_get(s,bp_q(box+0x110),8);
    if (!range || !vp) return bp_fail(s,BR_NOTYET,"chooser range read");
    if (bp_q(vp)!=0x32135b0 || bp_q(vp+0x18)!=table || bp_q(vp+0x278)!=table ||
        vp[0x111] || bp_u(vp+0x124) || bp_u(range)!=o->background ||
        bp_u(range+4)!=o->background+1u) return bp_fail(s,BR_STOCK,"chooser selection");
    for (int i=0;i<SRC_COLORS;i++)
        if (!bp_text(s,bp_q(rows+8*i),NULL,src_colors[i])) return bp_fail(s,BR_STOCK,"chooser colour");
    o->chooser=1;
    return BR_GOOD;
}
static inline int src_decode(bp_scan *s, ea view, void *out)
{
    br_source *o = out;
    int type = bp_type(s,view,VT_SOURCEVIEW);
    if (type != BR_GOOD) return bp_fail(s,type,"view type");
    const uint8_t *v = bp_get(s,view,0x340);
    if (!v) return bp_fail(s,BR_NOTYET,"view read");
    if (!bp_rect(v,VT_SOURCEVIEW,0,0,0,1280,800) || bp_q(v+0x38) ||
        !bp_visible(v) || bp_disabled(v)) return bp_fail(s,BR_STOCK,"view bounds or flags");
    o->view=view;
    int beside=0;
    ea front=0;
    int clear = src_clear(s,v,&beside,&front);
    /* A new attached chooser can change the child vector before its
     * flags are available. Withdraw the old picture on that first look. */
    if (front || (clear!=BR_GOOD && !s->plan->building && bp_q(v+0x2d0)))
        s->plan->uncovered=1;
    if (clear != BR_GOOD) return clear;
    clear = bp_above(s,view,v);
    if (clear != BR_GOOD) return bp_fail(s,clear,"foreground sibling");
    s->plan->body=1;
    const uint8_t *title = bp_get(s,bp_q(v+0x138),0xc8);
    const uint8_t *bar = bp_get(s,bp_q(v+0x148),0x110);
    const uint8_t *info = bp_get(s,bp_q(v+0x150),0x118);
    const uint8_t *stream = bp_get(s,bp_q(v+0x158),0xc8);
    const uint8_t *gear = bp_get(s,bp_q(v+0x160),0x120);
    const uint8_t *status = bp_get(s,bp_q(v+0x310),0x70);
    if (!title || !bar || !info || !stream || !gear || !status) return bp_fail(s,BR_NOTYET,"pane read");
    const int foreign = bp_visible(stream);
    if (foreign) s->plan->uncovered=1;
    if ((foreign && (bp_visible(info) || bp_visible(gear))) || (bp_visible(info) && (bp_visible(gear) || bp_disabled(info))) ||
        (bp_visible(gear) && bp_disabled(gear))) return bp_fail(s,BR_STOCK,"pane visibility");
    if (!bp_rect(title,0x3004270,view,0,0,1280,70) || !bp_visible(title) ||
        !bp_rect(bar,0x2de4dc8,view,640,70,640,70) ||
        !bp_rect(info,0x2df55b8,view,640,140,640,563) || !bp_rect(gear,0x2dc8a68,view,640,140,640,563) ||
        !bp_rect(stream,0x2df7eb0,view,640,140,640,563) || !status || bp_q(status)!=0x2df45f0 ||
        bp_q(status+0x28)!=bp_q(v+0x148)) return bp_fail(s,BR_STOCK,"pane geometry or type");
    /* Everything above is independent of the current selection. The
     * continuous reader may rediscover rows behind this checked shell. */
    if (s->plan->follow && !s->plan->uncovered) s->plan->prefix=s->used;
    /* A confirmed pane change invalidates every value in the last one. */
    s->plan->pane=1+(bp_visible(info) ? SRC_INFO : bp_visible(gear) ? SRC_SETTINGS : SRC_LIST);
    int left = src_left(s,view,v,o);
    if (left != BR_GOOD) return left;
    /* Only resting on the left detent is ours. An activated selection,
     * right focus or conflicting pane belongs to the native UI. */
    int login = o->cursor>=0 && o->row[o->cursor].kind==SRC_SKIP;
    if (beside && !login) return src_gap(s,"unexpected panel");
    if (login && (o->right || o->chosen==o->cursor || foreign || bp_visible(info) || bp_visible(gear))) {
        s->plan->uncovered=1;
        return bp_fail(s,BR_STOCK,"pane conflict");
    }
    if (foreign) o->hole = 1;
    if (front) {
        if (o->hole || o->cursor<0) return bp_fail(s,BR_STOCK,"overlay without local selection");
        if (front==bp_q(v+0x2d0)+0x90) {
            if (!bp_ptr(bp_q(v+0x2d8)) || !bp_visible(gear)) return bp_fail(s,BR_STOCK,"chooser without settings");
            int rc=src_beside(s,view,v,bar,info,gear,status,o);
            return rc==BR_GOOD ? src_chooser(s,v,o) : rc;
        }
        o->message=front;
        int rc=bp_box(s,view,front,&o->native);
        if (rc!=BR_GOOD) return bp_fail(s,rc,"message layout");
    }
    if (!o->hole) return src_beside(s,view,v,bar,info,gear,status,o);
    /* A detent from a USB can discard the entire right-hand tail.
     * Confirm only the retained prefix in vector two. The inert side
     * prompt stays behind an opaque, empty pane. No login descendants. */
    if (login && s->plan->follow && s->have==s->plan->n && s->used<s->have) {
        for (int i=0;i<s->used;i++) if (!s->seen[i]) return bp_fail(s,BR_STOCK,"incomplete panel plan");
        s->plan->n=s->have=s->used;
        const bp_span *last=&s->plan->span[s->used-1];
        s->plan->bytes=last->pos+last->n;
    }
    if (login) o->hole=0;
    o->pane = SRC_LIST;
    return BR_GOOD;
}
static inline int src_decimal(const char *text, uint64_t value, int tenths)
{
    char digits[24];
    unsigned n = 0;
    do {
        digits[n++] = (char)('0'+value%10);
        value /= 10;
        if (tenths && n==1) digits[n++] = '.';
    } while (value || (tenths && n==2));
    while (n) {
        const char c=digits[--n];
        if (*text!=c && !(c=='.' && *text==',')) return 0;
        text++;
    }
    return !*text;
}
static inline int br_source_read(br_page_cache *cache, br_source *out)
{
    int rc = bp_read(cache,src_decode,out,sizeof *out);
    if (rc != BR_GOOD) return rc;
    title_compose(out->date);
    title_compose(out->info[2]);
    for (int i = 0; i < out->n; i++) {
        title_compose(out->row[i].label);
        const br_source_row *r = out->row+i;
        if (r->kind == SRC_MOD && strcmp(r->label,"MOD MENU")) { cache->reason="MOD row text"; rc=BR_STOCK; }
        if (r->kind == SRC_USB && !r->label[0]) { cache->reason="empty USB name"; rc=BR_STOCK; }
    }
    if (out->pane == SRC_INFO) {
        if (out->no_library) {
            if (out->info[0][0] || out->info[1][0] || out->info[2][0]) { cache->reason="unexpected library labels"; rc=BR_STOCK; }
        } else if (!src_decimal(out->info[0],out->songs,0) || !src_decimal(out->info[1],out->playlists,0) ||
                   !out->date[0] || strcmp(out->date,out->info[2])) { cache->reason="library labels"; rc=BR_NOTYET; }
        for (int i = 0; i < 2; i++) {
            double units = (double)(float)(i ? out->free_bytes : out->total) / 1073741824.0;
            const double x=10*units;
            const uint64_t base=(uint64_t)x;
            if (rc==BR_GOOD && !src_decimal(out->info[3+i],(uint64_t)(x+0.5),1) &&
                !(!(base&1) && x-base==0.5 && src_decimal(out->info[3+i],base,1))) {
                cache->reason=i ? "free value" : "size value";
                rc=BR_STOCK;
            }
        }
    }
    if (rc != BR_GOOD) {
        cache->n = cache->bytes = 0;
        memset(out,0,sizeof *out);
    }
    return rc;
}
static inline int src_present(br_model *m, int (*show)(const br_model *))
{
    return bp_present(m,m->source.message,&m->source.native,show);
}
#endif
#endif
