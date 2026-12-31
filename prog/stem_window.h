/* SPDX-License-Identifier: GPL-3.0-only
 * Keep the hole. Show the matching slice of our cards pixmap through
 * it as a child of the strip. Children clip the core's ordinary puts
 * without obscuring their parent for VisibilityNotify. X removes this
 * client's child on disconnect, even on SIGKILL. Never shape, move,
 * raise, select events on or unmap another client's window. */
#ifndef NS_STEM_WINDOW_H
#define NS_STEM_WINDOW_H
#include <X11/Xlib.h>
#include "overlap.h"
typedef struct {
    Window parent, child, under;
    unsigned revision, picture;
    int right;
} ov_mirror;
typedef void (*ov_shape_fn)(Display *, Window, int, int, int, XRectangle *, int, int, int);

static inline int ov_candidate(const XWindowAttributes *a)
{
    const long mask = VisibilityChangeMask | ExposureMask | ButtonPressMask;
    return a->override_redirect && a->class == InputOutput && a->map_state == IsViewable &&
           (a->all_event_masks & mask) == mask;
}

/* Filter both the ordinary shape and the BROWSE handoff. Never cut into
 * the cards for a stale Configure or before both copies are installed. */
static inline int ov_card_shape(ov_map map, const ov_mirror mirrors[2], int wy,
                                XRectangle base, XRectangle *out)
{
    for (int i=0;i<OV_MAX;i++) {
        ov_slot *s=map.slot+i;
        const XRectangle r=s->rect;
        if (!s->id || !ov_strip(r.x,r.y,r.width,r.height)) continue;
        const ov_mirror *m=mirrors+(r.x==650);
        if (!m->child || !m->under || m->parent!=s->id || m->revision!=s->revision || m->right<=r.x)
            s->id=None;
        else if (m->right<r.x+r.width) s->rect.width=m->right-r.x;
    }
    return ov_shape(&map,wy,base,out);
}

/* Drawing connection only. Prepare the replacement first. The caller
 * changes the main shape, THEN retires the previous pair on this same
 * connection. An ordinary card is as valid as a Stems card. */
static inline int ov_mirror_sync(ov_mirror *m, Display *d, ov_shape_fn shape,
                                 const ov_map *map, int side, unsigned picture,
                                 Pixmap cards, int wy, int right)
{
    const ov_slot *slot = NULL;
    if (picture && cards) for (int i=0;i<OV_MAX;i++) {
        const ov_slot *s = &map->slot[i];
        const XRectangle r = s->rect;
        if (s->id && r.x == (side ? 650 : 10) && r.x < right &&
            ov_strip(r.x,r.y,r.width,r.height)) {
            slot=s;
            if (right > r.x+r.width) right = r.x+r.width;
            break;
        }
    }
    if (slot && m->parent == slot->id && m->revision == slot->revision) {
        if (!m->child || (m->picture == picture && m->right == right)) return 0;
        if (m->right != right) {
            XResizeWindow(d,m->child,right,slot->rect.y-wy+slot->rect.height);
            XResizeWindow(d,m->under,right,slot->rect.y-wy+slot->rect.height);
            m->right = right;
        }
        m->picture = picture;
        XClearWindow(d,m->child);
        return 1;
    }
    const int had = m->under != None;
    *m = (ov_mirror){0};
    if (!slot) return had;
    /* The left strip doubles as the menu. Map OUTSIDE its bounds before
     * checking its current geometry. If the event was stale, nothing
     * showed. On any later resize (including during the round trip)
     * UnmapGravity takes the child down at the server. Moving a child
     * into place cannot remap it. */
    const XRectangle r = slot->rect;
    const int y = r.y-wy;
    XSetWindowAttributes attr = {.background_pixmap=cards, .win_gravity=UnmapGravity,
                                 .override_redirect=True};
    Window child = XCreateWindow(d,slot->id,-right,-y,right,y+r.height,0,CopyFromParent,
                                 InputOutput,CopyFromParent,CWBackPixmap|CWWinGravity|CWOverrideRedirect,&attr);
    shape(d,child,2 /* ShapeInput */,0,0,NULL,0,0,0);
    XMapWindow(d,child);
    *m = (ov_mirror){slot->id,child,None,slot->revision,picture,right};
    XWindowAttributes a;
    if (!XGetWindowAttributes(d,slot->id,&a) || !ov_candidate(&a) ||
        a.x != r.x || a.y != r.y || a.width != r.width || a.height != r.height) {
        XDestroyWindow(d,child);
        m->child = None; /* retry only on a new place or map */
        return 1;
    }
    /* Same pixmap origin as our main window. The parent clips the
     * negative part. Also stop at the edge of a stock FX panel. */
    XMoveWindow(d,child,-r.x,-y);

    /* A child leaves WITH the strip on MoveResize(-16,-16,1,1).
     * Put the identical slice directly BELOW the strip, above EP147.
     * X paints the exposed background in the park request itself, even
     * if our ConfigureNotify is still in flight. No visibility fight:
     * neither copy covers the core from above. Shape before mapping. */
    Window under=XCreateWindow(d,a.root,0,wy,right,y+r.height,0,CopyFromParent,
                               InputOutput,CopyFromParent,CWBackPixmap|CWOverrideRedirect,&attr);
    XRectangle slice={r.x,y,r.width,r.height};
    shape(d,under,2,0,0,NULL,0,0,0);
    shape(d,under,0,0,0,&slice,1,0,0);
    XWindowChanges below={.sibling=slot->id,.stack_mode=Below};
    XConfigureWindow(d,under,CWSibling|CWStackMode,&below);
    XMapWindow(d,under);
    m->under=under;
    return 1;
}

static inline void ov_retire(Display *d, ov_mirror old, const ov_mirror *next)
{
    if (old.child && old.child!=next->child) XDestroyWindow(d,old.child);
    if (old.under && old.under!=next->under) XDestroyWindow(d,old.under);
}
#endif
