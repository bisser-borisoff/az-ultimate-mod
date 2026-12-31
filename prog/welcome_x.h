/* SPDX-License-Identifier: GPL-3.0-only
 * Included by main.c. A still background of a child of W.w, like the
 * cards. Never a root window, a focus target or an SDK surface. */
#ifndef NS_WELCOME_X_H
#define NS_WELCOME_X_H
#include "welcome_pixels.h"

static Window welcome_child;
static unsigned welcome_mask;
#define WREAD(f) __atomic_load_n(&S->f,__ATOMIC_ACQUIRE)
#define WSTATE(n) __atomic_store_n(&S->welcome_up,(uint8_t)(n),__ATOMIC_RELEASE)
/* The mod knows the SDK decks. Only this painter knows whether a
 * prediction, grey load screen, card or texture is still in flight. */
static int welcome_ready(unsigned face)
{
    if (!face || WREAD(welcome)!=face || !WREAD(visible) || !WREAD(pr_up) ||
        WREAD(decks)!=g_decks || browse_shows() || WREAD(touch.cover) ||
        ns_message(S,now_ns()) || WREAD(msg) || ms_card() || K.up || WREAD(touch.over) ||
        WREAD(info_open) || WREAD(sheet) || WREAD(ctl_open) || (ns_guard(S)&3) ||
        g_up>=0 || g_due || g_quit || !ns_fits(S,ns_face(S,NS_GL))) return 0;
    for (int i=0;i<4;i++) {
        if (g_seen[i]!=generation(i) || g_lane[i]==LD_WORDS || g_pend[i] ||
            ns_uncertain(S,i) || (WREAD(load[i].seq)&1) || (WREAD(touch.play[i])&1)) return 0;
        if (!ns_gate(S,i) && !!WREAD(deck[i].loaded)!=!!atomic_load(&g_file[i])) return 0;
        if (g_seen[i] && g_lane[i]!=LD_EMPTY && !interactive(i)) return 0;
        if (!welcome_child && S->whole && (ns_small(g_decks) || slot_of(i)>=0)) {
            uint64_t card=ns_face(S,NS_WAVE+i);
            if (!ns_current(S,card) || (g_seen[i] && g_lane[i]!=LD_EMPTY &&
                !ns_has(card,NS_BPM_READY))) return 0;
        }
        if (g_lane[i]==LD_LIVE && g_seen[i] && (g_decks!=2 || slot_of(i)>=0) &&
            !ns_wave_current(S,i)) return 0;
    }
    return 1;
}
static void welcome_hide(void)
{
    if (welcome_child) {
        WSTATE(128|welcome_mask);
        /* X paints both the frozen live lanes and the ordinary cards
         * from their backgrounds in the destroy request itself. */
        if (wave_offset) {
            XGrabServer(W.d);
            wave_shape((XRectangle){0,0,SC.fx_hole?NS_FX_HOLE:NS_W,GE->wh});
        }
        XDestroyWindow(W.d,welcome_child);
        if (wave_offset) XUngrabServer(W.d);
        XSetWindowBackgroundPixmap(W.d,W.gl,None);
        XSync(W.d,False);
        welcome_child=None;
    }
    WSTATE(WREAD(welcome)?128:0);
}
static int welcome_show(unsigned face)
{
    const unsigned errors=wave_errors;
    /* Extend only the black ground. The art and OK stay in panel coordinates. */
    fi_rect a=fi_screen_area(face,S->whole);
    a.y-=fi_offset(face,S->whole);
    welcome_canvas c={a,calloc((size_t)a.w*a.h,sizeof(uint32_t))};
    if (!c.pixels) return 0;
    fi_paint paint={&c,welcome_fill,welcome_image,0};
    XImage *im=fi_draw(&paint,face) ? XCreateImage(W.d,W.v,W.depth,ZPixmap,0,
        (char *)c.pixels,a.w,a.h,32,a.w*4) : NULL;
    if (!im) { free(c.pixels); return 0; }
    XGCValues values={.graphics_exposures=False};
    GC gc=XCreateGC(W.d,W.w,GCGraphicsExposures,&values);
    if (!gc) { XDestroyImage(im); return 0; }
    Pixmap bg=XCreatePixmap(W.d,W.w,a.w,a.h,W.depth);
    XPutImage(W.d,bg,gc,im,0,0,0,0,a.w,a.h);
    XDestroyImage(im);
    XSetWindowAttributes attr={.background_pixmap=bg};
    Window child=XCreateWindow(W.d,W.w,a.x,a.y+fi_offset(face,S->whole)-GE->wy+wave_offset,
        a.w,a.h,0,CopyFromParent,InputOutput,CopyFromParent,CWBackPixmap,&attr);
    W.shape(W.d,child,2,0,0,NULL,0,0,0);
    XFreePixmap(W.d,bg);
    /* X does not retain covered EGL pixels. Give the live drawable
     * its own last complete image until unmap, including the reminder. */
    Pixmap last=XCreatePixmap(W.d,W.gl,NS_W,GE->h,W.depth);
    XCopyArea(W.d,W.gl,last,gc,0,0,NS_W,GE->h,0,0);
    XFreeGC(W.d,gc);
    XSync(W.d,False);
    WSTATE(face|128);
    if (errors!=wave_errors || !welcome_ready(face)) {
        XDestroyWindow(W.d,child);
        XFreePixmap(W.d,last);
        return 0;
    }
    XSetWindowBackgroundPixmap(W.d,W.gl,last);
    XFreePixmap(W.d,last);
    /* Only Upper part needs a change of clip as well as a map. Group
     * these two requests. No drawing or round trip inside the grab. */
    if (wave_offset) XGrabServer(W.d);
    XMapWindow(W.d,child);
    if (wave_offset) {
        wave_shape((XRectangle){0,-wave_offset,NS_W,800-NS_BWY});
        XUngrabServer(W.d);
    }
    welcome_child=child;
    welcome_mask=face;
    XWindowAttributes actual;
    if (!XGetWindowAttributes(W.d,child,&actual) || actual.map_state!=IsViewable ||
        errors!=wave_errors || !welcome_ready(face)) {
        welcome_hide();
        return 0;
    }
    WSTATE(face);
    return 1;
}
/* Called after a completed swap, only on request. The small card leaves
 * the uncovered lanes live. A full page parks GL but keeps the existing
 * header, X event queue, heartbeats and stock escape paths responsive. */
static int welcome_step(int64_t due)
{
    const unsigned face=WREAD(welcome);
    if (welcome_child) {
        if (!welcome_ready(welcome_mask)) welcome_hide();
        return 0;
    }
    if (!face) { WSTATE(0); return 0; }
    if (WREAD(welcome_up) || !welcome_ready(face)) return 0;
    if (!welcome_show(face)) { WSTATE(128); return 0; }
    if (!(face&FI_PAGE)) return 0;
    st_end(due);
    const unsigned change=overlays.change;
    while (welcome_ready(face)) {
        const int64_t now=now_ns();
        if (now-WREAD(beat_ns)>NS_MSG_NS || (S->whole && now-__atomic_load_n(&g_cards_at,__ATOMIC_RELAXED)>150000000LL)) break;
        __atomic_fetch_add(&S->alive,1,__ATOMIC_RELAXED);
        events(now);
        if (change!=overlays.change) break;
        taps(1);
        usleep(8000);
    }
    welcome_hide();
    return 1;
}
#undef WREAD
#undef WSTATE
#endif
