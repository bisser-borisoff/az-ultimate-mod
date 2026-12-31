/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef NS_BRSHAPE_H
#define NS_BRSHAPE_H
enum { AZ_W = 89, AZ_H = 90 };
/* The companion starts below the 70 px header. Leave precisely the
 * checked opaque panel to the deck, including its border. */
static inline int source_panel_shape(XRectangle r[4], int x, int y, int w, int h)
{
    int n=0;
    y-=70;
    if (y>0) r[n++]=(XRectangle){0,0,1280,y};
    if (x>0) r[n++]=(XRectangle){0,y,x,h};
    if (x+w<1280) r[n++]=(XRectangle){x+w,y,1280-x-w,h};
    if (y+h<730) r[n++]=(XRectangle){0,y+h,1280,730-y-h};
    return n;
}
static inline int source_slot(int row, int x, int y, int w, int h)
{
    return (unsigned)row <= 8 && !x && y == 70 + row * AZ_H && w == AZ_W && h == AZ_H;
}
/* In window coordinates (the window starts at y=70). */
static inline int source_shape(XRectangle r[4], int beside, int row)
{
    /* ov_place_srcicon uses the absolute row number, even on scroll.
     * Truncation on a 1280x800 screen gives 89 x 90. */
    const int w = beside ? 640 : 1280;
    int n = 0;
    if (row < 0 || row > 8) r[n++] = (XRectangle){0, 0, w, 730};
    else {
        const int y = row * AZ_H, end = y + AZ_H < 730 ? y + AZ_H : 730;
        if (y) r[n++] = (XRectangle){0, 0, w, y};
        r[n++] = (XRectangle){AZ_W, y, w - AZ_W, end - y};
        if (end < 730) r[n++] = (XRectangle){0, end, w, 730 - end};
    }
    if (beside) r[n++] = (XRectangle){640, 633, 640, 97};
    return n;
}
#endif
