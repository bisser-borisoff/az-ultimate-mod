/* SPDX-License-Identifier: GPL-3.0-only */
#include "info.h"
#include "round.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "info_fonts.h"

/* ---- the painter, as the Browse screen's ---- */
typedef struct { uint32_t *p; int x0, y0, x1, y1, w; } cv; /* the picture, w pixels in a row of it, and the part that may change */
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
    uint32_t *d = &c->p[y * c->w + x];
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
        uint32_t *d = c->p + j * c->w;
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
static const iglyph *glyph_of(int f, unsigned cp)
{
    return ns_find(IGLYPH + IFONT[f].first, IFONT[f].n, cp, IFONT[f].px);
}
static const iglyph *letter(int f, const char **s)
{
    const unsigned c = next_cp(s);
    const iglyph *g = glyph_of(f, c < 32 ? ' ' : c);
    return g ? g : ns_standin(c, IFONT[f].px);
}
int in_letter(int small, unsigned cp, in_sign *o)
{
    const iglyph *g = glyph_of(small ? IV17 : IV21, cp);
    if (g) *o = (in_sign){ glyph_bits(g, IBITS), g->w, g->h, g->dx, g->dy, g->adv };
    return g && g->off != -2;
}
static float width(int f, const char *s, const char *end, float ls)
{
    float w = 0;
    while (*s && (!end || s < end)) w += ns_advance(letter(f, &s), ls);
    return w;
}
static float ink(const cv *c, const iglyph *g, float x, int base, uint32_t k)
{
    const int X = (int)floorf(x + g->dx + .5f), Y = base + (int)g->dy;
    const unsigned char *b = glyph_bits(g, IBITS);
    for (int j = 0; j < g->h; j++) for (int i = 0; i < g->w; i++) if (b[j * g->w + i]) put(c, X + i, Y + j, k, (float)b[j * g->w + i] / 255.f);
    return g->adv;
}
/* from s to end (NULL: all of it), from x; right > 0: nothing goes past it (cut there, with three dots). cut: the dots in any case */
static float text(const cv *c, int f, float x, float base, const char *s, const char *end, uint32_t k, float ls, float right, int cut)
{
    const iglyph *dots = glyph_of(f, 0x2026);
    const int by = (int)floorf(base + .5f);
    if (right > 0 && x + width(f, s, end, ls) > right + .5f) cut = 1;
    while (*s && (!end || s < end)) {
        const iglyph *g = letter(f, &s);
        if (!g->adv) continue;
        if (cut && dots && right > 0 && x + g->adv + dots->adv > right) break;
        x += ink(c, g, x, by, k) + ls;
    }
    if (cut && dots) x += ink(c, dots, x, by, k) + ls;
    return x;
}
/* the letters' line of a text px high in a line L high whose top is y (Inter), as the browser that drew the design has it: in whole pixels above and below */
static float line(float y, float L, float px) { const float a = floorf(.96875f * px + .5f), d = floorf(.2412f * px + .5f); return y + floorf((L - a - d) / 2) + a; }
/* the rows a text takes in w: where each begins and ends. At most `most`; *more: the last one is cut */
typedef struct { const char *a, *b; } row;
static int wrap(int f, const char *s, float ls, float w, int most, row *o, int *more)
{
    int n = 0;
    *more = 0;
    while (*s == ' ') s++;
    while (*s && n < most) {
        const char *p = s, *fit = NULL, *brk = NULL;
        float x = 0;
        for (;;) {
            const char *was = p;
            if (!*p) { fit = brk = p; break; }
            if (*p == ' ' || *p == '\n') brk = p;
            const int nl = *p == '\n';
            x += ns_advance(letter(f, &p), ls);
            if (nl) { fit = was; break; }
            if (x > w + .5f && *was != ' ') { fit = brk && brk > s ? brk : was > s ? was : p; break; } /* a word longer than the row is broken */
        }
        o[n].a = s, o[n].b = fit, n++;
        s = fit;
        while (*s == ' ' || *s == '\n') s++;
    }
    if (*s && n) *more = 1;
    return n;
}

