/* SPDX-License-Identifier: GPL-3.0-only */
#include "stage.h"
#include "round.h"
#include "fx_decode.h"
#include "fx_rows.h"
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "stage_fonts.h"

/* ---- the painter, as the Browse screen's; a picture of any width ---- */
typedef struct { uint32_t *p; int w, x0, y0, x1, y1, ox, oy; } cv; /* p points to screen pixel (ox, oy), even when clipped */
static uint32_t over(uint32_t d, uint32_t s, unsigned k) /* k 0..256 of s over d */
{
    const unsigned q = 256 - k;
    return ((((s & 0xff00ff) * k + (d & 0xff00ff) * q) >> 8) & 0xff00ff) | ((((s & 0xff00) * k + (d & 0xff00) * q) >> 8) & 0xff00);
}
static uint32_t mix(uint32_t a, uint32_t b, float t) { return over(a, b, (unsigned)(t * 256 + .5f)); }
static cv clip(const cv *c, int x0, int y0, int x1, int y1)
{
    cv o = *c;
    if (x0 > o.x0) o.x0 = x0;
    if (y0 > o.y0) o.y0 = y0;
    if (x1 < o.x1) o.x1 = x1;
    if (y1 < o.y1) o.y1 = y1;
    return o;
}
static uint32_t *row(const cv *c, int y) { return c->p + (ptrdiff_t)(y - c->oy) * c->w; }
static void rect(const cv *c, int x, int y, int w, int h, uint32_t k, float a)
{
    const cv r = clip(c, x, y, x + w, y + h);
    const unsigned q = (unsigned)(a * 256 + .5f);
    for (int j = r.y0; j < r.y1; j++) {
        uint32_t *d = row(c, j);
        if (q >= 256) for (int i = r.x0; i < r.x1; i++) d[i - c->ox] = k;
        else for (int i = r.x0; i < r.x1; i++) d[i - c->ox] = over(d[i - c->ox], k, q);
    }
}
static float cov(float d) { return d <= -.5f ? 1 : d >= .5f ? 0 : .5f - d; }
static float corner(float i, float j, float x, float y, float w, float h, float r, float in)
{
    const float u = i + .5f, v = j + .5f, dx = u < x + r ? u - x - r : u > x + w - r ? u - x - w + r : 0, dy = v < y + r ? v - y - r : v > y + h - r ? v - y - h + r : 0;
    const float d = sqrtf(dx * dx + dy * dy) - r;
    return in > 0 ? cov(d) - cov(d + in) : cov(d);
}
/* a rounded box on whole pixels, from c0 at a0 (top) to c1 at a1 (bottom); edge > 0: only its border, that wide */
static void box(const cv *c, int x, int y, int w, int h, float r, uint32_t c0, float a0, uint32_t c1, float a1, float edge)
{
    const cv b = clip(c, x, y, x + w, y + h);
    if (r > (float)w / 2) r = (float)w / 2;
    if (r > (float)h / 2) r = (float)h / 2;
    const int R = (int)ceilf(r), E = (int)ceilf(edge);
    for (int j = b.y0; j < b.y1; j++) {
        const float t = ((float)(j - y) + .5f) / (float)h, a = a0 + (a1 - a0) * t;
        const uint32_t k = c0 == c1 ? c0 : mix(c0, c1, t);
        uint32_t *d = row(c, j);
        const int cor = j < y + R || j >= y + h - R;
        const float ev = edge <= 0 ? 1 : j < y + E || j >= y + h - E ? (edge >= 1 || j == y || j == y + h - 1 ? 1 : edge) : 0;
        const int in0 = cor ? x + R : edge > 0 && ev < 1 ? x + E : x, in1 = cor ? x + w - R : edge > 0 && ev < 1 ? x + w - E : x + w;
        for (int i = b.x0; i < b.x1; i++) {
            if (i >= in0 && i < in1) { /* the inside, all at once */
                const int e = in1 < b.x1 ? in1 : b.x1;
                const unsigned q = (unsigned)(a * ev * 256 + .5f);
                if (q >= 256) for (; i < e; i++) d[i - c->ox] = k;
                else if (q) for (; i < e; i++) d[i - c->ox] = over(d[i - c->ox], k, q);
                i = e - 1;
                continue;
            }
            const float v = cor ? corner((float)i, (float)j, (float)x, (float)y, (float)w, (float)h, r, edge) : 1;
            if (v > 0) d[i - c->ox] = over(d[i - c->ox], k, (unsigned)(a * v * 256 + .5f));
        }
    }
}
static const zglyph *letter(int f, char ch) /* ASCII; a font of digits has not all */
{
    for (int i = ZFONT[f].first, e = i + ZFONT[f].n; i < e; i++) if (ZGLYPH[i].cp == (unsigned char)ch) return &ZGLYPH[i];
    return &ZGLYPH[ZFONT[f].first];
}
static float width(int f, const char *s, float ls)
{
    float w = 0;
    while (*s) w += letter(f, *s++)->adv + ls;
    return w;
}
static float text(const cv *c, int f, float x, float base, const char *s, uint32_t k, int al, float ls) /* al -1 from x, 0 round it, 1 up to it */
{
    if (al == 0) x -= width(f, s, ls) / 2;
    if (al > 0) x -= width(f, s, ls);
    const int by = (int)floorf(base + .5f);
#ifdef SG_MEASURE
    SG_MEASURE(f, x, by, s, ls);
#endif
    for (; *s; s++) {
        const zglyph *g = letter(f, *s);
        const int gx = (int)floorf(x + g->dx + .5f), gy = by + (int)g->dy;
        const cv r = clip(c, gx, gy, gx + g->w, gy + g->h);
        for (int j = r.y0; j < r.y1; j++) {
            const unsigned char *q = ZBITS + g->off + (j - gy) * g->w;
            uint32_t *d = row(c, j);
            for (int i = r.x0; i < r.x1; i++) if (q[i - gx]) d[i - c->ox] = q[i - gx] == 255 ? k : over(d[i - c->ox], k, (q[i - gx] * 256u * 257u) >> 16);
        }
        x += g->adv + ls;
    }
    return x;
}
static float line(float y, float L, float px) { return y + L / 2 + .3639f * px; } /* the letters' line of a text px high in a line L high whose top is y (Inter) */
static void ctext(const cv *c, int f, int x, int y, int w, int h, const char *s, uint32_t k) { text(c, f, (float)x + (float)w / 2, line((float)y, (float)h, (float)ZFONT[f].px), s, k, 0, -.2f); }
/* a line through n points, w thick, in units of k pixels from ox, oy */
static void stroke(const cv *c, float ox, float oy, float k, const float *p, int n, float w, uint32_t rgb, float a)
{
    float x0 = 999, y0 = 999, x1 = -999, y1 = -999;
    for (int i = 0; i < n; i++) x0 = fminf(x0, p[2 * i]), x1 = fmaxf(x1, p[2 * i]), y0 = fminf(y0, p[2 * i + 1]), y1 = fmaxf(y1, p[2 * i + 1]);
    for (int j = (int)(oy + (y0 - w) * k); j <= (int)(oy + (y1 + w) * k); j++) for (int i = (int)(ox + (x0 - w) * k); i <= (int)(ox + (x1 + w) * k); i++) {
        if (i < c->x0 || i >= c->x1 || j < c->y0 || j >= c->y1) continue;
        const float X = ((float)i + .5f - ox) / k, Y = ((float)j + .5f - oy) / k;
        float d = 99;
        for (int s = 0; s + 1 < n; s++) {
            const float ax = p[2 * s], ay = p[2 * s + 1], dx = p[2 * s + 2] + 1e-4f - ax, dy = p[2 * s + 3] - ay;
            float t = ((X - ax) * dx + (Y - ay) * dy) / (dx * dx + dy * dy);
            t = t < 0 ? 0 : t > 1 ? 1 : t, d = fminf(d, hypotf(X - ax - t * dx, Y - ay - t * dy));
        }
        row(c, j)[i - c->ox] = over(row(c, j)[i - c->ox], rgb, (unsigned)(a * cov((d - w / 2) * k) * 256));
    }
}
static void solid(const cv *c, int x, int y, int w, int h, float r) { box(c, x, y, w, h, r, FINE(0x1f6edf, 0x1d67d3), 1, FINE(0x1557c0, 0x185bc4), 1, 0), box(c, x, y, w, h, r, 0xa0cdff, FINE(.55f, .28f), 0xa0cdff, FINE(.30f, .18f), 1); }
/* the chosen one of two that lie side by side: only its outline (b.sr, 2026-12-27: a full blue field was a bit too much). 2 px: 1 is lost beside the frame round both */
static void chosen(const cv *c, int x, int y, int w, int h, float r) { box(c, x, y, w, h, r, 0x3f93fa, 1, 0x3f93fa, 1, 2); }
#define INK 0xf4f6f9
#define DIM 0xa3abb8

