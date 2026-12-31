/* SPDX-License-Identifier: GPL-3.0-only */
#include "top.h"
#include <math.h>
#include <string.h>
#include "top_fonts.h"
#include "top_labels.h"

/* ---- the painter, as the Browse screen's ---- */
typedef struct { uint32_t *p; int x0, y0, x1, y1, stride; } cv; /* the picture and the part that may change */
static uint32_t over(uint32_t d, uint32_t s, unsigned k) /* k 0..256 of s over d */
{
    const unsigned q = 256 - k;
    return ((((s & 0xff00ff) * k + (d & 0xff00ff) * q) >> 8) & 0xff00ff) | ((((s & 0xff00) * k + (d & 0xff00) * q) >> 8) & 0xff00);
}
static uint32_t mix(uint32_t a, uint32_t b, float t)
{
    uint32_t o = 0;
    for (int s = 0; s < 24; s += 8) o |= (uint32_t)((float)(a >> s & 255) * (1 - t) + (float)(b >> s & 255) * t + .5f) << s;
    return o;
}
static void put(const cv *c, int x, int y, uint32_t k, float a)
{
    if (x < c->x0 || y < c->y0 || x >= c->x1 || y >= c->y1 || a <= 0) return;
    uint32_t *d = &c->p[y * c->stride + x];
    *d = over(*d, k, (unsigned)(a * 256 + .5f));
}
static float cov(float d) { return d <= -.5f ? 1 : d >= .5f ? 0 : .5f - d; }
static float box_sd(float x, float y, float cx, float cy, float hw, float hh, float r)
{
    const float dx = fabsf(x - cx) - hw + r, dy = fabsf(y - cy) - hh + r, ax = dx > 0 ? dx : 0, ay = dy > 0 ? dy : 0, m = dx > dy ? dx : dy;
    return sqrtf(ax * ax + ay * ay) + (m < 0 ? m : 0) - r;
}
/* a rounded box, from c0 at a0 (top) to c1 at a1 (foot); edge > 0: only its border, that wide */
static void box(const cv *c, float x, float y, float w, float h, float r, uint32_t c0, float a0, uint32_t c1, float a1, float edge)
{
    int X0 = (int)floorf(x), Y0 = (int)floorf(y), X1 = (int)ceilf(x + w), Y1 = (int)ceilf(y + h);
    if (X0 < c->x0) X0 = c->x0;
    if (Y0 < c->y0) Y0 = c->y0;
    if (X1 > c->x1) X1 = c->x1;
    if (Y1 > c->y1) Y1 = c->y1;
    for (int j = Y0; j < Y1; j++) {
        float t = ((float)j + .5f - y) / h;
        t = t < 0 ? 0 : t > 1 ? 1 : t;
        const uint32_t k = c0 == c1 ? c0 : mix(c0, c1, t);
        const float a = a0 + (a1 - a0) * t;
        const int flat = (float)j >= y + r && (float)j + 1 <= y + h - r; /* no corner in this row: its inside at once */
        const int in0 = (int)ceilf(x + (edge > 0 ? edge : 0)) + 1, in1 = (int)floorf(x + w - (edge > 0 ? edge : 0)) - 1;
        uint32_t *d = c->p + j * c->stride;
        for (int i = X0; i < X1; i++) {
            if (flat && i >= in0 && i < in1) {
                const int e = in1 < X1 ? in1 : X1;
                if (edge <= 0) for (const unsigned q = (unsigned)(a * 256 + .5f); i < e; i++) d[i] = over(d[i], k, q);
                i = e - 1;
                continue;
            }
            const float s = box_sd((float)i + .5f, (float)j + .5f, x + w / 2, y + h / 2, w / 2, h / 2, r);
            float v = cov(s);
            if (edge > 0) v -= cov(s + edge);
            put(c, i, j, k, a * v);
        }
    }
}
/* a line 1 px inside the top edge */
static void lip(const cv *c, float x, float y, float w, float h, float r, uint32_t k, float a)
{
    for (int j = (int)y; j < (int)(y + r + 2); j++) for (int i = (int)x; i < (int)(x + w + 1); i++) {
        const float px = (float)i + .5f, py = (float)j + .5f, v = cov(box_sd(px, py, x + w / 2, y + h / 2, w / 2, h / 2, r)) - cov(box_sd(px, py - 1, x + w / 2, y + h / 2, w / 2, h / 2, r));
        if (v > 0) put(c, i, j, k, a * v);
    }
}
static float seg_d(float px, float py, float ax, float ay, float bx, float by)
{
    const float dx = bx - ax, dy = by - ay;
    float t = ((px - ax) * dx + (py - ay) * dy) / (dx * dx + dy * dy);
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    return hypotf(px - ax - t * dx, py - ay - t * dy);
}

