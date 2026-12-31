/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef NS_WAVE_COLOR_H
#define NS_WAVE_COLOR_H
#include <stdint.h>
#include <stddef.h>
#define CD_MAPW 590
#define STEM_GREY 0x3e4654
static inline int stem_scale(int h, unsigned a) { return (int)((h*a+128)>>8); }
enum { NT_BANDS, NT_RGB, NT_BLUE };
extern unsigned nt_tone;
/* Fade the far treatment in between one and four samples per pixel (look 3) or two (the others: at zoom 3 it is all there).
 * The first two zooms at native speed keep B's exact reconstruction. */
static inline float nt_strength(float k)
{
    const float t = (nt_tone & 3) == 3 ? (k - 1.02f) / 3.f : k - 1.02f;
    return t <= 0 ? 0 : t >= 1 ? 1 : t;
}
typedef struct { float pull, line, wide, light, dim; } nt_far_tone; /* far: toward the first tallest column's colour; toward two neighbours instead of four. Near and far: how much
                                                                * wider the channels stand apart, and how far the brightest one goes to full light, as the overview's always does; how much darker its middle line is */
extern const nt_far_tone nt_tones[4];
#define NT_SOFT 218 /* 85 %: b.sr on the deck, 2026-12-28 */
__attribute__((weak)) unsigned nt_soft = NT_SOFT; /* here, for a card, a row and INFO are also drawn without view.c (tests) */
__attribute__((weak)) unsigned nt_soft3 = NT_SOFT; /* the same for the small 3-Band and Blue waves (b.sr, the same day); 256: as in 0.15.3 */
static inline uint32_t nt_dim(uint32_t c) { return ((c >> 16) * nt_soft3 >> 8) << 16 | ((c >> 8 & 255) * nt_soft3 >> 8) << 8 | (c & 255) * nt_soft3 >> 8; }
/* On the deck's own panel, moving, PWV5's colours look washed out (b.sr, 2026-12-28): at most 224 of 255, in eight steps, and thin lines of different colours run into one another there. The overview, brought to full
 * light by its format, does not. r, g, b 0..255 */
static inline void nt_vivid(float *r, float *g, float *b)
{
    const nt_far_tone t = nt_tones[nt_tone & 3];
    const float h = *r > *g ? *r > *b ? *r : *b : *g > *b ? *g : *b;
    if (h <= 0 || (t.wide <= 0 && t.light <= 0)) return;
    const float gain = 1 + t.light * (255 / h - 1);
    float *const c[3] = { r, g, b };
    for (int i = 0; i < 3; i++) { const float v = h - (h - *c[i]) * (1 + t.wide); *c[i] = (v > 0 ? v : 0) * gain; }
}
/* One normalized vertex attribute of the far strip, h in 0..31. */
typedef struct { uint8_t r, g, b, h; } nt_color;
static inline uint32_t nt_ink(nt_color v, int played)
{
    const unsigned k = nt_soft; /* the small waves' light, of 256: beside the large one they stood too bright (b.sr, 2026-12-28) */
    uint32_t c = (v.r * k >> 8) << 16 | (v.g * k >> 8) << 8 | v.b * k >> 8;
    return played ? (c & 0xfefefe) >> 1 : c;
}

/* Keep PWV4 at source resolution. In particular 590, 426, 373 and 508
 * all shrink directly from 1200, never from another view's map. */
#define NT_PWV4 1200
typedef struct { uint8_t r, g, b, h, second; } nt_preview;
/* The BROWSE bitmap already contains its gradient. Store the visible
 * 230 x 46 RGB pixels bottom first. Zero leaves the background alone. */
#define NT_ROW_W 230
#define NT_ROW_H 46
typedef struct { uint8_t px[NT_ROW_H][NT_ROW_W][3]; } nt_raster;
typedef struct { uint32_t *p; int stride, x0, y0, x1, y1; } nt_canvas;

/* EP147 1f673d8, 1f67a50, 1f68e44. Both boundaries are inclusive.
 * y counts from zero at the bottom. Dim only after Q15 truncation. */
static inline uint32_t nt_gradient(nt_preview v, int w, int below, int played)
{
    const int k = 32768 - w, grey = below ? 127*w : 0;
    const nt_color c = { (uint8_t)((v.r*k+grey)>>15), (uint8_t)((v.g*k+grey)>>15),
                         (uint8_t)((v.b*k+grey)>>15), 0 };
    return nt_ink(c, played);
}
static inline void nt_stem_map(nt_canvas c, int left, int bottom, int W, int H, int P, const nt_preview *map, const uint16_t *scale)
{
    const float ratio = (float)W / NT_PWV4, step = 1.f / ratio;
    float phase = 0;
    int at = 0;
    for (int i = 0; i < W; i++) {
        const int x = left+i;
        int j;
        if (ratio < .5f) j = (int)((float)i * step); /* 1f6789c: single precision */
        else {
            /* 1f682c0..1f684a8: the candidate points into the same
             * 12-byte scratch record each pass. Emit it on carry. */
            while (phase < 1 && at < NT_PWV4) phase += ratio, at++;
            if (phase < 1) break;
            phase -= 1;
            j = at-1;
        }
        if (x < c.x0 || x >= c.x1 || j >= NT_PWV4) continue;
        const nt_preview v = map[j];
        if (!(v.r | v.g | v.b)) continue;
        const int full = v.h*H >> 7;
        int h = full, second = v.second*H >> 7;
        if (scale) {
            unsigned a = scale[i*CD_MAPW/W];
            h = stem_scale(full+1,a)-1;
            second = stem_scale(second+1,a)-1;
            for (int y = h+1; y <= full && y < H && bottom-y > c.y0; y++)
                if (bottom-y <= c.y1) c.p[(bottom-1-y)*c.stride+x] = STEM_GREY;
        }
        const int unit = h > 0 ? 16384/h : 0;
        for (int y = bottom > c.y1 ? bottom-c.y1 : 0; y <= h && y < H && bottom-y > c.y0; y++)
            c.p[(bottom-1-y)*c.stride+x] = nt_gradient(v, y*unit, y <= second, i < P);
    }
}
static inline void nt_paint_map(nt_canvas c, int left, int bottom, int W, int H, int P, const nt_preview *map)
{
    nt_stem_map(c,left,bottom,W,H,P,map,NULL);
}
static inline void nt_paint_row(nt_canvas c, int left, int bottom, int W, int H, int P, const nt_raster *row)
{
    for (int y = 0; y < H; y++) {
        const int j = bottom-1-y;
        if (j < c.y0 || j >= c.y1) continue;
        for (int i = 0; i < W; i++) {
            const int x = left+i;
            if (x < c.x0 || x >= c.x1) continue;
            const uint8_t *p = row->px[y*NT_ROW_H/H][i*NT_ROW_W/W];
            if (p[0] | p[1] | p[2]) c.p[j*c.stride+x] = nt_ink((nt_color){p[0],p[1],p[2],0}, i < P);
        }
    }
}
/* DeviceSetting for each deck, published together by the Browse reader.
 * Two bits each for detail and overview. No foreign reads on the GL thread. */
extern unsigned nt_modes;
extern unsigned nt_force; /* test days: RGB everywhere */
static inline unsigned nt_settings(void) { return __atomic_load_n(&nt_force, __ATOMIC_RELAXED) ? 0x5555u * NT_RGB : __atomic_load_n(&nt_modes, __ATOMIC_RELAXED); }
static inline int nt_mode(unsigned modes, int deck, int overview)
{
    return (int)(modes >> (4 * deck + 2 * overview) & 3u);
}
#endif