/* ---- the parts ---- */
#define GREY 0xa3abb8
#define WHITE 0xf4f6f9
#define OX 6 /* the card in the picture */
static const float STARP[10][2] = { { 12, 2.8f }, { 14.9f, 8.8f }, { 21.4f, 9.6f }, { 16.6f, 14.1f }, { 17.9f, 20.6f }, { 12, 17.4f }, { 6.1f, 20.6f }, { 7.4f, 14.1f }, { 2.6f, 9.6f }, { 9.1f, 8.8f } };
static void star(const cv *c, float x, float y, float s, int on)
{
    const float u = s / 24;
    for (int j = (int)y; j <= (int)(y + s); j++) for (int i = (int)x; i <= (int)(x + s); i++) {
        const float px = ((float)i + .5f - x) / u, py = ((float)j + .5f - y) / u;
        float d = 99;
        int in = 0;
        for (int a = 0, b = 9; a < 10; b = a++) {
            const float q = seg_d(px, py, STARP[a][0], STARP[a][1], STARP[b][0], STARP[b][1]);
            if (q < d) d = q;
            if ((STARP[a][1] > py) != (STARP[b][1] > py) && px < (STARP[b][0] - STARP[a][0]) * (py - STARP[a][1]) / (STARP[b][1] - STARP[a][1]) + STARP[a][0]) in = !in;
        }
        const float e = (d - .85f) * u, v = cov(on && in ? -9 : e);
        put(c, i, j, on ? 0xffd23a : GREY, v);
    }
}
static void cross(const cv *c, float cx, float cy, float s, uint32_t k) /* 16 units on s px */
{
    const float u = s / 16;
    for (int j = (int)(cy - s); j <= (int)(cy + s); j++) for (int i = (int)(cx - s); i <= (int)(cx + s); i++) {
        const float x = (float)i + .5f - cx, y = (float)j + .5f - cy;
        put(c, i, j, k, cov(fminf(seg_d(x, y, -6 * u, -6 * u, 6 * u, 6 * u), seg_d(x, y, 6 * u, -6 * u, -6 * u, 6 * u)) - 1.15f * u));
    }
}
static void note(const cv *c, float x, float y, float s) /* a speech bubble, 24 units on s px */
{
    static const float P[7][2] = { { 3, 4 }, { 21, 4 }, { 21, 17 }, { 12, 17 }, { 7, 21.5f }, { 7, 17 }, { 3, 17 } };
    const float u = s / 24;
    for (int j = (int)y; j <= (int)(y + s); j++) for (int i = (int)x; i <= (int)(x + s); i++) {
        float d = 99;
        for (int a = 0, b = 6; a < 7; b = a++) d = fminf(d, seg_d(((float)i + .5f - x) / u, ((float)j + .5f - y) / u, P[a][0], P[a][1], P[b][0], P[b][1]));
        put(c, i, j, GREY, cov((d - 1) * u));
    }
}
static void no_cover(const cv *c, float x, float y, float s) /* a quiet note on dark ground */
{
    box(c, x, y, s, s, RND_KEY, 0x14171d, 1, 0x14171d, 1, 0);
    const float u = s / 100 * 2.1f, ox = x + .34f * s, oy = y + .28f * s;
    for (int j = (int)oy; j <= (int)(oy + 20 * u); j++) for (int i = (int)ox; i <= (int)(ox + 16 * u); i++) {
        const float px = ((float)i + .5f - ox) / u, py = ((float)j + .5f - oy) / u;
        const float ex = (px - 4.8f) / 3.8f, ey = (py - 15.8f) / 3, head = (sqrtf(ex * ex + ey * ey) - 1) * 3.3f * u;
        const float stem = box_sd(px, py, 7.65f, 9, .95f, 6.8f, 0) * u;
        const float flag = (seg_d(px, py, 9, 4.6f, 12.4f, 7.6f) < seg_d(px, py, 12.4f, 7.6f, 12.9f, 10.6f) ? seg_d(px, py, 9, 4.6f, 12.4f, 7.6f) - 1.1f : seg_d(px, py, 12.4f, 7.6f, 12.9f, 10.6f) - .75f) * u;
        put(c, i, j, 0x5b6371, cov(fminf(head, fminf(stem, flag))));
    }
}
/* the cover in a square of s px with round corners: smaller ones by area, larger ones between the pixels; the longer side is cut */
static void cover(const cv *c, float X, float Y, int s, const uint32_t *p, int w, int h)
{
    const int side = w < h ? w : h, ox = (w - side) / 2, oy = (h - side) / 2;
    for (int j = 0; j < s; j++) for (int i = 0; i < s; i++) {
        const float a0 = (float)i * (float)side / (float)s, a1 = (float)(i + 1) * (float)side / (float)s, b0 = (float)j * (float)side / (float)s, b1 = (float)(j + 1) * (float)side / (float)s;
        float q[3] = { 0, 0, 0 }, sum = 0;
        if (side >= s) {
            for (int y = (int)b0; y < side && (float)y < b1; y++) for (int x = (int)a0; x < side && (float)x < a1; x++) {
                const float k = (fminf(a1, (float)x + 1) - fmaxf(a0, (float)x)) * (fminf(b1, (float)y + 1) - fmaxf(b0, (float)y));
                const uint32_t v = p[(oy + y) * w + ox + x];
                q[0] += k * (float)(v >> 16 & 255), q[1] += k * (float)(v >> 8 & 255), q[2] += k * (float)(v & 255), sum += k;
            }
        } else {
            const float fx = (a0 + a1) / 2 - .5f, fy = (b0 + b1) / 2 - .5f;
            const int x0 = (int)floorf(fx), y0 = (int)floorf(fy);
            for (int t = 0; t < 4; t++) {
                int x = x0 + (t & 1), y = y0 + (t >> 1);
                const float k = (t & 1 ? fx - (float)x0 : 1 - fx + (float)x0) * (t >> 1 ? fy - (float)y0 : 1 - fy + (float)y0);
                x = x < 0 ? 0 : x >= side ? side - 1 : x, y = y < 0 ? 0 : y >= side ? side - 1 : y;
                const uint32_t v = p[(oy + y) * w + ox + x];
                q[0] += k * (float)(v >> 16 & 255), q[1] += k * (float)(v >> 8 & 255), q[2] += k * (float)(v & 255), sum += k;
            }
        }
        if (sum <= 0) continue;
        const uint32_t k = (uint32_t)(q[0] / sum + .5f) << 16 | (uint32_t)(q[1] / sum + .5f) << 8 | (uint32_t)(q[2] / sum + .5f);
        put(c, (int)X + i, (int)Y + j, k, cov(box_sd((float)i + .5f, (float)j + .5f, (float)s / 2, (float)s / 2, (float)s / 2, (float)s / 2, RND_KEY)));
    }
}