/* ---- letters ---- */
static const tglyph *glyph_of(int f, unsigned cp)
{
    return ns_find(TGLYPH + TFONT[f].first, TFONT[f].n, cp, TFONT[f].px);
}
static const tglyph *letter(int f, const char **s)
{
    const unsigned c = next_cp(s);
    const tglyph *g = glyph_of(f, c < 32 ? ' ' : c);
    return g ? g : ns_standin(c, TFONT[f].px);
}
static float width(int f, const char *s, const char *end, float ls)
{
    float w = 0;
    while (*s && (!end || s < end)) w += ns_advance(letter(f, &s), ls);
    return w;
}
static float ink(const cv *c, const tglyph *g, float x, int base, uint32_t k)
{
    const int X = (int)floorf(x + g->dx + .5f), Y = base + (int)g->dy;
    const unsigned char *b = glyph_bits(g, TBITS);
    for (int j = 0; j < g->h; j++) for (int i = 0; i < g->w; i++) if (b[j * g->w + i]) put(c, X + i, Y + j, k, (float)b[j * g->w + i] / 255.f);
    return g->adv;
}
/* from s to end (NULL: all of it), from x; right > 0: nothing goes past it (cut there, with three dots). cut: the dots in any case */
static float text(const cv *c, int f, float x, float base, const char *s, const char *end, uint32_t k, float ls, float right, int cut)
{
    const tglyph *dots = glyph_of(f, 0x2026);
    const int by = (int)floorf(base + .5f);
    if (right > 0 && x + width(f, s, end, ls) > right + .5f) cut = 1;
    while (*s && (!end || s < end)) {
        const tglyph *g = letter(f, &s);
        if (!g->adv) continue;
        if (cut && dots && right > 0 && x + g->adv + dots->adv > right) break;
        x += ink(c, g, x, by, k) + ls;
    }
    if (cut && dots) x += ink(c, dots, x, by, k) + ls;
    return x;
}
/* the letters' line of a text px high in a line L high whose top is y (Inter), as the browser that drew the design has it: in whole pixels above and below */
static float line(float y, float L, float px) { const float a = floorf(.96875f * px + .5f), d = floorf(.2412f * px + .5f); return y + floorf((L - a - d) / 2) + a; }

