/* area.h: which places of a window the X server is told to show anew.
 * The panel stands upright, so X turns every changed place, one at a time, and the chip that turns (RGA) refuses one longer than 16 times its width or
 * under 4096 pixels: then the processor does it, slowly, and holds everything up (Phase Meter's stutter, b.sr's deck, 2026-11). So: small and thin
 * places are grown, those that touch become one, and there are at most four. What is grown over is shown again as it is: the window's
 * background holds the whole picture. */
#ifndef AREA_H
#define AREA_H
typedef struct { int x, y, w, h; } ar_rect;
enum { AR_LONG = 14, AR_MIN = 4608, AR_MOST = 4 }; /* a little inside the limits */
static inline int ar_ok(ar_rect a) { return a.w > 0 && a.h > 0 && a.w * a.h >= AR_MIN && a.w <= a.h * AR_LONG && a.h <= a.w * AR_LONG; }
static inline void ar_span(int *at, int *len, int want, int all) /* wider to both sides, inside 0..all */
{
    if (want > all) want = all;
    if (*len < want) *at -= (want - *len) / 2, *len = want;
    if (*len > all) *len = all;
    if (*at < 0) *at = 0;
    if (*at + *len > all) *at = all - *len;
}
static inline ar_rect ar_grow(ar_rect a, int W, int H)
{
    ar_span(&a.y, &a.h, (a.w + AR_LONG - 1) / AR_LONG, H);
    ar_span(&a.x, &a.w, (a.h + AR_LONG - 1) / AR_LONG, W);
    if (a.w * a.h < AR_MIN) ar_span(&a.y, &a.h, 68, H), ar_span(&a.x, &a.w, 68, W); /* 68 x 68 is enough, and what was longer than that stays */
    if (a.w * a.h < AR_MIN) ar_span(&a.x, &a.w, (AR_MIN + a.h - 1) / a.h, W), ar_span(&a.y, &a.h, (AR_MIN + a.w - 1) / a.w, H); /* a window lower, or narrower, than that */
    return a;
}
static inline ar_rect ar_both(ar_rect a, ar_rect b)
{
    const int x = a.x < b.x ? a.x : b.x, y = a.y < b.y ? a.y : b.y, r = a.x + a.w > b.x + b.w ? a.x + a.w : b.x + b.w, f = a.y + a.h > b.y + b.h ? a.y + a.h : b.y + b.h;
    return (ar_rect){ x, y, r - x, f - y };
}
static inline ar_rect ar_cut(ar_rect a, int W, int H) /* what of it lies in the window */
{
    const long r = (long)a.x + a.w, f = (long)a.y + a.h;
    const int x = a.x < 0 ? 0 : a.x, y = a.y < 0 ? 0 : a.y;
    return (ar_rect){ x, y, (int)((r > W ? W : r) - x), (int)((f > H ? H : f) - y) };
}
static inline int ar_meet(ar_rect a, ar_rect b) { return a.x <= b.x + b.w && b.x <= a.x + a.w && a.y <= b.y + b.h && b.y <= a.y + a.h; }
/* r[0..n) made into at most AR_MOST places that X turns by itself, in place; returns how many. W, H: the window */
static inline int ar_plan(ar_rect *r, int n, int W, int H)
{
    int k = 0;
    for (int i = 0; i < n; i++) {
        const ar_rect a = ar_cut(r[i], W, H);
        if (r[i].w > 0 && r[i].h > 0 && a.w > 0 && a.h > 0) r[k++] = ar_grow(a, W, H);
    }
    n = k;
    for (;;) {
        int a = -1, b = -1;
        long least = 0;
        for (int i = 0; i < n && !(a >= 0 && least < 0); i++) for (int j = i + 1; j < n; j++) {
            const ar_rect u = ar_both(r[i], r[j]);
            const long cost = ar_meet(r[i], r[j]) ? -1 : (long)u.w * u.h - (long)r[i].w * r[i].h - (long)r[j].w * r[j].h; /* pixels shown for nothing */
            if (a < 0 || cost < least) a = i, b = j, least = cost;
            if (cost < 0) break;
        }
        if (a < 0 || (least >= 0 && n <= AR_MOST)) return n;
        r[a] = ar_grow(ar_both(r[a], r[b]), W, H), r[b] = r[--n];
    }
}
#endif