/* ---- places, in the card: the painting and the finger take them from here ---- */
#define BIG_X 90
#define BIG_W 519
#define CELL 56
static float card_h(const in_model *m) { return m->four ? 350 : 373; }
static float stars_y(const in_model *m) { return m->four ? 122 : 132; }
#define SAVE_X (BIG_X + 5 * CELL + 12)
#define SAVE_W 140
#define UNDO_X (SAVE_X + SAVE_W + 8)
#define UNDO_W (BIG_X + BIG_W - UNDO_X)
static int armed(const in_model *m) { return m->have && m->can && m->pick >= 0 && !m->say; }
int in_tap(const in_model *m, int x, int y, int *n)
{
    const float px = (float)(x - IN_X - OX), py = (float)(y - IN_Y), step = (card_h(m) - 11) / 4, sy = stars_y(m);
    *n = 0;
    if (!in_over(m->four, x, y)) return IN_HIT_NONE;
    if (px < 0) return IN_HIT_NONE; /* the gap before the card */
    if (px < 80) { /* the tabs: to the card's edge, and half the gap between them */
        const int k = (int)((py - 5.5f) / step);
        *n = k < 0 ? 0 : k > 3 ? 3 : k;
        return IN_HIT_TAB;
    }
    if (!m->have || !m->can || m->say == IN_SAY_SAVING) return IN_HIT_NONE;
    if (py < sy - 4 || py >= sy + 56) return IN_HIT_NONE;
    if (px >= BIG_X - 6 && px < BIG_X + 5 * CELL + 6) {
        const int k = (int)((px - BIG_X) / CELL) + 1;
        *n = k < 1 ? 1 : k > 5 ? 5 : k;
        return IN_HIT_STAR;
    }
    if (!armed(m)) return IN_HIT_NONE;
    if (px >= SAVE_X && px < SAVE_X + SAVE_W + 4) return IN_HIT_SAVE;
    return px >= UNDO_X - 4 ? IN_HIT_X : IN_HIT_NONE;
}