/* ---- the strip's own shapes (docs/az-mods-2/header/work: kit.css, header.js; corners by the scale 22 / 14 / 9 / 5) ---- */
#include "round.h"
#define R_OUT RND_KEY
#define R_IN RND_TAG
#define C_TEXT 0xdfe4ec
#define C_DIM 0x5b626d
static void pill(const cv *c, float x, float y, float w, float h, int lit) /* lit: asked for, not answered yet */
{
    box(c, x, y, w, h, R_OUT, lit ? 0x343b47 : FINE(0x22262e, 0x1f2229), 1, lit ? 0x282d36 : FINE(0x171a20, 0x191c22), 1, 0);
    box(c, x, y, w, h, R_OUT, 0xffffff, FINE(.15f, .12f), 0xffffff, FINE(.15f, .12f), 1);
}
static void lit(const cv *c, float x, float y, float w, float h, float r) { box(c, x, y, w, h, r, FINE(0x2577e6, 0x226fda), 1, FINE(0x1a62cf, 0x1c65d0), 1, 0); lip(c, x, y, w, h, r, 0xffffff, FINE(.4f, .16f)); }
static void lamp(const cv *c, float x, float cy, int on) /* 9 px, from x */
{
    const float cx = x + 4.5f;
    if (!on) { box(c, x, cy - 4.5f, 9, 9, 4.5f, 0x8a93a1, 1, 0x8a93a1, 1, 1.5f); return; }
    for (int j = (int)cy - 13; j < (int)cy + 13; j++) for (int i = (int)cx - 13; i < (int)cx + 14; i++) { /* its light: a shadow 7 px soft */
        const float d = hypotf((float)i + .5f - cx, (float)j + .5f - cy) - 4.5f, t = 1 - (d + 3.5f) / 10.5f;
        if (t > 0) put(c, i, j, 0x3c96ff, FINE(.75f, .35f) * (t > 1 ? 1 : t * t * (3 - 2 * t)) * .8f);
    }
    box(c, x, cy - 4.5f, 9, 9, 4.5f, 0x4fa3ff, 1, 0x4fa3ff, 1, 0);
}
static void stroke(const cv *c, float ox, float oy, float k, const float *p, int n, float w, uint32_t rgb, float a) /* lines from point to point of a 24 x 24 drawing, k times as large */
{
    float x0 = 99, y0 = 99, x1 = 0, y1 = 0;
    for (int i = 0; i < n; i++) x0 = fminf(x0, p[2 * i]), x1 = fmaxf(x1, p[2 * i]), y0 = fminf(y0, p[2 * i + 1]), y1 = fmaxf(y1, p[2 * i + 1]);
    for (int j = (int)(oy + (y0 - w) * k); j <= (int)(oy + (y1 + w) * k); j++) for (int i = (int)(ox + (x0 - w) * k); i <= (int)(ox + (x1 + w) * k); i++) {
        const float X = ((float)i + .5f - ox) / k, Y = ((float)j + .5f - oy) / k;
        float d = 99;
        for (int s = 0; s + 1 < n; s++) d = fminf(d, seg_d(X, Y, p[2 * s], p[2 * s + 1], p[2 * s + 2] + 1e-4f, p[2 * s + 3]));
        put(c, i, j, rgb, a * cov((d - w / 2) * k));
    }
}
/* one of the fixed words in its place at x, y; returns where the room in front of it begins */
static float word(const cv *c, int l, float x, float y, uint32_t k)
{
    const int X = (int)x + TLABEL[l].x, Y = (int)y + TLABEL[l].y, w = TLABEL[l].w;
    const unsigned char *b = TLBITS + TLABEL[l].off;
    for (int j = 0; j < TLABEL[l].h; j++) for (int i = 0; i < w; i++) if (b[j * w + i]) put(c, X + i, Y + j, k, (float)b[j * w + i] / 255);
    return floorf(x) + TLABEL[l].at;
}
/* a drawing given by how much of each pixel is drawn, w x h, made ow x oh at x, y */
static void drawn(const cv *c, const uint8_t *m, int stride, int w, int h, float x, float y, int ow, int oh, uint32_t rgb)
{
    for (int j = 0; j < oh; j++) for (int i = 0; i < ow; i++) {
        const float x0 = (float)i * (float)w / (float)ow, x1 = (float)(i + 1) * (float)w / (float)ow, y0 = (float)j * (float)h / (float)oh, y1 = (float)(j + 1) * (float)h / (float)oh;
        float sum = 0, all = 0;
        for (int v = (int)y0; v < h && (float)v < y1; v++) for (int u = (int)x0; u < w && (float)u < x1; u++) {
            const float a = (fminf(x1, (float)u + 1) - fmaxf(x0, (float)u)) * (fminf(y1, (float)v + 1) - fmaxf(y0, (float)v));
            sum += a * m[v * stride + u], all += a;
        }
        if (all > 0) put(c, (int)x + i, (int)y + j, rgb, sum / all / 255);
    }
}

