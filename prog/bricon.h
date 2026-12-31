/* SPDX-License-Identifier: GPL-3.0-only
 * SOURCE, painter thread only. The core's srcicon is an unnamed root
 * child. ov_create_windows gives it these masks and an empty input shape. */
#ifndef NS_BRICON_H
#define NS_BRICON_H

static struct {
    Window peer, tile, dock;
    Window rail;             /* our input-empty copy inside the departing icon */
    int64_t until;
    Pixmap pixels;
    XRectangle *(*rects)(Display *, Window, int, int *, int *);
} icon;

static int icon_matches(Window w, const XWindowAttributes *a, int row)
{
    const long mask = ButtonPressMask | ExposureMask | VisibilityChangeMask;
    if (!a->override_redirect || a->border_width || (a->all_event_masks & mask) != mask ||
        !source_slot(row, a->x, a->y, a->width, a->height)) return 0;
    int n = -1, order;
    XRectangle *r = icon.rects(W.d, w, 2 /* ShapeInput */, &n, &order);
    if (r) XFree(r);
    if (n != 0) return 0;
    r = icon.rects(W.d, w, 0 /* ShapeBounding */, &n, &order);
    const int full = r && n == 1 && !r->x && !r->y && r->width == AZ_W && r->height == AZ_H;
    if (r) XFree(r);
    return full;
}

static int dock_rect(int x,int y,int w,int h)
{
    /* menu_layout.c, 1280 x 800. The focused menu spans the full width. */
    return x==640 && y==70 && w==640 && h==625;
}
/* Subscribe before the first look, including windows already mapped.
 * Wake the cut on map, move, restack or withdrawal even on a still page.
 * Events are hints only. Recheck the live window under the server grab. */
static int icon_update(int before, int row)
{
    if (!icon.rects) return 0;
    if ((before < 0) != (row < 0))
        XSelectInput(W.d, DefaultRootWindow(W.d), row < 0 ? 0 : SubstructureNotifyMask);
    int check = row != before;
    while (XPending(W.d)) {
        XEvent e;
        XNextEvent(W.d, &e);
        if (e.type == MapNotify && e.xmap.window != icon.tile && e.xmap.window != icon.rail) check = 1;
        if (e.type == ConfigureNotify) {
            XConfigureEvent *c = &e.xconfigure;
            if (c->window != icon.tile && (c->window == icon.peer || c->window == icon.dock ||
                (icon.rail && c->width >= NS_W && c->height >= 625) ||
                dock_rect(c->x,c->y,c->width,c->height) ||
                (!c->x && !c->y && c->width >= NS_W && c->height >= 800) ||
                source_slot(row, c->x, c->y, c->width, c->height))) check = 1;
        }
        if ((e.type == UnmapNotify && (e.xunmap.window == icon.peer || e.xunmap.window == icon.dock)) ||
            (e.type == DestroyNotify && (e.xdestroywindow.window == icon.peer || e.xdestroywindow.window == icon.dock))) check = 1;
        if (icon.until) {
            /* A park followed by a remap is a new use, even within
             * one paint interval. Never renew the departing icon. */
            if (e.type == UnmapNotify && (e.xunmap.window == icon.peer || e.xunmap.window == icon.rail))
                icon.until = 1, check = 1;
            if (e.type == DestroyNotify && e.xdestroywindow.window == icon.rail)
                icon.rail = None, icon.until = 1, check = 1;
        }
    }
    return check;
}

/* A notification always comes AFTER a move/unmap. Put our own tile under
 * the icon before cutting, so even the first exposed pixel comes from our
 * pixmap. Never move or raise the core's window. Called with X grabbed. */