/* ---- the panel ---- */
static const uint32_t LINE[5] = { 0x18a0ff, 0xff8a2b, 0xa9dc3c, 0x3fd05a, 0xc060ff }, /* the groups' colours, as on the tab (scene.c) */
    DEEP[5] = { 0x0b6fbf, 0xa8560e, 0x637f16, 0x1c7f33, 0x8a3fc4 }, UP[5] = { 0x1a7cc6, 0xb36320, 0x728c28, 0x2c8b42, 0x954fcb }, WORD[5] = { 0x4cb8ff, 0xffa45c, 0xc0e860, 0x64dd78, 0xcf8cff };
static void channels(const cv *c, float right, float cy, int ch, uint32_t lit, uint32_t dim, float a) /* 3 1 2 4, as on the tab */
{
    static const int ORDER[4] = { FXD_CH_3, FXD_CH_1, FXD_CH_2, FXD_CH_4 };
    static const char *const DIGIT[4] = { "3", "1", "2", "4" };
    if (ch == FXD_CH_MST || ch == FXD_CH_MIC) { text(c, Z16B, right, cy + 5.8f, ch == FXD_CH_MST ? "MST" : "MIC", lit, 1, 0); return; }
    const int A = ch == FXD_CH_CFA, B = ch == FXD_CH_CFB;
    if (A || B) text(c, Z16B, right - 5 - 20.f * (A ? 2.5f : .5f), cy + 5.8f, A ? "A" : "B", lit, 0, 0);
    for (int i = 0; i < 4; i++) {
        const float x = right - 5 - 20.f * (float)(3 - i);
        if ((A && i < 2) || (B && i >= 2)) continue;
        if (ch == ORDER[i]) text(c, Z16B, x, cy + 5.8f, DIGIT[i], lit, 0, 0);
        else box(c, (int)(x - 2.5f), (int)(cy - 2.5f), 5, 5, 2.5f, dim, a, dim, a, 0);
    }
}
/* the stock panel's signs at the ends of the X-PAD's line: 26 x 20 round cx, cy */
static void sign(const cv *c, int i, float cx, float cy, uint32_t k)
{
    float p[80];
    int n = 0;
#define P(x, y) (p[2 * n] = (x), p[2 * n + 1] = (y), n++)
#define END(w, a) (stroke(c, cx, cy, 1, p, n, w, k, a), n = 0)
    switch (i) {
    case FXI_BARS: for (int b = 0; b < 5; b++) { P(-11 + 5.5f * (float)b, 9), P(-11 + 5.5f * (float)b, -9 + 4 * (float)b); END(2, 1); } break;
    case FXI_BARS2: for (int b = 0; b < 3; b++) { P(-10 + 10 * (float)b, 9), P(-10 + 10 * (float)b, -9 + 4 * (float)b); END(2, 1); } break;
    case FXI_LOW: case FXI_HIGH:
        for (int b = 2; b >= 0; b--) { /* three curves; the clear one first */
            const float s = i == FXI_LOW ? 1 : -1, d = (float)b * 5;
            for (int q = 0; q <= 10; q++) { const float t = (float)q / 10 * 1.5708f; P(s * (-3 + d + 9 * sinf(t)), 9 - 16 * cosf(t)); }
            if (!b) P(s * 6, 9);
            END(2, b == 0 ? 1 : b == 1 ? .55f : .3f);
            P(s * -12, -7), P(s * (-3 + d), -7), END(2, b == 0 ? 1 : 0);
        }
        break;
    case FXI_FAST: case FXI_SLOW:
        for (int q = 0; q <= 38; q++) { const float t = (float)q / 38; P(-12 + 24 * t, -8 * sinf(t * 6.2832f * (i == FXI_FAST ? 3 : 1))); }
        END(2, 1);
        break;
    case FXI_SQUARE: P(-10, 9), P(-10, -8), P(0, -8), P(0, 8), P(10, 8), P(10, -9), END(2, 1); break;
    case FXI_SAW: P(-9, 9), P(-9, -8), P(10, 8), END(2, 1); break;
    case FXI_TRI: P(-10, 8), P(0, -8), P(10, 8), END(2, 1); break;
    }
#undef P
#undef END
}
#define LABEL 0xb9c0ca
/* the X-PAD's row in 112 px: its six fields side by side as on the unit, each a fraction written upright, so that all six fit; or one line with its two ends under it */
static void upright(const cv *c, float mid, int y, int h, const char *s, uint32_t k)
{
    const char *bar = strchr(s, '/');
    if (!bar) { text(c, Z13, mid, line((float)y, (float)h, 13), s, k, 0, 0); return; }
    char up[8];
    snprintf(up, sizeof up, "%.*s", (int)(bar - s), s);
    const float cy = (float)y + (float)h / 2;
    text(c, Z13, mid, cy - 3, up, k, 0, 0), text(c, Z13, mid - .4f, cy + 12, bar + 1, k, 0, -.9f);
    box(c, (int)mid - 5, (int)cy, 10, 1, 0, k, .7f, k, .7f, 0);
}
static void pad_row(const cv *c, const sg_model *m, int y, int group)
{
    const int bx = SG_X + 10, bw = SG_W - 20, h = 50;
    const fxr_pad *q = &FXR_PAD[m->type];
    text(c, Z13, (float)bx + 2, line((float)y, 18, 13), "X-Pad", LABEL, -1, 0);
    text(c, Z13B, (float)(bx + bw) - 2, line((float)y, 18, 13), q->what, WORD[group], 1, 0);
    y += 22;
    box(c, bx, y, bw, h, RND_KEY, 0xffffff, .07f, 0xffffff, .07f, 0);
    if (q->f[0]) {
        for (int i = 0; i < 6; i++) {
            const int x0 = bx + bw * i / 6, x1 = bx + bw * (i + 1) / 6, hit = m->zone == i + 1;
            if (hit) box(c, x0, y + 9, x1 - x0 + 1, h - 18, RND_TAG, UP[group], 1, DEEP[group], 1, 0); /* low, round the figures: the strip on the unit is narrow, a field as high as this one felt wrong (b.sr) */
            else if (i && m->zone != i) rect(c, x0, y + 14, 1, h - 28, 0xffffff, .10f);
            upright(c, (float)(x0 + x1) / 2 + .5f, y, h, q->f[i], hit ? 0xffffff : 0xc3cad5);
        }
        return;
    }
    const float cy = (float)y + (float)h / 2;
    sign(c, q->ia, (float)bx + 20, cy, 0xdfe4ec), sign(c, q->ib, (float)(bx + bw) - 20, cy, 0xf0f3f7);
    if (q->im) sign(c, q->im, (float)bx + (float)bw / 2, cy, 0xf0f3f7);
    text(c, Z13, (float)bx + 2, line((float)(y + h) + 4, 18, 13), q->a, 0xc3cad5, -1, 0), text(c, Z13, (float)(bx + bw) - 2, line((float)(y + h) + 4, 18, 13), q->b, 0xc3cad5, 1, 0);
    if (m->at) rect(c, bx + 3 + (m->at - 1) * (bw - 9) / 126, y + 2, 3, h - 4, WORD[group], 1);
}
/* the rotary: what turns Zoom and Grid. As on the unit, from above: a full cap in a ring, with no mark on it, for it turns without an end; round it the two ways to turn (R1, b.sr, 2026-12-28). 19 px high, under the X-PAD's words */
static void encoder(const cv *c, float cx, float cy)
{
    enum { N = 6 };
    for (int j = (int)cy - 15; j < (int)cy + 16; j++) for (int i = (int)cx - 16; i < (int)cx + 17; i++) {
        float sum[3] = { 0 }, all = 0;
        for (int q = 0; q < N * N; q++) {
            const float x = (float)i + ((float)(q % N) + .5f) / N - cx, y = (float)j + ((float)(q / N) + .5f) / N - cy, r = hypotf(x, y), a = atan2f(fabsf(x), -y) * 57.29578f;
            float k = -1; /* grey, 0..1 */
            const float lit = .5f - .5f * y / 7; /* the light comes from above */
            if (r < 5.5f) k = .66f + .30f * lit; else if (r > 7 && r < 8.2f) k = .60f;
            /* the arrows: an arc on each side, the head at its lower end */
            const float R = 11, a0 = 40, a1 = 116, tip = 145;
            if (a > a0 && a < a1 && fabsf(r - R) < .8f) k = .76f;
            if (a >= a1 && a < tip && fabsf(r - R) < 3 * (tip - a) / (tip - a1)) k = .76f;
            if (hypotf(fabsf(x) - R * sinf(a0 / 57.29578f), y + R * cosf(a0 / 57.29578f)) < .8f) k = .76f;
            if (k >= 0) sum[0] += k * .96f, sum[1] += k, sum[2] += fminf(1, k * 1.06f), all++;
        }
        if (all <= 0) continue;
        const uint32_t rgb = (uint32_t)(sum[0] / all * 255 + .5f) << 16 | (uint32_t)(sum[1] / all * 255 + .5f) << 8 | (uint32_t)(sum[2] / all * 255 + .5f);
        if (i >= c->x0 && i < c->x1 && j >= c->y0 && j < c->y1) row(c, j)[i - c->ox] = over(row(c, j)[i - c->ox], rgb, (unsigned)(all / (N * N) * 256 + .5f));
    }
}
static void row2(const cv *c, int y, const char *name, uint32_t nk, const char *v, const char *unit, uint32_t vk)
{
    const float r = (float)(SG_X + SG_W - 12), uw = unit[0] ? width(Z13, unit, 0) + 3 : 0;
    text(c, Z13, (float)(SG_X + 12), line((float)y, 20, 13), name, nk, -1, 0);
    if (unit[0]) text(c, Z13, r, line((float)y, 20, 13), unit, 0xc3cad5, 1, 0);
    text(c, Z16B, r - uw, line((float)y, 20, 16), v, vk, 1, 0);
}
/* Recover the ink coverage from two backgrounds. The panel ground is in scene.c. */
static void words(uint32_t px[SG_PH][SG_PW], const sg_model *m, uint32_t ground)
{
    const cv C = { &px[0][0], SG_PW, SG_X, SG_T, SG_X + SG_W, SG_T + SG_PH, SG_X, SG_T }, *const c = &C;
    const int four = m->four, X = SG_X, W = SG_W, T = SG_T, known = m->known && m->type >= 0 && m->type < 14, on = known && m->on, group = known ? fxd_group(m->type) : 0;
    const float mid = (float)X + (float)W / 2;
    char t[24];
    rect(c, SG_X, T, SG_PW, SG_PH, ground, 1);
    if (on) { const cv q = clip(c, X, T, X + W, T + SG_HEADER_H); box(&q, X - RND_CARD, T, W + RND_CARD, 68, RND_CARD, UP[group], 1, DEEP[group], 1, 0); }
    const char *name = known ? fxd_short_name(m->type) : "BEAT FX";
    text(c, width(Z18, name, 0) > (float)W - 18 ? Z16B : Z18, mid, line((float)T, on ? SG_HEADER_H : 36, 18), name, known ? 0xffffff : 0x8d95a2, 0, 0);
    if (known && !on) rect(c, X + 12, T + 34, W - 24, 2, LINE[group], 1);
    if (known) {
        if (m->ch == FXD_CH_MST || m->ch == FXD_CH_MIC) text(c, Z16B, mid, (float)T + 52 + 5.8f, m->ch == FXD_CH_MST ? "MST" : "MIC", 0xffffff, 0, 0);
        else channels(c, mid + 35, (float)T + 52, m->ch, 0xffffff, 0x7d8592, 1);
        const char *v[3];
        const fxr_pad *q = &FXR_PAD[m->type];
        const uint32_t side = 0xc3cad5;
        int y = T + (four ? 68 : 72);
        if (m->type == FXR_REVERB) {
            const int l = m->len < 0 ? 0 : m->len > 100 ? 100 : m->len;
            snprintf(t, sizeof t, "%d", l);
            const float w = width(Z24, t, -.3f) + width(Z15, "%", 0) + 2;
            text(c, Z15, text(c, Z24, mid - w / 2, line((float)y, 28, 24), t, 0xffffff, -1, -.3f) + 2, line((float)y, 28, 24), "%", 0xc3cad5, -1, 0);
            box(c, X + 12, y + 30, W - 24, 6, RND_BAR, 0xffffff, .16f, 0xffffff, .16f, 0);
            if (l) box(c, X + 12, y + 30, l * (W - 24) / 100 < 6 ? 6 : l * (W - 24) / 100, 6, RND_BAR, 0xffffff, 1, 0xffffff, 1, 0);
        } else if (fxr_beat(m->type, m->beat, v)) { /* the one before, the one that is, the one after: on one line, as the BEAT buttons go */
            const int grey = m->off || m->zone || (m->at && !strcmp(q->what, "Time"));
            static const struct { int f, px, sf; } FIT[3] = { { Z24, 24, Z15 }, { Z21, 21, Z13 }, { Z18, 18, Z13 } };
            int i = 0;
            while (i < 2 && width(FIT[i].f, v[1], -.3f) / 2 + fmaxf(width(FIT[i].sf, v[0], 0), width(FIT[i].sf, v[2], 0)) > (float)W / 2 - 16) i++;
            const float base = line((float)y, 34, (float)FIT[i].px);
            text(c, FIT[i].f, mid, base, v[1], grey ? 0x8d95a2 : 0xffffff, 0, -.3f);
            text(c, FIT[i].sf, (float)X + 11, base, v[0], side, -1, 0), text(c, FIT[i].sf, (float)(X + W) - 11, base, v[2], side, 1, 0);
        }
        y = T + (four ? 114 : 120);
        rect(c, X + 12, y, W - 24, 1, 0xffffff, .12f), y += four ? 8 : 10;
        if (m->type != FXR_REVERB) snprintf(t, sizeof t, "%d", m->ms), row2(c, y, "Time", LABEL, t, "ms", INK), y += 23;
        if (m->bpm10 > 0) snprintf(t, sizeof t, "%d.%d", m->bpm10 / 10, m->bpm10 % 10); else memcpy(t, "--.-", 5);
        const float e = 12 + width(Z13, m->tap ? "Tap" : "Auto", 0);
        row2(c, y, m->tap ? "Tap" : "Auto", m->tap ? 0x5fe07a : LABEL, t, "", m->tap ? 0x5fe07a : INK);
        if (m->q) text(c, Z16B, (float)X + e + 8, line((float)y, 20, 16), "Q", m->q == 2 ? 0xff5a4d : 0x8791a0, -1, 0);
        y = T + (four ? 174 : 186);
        rect(c, X + 12, y, W - 24, 1, 0xffffff, .12f);
        pad_row(c, m, y + (four ? 8 : 12), group);
    }
    const int zy = sg_keys_y(four);
    encoder(c, mid, (float)zy - (four ? 13.f : 14.5f));
    box(c, X + 10, zy, W - 20, SG_KEY_H, RND_KEY, 0xffffff, .08f, 0xffffff, .05f, 0);
    chosen(c, X + 10 + (m->grid ? 56 : 0), zy, 56, SG_KEY_H, RND_KEY);
    ctext(c, Z16, X + 10, zy, 56, SG_KEY_H, "Zoom", m->grid ? LABEL : 0xffffff), ctext(c, Z16, X + 66, zy, 56, SG_KEY_H, "Grid", m->grid ? 0xffffff : m->grid_can ? 0xc3cad5 : 0x6d7583);
}
void sg_paint(uint32_t px[SG_PH][SG_PW], const sg_model *m)
{
    static uint32_t W[SG_PH][SG_PW]; /* one thread paints (stagerun.c) */
    words(px, m, 0x000000), words(W, m, 0xffffff);
    for (int y = 0; y < SG_PH; y++) for (int i = 0; i < SG_PW; i++) {
        const uint32_t k = px[y][i], w = W[y][i];
        if (w == k) { px[y][i] = k | 0xff000000u; continue; }
        if (!k && w == 0xffffff) continue;
        const int a = 255 - ((int)(w >> 8 & 255) - (int)(k >> 8 & 255)), A = a < 0 ? 0 : a > 255 ? 255 : a;
        uint32_t o = (uint32_t)A << 24;
        for (int s = 0; s < 24 && A; s += 8) { const int v = (int)(k >> s & 255) * 255 / A; o |= (uint32_t)(v > 255 ? 255 : v) << s; }
        px[y][i] = o;
    }
}
/* ---- GRID ADJUST ---- */
enum { K_Y = 12, K_H = 70, K_W = 158, SW_X = 114 };
static int key_y(int four) { return sg_sheet_y(four) + (sg_sheet_h(four) - K_H) / 2; }
static int key_x(int i) { return 304 + (K_W + 10) * i; } /* Snap, Shift, back, forth, Reset */
static const uint8_t ROW[5] = { SG_SNAP, SG_SHIFT, SG_BACK, SG_FORTH, SG_RESET };
enum { CELL2 = 84, CELL4 = 44 };
static void half(const cv *c, int x, int y, int right, uint32_t k)
{
    const float cx = (float)x + (float)K_W / 2, tx = cx + (right ? 24 : -24);
    ctext(c, Z21, x + (right ? -9 : 9), y, K_W, K_H, "1/2", k);
    for (int j = 0; j < 13; j++) {
        const float hw = 6 - fabsf((float)j - 6);
        for (int i = 0; i < (int)hw + 2; i++) {
            const float a = hw + 1 - (float)i;
            const int px = right ? (int)tx - 4 + i : (int)tx + 4 - i, py = y + K_H / 2 - 6 + j;
            if (a > 0 && px >= c->x0 && px < c->x1 && py >= c->y0 && py < c->y1) row(c, py)[px - c->ox] = over(row(c, py)[px - c->ox], k, a >= 1 ? 256 : (unsigned)(a * 256));
        }
    }
}
static void key(const cv *c, int x, int y, int w, int dead, int down)
{
    if (dead) { box(c, x, y, w, K_H, RND_KEY, 0x181b20, 1, 0x15181c, 1, 0), box(c, x, y, w, K_H, RND_KEY, 0xffffff, .07f, 0xffffff, .07f, 1); return; }
    if (down) { solid(c, x, y, w, K_H, RND_KEY); return; }
    box(c, x, y, w, K_H, RND_KEY, FINE(0x2a303a, 0x272c35), 1, FINE(0x1f242c, 0x20252d), 1, 0), box(c, x, y, w, K_H, RND_KEY, 0xffffff, FINE(.20f, .12f), 0xffffff, FINE(.09f, .08f), 1);
}
void sg_sheet_paint(uint32_t *px, int stride, int x0, int y0, int w, int h, const sg_sheet *m)
{
    const cv C = { px, stride, x0, y0, x0 + w, y0 + h, x0, y0 }, *const c = &C;
    const int four = m->four, Y = sg_sheet_y(four), H = sg_sheet_h(four), BY = key_y(four);
    rect(c, 0, Y - 5, NS_W, H + 11, 0x050608, 1), box(c, SG_SX, Y, SG_SW, H, RND_BOX, 0x1c1f25, 1, 0x121418, 1, 0), box(c, SG_SX, Y, SG_SW, H, RND_BOX, 0xffffff, .16f, 0xffffff, .14f, 1);
    const float ty = (float)(BY - K_Y);
    text(c, Z20, 28, line(ty + 22, 25, 20), "Grid", INK, -1, -.2f), text(c, Z20, 28, line(ty + 47, 25, 20), "Adjust", INK, -1, -.2f);
    /* the switch: whose grid */
    const int n = four ? 4 : 2, cw = four ? CELL4 : CELL2;
    box(c, SW_X, BY, 6 + n * cw, K_H, RND_KEY, 0x0c0e12, 1, 0x0c0e12, 1, 0), box(c, SW_X, BY, 6 + n * cw, K_H, RND_KEY, 0xffffff, .14f, 0xffffff, .14f, 1);
    for (int i = 0; i < n; i++) {
        const int x = SW_X + 3 + cw * i, is = m->deck >= 0 && (four ? m->deck == i : (m->deck & 1) == i), can = !four || (m->live >> (SG_D1 + i) & 1);
        if (is) chosen(c, x, BY + 3, cw, 64, RND_TAG);
        if (four) { const char d[2] = { (char)('1' + i), 0 }; ctext(c, Z21, x, BY, cw, K_H, d, is ? 0xffffff : can ? DIM : 0x5f6773); continue; }
        text(c, Z13, (float)(x + cw / 2), line((float)(BY + 12), 16, 13), "Deck", is ? 0xffffff : DIM, 0, 0), ctext(c, Z21, x, BY + 27, cw, 30, i ? "2/4" : "1/3", is ? 0xffffff : DIM);
    }
    static const char *const N[5] = { "Snap", "Shift", "", "", "Reset" };
    for (int i = 0; i < 5; i++) {
        const int dead = !(m->live >> ROW[i] & 1), down = m->down == ROW[i] + 1, k = dead ? 0x5f6773 : INK;
        key(c, key_x(i), BY, K_W, dead, down);
        if (N[i][0]) ctext(c, Z21, key_x(i), BY, K_W, K_H, N[i], (uint32_t)k); else half(c, key_x(i), BY, i == 3, (uint32_t)k);
    }
    key(c, 1190, BY, 66, 0, m->down == SG_CLOSE + 1);
    static const float a[] = { 5, 5, 19, 19 }, b[] = { 19, 5, 5, 19 };
    const float q = 15.f / 14, cy = (float)BY + K_H / 2.f;
    stroke(c, 1223 - 12 * q, cy - 12 * q, q, a, 2, 2.2f / q, 0xffffff, 1), stroke(c, 1223 - 12 * q, cy - 12 * q, q, b, 2, 2.2f / q, 0xffffff, 1);
}
int sg_sheet_hit(const sg_sheet *m, int x, int y)
{
    const int four = m->four, Y = sg_sheet_y(four), n = four ? 4 : 2, cw = four ? CELL4 : CELL2;
    if (y < Y - 4 || y >= Y + sg_sheet_h(four) + 4 || x < 0 || x >= NS_W) return -2;
    if (x >= SW_X && x < SW_X + 6 + n * cw) { int i = (x - SW_X - 3) / cw; i = i < 0 ? 0 : i >= n ? n - 1 : i; return four ? SG_D1 + i : i; }
    for (int i = 0; i < 5; i++) if (x >= key_x(i) - 4 && x < key_x(i) + K_W + 5) return ROW[i];
    return x >= 1160 ? SG_CLOSE : -1; /* X: down to the edge */
}