static const struct { short x, w, word; } WAVE[TK_REC] = { { 12, 80, TL_2 }, { 92, 92, TL_24 }, { 184, 80, TL_4 }, { 272, 121, TL_SMART }, { 393, 138, TL_AHOT }, { 531, 106, TL_ACUE }, { 637, 109, TL_CONT } };
static void wave(const cv *c, const tp_model *m)
{
    const float y = 13, h = 36;
    pill(c, 12, y, 252, h, 0), pill(c, 272, y, 474, h, 0);
    for (int k = 0; k < TK_REC; k++) {
        const float x = WAVE[k].x, w = WAVE[k].w;
        const int on = k < 3 && k == m->layout;
        if (m->press == k && !on) box(c, x + 2, y + 2, w - 4, h - 4, R_IN, 0xffffff, .12f, 0xffffff, .12f, 0);
        if (k < 3) { /* the layouts too have a lamp before the word, as the cue settings beside them (b.sr, 2026-12-28) */
            const int l = WAVE[k].word;
            const float all = 9 + 7 + (float)TLABEL[l].w, from = floorf(x + (w - all) / 2 + .5f);
            word(c, l, from + 16 - (float)TLABEL[l].x, y, on ? 0xffffff : C_TEXT), lamp(c, from, y + h / 2, on);
            continue;
        }
        const float at = word(c, WAVE[k].word, x, y, C_TEXT);
        lamp(c, at, y + h / 2, m->lamp[k - 3]);
    }
    if (!m->rec) return;
    box(c, 756, y, 82, h, R_OUT, m->press == TK_REC ? 0xe8403c : 0xd8201c, 1, m->press == TK_REC ? 0xe8403c : 0xd8201c, 1, 0);
    const float at = word(c, TL_REC, 756, y, 0xffffff);
    box(c, at, y + h / 2 - 5.5f, 11, 11, 5.5f, 0xffffff, 1, 0xffffff, 1, 0);
    if (strlen(m->clock) > 5) {
        const char *end = strchr(m->clock, ' ');
        const int font = width(TCLOCK, m->clock, end, 0) > 63 ? TMINI : TCLOCK;
        text(c, font, 877 - width(font, m->clock, end, 0)/2, line(end ? 10 : y, end ? 21 : h, TFONT[font].px),
             m->clock, end, 0xf4f6f9, 0, 0, 0);
        if (end) text(c, TMINI, 877 - width(TMINI, end+1, NULL, 0)/2, line(31, 16, 13),
                      end+1, NULL, 0xf4f6f9, 0, 0, 0);
    } else if (m->clock[0]) text(c, TCLOCK, 846 + (62 - width(TCLOCK, m->clock, NULL, 0)) / 2, line(y, h, 21) + 1, m->clock, NULL, 0xf4f6f9, 0, 0, 0);
}
static void key(const cv *c, const tp_btn *b, int l, int lamps) /* a button of BROWSE in the stock's own place */
{
    const float y = 12, h = 46, x = b->x, w = b->w;
    if (!b->on) return;
    pill(c, x, y, w, h, 0);
    if (!lamps && b->state) lit(c, x + 1, y + 1, w - 2, h - 2, R_OUT - 1);
    const float at = word(c, l, x + (w - 110) / 2, y, b->dis ? C_DIM : lamps || b->state ? 0xffffff : C_TEXT);
    if (lamps) lamp(c, at, y + h / 2, b->state);
}
/* SEARCH's field, in the stock one's place (102,10, 544, 426 or 308 x 50): a finger on it is for that, and one on its X, which lies on the stock X */
static void entry(const cv *c, const tp_model *m)
{
    const int lit = m->typing, X0 = 162, W = m->find, X1 = 56 + W, XX = 81 + W;
    box(c, 112, 12, (float)W + 4, 46, R_OUT, 0x0c0e12, 1, 0x0c0e12, 1, 0), box(c, 112, 12, (float)W + 4, 46, R_OUT, lit ? 0x4a9fff : 0xffffff, lit ? .9f : .16f, lit ? 0x4a9fff : 0xffffff, lit ? .9f : .16f, lit ? 1.5f : 1);
    for (int j = 22; j < 48; j++) for (int i = 122; i < 149; i++) { /* the glass */
        const float X = (float)i + .5f - 135, Y = (float)j + .5f - 34.3f, d = fabsf(hypotf(X, Y) - 7) - 1, h = seg_d(X, Y, 5.1f, 5.1f, 10, 10) - 1;
        put(c, i, j, 0xa3abb8, cov(d < h ? d : h));
    }
    const char *at = m->title;
    for (int i = 0; i < m->caret && *at; i++) next_cp(&at);
    const float w = width(TTITLE, m->title, at, -.3f), room = (float)(X1 - X0) - 6, by = lit && w > room ? w - room : 0; /* a text longer than the field: the caret stays in sight */
    const cv r = { c->p, c->x0 > X0 - 2 ? c->x0 : X0 - 2, c->y0, c->x1 < X1 ? c->x1 : X1, c->y1, c->stride };
    text(&r, TTITLE, (float)X0 - by, line(12, 46, 22), m->title, NULL, 0xffffff, -.3f, 0, 0);
    if (lit) for (int j = 22; j < 49; j++) for (int i = 0; i < 2; i++) put(&r, (int)((float)X0 - by + w) + (*at ? -1 : 2) + i, j, 0x4a9fff, 1);
    static const float a[] = { 5, 5, 19, 19 }, b[] = { 19, 5, 5, 19 };
    const float k = 12.f / 14;
    stroke(c, (float)XX - 12 * k, 35 - 12 * k, k, a, 2, 2.2f / k, 0xc3cad5, 1), stroke(c, (float)XX - 12 * k, 35 - 12 * k, k, b, 2, 2.2f / k, 0xc3cad5, 1);
}
static void browse(const cv *c, const tp_model *m)
{
    const float y = 12, h = 46;
    pill(c, 8, y, 92, h, 0);
    if (m->usb == 1 || m->usb == 2 || m->usb == -1 || m->usb == -2) {
        const float at = word(c, m->usb == 1 || m->usb == -1 ? TL_USB1 : TL_USB2, 8, y, C_TEXT), ix = at + 11, iy = y + h / 2 - 10, k = 20.f / 24;
        static const float neck[] = { 9, 9, 9, 3.5f, 15, 3.5f, 15, 9 }, a[] = { 11, 6, 11.01f, 6 }, b[] = { 13, 6, 13.01f, 6 };
        if (m->bar) box(c, at, y + h / 2 - 10, 5, 20, 2.5f, m->bar & 0xffffff, 1, m->bar & 0xffffff, 1, 0);
        if (m->usb < 0) {
            for (int j = 0; j < 22; j++) for (int i = 0; i < 22; i++)
                put(c, (int)ix - 2 + i, 24 + j, m->tile[j*22+i], 1);
        } else {
            box(c, ix + (7 - .95f) * k, iy + (9 - .95f) * k, (10 + 1.9f) * k, (12 + 1.9f) * k, 3.45f * k, C_TEXT, 1, C_TEXT, 1, 1.9f * k);
            stroke(c, ix, iy, k, neck, 4, 1.9f, C_TEXT, 1), stroke(c, ix, iy, k, a, 2, 1.9f, C_TEXT, 1), stroke(c, ix, iy, k, b, 2, 1.9f, C_TEXT, 1);
        }
    } else { /* the stock's own drawing of it, in the middle */
        int x0 = TP_DEVW, y0 = TP_DEVH, x1 = 0, y1 = 0;
        for (int j = 0; j < TP_DEVH; j++) for (int i = 0; i < TP_DEVW; i++) if (m->device[j * TP_DEVW + i] > 40) x0 = i < x0 ? i : x0, x1 = i > x1 ? i : x1, y0 = j < y0 ? j : y0, y1 = j > y1 ? j : y1;
        if (x1 >= x0) {
            const int w = x1 - x0 + 1, g = y1 - y0 + 1;
            const float k = fminf(1, fminf(76.f / (float)w, 40.f / (float)g));
            const int ow = (int)((float)w * k), oh = (int)((float)g * k);
            if (m->bar) box(c, 13, y + h / 2 - 10, 5, 20, 2.5f, m->bar & 0xffffff, 1, m->bar & 0xffffff, 1, 0);
            drawn(c, m->device + y0 * TP_DEVW + x0, TP_DEVW, w, g, (float)(8 + (92 - ow) / 2 + (m->bar ? 3 : 0)), y + (float)((46 - oh) / 2), ow, oh, C_TEXT);
        }
    }
    if (m->back.on) {
        static const float shaft[] = { 20, 12, 4.5f, 12 }, tip[] = { 11, 5, 4, 12, 11, 19 };
        const uint32_t k = m->back.dis ? C_DIM : C_TEXT;
        pill(c, 113, y, 46, h, 0);
        stroke(c, 125, 24, 22.f / 24, shaft, 2, 2.5f, k, 1), stroke(c, 125, 24, 22.f / 24, tip, 3, 2.5f, k, 1);
    }
    float x = (float)m->title_x + 5, right = 903;
    if (m->back.on && x < 172) x = 172; /* never under the button */
    if (m->icon) drawn(c, m->mask, TP_ICON, TP_ICON, TP_ICON, 180, 22, 26, 26, C_TEXT), x = 218;
    if (m->sw) {
        for (int j = 0; j < m->sh; j++) for (int i = 0; i < m->sw; i++) { const uint32_t p = m->stream[j * m->sw + i]; const float a = (float)(p >> 24) / 255; if (a > 0) put(c, (int)x + i, (int)(y + h / 2) - m->sh / 2 + j, p & 0xffffff, a); }
        x += (float)m->sw + 8;
    }
    const tp_btn *const all[4] = { &m->columns, &m->reset, &m->preview, &m->font };
    for (int i = 0; i < 4; i++) if (all[i]->on && all[i]->x < right) right = all[i]->x;
    if (m->find) entry(c, m); else text(c, TTITLE, x, line(y, h, 22), m->title, NULL, 0xffffff, -.02f * 22, right - 14, 0);
    key(c, &m->columns, TL_COLUMNS, 0), key(c, &m->reset, TL_RESET, 0), key(c, &m->preview, TL_PREVIEW, 1);
    if (m->font.on) { /* three sizes in one button of the stock's: each tap is the next */
        static const int w[3] = { 36, 38, 36 };
        float q = m->font.x;
        pill(c, q, y, 110, h, 0);
        for (int i = 0; i < 3; q += (float)w[i++]) {
            const int on = i == m->font.state;
            if (on) lit(c, q + 2, y + 2, (float)w[i] - 4, h - 4, R_IN);
            word(c, (on ? TL_A14ON : TL_A14) + i, q, y, on ? 0xffffff : m->font.dis ? C_DIM : C_TEXT);
        }
    }
}
int tp_can(const char *s)
{
    while (*s) { const unsigned c = next_cp(&s); if (c >= 32 && !glyph_of(TTITLE, c)) return 0; }
    return 1;
}
/* Fit the caution card in the banner's own 70 pixels. No duplicate
 * line across the rows, no change to the stock header's touch area. */