static Window icon_find(int row, Window leaving)
{
    Window root, parent, *children = NULL, found = None;
    unsigned n = 0;
    icon.dock = None;
    if (row < 0 || !XQueryTree(W.d, DefaultRootWindow(W.d), &root, &parent, &children, &n)) return None;
    int below_browse = 0, saw_browse = 0;
    for (unsigned i = n; i > 0; i--) {
        Window w = children[i-1];
        if (w == W.w) { saw_browse=1; if (!found) below_browse = 1; continue; }
        XWindowAttributes a;
        if (w == icon.tile || w == H0st.wave || !XGetWindowAttributes(W.d, w, &a) ||
            a.class != InputOutput || a.map_state != IsViewable) continue;
        /* A mapped icon behind EP147 cannot cover a hole. */
        if (!a.x && !a.y && a.width >= NS_W && a.height >= 800) break;
        if (leaving && a.y==BR_Y && a.height==625 && (a.width==NS_W || dock_rect(a.x,a.y,a.width,a.height))) {
            found=None;
            break;
        }
        if (a.override_redirect && dock_rect(a.x,a.y,a.width,a.height)) icon.dock=w;
        if (!found && icon_matches(w, &a, row)) found=w;
        if (found && icon.dock) break;
    }
    if (children) XFree(children);
    if (!found || (leaving && (found!=leaving || !saw_browse))) return None;
    if (leaving) {
        /* The core draws directly into a leaf. Never cover another child. */
        children=NULL;
        if (!XQueryTree(W.d,found,&root,&parent,&children,&n)) return None;
        const int ours = icon.rail ? n==1 && children[0]==icon.rail : n==0;
        if (children) XFree(children);
        if (!ours) return None;
    }
    if (!icon.tile) {
        icon.pixels = XCreatePixmap(W.d, W.w, AZ_W, AZ_H, DefaultDepth(W.d, DefaultScreen(W.d)));
        XSetWindowAttributes a = { .override_redirect = True, .background_pixmap = icon.pixels };
        icon.tile = XCreateWindow(W.d, root, 0, BR_Y, AZ_W, AZ_H, 0, CopyFromParent, InputOutput,
                                   CopyFromParent, CWOverrideRedirect | CWBackPixmap, &a);
        W.shape(W.d, icon.tile, 2, 0, 0, NULL, 0, 0, 0);
    }
    XWindowChanges c = { .y = BR_Y + row * AZ_H, .sibling = below_browse ? found : W.w, .stack_mode = Below };
    XConfigureWindow(W.d, icon.tile, CWY | CWSibling | CWStackMode, &c);
    return found;
}

static void icon_back(int row)
{
    const int y = row * AZ_H, h = y + AZ_H <= BR_H ? AZ_H : BR_H - y;
    XCopyArea(W.d, W.m, icon.pixels, W.g, 0, y, AZ_W, h, 0, 0);
    XMapWindow(W.d, icon.tile);
    XClearWindow(W.d, icon.tile);
    if (icon.rail) XClearWindow(W.d, icon.rail);
}

static int icon_allowed(void)
{
    return (!icon.until || now_ns()<icon.until) &&
        __atomic_load_n(&S->br_up,__ATOMIC_ACQUIRE) && __atomic_load_n(&S->br_want,__ATOMIC_ACQUIRE)==1 &&
        !__atomic_load_n(&S->msg,__ATOMIC_ACQUIRE) && !__atomic_load_n(&S->info_open,__ATOMIC_ACQUIRE);
}

/* As for the Stems strips, X clips our child to its parent. It cannot
 * float over a menu, provoke a raise via VisibilityNotify, or survive
 * a park. Use the same pixels below the hole and inside the icon.
 * The server is grabbed from identity check through map. */
static void icon_rail(void)
{
    XSetWindowAttributes a = { .override_redirect=True, .background_pixmap=icon.pixels,
        .win_gravity=UnmapGravity, .event_mask=StructureNotifyMask };
    icon.rail=XCreateWindow(W.d,icon.peer,0,0,AZ_W,AZ_H,0,CopyFromParent,InputOutput,
        CopyFromParent,CWOverrideRedirect|CWBackPixmap|CWWinGravity|CWEventMask,&a);
    W.shape(W.d,icon.rail,2,0,0,NULL,0,0,0);
    XMapWindow(W.d,icon.rail);
    icon.until=now_ns()+270000000LL; /* 30 ms of the 300 for scheduling and X */
}
#endif