/* ---- the panel ---- */
static void tabs(const cv *c, const in_model *m)
{
    const float h = (card_h(m) - 11) / 4;
    for (int i = 0; i < 4; i++) {
        const float x = OX + 8, y = 8 + (float)i * h, H = h - 5;
        const int on = m->deck == i, none = !on && !(m->on >> i & 1), f = none ? IN26L : IN26;
        const char s[2] = { (char)('1' + i), 0 };
        if (on) box(c, x, y, 60, H, RND_BOX, FINE(0x4a9fff, 0x3f93fa), 1, FINE(0x1b74ee, 0x2a80f1), 1, 0), lip(c, x, y, 60, H, RND_BOX, 0xffffff, FINE(.5f, .2f));
        else {
            if (!none) box(c, x, y, 60, H, RND_BOX, 0xffffff, .045f, 0xffffff, .045f, 0);
            box(c, x, y, 60, H, RND_BOX, 0xffffff, .085f, 0xffffff, .085f, 1);
        }
        text(c, f, x + 30 - width(f, s, NULL, 0) / 2, floorf(y + H / 2 + 9.46f), s, NULL, on ? 0x050a14 : none ? 0x848d9b : 0xdfe4ec, 0, 0, 0);
    }
}
static void middle(const cv *c, int f, float x, float w, float base, const char *s, uint32_t k) { text(c, f, x + (w - width(f, s, NULL, 0)) / 2, base, s, NULL, k, 0, 0, 0); }
static void title(const cv *c, const in_model *m, float x, float y, float w, float h)
{
    static const struct { int f, lh, af, alh, gap, lf, llh, asz, lsz; } S[3] = { { IT27, 33, IA20, 26, 5, IL16, 23, 20, 16 }, { IT23, 27, IA20, 26, 5, IL16, 23, 20, 16 }, { IT20, 23, IA18, 22, 2, IL15, 18, 18, 15 } };
    row r[3];
    int i, n = 0, more = 0;
    float H = 0;
    for (i = 0; i < 3; i++) { /* the largest letters with which all of it has its place */
        n = wrap(S[i].f, m->t.title, -.02f * IFONT[S[i].f].px, w, 3, r, &more);
        H = (float)(n * S[i].lh + (m->t.artist[0] ? S[i].alh + S[i].gap : 0) + (m->t.album[0] ? S[i].llh : 0));
        if (H <= h && !more) break;
    }
    if (i == 3) i = 2;
    y += (h - H) / 2;
    for (int k = 0; k < n; k++, y += (float)S[i].lh)
        text(c, S[i].f, x, line(y, (float)S[i].lh, IFONT[S[i].f].px), r[k].a, more && k == n - 1 ? NULL : r[k].b, WHITE, -.02f * IFONT[S[i].f].px, x + w, 0);
    if (m->t.artist[0]) y += (float)S[i].gap, text(c, S[i].af, x, line(y, (float)S[i].alh, (float)S[i].asz), m->t.artist, NULL, WHITE, 0, x + w, 0), y += (float)S[i].alh;
    if (m->t.album[0]) text(c, S[i].lf, x, line(y, (float)S[i].llh, (float)S[i].lsz), m->t.album, NULL, GREY, 0, x + w, 0);
}
/* two or more short texts in a row, with a thin bar between */
static float joined(const cv *c, int f, float x, float base, const char *const *s, int n, uint32_t k, float gap)
{
    for (int i = 0, any = 0; i < n; i++) {
        if (!s[i][0]) continue;
        if (any++) x = text(c, f, x + gap, base, "|", NULL, 0x5b6371, 0, 0, 0) + gap;
        x = text(c, f, x, base, s[i], NULL, k, 0, 0, 0);
    }
    return x;
}
/* the track's color with its name, and under it the stick and the bit rate */
static void source(const cv *c, float X, float y, float right, int color, const char *color_name, int port, unsigned kbps)
{
    static const uint32_t DOT[9] = { 0, 0xff6fe0, 0xff3b30, 0xff9a2b, 0xffd83a, 0x3fdc55, 0x4cc8ff, 0x2f7bff, 0xa855ff }; /* rekordbox's eight, in its order */
    static const char *const NAME[9] = { "", "Pink", "Red", "Orange", "Yellow", "Green", "Aqua", "Blue", "Purple" };
    char usb[16] = "", rate[24] = "";
    if (port) snprintf(usb, sizeof usb, "USB %d", port);
    if (kbps > 0 && kbps < 100000) snprintf(rate, sizeof rate, "%u kbps", kbps);
    const char *const src[2] = { usb, rate };
    const int two = usb[0] || rate[0];
    if (color) {
        const float b = line(two ? y + 5 : y, two ? 21 : 52, 17);
        const uint32_t k = DOT[color];
        box(c, X, floorf(b + .5f) - 13, 13, 13, 6.5f, k, 1, k, 1, 0);
        text(c, IV17, X + 21, b, color_name[0] ? color_name : NAME[color], NULL, WHITE, 0, right, 0);
    }
    joined(c, IS15, X, line(color ? y + 27 : y, color ? 20 : 52, 15.5f), src, 2, 0xc3cad5, 7);
}
static void buttons(const cv *c, const in_model *m, float x, float y)
{
    if (m->stars >= 0) {
        if (armed(m) || m->say == IN_SAY_SAVING) box(c, x, y, 5 * CELL, 52, RND_KEY, 0xffd23a, .10f, 0xffd23a, .10f, 0), box(c, x, y, 5 * CELL, 52, RND_KEY, 0xffd23a, .75f, 0xffd23a, .75f, 1.5f);
        else if (m->can) box(c, x, y, 5 * CELL, 52, RND_KEY, 0xffffff, .045f, 0xffffff, .045f, 0), box(c, x, y, 5 * CELL, 52, RND_KEY, 0xffffff, .095f, 0xffffff, .095f, 1), lip(c, x, y, 5 * CELL, 52, RND_KEY, 0xffffff, FINE(.10f, .05f));
        const int n = m->pick >= 0 ? m->pick : m->stars;
        for (int i = 0; i < 5; i++) star(c, x + (float)(i * CELL) + 13.5f, y + 11.5f, 29, i < n);
    }
    if (armed(m)) {
        const float sx = OX + SAVE_X, ux = OX + UNDO_X;
        box(c, sx, y, SAVE_W, 52, RND_KEY, 0x1f6edf, 1, 0x1557c0, 1, 0), lip(c, sx, y, SAVE_W, 52, RND_KEY, 0xffffff, .45f);
        middle(c, IB19, sx, SAVE_W, line(y, 52, 19), "Save", 0xffffff);
        box(c, ux, y, UNDO_W, 52, RND_KEY, 0x39414e, 1, 0x282e38, 1, 0), box(c, ux, y, UNDO_W, 52, RND_KEY, 0xffffff, .13f, 0xffffff, .13f, 1), lip(c, ux, y, UNDO_W, 52, RND_KEY, 0xffffff, .26f);
        cross(c, ux + (float)UNDO_W / 2, y + 26, 15, 0xffffff);
        return;
    }
    /* without stars it all moves to the left: nothing is missed */
    const float X = m->stars >= 0 ? x + 316 : x, right = OX + BIG_X + BIG_W;
    if (m->say) {
        static const char *const SAY[] = { "", "Saving", "Not saved", "Dry run, not saved" };
        text(c, IV17, X, line(y, 52, 17), SAY[m->say], NULL, m->say == IN_SAY_SAVING ? 0xc3cad5 : 0xffb45e, 0, right, 0);
        return;
    }
    source(c, X, y, right, m->t.color, m->t.color_name, m->usb, m->t.rate);
}
static void big(const cv *c, float x, float y, float w, const char *l, const char *v, int f)
{
    const float px = IFONT[f].px;
    text(c, IB14, x, line(y, 16, 14), l, NULL, GREY, 0, x + w, 0);
    text(c, f, x, line(y + 17, px + 8, px), v, NULL, WHITE, -.012f * px, x + w, 0);
}
static void pretty_date(const char *in, char *o, size_t n)
{
    static const char *const M[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    int y = 0, m = 0, d = 0;
    o[0] = 0;
    if (sscanf(in, "%4d-%2d-%2d", &y, &m, &d) == 3 && m >= 1 && m <= 12 && d >= 1 && d <= 31 && y > 0) snprintf(o, n, "%d %s %d", d, M[m - 1], y);
}
static void fields(const cv *c, const in_model *m)
{
    const int bare = m->stars < 0 && !m->usb && !m->t.rate && !m->t.color && !m->say; /* nothing stands under the cover: what follows moves up */
    const float x = OX + BIG_X, w = BIG_W, H = card_h(m), y = stars_y(m) + (bare ? -8 : 52);
    char added[24], bpm[16] = "", bpmd[8] = "", len[16] = "", year[12] = "";
    pretty_date(m->t.added, added, sizeof added);
    if (m->t.bpm >= 100 && m->t.bpm < 100000) { const unsigned q = (m->t.bpm + 5) / 10; snprintf(bpm, sizeof bpm, "%u", q / 10 % 10000), snprintf(bpmd, sizeof bpmd, ".%u", q % 10); }
    if (m->t.len_s > 0 && m->t.len_s < 360000) snprintf(len, sizeof len, "%02d:%02d", m->t.len_s / 60, m->t.len_s % 60);
    if (m->t.year > 0 && m->t.year < 10000) snprintf(year, sizeof year, "%d", m->t.year);
    const int names = m->t.label[0] || m->t.remixer[0] || m->t.orig[0], memo = m->t.comment[0] != 0;
    row r[2];
    int more = 0;
    const int rows = memo ? wrap(IV17, m->t.comment, 0, w - 30, 2, r, &more) : 0;
    const float memo_y = names ? y + 17 : y + 18;
    box(c, x, y + (rows || names ? 9 : 17), w, 1, 0, 0xffffff, .09f, 0xffffff, .09f, 0);
    if (rows) {
        note(c, x, memo_y + 2, 20);
        for (int i = 0; i < rows; i++) text(c, IV17, x + 30, line(memo_y + 22 * (float)i, 22, 17), r[i].a, more && i == rows - 1 ? NULL : r[i].b, 0xffffff, 0, x + w, 0);
    }
    if (!names) { /* room for two large rows */
        const float off = rows ? rows == 2 ? 46 : 26 : 0, st = (H - y - 34 - off) / 2, c3 = 316;
        const int f = rows ? IV21 : IV24;
        float at = y + (rows ? 28 : 31) + off;
        if (m->t.genre[0]) big(c, x, at, added[0] ? 300 : w, "Genre", m->t.genre, f);
        if (added[0]) big(c, m->t.genre[0] ? x + c3 : x, at, w - c3, "Added", added, rows ? IV21 : IV23);
        if (m->t.genre[0] || added[0]) at += st;
        static const float COL[4] = { 0, 158, 316, 426 };
        const char *const L[4] = { "BPM", "Key", "Length", "Year" }, *const V[4] = { bpm, m->key, len, year };
        for (int i = 0, k = 0; i < 4; i++) {
            if (!V[i][0]) continue;
            big(c, x + COL[k], at, k == 3 ? 93 : k == 2 ? 104 : 150, L[i], V[i], f);
            if (!i) { const float px = IFONT[f].px; text(c, rows ? ID17 : ID19, x + COL[k] + width(f, bpm, NULL, -.012f * px), line(at + 17, px + 8, px), bpmd, NULL, WHITE, -.012f * px, 0, 0); }
            k++;
        }
        return;
    }
    float yy = y + 17;
    if (rows) yy += rows == 2 ? 51 : 30;
    const float half = (w - 16) / 2, end = H - 33, st = (end - yy) / 2;
    const char *const L[4] = { "Genre", "Label", "Remixer", "Original artist" }, *const V[4] = { m->t.genre, m->t.label, m->t.remixer, m->t.orig };
    for (int i = 0, k = 0; i < 4; i++) {
        if (!V[i][0]) continue;
        const float X = x + (float)(k % 2) * (half + 16), Y = yy + st * (float)(k >> 1);
        text(c, IB14, X, line(Y - 2, 18, 14), L[i], NULL, GREY, 0, X + half, 0);
        text(c, IV17, X, line(Y + 15, 21, 17), V[i], NULL, WHITE, -.2f, X + half, 0);
        k++;
    }
    char b[32] = "", a[40] = "";
    if (bpm[0]) snprintf(b, sizeof b, "%s%s BPM", bpm, bpmd);
    if (added[0]) snprintf(a, sizeof a, "Added %s", added);
    const char *const all[5] = { b, m->key, len, year, a };
    joined(c, IF15, x, line(end, 22, 15.5f), all, 5, 0xe3e7ee, 5);
}
void in_paint(uint32_t *px, const in_model *m, const uint32_t *art, int cw, int ch)
{
    const cv c = { px, 0, 0, IN_W, IN_H, IN_W };
    const float H = card_h(m);
    for (int i = 0; i < IN_W * IN_H; i++) px[i] = 0x05070a; /* SC_BG: the gap that all the cards keep */
    box(&c, OX, 0, 625, H, RND_CARD, 0x17191e, 1, 0x0e1014, 1, 0), box(&c, OX, 0, 625, H, RND_CARD, 0xffffff, FINE(.24f, .15f), 0xffffff, FINE(.24f, .15f), 1); /* the decks' cards' own shade and rim */
    tabs(&c, m);
    const float x = OX + BIG_X, w = BIG_W;
    if (!m->have) {
        char s[32];
        snprintf(s, sizeof s, "Deck %d is empty", (m->deck & 3) + 1);
        middle(&c, IE26, x, w, line(H / 2 - 35, 32, 26), "No track", WHITE), middle(&c, IE18, x, w, line(H / 2 + 3, 24, 18), s, GREY);
        return;
    }
    const float C = m->four ? 104 : 108, y0 = m->four ? 10 : 14;
    for (int i = 5; i >= 1; i--) box(&c, x - (float)i, y0 - (float)i + 2, C + 2 * (float)i, C + 2 * (float)i, RND_KEY + (float)i, 0x000000, .07f, 0x000000, .07f, 0); /* a soft shadow */
    if (art && m->cover_n && cw > 0 && ch > 0) cover(&c, x, y0, (int)C, art, cw, ch);
    else no_cover(&c, x, y0, C);
    box(&c, x, y0, C, C, RND_KEY, 0xffffff, .14f, 0xffffff, .14f, 1);
    title(&c, m, x + C + 16, y0 - 2, w - C - 16, C + 4);
    buttons(&c, m, x, stars_y(m));
    fields(&c, m);
}
/* ---- the two places of the stock header while INFO is open: EDIT RATING is ours now, and its X is round ---- */
static void round_x(const cv *c, float x, float y);
void in_head(uint32_t *px)
{
    static uint32_t b[IN_W * IN_H]; /* painted as a part of a larger picture, of which the header's strip is taken */
    const cv c = { b, 0, 0, IN_W, IN_H, IN_W };
    memset(b, 0, sizeof b);
    round_x(&c, IN_HEAD_X1 + 5, 11);
    for (int j = 0; j < IN_HEAD_H; j++) memcpy(px + j * IN_HEAD_W, b + j * IN_W, IN_HEAD_W * 4);
}
void ib_x(uint32_t *px) /* the same over BROWSE, a window of its own */
{
    const cv c = { px, 0, 0, IB_XW, IB_XH, IB_XW };
    memset(px, 0, IB_XW * IB_XH * 4);
    round_x(&c, 5, 15); /* round the middle of the stock "i", 4 px lower than the stock X of WAVEFORM */
}
static void round_x(const cv *c, float x, float y)
{
    const float d = 38, r = 19;
    if (ns_look) box(c, x, y, d, d, r, 0x2a2e36, 1, 0x22252c, 1, 0), box(c, x, y, d, d, r, 0xffffff, .22f, 0xffffff, .14f, 1);
    else {
        for (int i = 5; i >= 1; i--) box(c, x - (float)i, y - (float)i + 3, d + 2 * (float)i, d + 2 * (float)i, r + (float)i, 0x000000, .07f, 0x000000, .07f, 0);
        for (int j = (int)y; j < (int)(y + d); j++) for (int i = (int)x; i < (int)(x + d); i++) { /* glass: light at the top, least at 55 % */
            const float t = ((float)j + .5f - y) / d, a = t < .55f ? .20f - .125f * t / .55f : .075f + .035f * (t - .55f) / .45f;
            put(c, i, j, 0xffffff, a * cov(box_sd((float)i + .5f, (float)j + .5f, x + r, y + r, r, r, r)));
        }
        box(c, x, y, d, d, r, 0xffffff, .07f, 0xffffff, .07f, 1), lip(c, x, y, d, d, r, 0xffffff, .36f);
    }
    cross(c, x + r, y + r, 16, 0xffffff);
}

/* ---- the same panel over BROWSE (design N-1, docs/az-mods-2/polish-2026-12-27): one track, the chosen one, everything at its own place so that nothing jumps while the knob turns ---- */
enum { IB_IN = 20, IB_CW = IB_W - 2 * IB_IN, IB_WAVE_Y = 408, IB_WAVE_TOP = IB_WAVE_Y + 24, IB_WAVE_H = 112, IB_BAR_Y = IB_WAVE_TOP + IB_WAVE_H + 3, IB_BAR_H = 18, IB_NOTE_Y = 577 };
static float light(uint32_t k) /* as the eye has it, 0..1 */
{
    static const float W[3] = { .0722f, .7152f, .2126f };
    float o = 0;
    for (int i = 0; i < 3; i++) { const float v = (float)(k >> (8 * i) & 255) / 255.f; o += W[i] * (v <= .03928f ? v / 12.92f : powf((v + .055f) / 1.055f, 2.4f)); }
    return o;
}
static uint32_t ink_over(uint32_t k) { const float l = light(k); return 1.05f / (l + .05f) >= (l + .05f) / (light(0x07090c) + .05f) ? 0xffffff : 0x07090c; } /* whichever stands out more */
/* the title, the artists on two rows where they need them, the album: the largest letters with which all of it has its place */
static void names(const cv *c, const ib_model *m, float x, float y, float w, float h)
{
    static const struct { int f, lh; } S[3] = { { IT27, 33 }, { IT23, 27 }, { IT20, 24 } };
    row r[3], a[2];
    int i, n = 0, more = 0, am = 0;
    float H = 0;
    const int an = wrap(IA18, m->artist, 0, w, 2, a, &am);
    for (i = 0; i < 3; i++) {
        n = wrap(S[i].f, m->title, -.02f * IFONT[S[i].f].px, w, 3, r, &more);
        H = (float)(n * S[i].lh + an * 22 + 8 + (m->album[0] ? 22 : 0));
        if (H <= h && !more) break;
    }
    if (i == 3) i = 2;
    y += (h - H) / 2;
    for (int k = 0; k < n; k++, y += (float)S[i].lh) text(c, S[i].f, x, line(y, (float)S[i].lh, IFONT[S[i].f].px), r[k].a, more && k == n - 1 ? NULL : r[k].b, WHITE, -.02f * IFONT[S[i].f].px, x + w, 0);
    y += 5;
    for (int k = 0; k < an; k++, y += 22) text(c, IA18, x, line(y, 22, 18), a[k].a, am && k == an - 1 ? NULL : a[k].b, WHITE, 0, x + w, 0);
    text(c, IL15, x, line(y + 3, 20, 15), m->album, NULL, GREY, 0, x + w, 0);
}
/* the whole track: its wave on the phrases' colours, their names under it, cues above */
static void whole(const cv *c, const ib_wave *g)
{
    static const uint32_t C[3] = { 0x1767ff, 0xffad24, 0xffffff };
    const float x = IB_IN, w = IB_CW, h = IB_WAVE_H, all = IB_WAVE_H + 3 + IB_BAR_H;
    const int bars = g && g->nph, H = bars ? (int)all : IB_WAVE_H;
    box(c, x, IB_WAVE_TOP, w, (float)H, 0, 0x07080b, 1, 0x07080b, 1, 0);
    if (!g) goto corners;
    for (int i = 0; i < g->nph; i++) {
        const float a = floorf(x + g->ph[i].x0 * w), b = floorf(x + g->ph[i].x1 * w);
        box(c, a, IB_WAVE_TOP, b - a, h, 0, g->ph[i].rgb, .22f, g->ph[i].rgb, .22f, 0), box(c, a, IB_BAR_Y, b - a, IB_BAR_H, 0, g->ph[i].rgb, 1, g->ph[i].rgb, 1, 0);
        if (i) box(c, a, IB_BAR_Y, 1, IB_BAR_H, 0, 0, .55f, 0, .55f, 0);
    }
    const nt_canvas dst = { c->p, c->w, c->x0, c->y0, c->x1, c->y1 };
    if (g->rgb) nt_paint_map(dst, IB_IN, IB_WAVE_TOP + IB_WAVE_H, IB_CW, IB_WAVE_H-4, 0, g->rgb);
    else if (g->row) nt_paint_row(dst, IB_IN, IB_WAVE_TOP + IB_WAVE_H, IB_CW, IB_WAVE_H-4, 0, g->row);
    else for (int i = 0; i < IB_CW && g->cols > 0; i++) {
        int m[3] = { 0, 0, 0 };
        const int a = i * g->cols / IB_CW, e = (i + 1) * g->cols / IB_CW;
        for (int j = a; j < e || j == a; j++) for (int q = 0; q < 3; q++) if (g->h[j][q] > m[q]) m[q] = g->h[j][q];
        for (int q = 2; q >= 0; q--) { const float t = (float)m[q] * (h - 4) / 255; if (t > 0) box(c, x + (float)i, IB_WAVE_TOP + h - t, 1, t, 0, nt_dim(C[q]), 1, nt_dim(C[q]), 1, 0); }
    }
    for (int i = 0; i < g->nph; i++) {
        const float a = floorf(x + g->ph[i].x0 * w);
        if (width(IB14, g->ph[i].name, NULL, 0) + 12 <= (g->ph[i].x1 - g->ph[i].x0) * w) text(c, IB14, a + 6, line(IB_BAR_Y, IB_BAR_H, 14), g->ph[i].name, NULL, ink_over(g->ph[i].rgb), 0, 0, 0);
    }
corners:
    for (int s = 0; s < 4; s++) for (int j = 0; j < RND_TAG; j++) for (int i = 0; i < RND_TAG; i++) { /* the round ones */
        const float X = (s & 1 ? x + w - RND_TAG : x) + (float)i, Y = (float)((s & 2 ? IB_WAVE_TOP + H - RND_TAG : IB_WAVE_TOP) + j);
        put(c, (int)X, (int)Y, mix(0x17191e, 0x0e1014, Y / IB_H), 1 - cov(box_sd(X + .5f, Y + .5f, x + w / 2, IB_WAVE_TOP + (float)H / 2, w / 2, (float)H / 2, RND_TAG)));
    }
    if (!g) return;
    for (int i = 0; i < g->nmem; i++) for (int j = 0; j < 6; j++) box(c, floorf(x + g->mem[i].x * w) - 5 + (float)j, (float)(IB_WAVE_TOP + j), (float)(10 - 2 * j), 1, 0, g->mem[i].rgb, 1, g->mem[i].rgb, 1, 0);
    /* the letters, in time; close ones side by side */
    int ord[8], n = 0;
    float lx[8];
    for (int i = 0; i < 8; i++) if (g->hot[i].on) { int j = n++; while (j > 0 && g->hot[ord[j - 1]].x > g->hot[i].x) ord[j] = ord[j - 1], j--; ord[j] = i; }
    for (int j = 0; j < n; j++) { lx[j] = floorf(x + g->hot[ord[j]].x * w) - 9; if (lx[j] < x) lx[j] = x; if (j && lx[j] < lx[j - 1] + 20) lx[j] = lx[j - 1] + 20; }
    for (int j = n - 1; j >= 0; j--) { const float hi = j < n - 1 ? lx[j + 1] - 20 : x + w - 18; if (lx[j] > hi) lx[j] = hi; }
    for (int q = 0; q < n; q++) {
        const int i = ord[q];
        const char s[2] = { (char)('A' + i), 0 };
        const uint32_t k = g->hot[i].rgb;
        if (g->hot[i].loop) box(c, lx[q], IB_WAVE_Y, 18, 18, RND_TAG, 0x0c0e12, 1, 0x0c0e12, 1, 0), box(c, lx[q], IB_WAVE_Y, 18, 18, RND_TAG, k, 1, k, 1, 1.5f); /* a loop: open, as on the decks' maps */
        else box(c, lx[q], IB_WAVE_Y, 18, 18, RND_TAG, k, 1, k, 1, 0);
        text(c, IB14, lx[q] + 9 - width(IB14, s, NULL, 0) / 2, line(IB_WAVE_Y, 18, 14), s, NULL, g->hot[i].loop ? mix(k, 0xffffff, .2f) : ink_over(k), 0, 0, 0);
    }
}
#define IB_ROWS 32
static int memo(const ib_model *m, row *r, int *more) { return m->comment[0] ? wrap(IV17, m->comment, 0, IB_CW - 30, IB_ROWS, r, more) : 0; }
int ib_pages(const ib_model *m) { row r[IB_ROWS]; int more; return (memo(m, r, &more) + 1) / 2; }
void ib_paint(uint32_t *px, const ib_model *m, const uint32_t *art, int cw, int ch, const ib_wave *g)
{
    static uint32_t bare[IB_W * IB_H]; /* the card alone: the same each time */
    static int is = -1;
    const cv c = { px, 0, 0, IB_W, IB_H, IB_W };
    const float x = IB_IN, w = IB_CW, C = IB_COVER, at = 278, at2 = 344;
    if (is != ns_look) {
        const cv b = { bare, 0, 0, IB_W, IB_H, IB_W };
        for (int i = 0; i < IB_W * IB_H; i++) bare[i] = 0x050608;
        box(&b, 0, 0, IB_W, IB_H, 0, 0x17191e, 1, 0x0e1014, 1, 0), box(&b, 0, 0, IB_W, IB_H, RND_CARD, 0xffffff, FINE(.24f, .15f), 0xffffff, FINE(.24f, .15f), 1); /* its corners are cut where it is laid (ib_corner) */
        is = ns_look;
    }
    memcpy(px, bare, sizeof bare);
    if (!m->title[0] && !m->have) return; /* nothing is known of it yet */
    if (art && m->cover_n && cw > 0 && ch > 0) cover(&c, x, IB_IN, IB_COVER, art, cw, ch);
    else if (m->cover_waits) box(&c, x, IB_IN, C, C, RND_KEY, 0x14171d, 1, 0x14171d, 1, 0);
    else no_cover(&c, x, IB_IN, C);
    box(&c, x, IB_IN, C, C, RND_KEY, 0xffffff, .14f, 0xffffff, .14f, 1);
    names(&c, m, x + C + 20, IB_IN, w - C - 20, C);
    for (int i = 0; i < 5 && m->stars >= 0; i++) star(&c, x + 40.f * (float)i - 1, 207, 28, i < m->stars);
    source(&c, x + 316, 196, x + w, m->color, m->color_name, m->usb, m->rate);
    box(&c, x, 260, w, 1, 0, 0xffffff, .09f, 0xffffff, .09f, 0);
    char added[24], bpm[16] = "", bpmd[8] = "", len[16] = "", year[12] = "";
    pretty_date(m->added, added, sizeof added);
    if (m->bpm >= 100 && m->bpm < 100000) { const unsigned q = (m->bpm + 5) / 10; snprintf(bpm, sizeof bpm, "%u", q / 10 % 10000), snprintf(bpmd, sizeof bpmd, ".%u", q % 10); }
    if (m->len_s > 0 && m->len_s < 360000) snprintf(len, sizeof len, "%02d:%02d", m->len_s / 60, m->len_s % 60);
    if (m->year > 0 && m->year < 10000) snprintf(year, sizeof year, "%d", m->year);
    if (bpm[0]) { const float P = IFONT[IV24].px; big(&c, x, at, 150, "BPM", bpm, IV24), text(&c, ID19, x + width(IV24, bpm, NULL, -.012f * P), line(at + 17, P + 8, P), bpmd, NULL, WHITE, -.012f * P, 0, 0); }
    if (m->key[0] && m->match) { /* it goes with the master, as in the list */
        const float kw = width(IV24, m->key, NULL, 0) + 18;
        text(&c, IB14, x + 158, line(at, 16, 14), "Key", NULL, GREY, 0, 0, 0), box(&c, x + 157, at + 18, kw, 31, RND_KEY, FINE(0x19d94f, 0x1bcb4c), 1, FINE(0x19d94f, 0x1bcb4c), 1, 0);
        text(&c, IV24, x + 166, line(at + 17, 32, 24), m->key, NULL, 0x03240d, 0, 0, 0);
    } else if (m->key[0]) big(&c, x + 158, at, 150, "Key", m->key, IV24);
    if (len[0]) big(&c, x + 316, at, 104, "Length", len, IV24);
    if (year[0]) big(&c, x + 426, at, 93, "Year", year, IV24);
    if (m->genre[0]) big(&c, x, at2, 300, "Genre", m->genre, IV24);
    if (added[0]) big(&c, x + 316, at2, w - 316, "Added", added, IV23);
    whole(&c, g);
    if (!g && m->no_wave) middle(&c, IV17, x, w, line(IB_WAVE_TOP, IB_WAVE_H, 17), "No waveform", 0x7e8999);
    row r[IB_ROWS];
    int more = 0;
    const int rows = memo(m, r, &more), from = m->page > 0 && 2 * m->page < rows ? 2 * m->page : 0, turns = m->page >= 0;
    if (!rows) return;
    note(&c, x, IB_NOTE_Y + 2, 20);
    for (int i = 0; i < 2 && from + i < rows; i++) { /* a long one goes two rows at a time; at rest its end is cut */
        const int cut = i == 1 && ((!turns && rows > 2) || (more && from + i == rows - 1));
        text(&c, IV17, x + 30, line((float)(IB_NOTE_Y + 21 * i), 22, 17), r[from + i].a, cut ? NULL : r[from + i].b, 0xffffff, 0, x + w, 0);
    }
}
float ib_corner(int x, int y) /* how much of the card covers this pixel of its picture */
{
    if ((x >= RND_CARD && x < IB_W - RND_CARD) || (y >= RND_CARD && y < IB_H - RND_CARD)) return 1;
    return cov(box_sd((float)x + .5f, (float)y + .5f, IB_W / 2.f, IB_H / 2.f, IB_W / 2.f, IB_H / 2.f, RND_CARD));
}