int tp_banner(uint32_t *px, const char *words)
{
    const cv c={px,0,0,NS_W,TOP_H,NS_W};
    if (!tp_can(words)) return 0;
    float w=width(TTITLE,words,NULL,0);
    if (w>NS_W-120) return 0;
    memset(px,0,NS_W*TOP_H*4);
    float x=floorf((NS_W-w-108)/2);
    pill(&c,x,5,w+108,60,0);
    box(&c,x,5,64,60,R_OUT,0xffb43a,1,0xf79a1c,1,0);
    box(&c,x+48,5,16,60,0,0xffb43a,1,0xf79a1c,1,0);
    for (int j=18;j<52;j++) for (int i=14;i<51;i++) {
        float e=fminf(seg_d(i,j,32,20,48,48),fminf(seg_d(i,j,48,48,16,48),seg_d(i,j,16,48,32,20)));
        put(&c,(int)x+i,j,0x1b1000,cov(e-1.6f));
    }
    text(&c,TTITLE,x+32-width(TTITLE,"!",NULL,0)/2,45,"!",NULL,0x1b1000,0,0,0);
    text(&c,TTITLE,x+86,line(5,60,22),words,NULL,0xffffff,0,0,0);
    return 1;
}
void tp_paint(uint32_t *px, const tp_model *m)
{
    const cv c = { px, 0, 0, TOP_W, TOP_H, TOP_W };
    memset(px, 0, TOP_W * TOP_H * 4);
    if (m->mode == TP_WAVE) wave(&c, m); else if (m->mode == TP_BROWSE) browse(&c, m);
}
int tp_hit(const tp_model *m, int x, int y)
{
    if (m->mode != TP_WAVE || x < 0 || x >= TOP_W || y < 0 || y >= TOP_HW) return TK_NONE;
    if (x < 268) return x < 92 ? TK_2 : x < 184 ? TK_24 : TK_4;
    if (x < 751) return x < 393 ? TK_SMART : x < 531 ? TK_AHOT : x < 637 ? TK_ACUE : TK_CONT;
    return m->rec ? TK_REC : TK_NONE;
}
