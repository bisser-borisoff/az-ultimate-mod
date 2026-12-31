/* SPDX-License-Identifier: GPL-3.0-only
 * The core raises its covered windows, then sdk_overlay_place_xwin
 * raises ours in the same pass. Avoid covering them in the first place.
 * These are screen coordinates on the AZ, not relative to our window. */
#ifndef NS_OVERLAP_H
#define NS_OVERLAP_H
#include <string.h>
enum { OV_MAX = 12, OV_PARTS = 64 };
typedef struct { unsigned long id; XRectangle rect; unsigned revision; } ov_slot;
typedef struct { ov_slot slot[OV_MAX]; unsigned change; } ov_map;
static inline int ov_strip(int x, int y, int w, int h)
{
    return (x == 10 || x == 650) && w == 619 &&
           ((y == 530 && h == 20) || (y == 483 && h == 67));
}
static inline int ov_small(int x, int y, int w, int h)
{
    /* screen_overlays.c STATS, stem_overlay.c lanes, strips and 4-deck dots.
     * Match the actual rectangle: no cut for the FX choice or a parked window. */
    if (y == 56 && h == 26 && w > 0 && x+w == 1270) {
        /* Each slot is truncated separately at 1280 px. Two are 99 px,
         * two 104 px and one 76 px. */
        for (int a = 0; a <= 2; a++) for (int b = 0; b <= 2; b++) {
            const int rest = w - 99*a - 104*b;
            if (rest == 0 || rest == 76) return 1;
        }
    }
    return ov_strip(x,y,w,h) ||
           (x == 0 && w == 144 && h == 38 && (y == 80 || y == 202 || y == 324 || y == 446));
}
static inline void ov_place(ov_map *m, unsigned long id, int x, int y, int w, int h)
{
    int free_slot = -1;
    const int show = ov_small(x, y, w, h);
    const XRectangle r = {x, y, w, h};
    for (int i = 0; i < OV_MAX; i++) {
        ov_slot *s = &m->slot[i];
        if (!s->id) free_slot = i;
        if (s->id != id) continue;
        if (show && !memcmp(&s->rect, &r, sizeof r)) return;
        *s = (ov_slot){show ? id : 0, r, ++m->change};
        return;
    }
    if (show && free_slot >= 0) m->slot[free_slot] = (ov_slot){id, r, ++m->change};
}
/* One ShapeSet request. Setting the full window before subtracting holes
 * would itself generate a new VisibilityNotify for every other window. */
static inline int ov_shape(const ov_map *m, int wy, XRectangle base, XRectangle *out)
{
    int n = 1;
    out[0] = base;
    for (int i = 0; i < OV_MAX; i++) if (m->slot[i].id) {
        const XRectangle h = m->slot[i].rect;
        for (int j = n-1; j >= 0; j--) {
            const XRectangle a = out[j];
            const int right = a.x+a.width, bottom = a.y+a.height;
            const int x0 = h.x > a.x ? h.x : a.x, y0 = h.y-wy > a.y ? h.y-wy : a.y;
            const int x1 = h.x+h.width < right ? h.x+h.width : right;
            const int y1 = h.y-wy+h.height < bottom ? h.y-wy+h.height : bottom;
            if (x1 <= x0 || y1 <= y0 || n+3 > OV_PARTS) continue;
            out[j] = out[--n];
            if (y0 > a.y) out[n++] = (XRectangle){a.x,a.y,a.width,y0-a.y};
            if (y1 < bottom) out[n++] = (XRectangle){a.x,y1,a.width,bottom-y1};
            if (x0 > a.x) out[n++] = (XRectangle){a.x,y0,x0-a.x,y1-y0};
            if (x1 < right) out[n++] = (XRectangle){x1,y0,right-x1,y1-y0};
        }
    }
    return n;
}
#endif
