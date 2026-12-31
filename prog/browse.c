/* SPDX-License-Identifier: GPL-3.0-only */
#include "browse.h"
#include "brvals.h"
#include "mttouch.h"
#include "round.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "browse_fonts.h"
#include "service_icons.h"

/* ---- the painter ---- */
typedef struct { uint32_t (*p)[BR_W]; int x0, y0, x1, y1; } cv; /* a picture and the part that may change; y counts from the window's top */
static uint32_t over(uint32_t d, uint32_t s, unsigned k) /* k 0..256 of s over d */
{
    const unsigned q = 256 - k;
    return ((((s & 0xff00ff) * k + (d & 0xff00ff) * q) >> 8) & 0xff00ff) | ((((s & 0xff00) * k + (d & 0xff00) * q) >> 8) & 0xff00);
}
static uint32_t mix(uint32_t a, uint32_t b, float t) { return over(a, b, (unsigned)(t * 256 + .5f)); }
static float luma(uint32_t c) { return (.299f * (float)(c >> 16 & 255) + .587f * (float)(c >> 8 & 255) + .114f * (float)(c & 255)) / 255.f; }
static cv clip(const cv *c, int x0, int y0, int x1, int y1)
{
    cv o = *c;
    if (x0 > o.x0) o.x0 = x0;
    if (y0 > o.y0) o.y0 = y0;
    if (x1 < o.x1) o.x1 = x1;
    if (y1 < o.y1) o.y1 = y1;
    return o;
}
static void rect(const cv *c, int x, int y, int w, int h, uint32_t k, float a)
{
    const cv r = clip(c, x, y, x + w, y + h);
    const unsigned q = (unsigned)(a * 256 + .5f);
    for (int j = r.y0; j < r.y1; j++) {
        uint32_t *d = c->p[j];
        if (q >= 256) for (int i = r.x0; i < r.x1; i++) d[i] = k;
        else for (int i = r.x0; i < r.x1; i++) d[i] = over(d[i], k, q);
    }
}
static float cov(float d) { return d <= -.5f ? 1 : d >= .5f ? 0 : .5f - d; }
/* how much of pixel i, j a rounded box covers, when that pixel is in one of its corners' squares */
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
        uint32_t *d = c->p[j];
        const int cor = j < y + R || j >= y + h - R;
        const float ev = edge <= 0 ? 1 : j < y + E || j >= y + h - E ? (edge >= 1 || j == y || j == y + h - 1 ? 1 : edge) : 0;
        const int in0 = cor ? x + R : edge > 0 && ev < 1 ? x + E : x, in1 = cor ? x + w - R : edge > 0 && ev < 1 ? x + w - E : x + w;
        for (int i = b.x0; i < b.x1; i++) {
            if (i >= in0 && i < in1) { /* the inside, all at once */
                const int e = in1 < b.x1 ? in1 : b.x1;
                const unsigned q = (unsigned)(a * ev * 256 + .5f);
                if (q >= 256) for (; i < e; i++) d[i] = k;
                else if (q) for (; i < e; i++) d[i] = over(d[i], k, q);
                i = e - 1;
                continue;
            }
            const float v = cor ? corner((float)i, (float)j, (float)x, (float)y, (float)w, (float)h, r, edge) : 1;
            if (v > 0) d[i] = over(d[i], k, (unsigned)(a * v * 256 + .5f));
        }
    }
}
static const bglyph *glyph_of(int f, unsigned cp)
{
    /* A pane's stock heading can be localized. H15 only has ASCII. */
    if (f == H15 && cp >= 128) f = W16;
    return ns_find(BGLYPH + BFONT[f].first, BFONT[f].n, cp, BFONT[f].px);
}
static const bglyph *letter(int f, const char **s)
{
    const unsigned c = next_cp(s);
    const bglyph *g = glyph_of(f, c < 32 ? ' ' : c);
    return g ? g : ns_standin(c, BFONT[f].px);
}
static float width(int f, const char *s, float ls)
{
    float w = 0;
    while (*s) w += ns_advance(letter(f, &s), ls);
    return w;
}
static void mask(const cv *c, int x, int y, int w, int h, const unsigned char *b, uint32_t k, unsigned a)
{
    const cv r = clip(c, x, y, x + w, y + h);
    for (int j = r.y0; j < r.y1; j++) {
        const unsigned char *q = b + (j - y) * w;
        uint32_t *d = c->p[j];
        for (int i = r.x0; i < r.x1; i++) if (q[i-x]) d[i] = q[i-x] == 255 && a == 256 ? k : over(d[i], k, (q[i-x] * a * 257u) >> 16);
    }
}
/* al -1 from x, 0 round it, 1 up to it; base: the letters' line; right > 0: nothing begins past it (cut there, with three dots) */
static float text(const cv *c, int f, float x, float base, const char *s, uint32_t k, int al, float ls, float right)
{
    if (al == 0) x -= width(f, s, ls) / 2;
    if (al > 0) x -= width(f, s, ls);
    const bglyph *dot = glyph_of(f, '.');
    const float dots = 3 * (dot->adv + ls);
    const int cut = right > 0 && x + width(f, s, ls) > right + .5f, by = (int)floorf(base + .5f);
    while (*s) {
        const bglyph *g = letter(f, &s);
        if (!g->adv) continue;
        if (cut && x + g->adv + dots > right) {
            for (int i = 0; i < 3; i++) mask(c, (int)floorf(x + dot->dx + .5f), by + (int)dot->dy, dot->w, dot->h, BBITS + dot->off, k, 256), x += dot->adv + ls;
            return x;
        }
        if (g->w && x < (float)c->x1) mask(c, (int)floorf(x + g->dx + .5f), by + (int)g->dy, g->w, g->h, glyph_bits(g, BBITS), k, 256);
        x += g->adv + ls;
    }
    return x;
}
static float line(float y, float L, float px) { return y + L / 2 + .3639f * px; } /* the letters' line of a text px high in a line L high whose top is y (Inter) */
static void icon(const cv *c, int i, int x, int y, uint32_t k) { mask(c, x, y, BICON[i].s, BICON[i].s, BBITS + BICON[i].off, k, 256); }
/* dir 0: point down, 1: up */
static void tri(const cv *c, float cx, float cy, float hw, float hh, int up, uint32_t k)
{
    const cv r = clip(c, (int)floorf(cx - hw), (int)floorf(cy - hh), (int)ceilf(cx + hw), (int)ceilf(cy + hh));
    for (int j = r.y0; j < r.y1; j++) for (int i = r.x0; i < r.x1; i++) {
        int n = 0;
        for (int q = 0; q < 16; q++) {
            const float x = ((float)i + ((float)(q % 4) + .5f) / 4 - cx) / hw, y = ((float)j + ((float)(q / 4) + .5f) / 4 - cy) / hh, t = ((up ? -y : y) + 1) / 2;
            n += t >= 0 && t <= 1 && fabsf(x) <= 1 - t;
        }
        if (n) c->p[j][i] = over(c->p[j][i], k, (unsigned)n * 16);
    }
}

/* ---- colours (the design's) ---- */
#define OUT 0x050608
#define INK 0xf4f6f9
#define DIM 0xa3abb8
#define HEADC 0xb4bcc9
static const uint32_t DOT[9] = { 0, 0xff6fe0, 0xff3b30, 0xff9a2b, 0xffe14a, 0x3fdc55, 0x4cc8ff, 0x2f74ff, 0xa24dff }; /* rekordbox's eight, in its order */
static const uint32_t LOW = 0x1767ff, MID = 0xffad24, HIGH = 0xffffff, LOWD = 0x123a80, MIDD = 0x7d5a22, HIGHD = 0x7b8088;
static uint32_t ink_on(uint32_t c) { return luma(c) > .36f ? 0x0b0d10 : 0xffffff; }

/* a card's ground and border */
static void card(const cv *c, int x, int y, int w, int h, float r, int quiet) { box(c, x, y, w, h, r, quiet ? 0x13151a : 0x17191e, 1, quiet ? 0x0c0e11 : 0x0e1014, 1, 0); }
static void rim(const cv *c, int x, int y, int w, int h, float r) { box(c, x, y, w, h, r, 0xffffff, FINE(.16f, .12f), 0xffffff, FINE(.16f, .12f), 1); }
/* what was drawn over a card's bottom corners goes again: outside them the ground, on them the border */
static void corners(const cv *c, uint32_t bg[BR_H][BR_W], int x, int y, int w, int h, int r)
{
    for (int s = 0; s < 2; s++) {
        const cv q = clip(c, s ? x + w - r : x, y + h - r, s ? x + w : x + r, y + h);
        for (int j = q.y0; j < q.y1; j++) for (int i = q.x0; i < q.x1; i++) {
            const float v = corner((float)i, (float)j, (float)x, (float)y, (float)w, (float)h, (float)r, 0);
            if (v < 1) c->p[j][i] = over(c->p[j][i], bg[j][i], (unsigned)((1 - v) * 256 + .5f));
        }
    }
}
/* the corners of a box drawn full of something: outside its round the ground again, whose colour runs from c0 at y0 to c1 at y1 (or bg) */
static void round_off(const cv *c, int x, int y, int w, int h, int r, uint32_t bg[BR_H][BR_W], uint32_t c0, int y0, uint32_t c1, int y1)
{
    for (int q = 0; q < 4; q++) {
        const int X = q & 1 ? x + w - r : x, Y0 = q & 2 ? y + h - r : y;
        const cv z = clip(c, X, Y0, X + r, Y0 + r);
        for (int j = z.y0; j < z.y1; j++) for (int i = z.x0; i < z.x1; i++) {
            const float a = corner((float)i, (float)j, (float)x, (float)y, (float)w, (float)h, (float)r, 0);
            if (a < 1) c->p[j][i] = over(c->p[j][i], bg ? bg[j][i] : mix(c0, c1, (float)(j - y0) / (float)(y1 - y0)), (unsigned)((1 - a) * 256));
        }
    }
}
static void raised(const cv *c, int x, int y, int w, int h, float r) /* a glass button */
{
    box(c, x, y, w, h, r, FINE(0x3a3e46, 0x2f333b), 1, FINE(0x282b31, 0x272a31), 1, 0), box(c, x, y, w, h, r, 0xffffff, FINE(.30f, .16f), 0xffffff, .09f, 1);
}
static void button(const cv *c, int x, int y, int w, int h) { box(c, x, y, w, h, RND_KEY, FINE(0x2a303a, 0x272c35), 1, FINE(0x1f242c, 0x20252d), 1, 0), box(c, x, y, w, h, RND_KEY, 0xffffff, FINE(.20f, .12f), 0xffffff, FINE(.09f, .08f), 1); }
static void solid(const cv *c, int x, int y, int w, int h, float r) { box(c, x, y, w, h, r, FINE(0x1f6edf, 0x1d67d3), 1, FINE(0x1557c0, 0x185bc4), 1, 0); box(c, x, y, w, h, r, 0xa0cdff, FINE(.55f, .28f), 0xa0cdff, FINE(.30f, .18f), 1); }
/* columns h (0..255 of the cell's stock height) as a wave W x H at x, y; scale: px for 255; P: what lies left of it is over */
static void wave(const cv *c, int x, int y, int W, int H, const uint8_t (*h)[3], const nt_raster *rgb, int n, float scale, int P)
{
    const cv r = clip(c, x, y, x + W, y + H);
    if (rgb) {
        nt_paint_row((nt_canvas){ &c->p[0][0], BR_W, r.x0, r.y0, r.x1, r.y1 }, x, y+H, W, H, P, rgb);
        return;
    }
    int t[BR_W][3]; /* where each band begins, in 1/256 px */
    if (r.x1 <= r.x0) return;
    const uint32_t K[2][3] = { { nt_dim(LOW), nt_dim(MID), nt_dim(HIGH) }, { nt_dim(LOWD), nt_dim(MIDD), nt_dim(HIGHD) } };
    for (int i = r.x0; i < r.x1; i++) {
        int a = (int)((int64_t)(2 * (i - x) + 1) * n / (2 * W)), b = a;
        float f = 0;
        if (W > 2 * n) { const float at = (float)(i - x) * (float)(n - 1) / (float)(W - 1); a = (int)at, b = a + 1 < n ? a + 1 : a, f = at - (float)a; } /* stretched: from column to column */
        for (int k = 0; k < 3; k++) { const int v = (int)(((float)h[a][k] * (1 - f) + (float)h[b][k] * f) * scale * 256); t[i][k] = (y + H) * 256 - (v > H * 256 ? H * 256 : v); }
    }
    for (int j = r.y0; j < r.y1; j++) {
        uint32_t *d = c->p[j];
        const int e = (j + 1) * 256;
        for (int i = r.x0; i < r.x1; i++) {
            const int *q = t[i];
            if (e <= q[2]) continue;
            const int old = i < x + P;
            if (e - 256 >= q[0]) { d[i] = K[old][0]; continue; }
            d[i] = over(d[i], K[old][2], e - q[2] >= 256 ? 256u : (unsigned)(e - q[2]));
            if (e > q[1]) d[i] = over(d[i], K[old][1], e - q[1] >= 256 ? 256u : (unsigned)(e - q[1]));
            if (e > q[0]) d[i] = over(d[i], K[old][0], (unsigned)(e - q[0]));
        }
    }
}
static void playhead(const cv *c, int x, int y, int h) { rect(c, x - 3, y - 1, 6, h + 2, 0x000000, .85f), rect(c, x - 1, y, 3, h, 0xffffff, 1); }
static void letter_box(const cv *c, char l, float x, int y, int s, uint32_t k, int open)
{
    const char t[2] = { l, 0 };
    const int X = (int)floorf(x - (float)s / 2 + .5f), f = s > 17 ? Q15 : X12;
    const float r = ns_look ? RND_TAG : (float)s * .29f;
    if (open) box(c, X, y, s, s, r, 0x0c0e12, 1, 0x0c0e12, 1, 0), box(c, X, y, s, s, r, k, 1, k, 1, 1.5f);
    else box(c, X, y, s, s, r, k, 1, k, 1, 0);
    text(c, f, (float)X + (float)s / 2, line((float)y, (float)s, (float)BFONT[f].px), t, open ? mix(k, 0xffffff, .2f) : ink_on(k), 0, 0, 0);
}
static void number(const cv *c, int n, int x, int y, int s, int f, float r)
{
    char t[4];
    snprintf(t, sizeof t, "%d", n % 10);
    box(c, x, y, s, s, r, FINE(0x4a9dff, 0x3f93fa), 1, FINE(0x2079f0, 0x2a80f1), 1, 0);
    if (!ns_look) rect(c, x + (int)r, y, s - 2 * (int)r, 1, 0xffffff, .4f);
    text(c, f, (float)x + (float)s / 2, line((float)y, (float)s, (float)BFONT[f].px), t, 0x04101f, 0, 0, 0);
}
static void key_cell(const cv *c, int f, int kb, const char *key, int match, int x, int y, int w, uint32_t k)
{
    if (!key[0]) return;
    if (match) box(c, x + FINE(0, 2), y + FINE(0, 2), w - FINE(0, 4), FINE(32, 28), FINE(RND_KEY, RND_TAG), FINE(0x19d94f, 0x1bcb4c), 1, FINE(0x19d94f, 0x1bcb4c), 1, 0);
    text(c, match ? kb : f, (float)x + (float)w / 2, line((float)y, 32, (float)BFONT[f].px), key, match ? 0x03240d : k, 0, 0, 0);
}
/* "126.0": the tenths smaller, up to x */
static void bpm_cell(const cv *c, int big, int small, const char *s, float right, float base, uint32_t k)
{
    char a[12];
    snprintf(a, sizeof a, "%s", s);
    char *p = strchr(a, '.');
    if (p) text(c, small, right, base, s + (p - a), k, 1, -.36f, 0), right -= width(small, s + (p - a), -.36f), *p = 0;
    text(c, big, right, base, a, k, 1, -.46f, 0);
}

int br_key_goes(int a, int b)
{
    if (a < 1 || b < 1 || a > 24 || b > 24) return 0;
    if (a == b) return 1;
    const int na = (a - 1) / 2, nb = (b - 1) / 2, d = (na - nb + 12) % 12;
    return (a & 1) == (b & 1) ? (d == 1 || d == 11 ? 2 : 0) : d == 0 ? 2 : 0;
}

/* ---- the places ---- */
#define Y(v) ((v) - BR_Y) /* a line of the screen in the picture */
enum { LIST_Y = Y(71), LIST_H = 631, ROW_Y = Y(BR_ROWS_Y), ROWS_H = BR_ROWSH, PAGES = 13 };
static int RH = BR_ROWH, FT; /* a row's height and the letters' size (br_model.font) of this drawing */
#define PAGE (ROWS_H / RH) /* 11 rows, or 13 */
static const struct { uint8_t t, s, n, b, d, k, kb; int px, spx, npx, bpx, kpx; } SZ[3] = { { T24, T19, N20, B23, B18, K21, K21B, 24, 19, 20, 23, 21 }, { T21, T19, N18, B20, B16, K19, K19B, 21, 19, 18, 20, 19 }, { T28, T22, N23, B27, B21, K23, K23B, 28, 22, 23, 27, 23 } };
enum { STRIP_Y = Y(707), STRIP_H = 88 };
typedef struct { const br_model *m; const br_look (*look)[BR_ROWS]; const br_deck *d; const br_big *big; uint32_t (*bg)[BR_W];
                 int cx, cw;       /* the list's card (the left pane's) */
                 int cue_i, cue_y, cue_h; /* the finger preview: its row's number (-1 none), the wave's place in the picture */
                 int roll;         /* px the chosen name of the open list has rolled */
                 int cue_0, cue_1; /* ... with its row: from, to */
                 int ib, end;      /* INFO lies over the list (br_ib): 1 it moves, 2 in its place; where the list's parts end then, else 0 */
} view;

/* ---- the left side ---- */
/* EP147 root IDs, not list kinds or command IDs. Keep the order supplied
 * by the deck. A missing image in the stock strip still gets a word. */
typedef struct { const char *name, *second; int icon; const uint8_t *shape; } category;
#define ITEM(word, ic) { .name = word, .icon = ic }
static const category MENU[] = {
    [0x01] = ITEM("Genre", BI_LIST25), [0x02] = ITEM("Artist", BI_ARTIST25),
    [0x03] = ITEM("Album", BI_ALBUM25), [0x04] = ITEM("Track", BI_TRACK25),
    [0x05] = ITEM("Playlist", BI_LIST25), [0x06] = ITEM("BPM", BI_BPM25),
    [0x07] = ITEM("Rating", BI_STAR25), [0x08] = ITEM("Year", BI_DATE25),
    [0x09] = ITEM("Remixer", BI_ARTIST25), [0x0a] = ITEM("Label", BI_LIST25),
    [0x0b] = ITEM("Original", BI_ARTIST25), [0x0c] = ITEM("Key", BI_KEY25),
    [0x0f] = ITEM("Color", BI_COLOR25), [0x11] = ITEM("Folder", BI_FOLDER25),
    [0x12] = ITEM("Search", BI_SEARCH25), [0x13] = ITEM("Time", BI_HISTORY25),
    [0x14] = ITEM("Bitrate", BI_LIST25), [0x15] = ITEM("File Name", BI_LIST25),
    [0x16] = ITEM("History", BI_HISTORY25), [0x17] = ITEM("Bank List", BI_LIST25),
    [0x18] = ITEM("Key", BI_KEY25), [0x19] = ITEM("My Tag", BI_LIST25),
    [0x1a] = ITEM("Matching", BI_MATCH25), [0x1b] = ITEM("Date", BI_DATE25),
    [0x1e] = ITEM("CDDA", BI_LIST25), [0x28] = ITEM("Tag List", BI_TAG25),
    [0x32] = { "Drag", "& Drop", BI_LIST25, NULL },
    [0x33] = { "DJM Live", "Sampler", BI_LIST25, NULL },
    [0x34] = ITEM("REC", BI_LIST25),
    [0x3c] = { .name = "Top100", .shape = CHART25 },
    [0x3d] = ITEM("Genre", BI_ALBUM25), [0x3e] = ITEM("My Playlist", BI_LIST25),
    [0x3f] = { "Curated", "Playlist", BI_STAR25, NULL },
    [0x40] = { .name = "My", .second = "Collection", .shape = SHELF25 },
    [0x41] = ITEM("Genres", BI_ALBUM25),
    [0x42] = { .name = "Moods", .shape = MOOD25 },
    [0x43] = { .name = "Home", .shape = HOME25 },
    [0x44] = ITEM("Genres", BI_ALBUM25),
    [0x45] = { .name = "Charts", .shape = CHART25 },
    [0x46] = { .name = "Library", .shape = SHELF25 },
    [0x47] = { .name = "Made to DJ", .shape = MIXER25 },
    [0x48] = { .name = "Your", .second = "Library", .shape = SHELF25 }
};
static const category *menu_item(unsigned id)
{
    static const category other = ITEM("Other", BI_LIST25);
    return id < sizeof MENU / sizeof MENU[0] && MENU[id].name ? &MENU[id] : &other;
}
#undef ITEM
static void cell(const cv *c, int x, int y, int w, int h, int ic, const char *name, uint32_t ik, uint32_t k, int f)
{
    const int s = BICON[ic].s, top = y + (h - s - 6 - 16) / 2;
    icon(c, ic, x + (w - s) / 2, top, ik);
    text(c, f, (float)x + (float)w / 2, line((float)(top + s + 6), 16, 14), name, k, 0, -.14f, 0);
}
static void menu_word(const cv *c, int y, const char *word, uint32_t k, int f)
{
    float ls = -.14f, w = width(f, word, ls);
    if (w > 72) ls -= (w - 72) / (float)strlen(word); /* ASCII captions */
    text(c, f, 50, line((float)y, 16, 14), word, k, 0, ls, 0);
}
static void lit(const cv *c, int x, int y, int w, int h) { box(c, x, y, w, h, RND_KEY, 0x4a9fff, FINE(.34f, .30f), 0x286edc, FINE(.24f, .26f), 0), box(c, x, y, w, h, RND_KEY, 0xbedcff, FINE(.55f, .30f), 0x6eafff, FINE(.40f, .30f), 1); }
static void left(const cv *c, const view *v)
{
    const br_model *m = v->m;
    if (m->menu_n < 0) return;
    if (!m->menu_n) { /* PLAYLIST, four banks that keep a list each, and the bin. A bank with no list keeps the open one when it is touched; the bin puts a cross on the others */
        const br_bank *b = &m->bank;
        if (b->on) {
            if (b->list) lit(c, 11, Y(74), 84, 64);
            cell(c, 11, Y(74), 84, 64, BI_LIST25, "Playlist", b->list ? 0x7dbcff : 0xc3cad5, b->list ? 0xffffff : 0xc3cad5, b->list ? U14B : U14);
        }
        text(c, U14, 53, line((float)Y(154), 20, 14), "Bank", DIM, 0, 0, 0);
        for (int i = 0; i < 4; i++) {
            char n[8];
            const int y = Y(183 + 90 * i), open = b->b[i] == 2, none = b->b[i] == 1;
            snprintf(n, sizeof n, "Bank %d", i + 1);
            if (open) lit(c, 12, y, 82, 70);
            else if (none) box(c, 12, y, 82, 70, RND_KEY, 0xffffff, .028f, 0xffffff, .028f, 0), box(c, 12, y, 82, 70, RND_KEY, 0xffffff, .09f, 0xffffff, .09f, 1);
            else button(c, 12, y, 82, 70);
            cell(c, 12, y, 82, 70, BI_BANK25, n, open ? 0x7dbcff : none ? 0x5f6773 : 0xffffff, none ? 0x6d7583 : 0xffffff, open ? U14B : U14);
            if (b->x >> i & 1) { /* this one goes when it is touched */
                box(c, 68, y - 3, 28, 28, 14, 0xff453a, 1, 0xd92f26, 1, 0), box(c, 68, y - 3, 28, 28, 14, 0x0e1014, 1, 0x0e1014, 1, 2);
                for (int k = 0; k < 10; k++) rect(c, 77 + k, y + 6 + k, 2, 1, 0xffffff, 1), rect(c, 86 - k, y + 6 + k, 2, 1, 0xffffff, 1);
            }
        }
        if (b->bin) box(c, 22, Y(566), 62, 60, RND_KEY, 0xffffff, .028f, 0xffffff, .028f, 0), box(c, 22, Y(566), 62, 60, RND_KEY, 0xffffff, .09f, 0xffffff, .09f, 1);
        else button(c, 22, Y(566), 62, 60);
        icon(c, BI_BIN27, 40, Y(583), b->bin ? 0x5f6773 : 0xffffff);
        return;
    }
    const cv r = clip(c, 7, Y(71), 99, Y(699));
    for (int i = m->menu_top / 70; i < m->menu_n; i++) {
        const int y = Y(74) + i * 70 - m->menu_top;
        if (y > Y(700)) break;
        const category *item = menu_item(m->menu[i]);
        const int on = i == m->menu_sel, full = on && !m->entered;
        if (full) solid(&r, 10, y, 80, 62, RND_KEY);
        else if (on) lit(&r, 10, y, 80, 62);
        const uint32_t ik = full ? 0xffffff : on ? 0x7dbcff : 0xc3cad5, k = on ? 0xffffff : 0xc3cad5;
        const int f = on ? U14B : U14;
        if (m->menu[i] < 0x3c && !item->second) {
            cell(&r, 10, y, 80, 62, item->icon, item->name, ik, k, f);
            continue;
        }
        const int top = y + (item->second ? 2 : 7);
        if (item->shape) mask(&r, 38, top, 25, 25, item->shape, ik, 256);
        else icon(&r, item->icon, 38, top, ik);
        menu_word(&r, y + (item->second ? 29 : 38), item->name, k, f);
        if (item->second) menu_word(&r, y + 44, item->second, k, f);
    }
    if (m->menu_n > 9) {
        const int all = m->menu_n * 70, H = 602;
        box(c, 93, Y(84), 4, H, 2, 0xffffff, .08f, 0xffffff, .08f, 0);
        box(c, 93, Y(84) + H * m->menu_top / all, 4, H * 630 / all, 2, 0xffffff, .42f, 0xffffff, .42f, 0);
    }
}

/* ---- the list's rows ---- */
static int col_x(const br_model *m, int id, int *w)
{
    int x = m->x0;
    for (int i = 0; i < m->ncol; i++) { if (m->col[i].id == id) { if (w) *w = m->col[i].w; return x; } x += m->col[i].w; }
    if (w) *w = 0;
    return -1;
}
static const char *col_name(const br_model *m, int id) { for (int i = 0; i < m->ncol; i++) if (m->col[i].id == id) return m->col[i].name; return ""; }
static int is_color(const br_model *m) { return !strcmp(col_name(m, BC_ART), "Color"); }
/* the field a column of the full-width list shows in place of its own, 0 none */
static int col_field(const br_model *m, int id) { for (int i = 0; i < m->ncol; i++) if (m->col[i].id == id) return m->field[i]; return 0; }
#define SEL0 FINE(0x1f6edf, 0x1d67d3)
#define SEL1 FINE(0x1557c0, 0x185bc4)
/* the knob is in the left menu, or on the buttons of Select Deck To Load: the row is only marked */
static int only_marked(const br_model *m) { return (!m->entered && m->menu_n > 0) || m->win.kind == BW_LOAD; }
/* the selected row's bar and its shadow; y: the row's top in the picture */
static void bar(const cv *c, int x, int y, int w, int idle)
{
    if (idle) { box(c, x, y, w, RH, RND_KEY, FINE(0x3b424f, 0x373d49), 1, FINE(0x2f3540, 0x30363f), 1, 0); box(c, x, y, w, RH, RND_KEY, 0xffffff, FINE(.28f, .14f), 0xffffff, FINE(.14f, .09f), 1); return; }
    box(c, x, y, w, RH, RND_KEY, SEL0, 1, SEL1, 1, 0);
    box(c, x, y, w, RH, RND_KEY, 0xb4d8ff, FINE(.60f, .28f), 0xa0cdff, FINE(.42f, .20f), 1);
}
static void shadow(const cv *c, int x, int w, int bar_y) /* of a bar at bar_y, on the rows beside it */
{
    static uint8_t a[2][21]; /* below, above: 0..20 px away */
    if (!a[0][0]) for (int i = 0; i <= 20; i++) for (int k = 0; k < 2; k++) a[k][i] = (uint8_t)(256 * .5f * .5f * erfcf(((float)i + .5f + (k ? 4 : -4)) / (8 * 1.4142f)) + .5f);
    for (int i = 0; i <= 20; i++) rect(c, x + 6, bar_y + RH + i, w - 12, 1, 0, (float)a[0][i] / 256), rect(c, x + 6, bar_y - 1 - i, w - 12, 1, 0, (float)a[1][i] / 256);
}
static void h_mark(const cv *c, int x, int y, uint32_t k) /* the track has hot cues */
{
    box(c, x, y, 18, 18, 5, k, 1, k, 1, 1.5f), text(c, X12, (float)x + 9, line((float)y, 18, 12), "H", k, 0, 0, 0);
}
static uint32_t row_ink(const br_row *r, int s) { return r->loaded ? (s ? 0xd3ffe1 : 0x62f090) : r->played ? (s ? 0xd3ffe1 : 0x35b35f) : s ? 0xffffff : INK; }
static void mark(const cv *c, const br_row *r, int x, int y, int s, uint32_t sub) /* what stands before a track's name; r->icon: browse_map.h */
{
    const int t = (RH - 24) / 2, ic = r->icon, hot = ic == 6 || ic == 7 || ic == 10 || ic == 11, tag = ic == 5 || ic == 7 || ic == 9 || ic == 11, note = ic >= 8 && ic <= 11;
    const uint32_t k = r->loaded ? row_ink(r, s) : sub;
    if (r->loaded && r->deck >= 0) {
        number(c, r->deck + 1, x - 3, y + t, 24, N17, RND_TAG);
        if (s) box(c, x - 4, y + t - 1, 26, 26, RND_TAG + 1, 0xffffff, .75f, 0xffffff, .75f, 1.5f);
        return;
    }
    if (tag) { /* it is in the Tag List: the stock's check, and a small H */
        icon(c, BI_CHECK24, x - 1, y + t + 1, s ? 0xffffff : 0xff5a4d);
        if (hot) text(c, X12, (float)x + 1, (float)(y + t + 7), "H", k, 0, 0, 0);
    } else if (hot || r->loaded) h_mark(c, x, y + (RH - 18) / 2, k);
    else icon(c, BI_NOTE24, x - 3, y + t, k);
    if (note) text(c, X12, (float)x + 23, (float)(y + t + 25), "C", k, 0, 0, 0);
}
static void cover(const cv *c, const uint32_t *a, int x, int y)
{
    const int S = RH - 8;
    const cv r = clip(c, x, y, x + S, y + S);
    for (int j = r.y0; j < r.y1; j++) for (int i = r.x0; i < r.x1; i++) {
        const int u = i - x, w = j - y, cor = (u < RND_TAG || u >= S - RND_TAG) && (w < RND_TAG || w >= S - RND_TAG);
        const float k = cor ? corner((float)i, (float)j, (float)x, (float)y, (float)S, (float)S, RND_TAG, 0) : 1;
        uint32_t p = a[w * BR_ART + u];
        if (S != BR_ART) { /* smaller: the middle of the four that lie nearest */
            const int u0 = u * BR_ART / S, w0 = w * BR_ART / S, u1 = u0 + 1 < BR_ART ? u0 + 1 : u0, w1 = w0 + 1 < BR_ART ? w0 + 1 : w0;
            const uint32_t q[4] = { a[w0 * BR_ART + u0], a[w0 * BR_ART + u1], a[w1 * BR_ART + u0], a[w1 * BR_ART + u1] };
            uint32_t rb = 0, g = 0;
            for (int n = 0; n < 4; n++) rb += (q[n] & 0xff00ff) >> 2 & 0x3f003f, g += q[n] >> 8 & 255;
            p = rb | (g >> 2) << 8;
        }
        c->p[j][i] = k >= 1 ? p : over(c->p[j][i], p, (unsigned)(k * 256));
    }
}
static void art_cell(const cv *c, const br_look *l, int x, int y)
{
    if (l && l->art_n) { cover(c, l->art, x, y); return; }
    box(c, x, y, RH - 8, RH - 8, RND_TAG, 0x1d2129, 1, 0x1d2129, 1, 0), icon(c, BI_NOTE24, x + (RH - 32) / 2, y + (RH - 32) / 2, 0x5a616d);
}
/* a name. One that has no room and is the chosen one rolls: roll px to the left, and it comes in again from the right (br_paint) */
enum { ROLL_GAP = 60 };
static void name(const cv *c, int f, float x, float base, const char *s, uint32_t k, float right, int roll)
{
    if (!roll) { text(c, f, x, base, s, k, -1, -.36f, right); return; }
    const cv in = clip(c, (int)x, 0, (int)right, BR_H);
    if (in.x1 <= in.x0) return;
    text(&in, f, x - (float)roll, base, s, k, -1, -.36f, 0), text(&in, f, x - (float)roll + ceilf(width(f, s, -.36f)) + ROLL_GAP, base, s, k, -1, -.36f, 0);
}
/* a text of the second column's kind in a column w wide at x: a color's dot, then the words, cut at the column's end */
static void words(const cv *c, int x, int w, int y, int dot, const char *s, uint32_t k)
{
    float at = (float)x + 10;
    if (dot) box(c, x + 10, y + RH / 2 - 9, 18, 18, 9, DOT[dot], 1, DOT[dot], 1, 0), at += 26;
    text(c, SZ[FT].s, at, line((float)y, (float)RH, (float)SZ[FT].spx), s, k, -1, -.1f, (float)(x + w - 12));
}
/* Use the small tabular face only where the normal digits and inset cannot fit. */
static void numeric_cell(const cv *c, int x, int w, int y, const char *s, int bpm, uint32_t ink)
{
    const cv in = clip(c, x, 0, x + w, BR_H);
    int f = bpm ? SZ[FT].b : SZ[FT].n;
    float need = width(f, s, bpm ? -.46f : 0);
    const char *tail = bpm ? strchr(s, '.') : NULL;
    if (tail) need += width(SZ[FT].d, tail, -.36f) - width(f, tail, -.46f);
    if (need + 12 > (float)w) {
        float ls = -.5f;
        if (width(S12, s, ls) > (float)w - 2) s = "-";
        text(&in, S12, (float)x + (float)w / 2, line((float)y, (float)RH, 12), s, ink, 0, ls, 0);
    } else if (bpm) bpm_cell(&in, f, SZ[FT].d, s, (float)(x + w - 10), line((float)y, (float)RH, (float)SZ[FT].bpx), ink);
    else text(&in, f, (float)x + 10, line((float)y, (float)RH, (float)SZ[FT].npx), s, ink, -1, 0, 0);
}
/* Half-size masks from the same filled and empty stars as Track Filter.
 * Very narrow cells keep the numeric n/5. */
static void live_cell(const cv *c, int x, int w, int y, const char *s, int field, uint32_t ink)
{
    if (field!=BF_RATING || w<89 || s[0]<'0' || s[0]>'5' || strcmp(s+1,"/5")) {
        numeric_cell(c,x,w,y,s,0,ink);
        return;
    }
    for (int i=0;i<5;i++) {
        const unsigned char *src=BBITS+BICON[i<s[0]-'0' ? BI_STARF34 : BI_STAR34].off;
        unsigned char small[17*17];
        for (int j=0;j<17*17;j++) {
            const unsigned char *p=src+68*(j/17)+2*(j%17);
            small[j]=(p[0]+p[1]+p[34]+p[35]+2)/4;
        }
        mask(c,x+(w>=105?10:2)+17*i,y+(RH-17)/2,17,17,small,ink,256);
    }
}
static int live_number(int field) { return field == BF_RATING || field == BF_COUNT; }
/* column id of row k shows a field: it is drawn, inside the column, and 1 */
static int field_cell(const cv *c, const br_model *m, int k, int id, int skip, int y, uint32_t ink)
{
    int w, x;
    const int at = br_fslot(id);
    if (at < 0 || !col_field(m, id) || (x = col_x(m, id, &w)) < 0) return 0;
    const cv in = clip(c, x, 0, x + w - 2, BR_H);
    if (live_number(col_field(m,id))) live_cell(c, x + skip, w - skip, y, m->val[k][at], col_field(m,id), ink);
    else if (in.x1 > in.x0) words(&in, x + skip, w - skip, y, m->vdot[k][at] <= 8 ? m->vdot[k][at] : 0, m->val[k][at], ink);
    return 1;
}
static void badge(const cv *c, const uint32_t *mark, int x, int y)
{
    const cv b = clip(c, x, y-9, x+18, y+9);
    for (int j = b.y0; j < b.y1; j++) for (int i = b.x0; i < b.x1; i++) {
        const uint32_t px = cd_mark_pixel(mark, 18, i-x, j-y+9);
        const float a = corner(i, j, x, y-9, 18, 18, 4, 0);
        c->p[j][i] = over(c->p[j][i], px, (unsigned)(a * 256 + .5f));
    }
}
typedef struct {
    int x, y, w, fill, limit; /* top left of the line, title's new right edge (0 unchanged) */
    const uint32_t *mark;
} download;
static download download_at(const br_screen *s, const br_model *m, int p, int i, int y)
{
    const br_list *l = &m->l[p];
    const int k = i - l->first;
    download d = { 0 };
    if (!l->tracks || i >= l->total || k < 0 || k >= l->n) return d;
    const br_row *r = &l->row[k];
    const int service = cd_service((m->media >> 32) & 31);
    if (!service || !r->held || !r->downloading || !(r->fraction >= 0 && r->fraction < 1)) return d;
    d.y = y + RH / 2 - 3;
    int w, x = col_x(m, BC_PREVIEW, &w), gap = 0;
    if (m->view == BV_LIST && x >= 0 && !col_field(m, BC_PREVIEW)) {
        /* The small wave's cell. Stock fills 150 px at 1f6f204. */
        const int edge = m->x0 ? 4 : 12;
        x += edge, w -= edge;
        gap = w >= 190 ? 27 : 0;
        d.w = w >= 162 ? 150 : w - 12;
        if (d.w <= 0) return (download){ 0 };
        d.x = x + (w - d.w + gap) / 2;
    } else {
        /* No Preview: the end of the title, leaving the other fields intact. */
        if (m->view == BV_PANES) x = p ? 721 : 104, w = p ? 547 : 612;
        else if ((x = col_x(m, BC_TITLE, &w)) < 0) return d;
        if (w < 270 || col_field(m, BC_TITLE)) {
            d.w = w > 150 ? 126 : w - 24;
            if (d.w <= 0) return (download){ 0 };
            d.x = x + (w - d.w) / 2, d.y = y + RH - 8;
        } else {
            d.w = 126, d.x = x + w - 18 - d.w;
            gap = 27, d.limit = d.x - gap - 10;
        }
    }
#if BR_SOURCE
    const int slot = service - CD_APPLE;
    if (gap && (s->marks.mask >> slot & 1)) d.mark = s->marks.px[slot];
#else
    (void)s;
#endif
    d.fill = (int)lroundf(r->fraction * (float)d.w);
    return d;
}
static void download_line(const cv *c, const download *d)
{
    if (d->mark) badge(c, d->mark, d->x - 27, d->y + 3);
    box(c, d->x, d->y, d->w, 6, 3, 0x354352, 1, 0x354352, 1, 0);
    if (d->fill) box(c, d->x, d->y, d->fill, 6, 3, 0x6ab5ff, 1, 0x409aff, 1, 0);
}
#if BR_STEM_MARKS
/* Both choices leave the title and its scrolling clip untouched. */
static void stem_tiles(const cv *c, const br_model *m, int p, int y, int end, unsigned bits)
{
    static const uint32_t colour[]={0x22e022,0xff3030,0xff33cc,0x4060ff};
    int x=end-9, top=y+(br_rowh(m)-23)/2, horizontal=0;
#if BR_STEM_MARKS == 2
    int title=m->view==BV_PANES ? -1 : col_x(m,BC_TITLE,NULL);
    if (m->view==BV_PANES || title>=0) {
        horizontal=1;
        x=title>=0 ? title+8 : (p ? 730 : 113)+(m->l[p].tracks ? 54 : 0);
        top=y+br_rowh(m)-7;
    }
#else
    (void)p;
#endif
    rect(c,x-1,top-1,horizontal?25:7,horizontal?5:25,0x101214,.8f);
    for (int j=0;j<4;j++) {
        uint32_t ink=bits&32 ? 0xffffff : colour[j];
        rect(c,x+(horizontal?6*j:0),top+(horizontal?0:6*j),5,horizontal?3:5,
             ink,bits&(1u<<j) ? 1.f : .32f);
    }
}
#endif
static void track_row(const cv *c, const view *v, int i, int y, const download *dl) /* row number i of the full-width list */
{
    const br_model *m = v->m;
    const br_list *l = &m->l[0];
    const int sel = i == l->sel, k = i - l->first, x0 = v->cx, wide = (i == v->cue_i ? 1266 : 1257) - x0 - 2, edge = m->x0 ? 0 : 8;
    const int idle = only_marked(m);
    if (l->sel >= 0 && abs(i - l->sel) == 1 && !idle) shadow(c, x0 + 2, 1255 - x0, y + (l->sel - i) * RH);
    const int cx2 = col_x(m, BC_ART, NULL), first = col_x(m, BC_PREVIEW, NULL) >= 0 ? col_x(m, BC_PREVIEW, NULL) + 240 : x0 + 16;
    if (i && !sel && i != l->sel + 1) rect(c, first, y, 1252 - first, 1, 0xffffff, .07f);
    if (i >= l->total) return;
    if (sel) bar(c, x0 + 2, y, wide, idle);
    if (k < 0 || k >= l->n || !l->row[k].held) return; /* EP147 has not got it yet */
    const br_row *r = &l->row[k];
    const br_look *o = &v->look[0][k];
    const int s = sel && !idle;
    const uint32_t ink = row_ink(r, s), sub = s ? 0xffffff : DIM, soft = r->loaded || r->played ? ink : sub;
    int w, x = col_x(m, BC_PREVIEW, &w);
    if (x >= 0 && !field_cell(c, m, k, BC_PREVIEW, edge, y, soft)) {
        const int wx = x + 4 + edge, ww = w - 4 - edge;
        box(c, wx, y + 3, ww, RH - 6, RND_TAG, 0x07080b, 1, 0x07080b, 1, 0);
        const int P = i == v->cue_i ? (int)lroundf(m->cue_pos * (float)ww) : 0;
        if (!dl->w && o->wave_n) wave(c, wx, y + 3, ww, RH - 6, o->wave, o->rgb, BR_WAVE, (float)(RH - 7) / 50 * 52 / 255, P);
        round_off(c, wx, y + 3, ww, RH - 6, RND_TAG, sel ? NULL : v->bg, idle ? FINE(0x3b424f, 0x373d49) : SEL0, y, idle ? FINE(0x2f3540, 0x30363f) : SEL1, y + RH);
        if (!dl->w && i == v->cue_i) { const cv in = clip(c, x, 0, x + w, BR_H); playhead(&in, wx + P, y + 1, RH - 2); }
    }
    if (cx2 >= 0 && !field_cell(c, m, k, BC_ART, 0, y, soft)) {
        col_x(m, BC_ART, &w);
        const cv in = clip(c, cx2, 0, cx2 + w, BR_H);
        if (!is_color(m)) art_cell(&in, o, cx2 + 4, y + 4);
        else if (o->color >= 1 && o->color <= 8) {
            if (s) box(c, cx2 + 8, y + RH / 2 - 12, 24, 24, 12, 0x050e20, .85f, 0x050e20, .85f, 0);
            box(c, cx2 + 11, y + RH / 2 - 9, 18, 18, 9, DOT[o->color], 1, DOT[o->color], 1, 0);
        }
    }
    if (!field_cell(c, m, k, BC_NUM, 0, y, soft) && (x = col_x(m, BC_NUM, &w)) >= 0) numeric_cell(c, x, w, y, r->num, 0, soft);
    const int xs = col_x(m, BC_SUB, &w);
    if (xs >= 0) {
        const cv in = clip(c, xs, 0, xs + w, BR_H);
        const char *label = col_name(m, BC_SUB);
        int field = !strcmp(label, "Rating") ? BF_RATING : !strcmp(label, "DJ Play Count") ? BF_COUNT : 0;
        if (field == BF_RATING || (field && width(SZ[FT].s, r->sub, -.1f) + 22 > w)) {
            char value[LF_TEXT];
            bv_live(m, r, field, value);
            live_cell(&in, xs, w, y, value, field, soft);
        } else words(&in, xs, w, y, r->dot, r->sub, soft);
    }
    if ((x = col_x(m, BC_TITLE, &w)) >= 0) {
        const cv in = clip(c, x, 0, x + w, BR_H);
        const int skip = live_number(col_field(m,BC_TITLE)) && w < 71 ? 0 : 31;
        if (skip) mark(&in, r, x + 10, y, s, sub);
        if (!field_cell(c, m, k, BC_TITLE, skip, y, ink)) name(&in, SZ[FT].t, (float)x + 41, line((float)y, (float)RH, (float)SZ[FT].px), r->title, ink, (float)(dl->limit ? dl->limit : x + w - 14), sel ? v->roll : 0);
    }
    if (!field_cell(c, m, k, BC_BPM, 0, y, soft) && (x = col_x(m, BC_BPM, &w)) >= 0) numeric_cell(c, x, w, y, r->bpm, 1, ink);
    if (!field_cell(c, m, k, BC_KEY, 0, y, soft) && (x = col_x(m, BC_KEY, &w)) >= 0) {
        const cv in = clip(c, x, 0, x + w, BR_H);
        int small = width(SZ[FT].kb, r->key, 0) > (float)w - 10;
        key_cell(&in, small ? S12 : SZ[FT].k, small ? X12 : SZ[FT].kb, r->key, r->match, x + 4, y + (RH - 32) / 2, w - 8 < 54 ? w - 8 : 54, ink);
    }
}
static int name_icon(int kind, int ic) /* -1: none, -1 - n: the number of deck n */
{
    static const signed char N[0x2d] = { [1] = BI_FOLDER24, BI_OPEN24, BI_ALBUM24, BI_NOTE24, BI_NOTE24, BI_NOTE24, BI_NOTE24, BI_NOTE24, BI_NOTE24, BI_NOTE24, BI_NOTE24, BI_NOTE24, BI_LIST24, BI_ARTIST24, BI_LIST24, BI_CLOCK24, BI_BPM24, BI_LIST24, BI_STAR24, BI_KEY24, BI_LIST24, BI_DATE24,
        [0x20] = BI_LIST24, BI_HISTORY24, BI_ARTIST24, BI_ARTIST24, BI_DATE24, [0x27] = -2, -3, -4, -5, -6, -7 };
    if (ic > 0 && ic < 0x2d && N[ic]) return N[ic];
    if (!ic) return -1; /* ALL */
    switch (kind) {
    case BK_FOLDER: return BI_FOLDER24;
    case BK_ALBUM: return BI_ALBUM24;
    case BK_ARTIST: case 0x14: case 0x15: return BI_ARTIST24;
    case BK_KEY: case BK_RELKEY: return BI_KEY24;
    case BK_HISTORY: case 8: return BI_HISTORY24;
    case 0xf: case 0x10: case 0x18: case 0x19: case 0x1a: case 0x1b: return BI_DATE24;
    case BK_TRACK: return BI_NOTE24;
    }
    return BI_LIST24;
}
/* R_ICON describes this row even when L_KIND names the enclosing
 * collection. Keep folders, ALL, decks and other specific marks intact. */
static int service_rows(const br_model *m) { return cd_service((m->media >> 32) & 31) != CD_LOCAL; }
static void pane_row(const cv *c, const view *v, int p, int i, int y, const download *dl)
{
    const br_model *m = v->m;
    const br_list *l = &m->l[p];
    const int x = p ? 721 : 104, w = p ? 547 : 612, tx = p ? 730 : 113, k = i - l->first, s = i == l->sel, thumb = l->total > PAGE, bw = w - (thumb ? 13 : 4);
    if (i >= l->total) return;
    const int idle = only_marked(m), on = s && !idle;
    if (l->sel >= 0 && abs(i - l->sel) == 1 && !idle) shadow(c, x + 2, bw, y + (l->sel - i) * RH);
    if (i && !s && i != l->sel + 1) rect(c, tx + (l->tracks ? 98 : 36), y, x + w - 16 - tx - (l->tracks ? 98 : 36), 1, 0xffffff, .07f);
    if (s) bar(c, x + 2, y, bw, idle);
    if (k < 0 || k >= l->n || !l->row[k].held) return;
    const br_row *r = &l->row[k];
    const uint32_t ink = l->tracks ? row_ink(r, on) : r->blocked ? (on ? 0xb3c2d6 : 0x737d90) :
                         r->loaded ? (on ? 0xd3ffe1 : 0x62f090) : on ? 0xffffff : INK;
    if (l->tracks) {
        art_cell(c, &v->look[p][k], tx - 2, y + 4);
        mark(c, r, tx + 56, y, on, on ? 0xffffff : DIM);
        name(c, SZ[FT].t, (float)tx + 87, line((float)y, (float)RH, (float)SZ[FT].px), r->title, ink, (float)(dl->limit ? dl->limit : x + w - 13), s ? v->roll : 0);
        return;
    }
    int ic = name_icon(l->kind, r->icon);
    const uint32_t tint = r->blocked ? ink : r->match ? 0x19d94f : r->loaded ? ink : on ? 0xffffff : DIM;
    const int service_list = ic == BI_LIST24 && service_rows(m);
    if (service_list && (r->icon == 0x0d || (r->icon != 0x0f && l->kind == BK_GENRE))) ic = BI_ALBUM24;
    if (r->dot) box(c, tx + 3, y + RH / 2 - 9, 18, 18, 9, DOT[r->dot], 1, DOT[r->dot], 1, 0);
    else if (service_list && ic == BI_LIST24 && (r->icon == 0x0f || l->kind == BK_PLAYLIST))
        mask(c, tx, y + (RH - 24) / 2, 24, 24, PLAYLIST24, tint, 256);
    else if (ic >= 0) icon(c, ic, tx, y + (RH - 24) / 2, tint);
    else if (ic < -1) { /* MATCHING: the decks */
        char n[12];
        const uint32_t q = on ? 0xffffff : DIM;
        snprintf(n, sizeof n, "%d", -1 - ic), box(c, tx + 1, y + RH / 2 - 11, 22, 22, RND_TAG, q, 1, q, 1, 1.5f), text(c, Q15, (float)tx + 12, line((float)(y + RH / 2 - 11), 22, 15), n, q, 0, 0, 0);
    }
    name(c, SZ[FT].t, (float)tx + (ic == -1 && !r->dot ? 0 : 36), line((float)y, (float)RH, (float)SZ[FT].px), r->title, ink, (float)(x + w - 22), s ? v->roll : 0);
}
static void thumb(const cv *c, int x, int total, int top)
{
    if (total <= PAGE) return;
    const int all = total * RH, H = ROWS_H - 6;
    int h = (int)((int64_t)H * ROWS_H / all);
    if (h < 26) h = 26;
    const int max = all - ROWS_H, y = ROW_Y + 3 + (int)((int64_t)(H - h) * (top < max ? top : max) / max);
    box(c, x, y, 4, h, 2, 0xffffff, .42f, 0xffffff, .42f, 0);
}
static float head(const cv *c, float x, const char *s, int sorted, int on, int desc)
{
    float end = (float)c->x1 - 2;
    if (x + width(H15, s, 0) + (sorted ? 18 : 0) > end) x = (float)c->x0 + 2;
    const int compact = sorted && width(S12, s, 0) + 18 > end - x;
    const float arrow = !sorted ? 0 : compact ? 9 : 18;
    float room = end - x - arrow;
    int f = width(H15, s, 0) <= room ? H15 : S12;
    if (room >= width(f, "...", 0))
        x = text(c, f, x, line((float)Y(91), 18, (float)BFONT[f].px), s, on ? 0x6db4ff : HEADC, -1, 0, x + room);
    if (sorted && x + arrow <= end)
        tri(c, x + (compact ? 6 : 12.5f), (float)Y(100), compact ? 3 : 5, compact ? 3 : 4, !desc, on ? 0x6db4ff : 0x8791a0);
    return x + arrow;
}
/* The track filter leaves something out of this list, and the heading says so in a solid orange label (B, b.sr, 2026-12-29: docs/az-mods-2/filter-on-2026-12-29).
 * It stands at x. In a narrow column it first moves left, as far as lo, and then steps down to the fullest that fits, never a word cut: "Filtered | 11 tracks",
 * "Filtered | 11", funnel and number, the funnel alone. Up to right */
static void filtered_label(const cv *c, float lo, float x, float right, int total)
{
    char n[24], d[16];
    snprintf(n, sizeof n, total == 1 ? "%d track" : "%d tracks", total), snprintf(d, sizeof d, "%d", total);
    const int f = (int)ceilf(width(L16, "Filtered", 0)), wn = (int)ceilf(width(W16, n, 0)), wd = (int)ceilf(width(W16, d, 0));
    const int wide[3] = { 38 + f + 12 + wn + 13, 38 + f + 12 + wd + 13, 38 + wd + 13 };
    int at = (int)x + wide[0] <= (int)right ? (int)x : (int)right - wide[0];
    if (at < (int)lo) at = (int)lo;
    int step = 0;
    while (step < 3 && wide[step] > (int)right - at) step++;
    int w = step < 3 ? wide[step] : 36;
    if (step == 3) { /* the square may come closer to the heading and to the end of the column, as far as the bare funnel could */
        at = (int)right - 36 < (int)lo - 6 ? (int)lo - 6 : (int)right - 36 < at ? (int)right - 36 : at;
        if (w > (int)right + 3 - at) w = (int)right + 3 - at;
    }
    if (w < 18) return;
    box(c, at, Y(82), w, 36, 9, 0xff8a2b, 1, 0xff8a2b, 1, 0);
    icon(c, BI_FUNNEL18, at + (step < 3 ? 12 : (w - 18) / 2), Y(91), 0x1c0d00);
    const float base = line((float)Y(82), 36, 16);
    if (step < 2) {
        text(c, L16, (float)(at + 38), base, "Filtered", 0x1c0d00, -1, 0, 0);
        rect(c, at + 38 + f + 6, Y(92), 1, 16, 0x964e14, 1);
        text(c, W16, (float)(at + 38 + f + 12), base, step ? d : n, 0x1c0d00, -1, 0, 0);
    } else if (step == 2) text(c, W16, (float)(at + 38), base, d, 0x1c0d00, -1, 0, 0);
}
/* the heading of a column that shows a field: its name, inside the column, and no arrow (the stock one does not sort by it). Where it ends; 0 the column has its own */
static float field_head(const cv *c, const br_model *m, int id, int skip)
{
    int w, x;
    if (!col_field(m, id) || (x = col_x(m, id, &w)) < 0) return 0;
    const cv in = clip(c, x, 0, x + w - 2, BR_H);
    if (in.x1 <= in.x0) return (float)x;
    int field = col_field(m,id);
    if (live_number(field)) {
        const char *name = col_name(m,id);
        if (width(S12,name,0) + 6 > w) name = field == BF_RATING ? "Rate" : "Plays";
        return head(&in, (float)(x + skip), name, 0, 0, 0);
    }
    return text(&in, H15, (float)(x + skip), line((float)Y(91), 18, 15), col_name(m, id), HEADC, -1, 0, (float)(x + w - 6));
}
static void list_head(const cv *c, const view *v)
{
    const br_model *m = v->m;
    const br_list *l = &m->l[0];
    int tw, sw, tx = col_x(m, BC_TITLE, &tw), sx = col_x(m, BC_SUB, &sw);
    const int e = sx >= 0 ? sx + sw : tx + tw;
    for (int i = 0, x = m->x0; i < m->ncol; x += m->col[i++].w) {
        const int id = m->col[i].id, w = m->col[i].w;
        int end = x + w;
        if (!v->ib && x < e && end > e - 70) end = e - 70;
        const cv in = clip(c, x, 0, end, BR_H);
        if (in.x1 <= in.x0) continue;
        int skip = id == BC_PREVIEW && !m->x0 ? 21 : 10;
        float at = v->ib ? 0 : field_head(&in, m, id, skip);
        if (!at) {
            const char *label;
            int by;
            switch (id) {
            case BC_TITLE: label = "Track"; by = 1; break;
            case BC_BPM: label = "BPM"; by = 3; break;
            case BC_KEY: label = "Key"; by = 4; break;
            case BC_PREVIEW: label = "Preview"; by = 9; break;
            case BC_SUB: if (v->ib) continue; label = m->col[i].name; by = 2; break;
            case BC_NUM: if (v->ib) continue; label = "#"; by = 0; break;
            case BC_ART:
                if (!v->ib && is_color(m)) text(&in, H15, (float)x + 20, line((float)Y(91), 18, 15), "Color", HEADC, 0, 0, 0);
                continue;
            default: continue;
            }
            int on = l->sort == by && (v->ib || by != 9);
            at = head(&in, (float)(x + skip), label, !v->ib && by != 9 && l->sort != 5, on, l->desc && on);
        }
        if (id != BC_TITLE) continue;
        const float count = fmaxf(at + 12, (float)x + 101);
        if (l->filter) /* where the funnel began, 3 px before it; in a narrow column right after the heading */
            filtered_label(&in, at + 9, count - 3, (float)end - 3, l->total);
        else if (!v->ib && count < (float)end) {
            char n[24];
            snprintf(n, sizeof n, l->total == 1 ? "%d track" : "%d tracks", l->total);
            if (count + width(C14, n, 0) > (float)end - 3) snprintf(n, sizeof n, "%d", l->total);
            if (count + width(C14, n, 0) <= (float)end - 3)
                text(&in, C14, count, line((float)Y(91), 18, 14), n, DIM, -1, 0, 0);
        }
    }
    if (v->ib || e < 70) return;
    if (m->win.kind == BW_SORT) solid(c, e - 70, Y(78), 60, 46, RND_KEY); else raised(c, e - 70, Y(78), 60, 46, RND_KEY);
    icon(c, BI_UPDOWN22, e - 51, Y(90), 0xf4f6f9);
}
static void empty(const cv *c, int x, int w) { text(c, E18, (float)x + (float)w / 2, line((float)Y(389), 52, 18), "Empty", HEADC, 0, 0, 0); } /* where the stock one says it */
static void empty_tags(const cv *c)
{
    icon(c, BI_TAG64, 606, Y(330), 0x7e8999);
    text(c, E26, 638, line((float)Y(412), 31, 26), "Tag List empty", 0xf4f6f9, 0, -.52f, 0);
    text(c, E18, 638, line((float)Y(451), 22, 18), "TAG TRACK adds the selected track", HEADC, 0, 0, 0);
}

/* ---- the finger preview: the row's wave, large. Above the row; on the first two rows below it (the header above is the deck's) ---- */
enum { CUE_H = 156, BIG_X = 16 };
static void cue_panel(const cv *c, const view *v)
{
    const br_model *m = v->m;
    const br_big *g = v->big && v->big->n && v->big->id == m->cue_id ? v->big : NULL;
    const int x = v->cx, w = 1268 - x, y = v->cue_y, H = v->cue_h, up = y == v->cue_0;
    const cv o = clip(c, x, y, x + w, y + H);
    /* one frame round the panel and its row; the panel's own round is on the side away from the row */
    const int f0 = v->cue_0, fh = v->cue_1 - f0;
    box(c, x - 2, f0 - 2, w + 4, fh + 4, RND_BOX + 2, 0x3f8dff, 1, 0x3f8dff, 1, 2);
    box(&o, x, up ? y : y - 24, w, H + 24, RND_BOX, 0x22385a, 1, 0x141d2c, 1, 0);
    const int has = g && (g->nph || g->nmem || g->hot[0].on || g->hot[1].on || g->hot[2].on || g->hot[3].on || g->hot[4].on || g->hot[5].on || g->hot[6].on || g->hot[7].on), bars = g && g->nph;
    const int X = x + BIG_X, top = y + (has ? 32 : 14), ph = bars ? 20 : 0, wh = H - (top - y) - (bars ? ph + 3 : 0) - 10, P = (int)lroundf(m->cue_pos * BR_BIG);
    const cv b = clip(c, X, top, X + BR_BIG, top + wh + (bars ? ph + 3 : 0));
    rect(&b, X, top, BR_BIG, wh + ph + 3, 0x07080b, 1);
    for (int i = 0; bars && i < g->nph; i++) rect(&b, X + g->ph[i].x0, top, g->ph[i].x1 - g->ph[i].x0, wh, g->ph[i].rgb, .20f), rect(&b, X + g->ph[i].x0, top + wh + 3, g->ph[i].x1 - g->ph[i].x0, ph, g->ph[i].rgb, 1);
    const br_look *lk = v->cue_i - m->l[0].first >= 0 && v->cue_i - m->l[0].first < m->l[0].n ? &v->look[0][v->cue_i - m->l[0].first] : NULL;
    if (g && g->rgb && (g->only_rgb || (lk && lk->wave_n ? lk->rgb != NULL : m->medium_rgb)))
        nt_paint_map((nt_canvas){ &b.p[0][0], BR_W, b.x0, b.y0, b.x1, b.y1 }, X, top+wh, BR_BIG, wh-4, P, g->color);
    else if (g) wave(&b, X, top, BR_BIG, wh, g->h, NULL, BR_BIG, (float)(wh - 4) / 255, P);
    else if (lk && lk->wave_n) wave(&b, X, top, BR_BIG, wh, lk->wave, lk->rgb, BR_WAVE, (float)(wh - 4) / 50 * 52 / 255, P);
    round_off(&b, X, top, BR_BIG, wh + (bars ? ph + 3 : 0), RND_KEY, NULL, 0x22385a, up ? y : y - 24, 0x141d2c, up ? y + H + 24 : y + H);
    if (bars) {
        for (int i = 1; i < g->nph; i++) rect(&b, X + g->ph[i].x0, top + wh + 3, 1, ph, 0, .55f);
        for (int i = 0; i < g->nnotch; i++) rect(&b, X + g->notch[i], top + wh + 3 + ph - 5, 1, 5, 0, .42f);
        for (int i = 0; i < g->nph; i++) {
            const int from = g->ph[i].x0 < P && P < g->ph[i].x0 + 58 && g->ph[i].x1 > P ? P + 3 : g->ph[i].x0;
            const char *n = phrase_name(g->ph[i].fam);
            if (width(P14, n, 0) + 14 <= (float)(g->ph[i].x1 - from)) text(&b, P14, (float)(X + from) + 8, line((float)(top + wh + 3), (float)ph, 14), n, ink_on(g->ph[i].rgb), -1, 0, 0);
        }
    }
    if (g) {
        for (int i = 0; i < g->nmem; i++) tri(c, (float)X + g->mem[i].x * BR_BIG, (float)top - 8, 6, 4.5f, 0, g->mem[i].rgb);
        /* the letters, in time; close ones side by side */
        int ord[8], n = 0;
        float at[8];
        for (int i = 0; i < 8; i++) if (g->hot[i].on) { int j = n++; while (j > 0 && g->hot[ord[j - 1]].x > g->hot[i].x) ord[j] = ord[j - 1], j--; ord[j] = i; }
        for (int j = 0; j < n; j++) { at[j] = (float)X + g->hot[ord[j]].x * BR_BIG; if (j && at[j] < at[j - 1] + 22) at[j] = at[j - 1] + 22; }
        for (int j = n - 1; j >= 0; j--) { const float hi = j < n - 1 ? at[j + 1] - 22 : (float)(X + BR_BIG); if (at[j] > hi) at[j] = hi; }
        for (int j = 0; j < n; j++) letter_box(c, (char)('A' + ord[j]), at[j], top - 23, 20, g->hot[ord[j]].rgb, 0);
    }
    playhead(c, X + P, top - 4, wh + (bars ? ph + 3 : 0) + 8);
    const int mx = (X + BR_BIG + x + w) / 2 + 2, my = y + H / 2;
    icon(c, BI_PHONES30, mx - 15, my - 28, 0xd7e8ff), text(c, L16, (float)mx, line((float)my + 8, 20, 16), "Link Cue", 0xd7e8ff, 0, 0, 0);
}

/* ---- the decks at the bottom ---- */
static void deck_time(const br_deck *d, char *s, size_t n)
{
    cd_clock(s, n, d->loaded ? d->pos_s : 0, d->remain && d->loaded, d->t);
}
static int deck_key(const br_deck *d) { return d->loaded && d->t ? br_key_of(d->t->key) : 0; }
enum { DX0 = 12, DX1 = 643, MAP_W = 373, MAP_Y = Y(759), MAP_H = 22, MINI_W = 208 };
static int map_x(int i) { return i ? 775 : 135; }
static float strip_title(const cv *c, const br_deck *d, int x, int y)
{
    if (d->detached) {
        box(c,x,y-9,18,18,RND_TAG,0xffa826,1,0xff941f,1,0);
        rect(c,x+8,y-6,2,7,0x171b23,1), rect(c,x+8,y+3,2,2,0x171b23,1);
        x += 23;
    }
    const cd_track *t = d->t;
    if (!t || t->service < CD_APPLE || t->service > CD_TIDAL) return (float)x;
    if (!t->mark)
        return text(c, D13B, (float)x, line((float)y-9, 18, 13), cd_service_name(t->service), DIM, -1, 0, 0) + 6;
    badge(c, t->mark, x, y);
    return (float)x+23;
}
/* A second layer can have an error even while this side's selected
 * deck is playing. Share only the name row. Keep its map and clock. */
static void strip_pair(const cv *c, const br_deck *d, const char *primary, const char *other,
                       int x, int center, int w)
{
    const int f=!*primary ? F16 :
        width(D13B,primary,-.4f)+width(D13B,other,-.4f)>w-75 ? X12 : D13B;
    const float ls=f==X12 ? -.65f : -.4f;
    int at=x+w-35-(int)ceilf(width(f,other,ls));
    if (at<x+80) at=x+80;
    number(c,d->deck+1,x+8,center-10,20,D13B,5);
    text(c,f,(float)x+34,line((float)center-11,22,BFONT[f].px),
         *primary ? primary : d->loaded ? d->title : "Not loaded",
         *primary ? 0xff5a4d : d->loaded ? INK : DIM,-1,ls,(float)at-6);
    number(c,(d->deck^2)+1,at,center-10,20,D13B,5);
    text(c,f,(float)at+26,line((float)center-11,22,BFONT[f].px),other,0xff5a4d,-1,ls,(float)x+w-4);
}
static void strip_name(const cv *c, const br_deck *d, int i, int match, const char *caution)
{
    const int x = i ? DX1 : DX0;
    number(c, d->deck + 1, x + 8, Y(713), 28, K19B, RND_KEY);
    if (caution[0] || !d->loaded) { text(c, T19, (float)x + 46, line((float)Y(711), 30, 19), caution[0] ? caution : "Not loaded", caution[0] ? 0xff5a4d : 0x6d7583, -1, -.28f, 0); return; }
    float right = (float)x + 503;
    if (d->t && d->t->key[0]) {
        const float w = width(match ? K19B : K19, d->t->key, 0) + (match ? 16 : 0);
        if (match) box(c, (int)(right - w), Y(714), (int)(w + .5f), 24, RND_TAG, FINE(0x19d94f, 0x1bcb4c), 1, FINE(0x19d94f, 0x1bcb4c), 1, 0);
        text(c, match ? K19B : K19, right - w / 2, line((float)Y(712), 28, 19), d->t->key, match ? 0x03240d : d->mt_off ? KEY_MT_OFF : INK, 0, 0, 0);
        text(c, D13, right - w - 7, line((float)Y(712), 28, 13), "Key", DIM, 1, 0, 0);
        right -= w + 7 + 32;
    }
    text(c, T19, strip_title(c,d,x+46,Y(726)), line((float)Y(711), 30, 19), d->title, INK, -1, -.28f, right < (float)x + 426 ? right : (float)x + 426);
}
static void strip_time(const cv *c, const br_deck *d, int i)
{
    const float x = (float)(i ? DX1 : DX0) + 12;
    char s[16];
    const float e = text(c, d->remain ? D13B : D13, x, line((float)Y(743), 15, 13), "Remain", d->remain ? 0xffffff : 0x929bab, -1, 0, 0);
    text(c, d->remain ? D13 : D13B, e + 9, line((float)Y(743), 15, 13), "Time", d->remain ? 0x929bab : 0xffffff, -1, 0, 0);
    deck_time(d, s, sizeof s);
    const int wide = strlen(s) > 5;
    text(c, M31, x - 2, line((float)Y(757), 34, 31), s, d->loaded ? INK : 0x6d7583, -1, wide ? -2.5f : -1.24f, 0);
}
static int strip_pos(const br_deck *d,int width)
{
    return d->loaded && d->t && d->t->have && d->pos_s >= 0 && d->t->len_s > 0 ?
        (int)lround(fmin(d->pos_s / d->t->len_s, 1) * width) : -1;
}
/* The same overview, stems, phrase ribbon and playhead at both sizes.
 * Only the full strip has room above the wave for markers. */
static void strip_map(const cv *c,const br_deck *d,int X,int P,int small)
{
    const int w=small?MINI_W:MAP_W, y=small?Y(753):MAP_Y, height=small?25:MAP_H;
    const int PB=y+height+2;
    const cd_track *t = d->t;
    if (!d->loaded || !t || !t->have) return;
    const float k = (float)w / CD_MAPW;
    rect(c, X, y, w, height, 0x07080b, 1);
    for (int j = 0; j < t->nph; j++) {
        const int a = X + (int)((float)t->ph[j].x0 * k), b = X + (int)((float)t->ph[j].x1 * k + .5f);
        rect(c, a, y, b - a, height, t->ph[j].rgb, .23f), rect(c, a, PB, b - a, 7, t->ph[j].rgb, 1);
        if (j) rect(c, a, PB, 1, 7, 0, .5f);
    }
    for (int j = 0; j < t->nnotch; j++) rect(c, X + (int)((float)t->notch[j] * k), PB, 1, 7, 0, .35f);
    if (t->rgb && (t->only_rgb || d->wave_rgb)) {
        nt_stem_map((nt_canvas){ &c->p[0][0], BR_W, c->x0, c->y0, c->x1, c->y1 }, X, y+height, w, height, P, t->color, d->stems.scaled ? d->stems.scale : NULL);
    } else {
        uint8_t h[MAP_W][3];
        for (int x=0;x<w;x++) {
            int i=x*CD_MAPW/w;
            memcpy(h[x],t->ov[i],3);
            if (!d->stems.scaled) continue;
            const int full=(h[x][2]*height+39)/78;
            for (int k=0;k<3;k++) h[x][k]=(uint8_t)stem_scale(h[x][k],d->stems.scale[i]);
            int audible=(h[x][2]*height+39)/78;
            if (full>audible) rect(c,X+x,y+height-full,1,full-audible,STEM_GREY,1);
        }
        wave(c, X, y, w, height, (const uint8_t (*)[3])h, NULL, w, (float)height / 78, P > 0 ? P : 0);
    }
    if (!small) {
        for (int j = 0; j < t->nmem; j++) tri(c, (float)X + (float)t->mem[j].x * k, (float)Y(749), 5, 3.8f, 0, t->mem[j].rgb);
        int ord[8], n = 0;
        float at[8];
        for (int q = 0; q < 8; q++) if (t->hot[q].on) { int j = n++; while (j > 0 && t->hot[ord[j - 1]].ms > t->hot[q].ms) ord[j] = ord[j - 1], j--; ord[j] = q; }
        for (int j = 0; j < n; j++) { at[j] = (float)X + (float)(t->hot[ord[j]].ms / 1000.0 / t->len_s * MAP_W); if (j && at[j] < at[j - 1] + 17) at[j] = at[j - 1] + 17; }
        for (int j = n - 1; j >= 0; j--) { const float hi = j < n - 1 ? at[j + 1] - 17 : (float)(X + MAP_W); if (at[j] > hi) at[j] = hi; }
        for (int j = 0; j < n; j++) letter_box(c, (char)('A' + ord[j]), at[j], Y(743), 16, t->hot[ord[j]].rgb, t->hot[ord[j]].loop);
    }
    if (P>=0) {
        rect(c,X+P-3,y-2,6,height+4,0,1);
        rect(c,X+P-1,y-1,3,height+3,0xffffff,1);
    }
}
static void bpm_text(const br_deck *d, char a[16], char b[16])
{
    const int two=d->hundredths!=0, q=two?d->hundredths:cd_tenths(d->bpm);
    snprintf(a,16,"%d",q/(two?100:10));
    snprintf(b,16,two?".%02d":".%d",q%(two?100:10));
}
static void strip_bpm(const cv *c, const br_deck *d, int i)
{
    const int x = (i ? DX1 : DX0) + 515, y = Y(715);
    box(c, x, y, 100, 72, RND_KEY, 0xffffff, FINE(.075f, .055f), 0xffffff, .03f, 0);
    if (d->master) box(c, x, y, 100, 72, RND_KEY, 0xff8a2b, 1, 0xff8a2b, 1, 2); else box(c, x, y, 100, 72, RND_KEY, 0xffffff, .20f, 0xffffff, .20f, FINE(2, 1));
    text(c, S12, (float)x + 9, line((float)y + 7, 16, 12), "BPM", 0xe0e5ec, -1, 0, 0);
    if (d->master) box(c, x + FINE(38, 41), y + 6, FINE(57, 54), 18, RND_TAG, 0xff8a2b, 1, 0xff8a2b, 1, 0), text(c, X12, (float)x + FINE(66.5f, 68), line((float)y + 6, 18, 12), "MASTER", 0x1c0d00, 0, -.24f, 0);
    if (!d->loaded || !(d->bpm > 1 && d->bpm < 1000)) return;
    char a[16], b[16], s[16];
    const uint32_t k = d->master ? 0xffa04e : 0xffffff;
    bpm_text(d, a, b);
    text(c, B17, text(c, B26, (float)x + 8, line((float)y + 23, 28, 26), a, k, -1, -.91f, 0), line((float)y + 23, 28, 26), b, k, -1, -.6f, 0);
    const double rate = cd_rate(d->t, d->bpm, d->rate);
    if (!(rate > 0)) return;
    double p = (rate - 1) * 100;
    if (fabs(p) < .005) p = 0;
    if (fabs(p) > 100) return;
    snprintf(s, sizeof s, p == 0 ? "0.00%%" : "%+.2f%%", p);
    text(c, U14, (float)x + 9, line((float)y + 50, 17, 14), s, 0xffffff, -1, 0, 0);
}
/* BPM / Key has just 48 px. Keep service and removal badges centred
 * beside both lines. T19 carries the deck's wide script support. */
static void mini_name(const cv *c,const br_deck *d,int x,int match)
{
    number(c,d->deck+1,x+9,Y(755),30,N20B,RND_KEY);
    float start=strip_title(c,d,x+50,Y(770));
    int font=F17;
    for (const char *p=d->title;*p;p++) if ((unsigned char)*p>=128) { font=T19; break; }
    text(c,font,start,Y(765),d->title,INK,-1,-.28f,x+232);
    if (!d->t || !d->t->key[0]) return;
    text(c,D13,start,Y(785),"Key",DIM,-1,0,0);
    int left=(int)start+26;
    if (match) {
        int w=(int)ceilf(width(U14B,d->t->key,0))+11;
        if (w<31) w=31;
        box(c,left,Y(771),w,18,4,0x19d94f,1,0x19d94f,1,0);
        text(c,U14B,left+w*.5f,Y(785),d->t->key,0x03240d,0,0,0);
    } else text(c,Q15,left+2,Y(785),d->t->key,d->mt_off?KEY_MT_OFF:INK,-1,0,x+232);
}
static void mini_time(const cv *c,const br_deck *d,int x,const char *tm)
{
    text(c,S12,x+462,Y(763),d->remain?"Remain":"Time",DIM,-1,0,0);
    text(c,F22,x+462,Y(787),tm,INK,-1,strlen(tm)>5?-1.7f:-.5f,0);
}
static void mini_bpm(const cv *c,const br_deck *d,int x,int w)
{
    if (d->master) box(c,x+538,Y(749),w-541,43,8,0xff8a2b,1,0xff8a2b,1,2);
    if (!(d->bpm>1 && d->bpm<1000)) return;
    char a[16],b[16];
    bpm_text(d,a,b);
    int r=x+w-14;
    uint32_t k=d->master?0xff9642:INK;
    text(c,S12,r,Y(763),"BPM",DIM,1,0,0);
    text(c,B16,r,Y(787),b,k,1,-.3f,0);
    text(c,B23,r-width(B16,b,-.3f),Y(787),a,k,1,-.46f,0);
}

/* ---- the track filter. Every button's middle is the stock one's, measured on the deck's own picture (stock/deck-filter.png): touches go
 * through to the stock buttons underneath ---- */
static void toggle(const cv *c, int cy, const char *s, int on)
{
    box(c, 20, Y(cy) - 14, 48, 28, 14, on ? 0x4a9fff : 0x3a404b, 1, on ? 0x1b74ee : 0x3a404b, 1, 0), box(c, 20, Y(cy) - 14, 48, 28, 14, 0xffffff, .16f, 0xffffff, .16f, 1);
    box(c, on ? 43 : 23, Y(cy) - 11, 22, 22, 11, on ? 0xffffff : DIM, 1, on ? 0xffffff : DIM, 1, 0);
    text(c, F18, 79, line((float)(Y(cy) - 14), 28, 18), s, on ? 0xffffff : HEADC, -1, 0, 0);
}
static void tabs(const cv *c)
{
    raised(c, 6, Y(70), 356, 45, RND_KEY), solid(c, 9, Y(73), 175, 39, RND_TAG);
    text(c, L16, 96.5f, line((float)Y(73), 39, 16), "BPM / Key", 0xffffff, 0, 0, 0), text(c, F16, 271.5f, line((float)Y(73), 39, 16), "My Tag", 0xcdd4de, 0, 0, 0);
    raised(c, 1136, Y(70), 114, 41, RND_KEY), text(c, F16, 1193, line((float)Y(70), 41, 16), "-Reset", INK, 0, 0, 0);
}
static void filter_bpm(const cv *c, const br_model *m)
{
    const int mas = m->f.master;
    char s[32];
    toggle(c, 212, "BPM", m->f.bpm_on);
    button(c, 187, Y(181), 104, 62), text(c, F17, 239, line((float)Y(181), 62, 17), "Reset", 0xe3e7ee, 0, 0, 0);
    static const struct { const char *t; int x, y; } B[4] = { { "+10", 297, 145 }, { "+1", 408, 145 }, { "\xe2\x88\x92" "10", 297, 215 }, { "\xe2\x88\x92" "1", 408, 215 } };
    for (int i = 0; i < 4; i++) button(c, B[i].x, Y(B[i].y), 104, 62), text(c, F22, (float)B[i].x + 52, line((float)Y(B[i].y), 62, 22), B[i].t, 0xe3e7ee, 0, 0, 0);
    /* no tempo chosen yet: EP147 keeps 0 there */
    if (m->f.bpm) {
        snprintf(s, sizeof s, "%d", m->f.bpm);
        const float base = line((float)Y(179), 52, 44), e = text(c, F44, 562, base, s, mas ? 0xffa04e : 0xffffff, -1, -1.54f, 0);
        text(c, F17, e + 8, base, "BPM", 0xe0e5ec, -1, 0, 0);
        if (mas) box(c, (int)e + 8, Y(169), 62, 19, RND_TAG, 0xff8a2b, 1, 0xff8a2b, 1, 0), text(c, X12, e + 39, line((float)Y(169), 19, 12), "MASTER", 0x1c0d00, 0, 0, 0);
        snprintf(s, sizeof s, "%.1f - %.1f BPM", m->f.bpm * (1 - m->f.range / 100.), m->f.bpm * (1 + m->f.range / 100.));
        text(c, F19, 738, line((float)Y(241), 26, 19), s, 0xc3cad5, 0, 0, 0);
    }
    snprintf(s, sizeof s, "\xc2\xb1%d", m->f.range);
    const float base = line((float)Y(179), 52, 44), e = text(c, F44, 785, base, s, 0xffffff, -1, -.88f, 0);
    text(c, F24, e + 4, base, "%", 0xffffff, -1, 0, 0);
    /* the slider: 0 to 6 %, on the stock one's own line */
    const int r = m->f.range > 6 ? 6 : m->f.range, x = 1005 + 185 * r / 6;
    box(c, 1005, Y(202), 186, 8, 4, 0x05070a, 1, 0x05070a, 1, 0), box(c, 1005, Y(202), 186, 8, 4, 0xffffff, .16f, 0xffffff, .16f, 1);
    if (r) box(c, 1005, Y(202), x - 1005, 8, 4, 0x4a9fff, 1, 0x1b74ee, 1, 0);
    box(c, x - 21, Y(206) - 18, 43, 43, 21.5f, 0, .35f, 0, .35f, 0), box(c, x - 21, Y(206) - 21, 43, 43, 21.5f, 0xffffff, 1, 0xd5dbe4, 1, 0);
}
static void filter_key(const cv *c, const br_model *m)
{
    const int mas = m->f.master;
    /* MASTER DECK, on the line between the two parts as on the deck */
    box(c, 24, Y(281), 144, 56, RND_KEY, 0x171a21, 1, 0x171a21, 1, 0);
    /* 1ca71f0 loads the dim face (2ea1b40) even when enabled.
     * Disabled is a separate JUCE state. Never change its touch route. */
    const int old_dim = m->f.master_fallback && !mas;
    const uint32_t ink = old_dim ? 0xb98256 : m->f.master_off ? 0x686e78 : mas ? 0xffb067 : 0x806655;
    const uint32_t edge = m->f.master_off ? 0x363b43 : (mas || old_dim) ? 0xff8a2b : 0x4a3529;
    if (old_dim)
        box(c, 24, Y(281), 144, 56, RND_KEY, 0xff8a2b, .05f, 0xff8a2b, .03f, 0);
    if (mas && !m->f.master_off)
        box(c, 24, Y(281), 144, 56, RND_KEY, 0xff8a2b, .28f, 0xff8a2b, .14f, 0);
    box(c, 24, Y(281), 144, 56, RND_KEY, edge, old_dim ? .40f : 1, edge, old_dim ? .40f : 1, 2);
    text(c, F16, 96, line((float)Y(290), 19, 16), "Master", ink, 0, 0, 0), text(c, F16, 96, line((float)Y(309), 19, 16), "Deck", ink, 0, 0, 0);
    toggle(c, 406, "Key", m->f.key_on);
    for (int i = 0; i < 24; i++) {
        char s[8];
        const int k = i + 1, x = 185 + 90 * (i / 2), y = Y(i & 1 ? 340 : 410), go = br_key_goes(k, m->f.key);
        if (m->f.classic) snprintf(s, sizeof s, "%s", CLASSIC[i]); else snprintf(s, sizeof s, "%d%c", i / 2 + 1, i & 1 ? 'B' : 'A');
        button(c, x, y, 85, 62);
        if (go == 1 && mas) box(c, x, y, 85, 62, RND_KEY, 0xffa04e, 1, 0xf5822a, 1, 0);
        else if (go == 1) solid(c, x, y, 85, 62, RND_KEY);
        else if (go) box(c, x, y, 85, 62, RND_KEY, 0x4a9fff, .16f, 0x4a9fff, .10f, 0), box(c, x, y, 85, 62, RND_KEY, 0x4a9fff, 1, 0x4a9fff, 1, 2);
        text(c, go ? K21B : F21, (float)x + 42.5f, line((float)y, 62, 21), s, go == 1 && mas ? 0x1c0d00 : go ? 0xffffff : 0xe3e7ee, 0, 0, 0);
    }
}
static void filter_rest(const cv *c, const br_model *m)
{
    toggle(c, 562, "Rating", m->f.rating_on), toggle(c, 683, "Color", m->f.color_on);
    button(c, 188, Y(534), 385, 56);
    for (int i = 0; i < 5; i++) icon(c, i < m->f.rating ? BI_STARF34 : BI_STAR34, 211 + 76 * i, Y(545), i < m->f.rating ? 0xffd23a : DIM);
    for (int i = 0; i < 8; i++) { /* a ring, or its color full on a lit button: any number of them */
        const int x = 185 + 90 * i, on = m->f.color >> i & 1;
        button(c, x, Y(650), 85, 62);
        if (on) box(c, x, Y(650), 85, 62, RND_KEY, 0xffffff, .30f, 0xffffff, .22f, 0), box(c, x, Y(650), 85, 62, RND_KEY, 0xffffff, .95f, 0xffffff, .85f, 2), box(c, x + 25, Y(650) + 13, 36, 36, 18, 0x0b0d10, 1, 0x0b0d10, 1, 0);
        box(c, x + 27, Y(665), 32, 32, 16, DOT[i + 1], 1, DOT[i + 1], 1, on ? 0 : 3);
    }
}

#include "brdraw.h"

#if BR_INNER
static void inner_ground(const cv *c,int view);
#endif
/* ---- the ground of a layout ---- */
static void ground(br_screen *s, const br_model *m)
{
    cv c = { s->bg, 0, 0, BR_W, BR_H };
    rect(&c, 0, 0, BR_W, BR_H, OUT, 1);
    if (m->view == BV_FILTER && !m->f.page) {
        card(&c, 6, Y(120), 1262, 618, RND_CARD, 0);
        rect(&c, 20, Y(306), 1234, 1, 0xffffff, .07f), rect(&c, 20, Y(501), 1234, 1, 0xffffff, .07f), rect(&c, 20, Y(622), 1234, 1, 0xffffff, .07f);
        rim(&c, 6, Y(120), 1262, 618, RND_CARD);
        for (int i = 0; i < 2; i++) card(&c, i ? 643 : 6, Y(746), i ? 625 : 631, 48, RND_KEY, 0), rim(&c, i ? 643 : 6, Y(746), i ? 625 : 631, 48, RND_KEY);
        return;
    }
#if BR_INNER
    if (br_inner(m->view)) inner_ground(&c,m->view);
    else
#endif
    if (m->view == BV_FILTER) {
        card(&c, 6, Y(120), 1263, 578, RND_CARD, 0);
        rim(&c, 6, Y(120), 1263, 578, RND_CARD);
    } else {
        if (m->menu_n >= 0) card(&c, 6, Y(70), 94, 630, RND_CARD, 0), rim(&c, 6, Y(70), 94, 630, RND_CARD);
        if (m->view == BV_LIST) {
            const int x = m->x0 ? 104 : 8;
            card(&c, x, LIST_Y, 1268 - x, LIST_H, RND_CARD, 0);
            rim(&c, x, LIST_Y, 1268 - x, LIST_H, RND_CARD);
            /* The three single-pane shells otherwise look identical.
             * Only the page name is known, even the count is unconfirmed. */
            if (m->frame) text(&c,E18,(float)(x+1268)/2,line(ROW_Y,BR_ROWH,18),
                               m->tag ? "TAG LIST" : m->search ? "SEARCH" : "PLAYLIST",HEADC,0,0,0);
        }
        else card(&c, 104, LIST_Y, 612, LIST_H, RND_CARD, 0), rim(&c, 104, LIST_Y, 612, LIST_H, RND_CARD), card(&c, 721, LIST_Y, 547, LIST_H, RND_CARD, 1), rim(&c, 721, LIST_Y, 547, LIST_H, RND_CARD);
    }
    for (int i = 0; i < 2; i++) { const int x = i ? DX1 : DX0; card(&c, x, STRIP_Y, 625, STRIP_H, RND_BOX, 0), rim(&c, x, STRIP_Y, 625, STRIP_H, RND_BOX); }
}

/* ---- the parts ---- */
static uint64_t mixh(uint64_t h, const void *p, size_t n) /* eight bytes at a time: a row is 300 bytes */
{
    const uint8_t *b = p;
    for (; n >= 8; b += 8, n -= 8) { uint64_t v; memcpy(&v, b, 8); h = (h ^ v) * 0x9e3779b97f4a7c15ull, h ^= h >> 32; }
    while (n--) h = (h ^ *b++) * 1099511628211ull;
    return h;
}
#define H(v) h = mixh(h, &(v), sizeof(v))
#define H0 14695981039346656037ull
static uint64_t hs(uint64_t h, const char *s) { return mixh(h * 31 + 1, s, strlen(s)); }
enum { P_LEFT, P_HEAD0, P_HEAD1, P_ROW0, P_ROW1 = P_ROW0 + PAGES + 2, P_BAR0 = P_ROW1 + PAGES + 2, P_BAR1, P_FILTER, P_STRIP = P_FILTER + 4, P_N = P_STRIP + 8 };
_Static_assert(P_N <= BR_PARTS, "BR_PARTS");
static uint64_t row_hash(uint64_t h, const view *v, int p, int i)
{
    const br_model *m = v->m;
    const br_list *l = &m->l[p];
    const int k = i - l->first, near = l->sel >= 0 && abs(i - l->sel) <= 1 ? i - l->sel + 2 : 0, in = i < l->total;
    const int idle = only_marked(m);
    H(near), H(in);
    if (near) H(idle);
    if (!in) return h;
    if (k < 0 || k >= l->n || !l->row[k].held) return h + 1;
    const br_row *r = &l->row[k];
    const br_look *o = &v->look[p][k];
    const uint8_t f[8] = { r->loaded, r->played, r->match, r->icon, r->dot, (uint8_t)r->deck, o->color, (uint8_t)l->kind };
    if (r->blocked) H(r->blocked);
#if BR_STEM_MARKS
    H(r->stem);
#endif
    H(f), H(o->wave_n), H(o->art_n), H(i);
    if (m->view == BV_PANES && !l->tracks && service_rows(m)) H(m->media);
    h = hs(hs(hs(hs(hs(h, r->title), r->sub), r->num), r->bpm), r->key);
    if (!p && m->view == BV_LIST && i == v->cue_i) H(m->cue_pos);
    if (!p && m->view == BV_LIST) for (int j = 0; j < m->ncol; j++) { const int at = br_fslot(m->col[j].id); if (m->field[j] && at >= 0) H(m->vdot[k][at]), h = hs(h, m->val[k][at]); }
    return h;
}
/* one drawing of the picture: part by part, each against what it showed before */
typedef struct { br_screen *s; const view *v; uint64_t lay, cue; int n, fresh, over, popped, carded, np; br_rect *out; cv c; br_rect part[BR_PARTS]; br_rect win; int winned, foot; } turn; /* foot: below it nothing of the list shows, for SEARCH's keyboard is there. carded: something under the message's card was drawn anew. part: all that was drawn, whole */
/* the part's place cleared and ready to be drawn on, or NULL: it shows this already */
static const cv *part_or_line(turn *t, int id, int x, int y, int w, int hh, uint64_t h, const download *line)
{
    const view *v = t->v;
    if (w <= 0 || hh <= 0 || y >= t->foot) { t->s->was[id] = 0; return NULL; } /* not there now: drawn anew when it is back */
    t->over = v->cue_i >= 0 && y < v->cue_1 + 2 && y + hh > v->cue_0 - 2 && x < 1270 && x + w > v->cx - 2;
    const br_pop *pop = t->s->pop;
    t->popped = pop && pop->n && y < Y(pop->y) + BR_POP && y + hh > Y(pop->y) && x < pop->x + BR_POP && x + w > pop->x;
    H(t->lay);
    if (t->over) H(t->cue);
    if (t->popped) H(pop->n);
    const br_rect *q = &t->win;
    const int low = q->w && y < q->y + q->h && y + hh > q->y && x < q->x + q->w && x + w > q->x;
    if (low) H(t->win); /* a small window lies over it: when that has gone, or lies elsewhere, this is drawn anew */
    const int under = y < BR_CARD_Y1 && x + w > BR_CARD_X;
    if (under) H(t->s->card.n);
    h |= 1;
    if (h == t->s->was[id]) {
        if (!line || t->s->filled[id] == line->fill) return NULL;
        /* Only the share moved. Rebuild the six scanlines against their
         * real background, including the selected row and any overlays. */
        const cv r = clip(&(cv){ t->s->px, x, y, x + w, y + hh },
                          line->x, line->y, line->x + line->w, line->y + 6);
        x = r.x0, y = r.y0, w = r.x1 - x, hh = r.y1 - y;
        if (w <= 0 || hh <= 0) return NULL;
    }
    if (line) t->s->filled[id] = (uint8_t)line->fill;
    t->s->was[id] = h, t->carded |= under, t->winned |= low;
    for (int j = y; j < y + hh; j++) memcpy(&t->s->px[j][x], &t->s->bg[j][x], (size_t)w * 4);
    t->part[t->np++] = (br_rect){ (short)x, (short)y, (short)w, (short)hh };
    if (!t->fresh) t->out[t->n++] = t->part[t->np - 1];
    t->c = (cv){ t->s->px, x, y, x + w, y + hh };
    return &t->c;
}
static const cv *part(turn *t, int id, int x, int y, int w, int hh, uint64_t h)
{
    return part_or_line(t, id, x, y, w, hh, h, NULL);
}
static void letter_over(const cv *c, const br_pop *p)
{
    const cv r = clip(c, p->x, Y(p->y), p->x + BR_POP, Y(p->y) + BR_POP);
    for (int j = r.y0; j < r.y1; j++) for (int i = r.x0; i < r.x1; i++) {
        const uint32_t s = p->px[(j - Y(p->y)) * BR_POP + i - p->x], a = s >> 24, d = c->p[j][i], q = 255 - a;
        uint32_t o = 0;
        for (int k = 0; k < 24; k += 8) { const uint32_t v = (s >> k & 255) + ((d >> k & 255) * q + 127) / 255; o |= (v > 255 ? 255 : v) << k; }
        c->p[j][i] = o;
    }
}
static void done(turn *t) { if (t->over) cue_panel(&t->c, t->v); if (t->popped) letter_over(&t->c, t->s->pop); }

/* the message's card, after everything else. Come, gone or changed: its whole place is new, the ground between the parts too */
static void card_ground(turn *t)
{
    if (t->s->card.n == t->s->card_was || t->fresh) return;
    for (int j = 0; j < BR_CARD_Y1; j++) memcpy(&t->s->px[j][BR_CARD_X], &t->s->bg[j][BR_CARD_X], (BR_W - BR_CARD_X) * 4);
    t->n = 0, t->out[t->n++] = (br_rect){ BR_CARD_X, 0, BR_W - BR_CARD_X, BR_CARD_Y1 };
}
static void card_over(turn *t)
{
    const br_card *k = &t->s->card;
    if (k->n && (t->carded || t->fresh || k->n != t->s->card_was))
        for (int j = k->y < 0 ? -k->y : 0; j < k->h && k->y + j < BR_H; j++) memcpy(&t->s->px[k->y + j][k->x], k->px + j * k->w, (size_t)(BR_W - k->x < k->w ? BR_W - k->x : k->w) * 4);
    t->s->card_was = k->n;
}

/* ---- a small window, over the list and INFO, under a message. It covers its whole place, so it is drawn anew when it changed itself or something under it did ---- */
static int same_place(const br_rect *a, const br_rect *b) { return a->x == b->x && a->y == b->y && a->w == b->w && a->h == b->h; }
static void win_ground(turn *t) /* where it was: the ground between the parts too */
{
    const br_rect *q = &t->s->win_at;
    if (!q->w || t->fresh || same_place(q, &t->win)) return;
    for (int j = q->y; j < q->y + q->h; j++) memcpy(&t->s->px[j][q->x], &t->s->bg[j][q->x], (size_t)q->w * 4);
    t->out[t->n++] = *q;
    if (q->y < BR_CARD_Y1 && q->x + q->w > BR_CARD_X) t->carded = 1;
}
static void keys_over(turn *t, const br_model *m, const br_deck deck[2])
{
    br_screen *s = t->s;
    const br_keys *k = &m->keys;
    const br_rect *q = &t->win;
    if (!k->up) { s->keys.up = 0; return; }
    int master_key = 0, match[2];
    uint64_t at[2];
    for (int i = 0; i < 2; i++) if (deck[i].master) master_key = deck_key(&deck[i]);
    for (int i = 0; i < 2; i++) {
        const br_deck *d = &deck[i];
        const int key = deck_key(d);
        const uint64_t bpm = cd_bpm_key(d->bpm);
        char tm[16];
        uint64_t h = H0;
        deck_time(d, tm, sizeof tm), match[i] = d->sync || (!d->mt_off && !d->master && br_key_goes(key, master_key));
        H(d->deck), H(d->loaded), H(d->master), H(bpm), H(d->hundredths), H(match[i]), H(d->mt_off), h = hs(h, tm), at[i] = hs(h, d->t ? d->t->key : "");
    }
    if (t->fresh || t->winned || !s->keys.up || s->keys.page != k->page || s->keys.off != k->off || !same_place(q, &s->win_at)) {
        const cv c = { s->px, q->x, q->y, q->x + q->w, q->y + q->h };
        keys_draw(&c, k, deck, match);
        if (!t->fresh) t->out[t->n++] = *q;
    } else {
        for (uint32_t d = s->keys.down ^ k->down, n = 0; d; d &= d - 1, n++) {
            const bk_key b = bk_cap(k->page, __builtin_ctz(d));
            if (n == 6) { /* so many at once: all of it, for the places in out are counted */
                const cv c = { s->px, q->x, q->y, q->x + q->w, q->y + q->h };
                keys_draw(&c, k, deck, match), t->out[t->n++] = *q;
                break;
            }
            const cv c = { s->px, b.x - 2, Y(b.y) - 2, b.x + b.w + 2, Y(b.y) + b.h + 2 };
            keys_draw(&c, k, deck, match), t->out[t->n++] = (br_rect){ (short)c.x0, (short)c.y0, (short)(c.x1 - c.x0), (short)(c.y1 - c.y0) };
        }
        for (int i = 0; i < 2; i++) if (at[i] != s->keys.at[i]) {
            const br_rect r = corner_at(i);
            const cv c = { s->px, r.x, r.y, r.x + r.w, r.y + r.h };
            keys_draw(&c, k, deck, match), t->out[t->n++] = r;
        }
    }
    s->keys.up = 1, s->keys.page = k->page, s->keys.off = k->off, s->keys.down = k->down, memcpy(s->keys.at, at, sizeof at);
}
static void win_over(turn *t, const br_model *m, const br_deck deck[2])
{
    keys_over(t, m, deck);
    if (m->keys.up) { t->s->win_is = 0, t->s->win_at = t->win; return; }
    br_screen *s = t->s;
    const br_win *w = &m->win;
    const br_rect *q = &t->win;
    uint64_t h = H0;
    if (q->w) {
        const br_list *l = &m->l[0];
        const int k = l->sel - l->first;
        h = mixh(h, w, sizeof *w), H(s->held), H(l->total);
        if (w->kind == BW_LOAD) for (int d = 0; d < 4; d++) h = hs(h, s->who[d]);
        if ((w->kind == BW_ASK || (w->kind == BW_MENU && w->menu == BM_TRACK)) && k >= 0 && k < l->n) h = hs(h, l->row[k].title);
        h |= 1;
        if (t->winned || t->fresh || h != s->win_is || !same_place(q, &s->win_at)) {
            const cv c = { s->px, q->x, q->y, q->x + q->w, q->y + q->h };
            win_draw(&c, s, m);
            if (!t->fresh) t->out[t->n++] = *q;
            if (q->y < BR_CARD_Y1 && q->x + q->w > BR_CARD_X) t->carded = 1;
        }
    } else h = 0;
    s->win_is = h, s->win_at = *q;
}

/* ---- INFO over the list. Its parts are drawn as ever, into the picture; what lies under the panel is kept beside (under), so that the panel can move on without the list being drawn anew ---- */
enum { EAR = 36 };
enum { UX = BR_IBX - 20, UH = IB_H + 2, PY = Y(BR_IBY) };
_Static_assert(UH == IB_H + 2 && BR_W - UX == BR_W - BR_IBX + 20, "br_screen.under");
static br_model beside(const br_model *m, int still) /* the list's columns next to it */
{
    br_model o = *m;
    int w, n = 0, x = m->x0;
    memset(o.col, 0, sizeof o.col), memset(o.field, 0, sizeof o.field);
    if (col_x(m, BC_PREVIEW, &w) >= 0) o.col[n++] = (br_col){ BC_PREVIEW, w, "" }, x += w;
    o.col[n++] = (br_col){ BC_BPM, 76, "" }, o.col[n++] = (br_col){ BC_KEY, 56, "" }, x += 132;
    o.col[n++] = (br_col){ BC_TITLE, (still ? BR_IBX - 7 : 1268) - x, "" }, o.ncol = n;
    return o;
}
void br_ib_heading(const br_model *m, int *x0, int *x1)
{
    const br_model b = beside(m, 1);
    int w, e = 0;
    const int ours = col_x(&b, BC_TITLE, NULL), theirs = col_x(m, BC_TITLE, &w);
    *x0 = ours > theirs ? ours : theirs, *x1 = theirs + w; /* the button with the two arrows stands at the end of it, or of the second column */
    if (col_x(m, BC_SUB, &e) < 0) *x1 -= 78;
    if (*x1 > BR_IBX) *x1 = BR_IBX;
    if (theirs < 0 || *x1 <= *x0) *x0 = *x1 = 0;
}
/* the places x0..x1, y0..y1 of the picture made of the list under it, the panel's shadow and the panel. dx BR_IBOUT: the list alone */
static void lay(turn *t, int x0, int y0, int x1, int y1)
{
    br_screen *s = t->s;
    const br_ib *b = &s->ib;
    static uint8_t dark[20]; /* its shadow, by the distance */
    if (!dark[0]) for (int i = 0; i < 20; i++) dark[i] = (uint8_t)(256 * .62f * .5f * erfcf(((float)i + .5f) / (12 * 1.4142f)) + .5f);
    if (x0 < UX) x0 = UX;
    if (y0 < 0) y0 = 0;
    if (x1 > BR_W) x1 = BR_W;
    if (y1 > UH) y1 = UH;
    if (y1 > t->foot) y1 = t->foot;
    if (x1 <= x0 || y1 <= y0) return;
    const int P = BR_IBX + (b->on ? b->dx : BR_IBOUT), e = P + IB_W < x1 ? P + IB_W : x1; /* the panel's left edge, and its right one in here */
    for (int j = y0; j < y1; j++) {
        uint32_t *d = s->px[j];
        const uint32_t *u = s->under[j]; /* its column 0 is UX */
        const int in = j >= PY && j < PY + IB_H && P < BR_W;
        memcpy(d + x0, u + (x0 - UX), (size_t)(x1 - x0) * 4);
        if (!in) continue;
        for (int i = P - 20 > x0 ? P - 20 : x0; i < P && i < x1; i++) d[i] = over(d[i], 0, dark[P - 1 - i]);
        const uint32_t *q = b->px + (j - PY) * IB_W; /* its column 0 is P */
        const int a = P > x0 ? P : x0, cor = j - PY < RND_CARD || j - PY >= IB_H - RND_CARD;
        if (a >= e) continue;
        if (!cor) { memcpy(d + a, q + (a - P), (size_t)(e - a) * 4); continue; }
        for (int i = a; i < e; i++) {
            if (i - P == RND_CARD) { const int f = P + IB_W - RND_CARD < e ? P + IB_W - RND_CARD : e; if (f > i) { memcpy(d + i, q + (i - P), (size_t)(f - i) * 4), i = f - 1; continue; } }
            const float k = ib_corner(i - P, j - PY); /* at its right end the bare card shows in them, whatever the rows under it hold */
            d[i] = k >= 1 ? q[i - P] : over(i - P < RND_CARD ? d[i] : s->bg[j][i], q[i - P], (unsigned)(k * 256));
        }
    }
    if (b->on && b->head >= 0) { /* the place that is listened to: green with headphones beside it, as on WAVEFORM; on the other side of it near the end */
        const cv c = { s->px, x0, y0, x1, y1 };
        const int X = P + b->head, hx = b->head + 10 + EAR > IB_W - 20 ? X - 9 - EAR : X + 10;
        rect(&c, X - 3, PY + 428, 6, 141, 0x000000, .85f), rect(&c, X - 1, PY + 429, 3, 139, 0x19d94f, 1);
        box(&c, hx, PY + 436, EAR, EAR, RND_KEY, 0x07080b, .82f, 0x07080b, .82f, 0), icon(&c, BI_PHONES30, hx + (EAR - 30) / 2, PY + 436 + (EAR - 30) / 2, 0x19d94f);
    }
    if (s->pop && s->pop->n) { const cv c = { s->px, x0 > P ? x0 : P, y0, x1, y1 }; letter_over(&c, s->pop); } /* over the panel as well */
    if (y0 < BR_CARD_Y1) t->carded = 1;
    if (t->win.w && y1 > t->win.y && y0 < t->win.y + t->win.h && x1 > t->win.x && x0 < t->win.x + t->win.w) t->winned = 1;
}
static void info_over(turn *t)
{
    br_screen *s = t->s;
    const br_ib *b = &s->ib, *w = &s->ib_was;
    const uint32_t pop = s->pop ? s->pop->n : 0;
    if (!b->on && !w->on) return;
    if (t->fresh || !w->on) for (int j = 0; j < UH; j++) memcpy(s->under[j], t->fresh ? &s->px[j][UX] : &s->bg[j][UX], sizeof s->under[0]); /* new columns: all of the list's parts are new now */
    for (int i = 0; i < t->np; i++) {
        const br_rect *r = &t->part[i];
        for (int j = r->y; j < r->y + r->h && j < UH && r->x + r->w > UX; j++) { const int x = r->x > UX ? r->x : UX; memcpy(&s->under[j][x - UX], &s->px[j][x], (size_t)(r->x + r->w - x) * 4); }
    }
    /* what of the panel is new */
    int x0 = BR_W, y0 = UH, x1 = 0, y1 = 0;
    const int at = b->on ? b->dx : BR_IBOUT, was = w->on ? w->dx : BR_IBOUT;
    if (t->fresh || b->on != w->on || s->card.n != s->ib_card || pop != s->ib_pop || !same_place(&t->win, &s->win_at)) x0 = UX, x1 = BR_W, y0 = 0, y1 = UH;
    else if (at != was) x0 = UX + (at < was ? at : was), x1 = BR_W, y0 = 0, y1 = UH;
    else {
        if (b->n != w->n && b->x1 > b->x0) x0 = BR_IBX + at + b->x0, x1 = BR_IBX + at + b->x1, y0 = PY + b->y0, y1 = PY + b->y1;
        if (b->head != w->head) for (int k = 0; k < 2; k++) {
            const int h = k ? b->head : w->head, X = BR_IBX + at + h;
            if (h < 0) continue;
            if (X - 10 - EAR < x0) x0 = X - 10 - EAR;
            if (X + 11 + EAR > x1) x1 = X + 11 + EAR;
            if (PY + 426 < y0) y0 = PY + 426;
            if (PY + 571 > y1) y1 = PY + 571;
        }
    }
    for (int i = 0; i < t->np; i++) { const br_rect *r = &t->part[i]; if (!(r->x >= x0 && r->y >= y0 && r->x + r->w <= x1 && r->y + r->h <= y1)) lay(t, r->x, r->y, r->x + r->w, r->y + r->h); }
    if (x0 < UX) x0 = UX;
    if (x1 > BR_W) x1 = BR_W;
    if (y0 < 0) y0 = 0;
    if (y1 > t->foot) y1 = t->foot;
    if (x1 > x0 && y1 > y0) { lay(t, x0, y0, x1, y1); if (!t->fresh) t->out[t->n++] = (br_rect){ (short)x0, (short)y0, (short)(x1 - x0), (short)(y1 - y0) }; }
    s->ib_was = *b, s->ib_card = s->card.n, s->ib_pop = pop;
}

static void paint_decks(turn *t, const br_model *m, const br_deck deck[2])
{
    const cv *c;
    int master_key = 0;
    for (int i = 0; i < 2; i++) if (deck[i].master) master_key = deck_key(&deck[i]);
    for (int i = 0; i < 2; i++) {
        const br_deck *d = &deck[i];
        const int match = d->sync || (!d->mt_off && !d->master && br_key_goes(deck_key(d), master_key)), id = P_STRIP + 4 * i, x = i ? DX1 : DX0;
        const uint64_t bpm = cd_bpm_key(d->bpm);
        const int small=m->view==BV_FILTER && !m->f.page;
        const int pos=strip_pos(d,small?MINI_W:MAP_W);
        const uint32_t tn = d->t ? d->n : 0;
        char tm[16];
        uint64_t h = H0;
        deck_time(d, tm, sizeof tm);
        H(d->loaded), H(tn);
        const uint64_t both = h;
        H(d->deck), H(d->detached), H(match), H(d->mt_off), h = hs(hs(h, d->title), m->caution[i]);
        if (d->t) h = hs(h, d->t->key);
        if (d->t && d->t->service) H(d->t->service), H(d->t->mark);
        const char *other=t->s->other_error[i];
        if (*other) h=hs(h,other);
        const int left=small && !i ? 6 : x, w=small && !i ? 631 : 625;
        if (small && (*other || *m->caution[i] || !d->loaded)) {
            /* The error owns all four areas. Retire the other three
             * cached rectangles even when the same track will return. */
            for (int j=1;j<4;j++) t->s->was[id+j]=0;
            if ((c=part(t,id,left,Y(746),w,48,h))) {
                if (*other) strip_pair(c,d,m->caution[i],other,left,Y(770),w);
                else {
                    number(c,d->deck+1,left+9,Y(755),30,N20B,RND_KEY);
                    text(c,T19,left+50,line(Y(746),48,19),*m->caution[i]?m->caution[i]:"Not loaded",
                         *m->caution[i]?0xff5a4d:0x6d7583,-1,-.28f,0);
                }
                done(t);
            }
            continue;
        }
        if (small) {
            if ((c=part(t,id,left,Y(746),236,48,h))) mini_name(c,d,left,match),done(t);
        } else if ((c=part(t,id,x,Y(707),511,34,h))) {
            if (*other) strip_pair(c,d,m->caution[i],other,x,Y(726),511);
            else strip_name(c,d,i,match,m->caution[i]);
            done(t);
        }
        h=both, H(d->remain), h=hs(h,tm);
        if (small) {
            if ((c=part(t,id+1,left+456,Y(746),82,48,h))) mini_time(c,d,left,tm),done(t);
        } else if ((c=part(t,id+1,x,Y(741),113,54,h))) strip_time(c,d,i),done(t);
        h=both, H(pos), H(d->wave_rgb), H(nt_soft3);
        if (!small && d->t) H(d->t->hot);
        H(d->stems.scaled); if (d->stems.scaled) H(d->stems.scale);
        if ((c=part(t,id+2,small?left+236:x+113,small?Y(746):Y(741),small?220:398,small?48:54,h)))
            strip_map(c,d,small?left+242:map_x(i),pos,small),done(t);
        h=both, H(d->master), H(bpm), H(d->hundredths);
        if (small) {
            if ((c=part(t,id+3,left+538,Y(746),w-538,48,h))) mini_bpm(c,d,left,w),done(t);
        } else {
            if (d->t && d->t->variable) H(d->rate);
            if ((c=part(t,id+3,x+511,Y(707),114,88,h))) strip_bpm(c,d,i),done(t);
        }
    }
}
/* Reader only. Check complete names, including the part that may scroll
 * into view. Printable ASCII is present in every wide face. */
static int mt_letters(int f, const char *s)
{
    while (*s) {
        if ((unsigned char)*s < 128) { ++s; continue; }
        const unsigned cp = next_cp(&s);
        if (!glyph_of(f, cp)) return 0;
    }
    return 1;
}
int br_list_letters(const br_model *m)
{
    if (m->view != BV_LIST && m->view != BV_PANES) return 1;
    for (int i=0; i<m->ncol; i++) if (!mt_letters(H15,m->col[i].name)) return 0;
    for (int i=0; i<2; i++) if (!mt_letters(T19,m->caution[i])) return 0;
    const int size = m->font>=0 && m->font<3 ? m->font : 0;
    const int title=SZ[size].t, sub=SZ[size].s, rh=br_rowh(m);
    const int panes=m->view==BV_PANES;
    const int show_title=panes || !col_field(m,BC_TITLE);
    const int show_sub=!panes && col_x(m,BC_SUB,NULL)>=0 && strcmp(col_name(m,BC_SUB),"Rating");
    for (int p=0;p<=panes;p++) {
        const br_list *l=m->l+p;
        if (panes && !mt_letters(H15,l->head)) return 0;
        const int top=br_list_top(m,p), end=top+br_list_height(m);
        for (int k=0;k<l->n;k++) {
            const int y=(l->first+k)*rh;
            const br_row *r=l->row+k;
            if (y>=end || y+rh<=top || !r->held) continue;
            if (show_title && !mt_letters(title,r->title)) return 0;
            if (show_sub && !mt_letters(sub,r->sub)) return 0;
            if (!panes) for (int i=0;i<m->ncol;i++) if (m->field[i]) {
                const int at=br_fslot(m->col[i].id);
                if (at>=0 && !mt_letters(sub,m->val[k][at])) return 0;
            }
        }
    }
    if (m->win.kind == BW_SORT)
        for (int i=0;i<m->win.n;i++) if (!mt_letters(T24,m->win.item[i])) return 0;
    const br_info *f=&m->info;
    return !f->on || !f->have || (mt_letters(title,f->title) && mt_letters(sub,f->artist) &&
        mt_letters(sub,f->album) && mt_letters(sub,f->genre) && mt_letters(sub,f->comment) &&
        mt_letters(sub,f->color_name));
}
int br_mt_letters(const br_mytag *p)
{
    for (int i = 0; i < 4; i++) {
        const br_mt_group *g = p->group + i;
        if (!mt_letters(T22, g->name)) return 0;
        for (int j = 0; j < g->n; j++) if (!mt_letters(T19, g->item[j].name)) return 0;
    }
    return 1;
}
static void mt_header(const cv *c, const br_mytag *p, const mt_screen *s, int master)
{
    raised(c, 6, 0, 356, 45, RND_KEY);
    solid(c, 184, 3, 175, 39, RND_TAG);
    text(c, F16, 96.5f, line(3, 39, 16), "BPM / Key", 0xcdd4de, 0, 0, 0);
    text(c, L16, 271.5f, line(3, 39, 16), "My Tag", 0xffffff, 0, 0, 0);
    const uint32_t orange = master ? 0xff8a2b : 0x626a75;
    box(c, 900, 1, 224, 40, RND_KEY, orange, .16f, orange, .16f, 0);
    box(c, 900, 1, 224, 40, RND_KEY, orange, 1, orange, 1, 1);
    text(c, H15, 1012, line(1, 40, 15), "Tags of the master deck", master ? 0xffb36b : DIM, 0, 0, 0);
    raised(c, 1136, 0, 114, 41, RND_KEY);
    if (s->reset_ms) {
        cv fill = clip(c, 1136, 0, 1136 + 114 * s->reset_ms / 1000, 41);
        solid(&fill, 1136, 0, 114, 41, RND_KEY);
    }
    text(c, F16, 1193, line(0, 41, 16), s->reset_ms ? "Reset" : "Reset  1s", p->reset_off ? DIM : INK, 0, 0, 0);
}
static void mt_heading(const cv *c, int y, const char *title, int on, int any)
{
    const uint32_t track = on ? 0x1f7bff : 0x4a505b, knob = on ? 0xffffff : 0xc3cad5;
    box(c, 22, y + 4, 44, 24, 12, track, 1, track, 1, 0);
    box(c, on ? 44 : 24, y + 6, 20, 20, 10, knob, 1, knob, 1, 0);
    text(c, T22, 78, line((float)y + 2, 28, 22), title, on ? INK : DIM, -1, -.44f, 176);
    y += 42;
    box(c, 22, y, 136, 36, RND_KEY, 0x20252d, 1, 0x20252d, 1, 0);
    box(c, 22, y, 136, 36, RND_KEY, 0xffffff, .09f, 0xffffff, .09f, 1);
    if (on) solid(c, 22 + 68 * any, y, 68, 36, RND_KEY);
    else raised(c, 22 + 68 * any, y, 68, 36, RND_KEY);
    text(c, H15, 56, line((float)y, 36, 15), "And", any ? DIM : INK, 0, 0, 0);
    text(c, H15, 124, line((float)y, 36, 15), "Or", any ? INK : DIM, 0, 0, 0);
}
static void paint_tags(turn *t, const br_mytag *p)
{
    const mt_screen *s = &t->s->tags;
    const mt_layout l = mt_place(p);
    const mt_choices v = s->preview ? s->want : mt_selected(p);
    const int master = s->master.track && (v.on[0] || v.on[1] || v.on[2] || v.on[3]);
    const cv *c;
    uint64_t h = H0;
    H(master), H(s->reset_ms), H(p->reset_off);
    if ((c = part(t, P_FILTER, 0, 0, BR_W, 50, h))) mt_header(c, p, s, master);
    /* Each band owns its divider and the last owns the unused tail. Changing
     * the lengths or scroll invalidates all four, including newly blank space. */
    h = H0, H(l), H(s->scroll);
    const uint64_t layout = h;
    for (int i = 0; i < 4; i++) {
        const br_mt_group *g = &p->group[i];
        const mt_band b = l.band[i];
        const int y = b.top - s->scroll, y0 = y < MT_Y0 ? MT_Y0 : y;
        const int y1 = i == 3 || y + b.h > MT_Y1 ? MT_Y1 : y + b.h;
        h = layout;
        if (y1 <= y0) { t->s->was[i] = 0; continue; }
        h = hs(h, g->name), H(g->n), H(v.on[i]), H(v.any[i]);
        for (int j = 0; j < g->n; j++) {
            h = hs(h, g->item[j].name), H(v.chosen[i][j]), H(s->master.mark[i][j]);
        }
        if (!(c = part(t, i, 16, Y(y0), 1238, y1 - y0, h))) continue;
        if (i) rect(c, 22, Y(y), 1230, 1, 0xffffff, .08f);
        mt_heading(c, Y(y) + mt_inset(b), g->name, v.on[i], v.any[i]);
        for (int j = 0; j < g->n; j++) {
            const int x = MT_X + j % MT_COLS * MT_PITCH, top = Y(b.first + j / MT_COLS * l.pitch - s->scroll);
            if (top + MT_BUTTON_H <= c->y0 || top >= c->y1) continue;
            const int chosen = v.chosen[i][j];
            if (chosen) solid(c, x, top, MT_BUTTON_W, MT_BUTTON_H, RND_KEY);
            else button(c, x, top, MT_BUTTON_W, MT_BUTTON_H);
            if (!v.on[i]) box(c, x, top, MT_BUTTON_W, MT_BUTTON_H, RND_KEY, 0x101217, chosen ? .4f : .15f, 0x101217, chosen ? .4f : .15f, 0);
            if (s->master.mark[i][j]) box(c, x, top, MT_BUTTON_W, MT_BUTTON_H, RND_KEY, 0xff8a2b, 1, 0xff8a2b, 1, 2);
            const char *label = g->item[j].name;
            const float w = width(T19, label, -.285f);
            text(c, T19, (float)x + (w > 134 ? 6 : (146 - w) / 2), line((float)top, 48, 19), label,
                 v.on[i] ? chosen ? 0xffffff : INK : chosen ? 0xcdd4de : DIM, -1, -.285f, (float)x + 140);
        }
    }
    if ((c = part(t, P_BAR0, 1254, Y(MT_Y0), 8, MT_Y1 - MT_Y0, layout)) && l.limit) {
        const int len = MT_Y1 - MT_Y0 - 20, size = len * len / (len + l.limit);
        box(c, 1256, Y(MT_Y0) + 10 + (len - size) * s->scroll / l.limit, 4, size, RND_BAR, 0xffffff, .44f, 0xffffff, .44f, 0);
    }
}
static void paint_filter(turn *t, const br_model *m)
{
    const cv *c;
    uint64_t h = H0;
    if ((c = part(t, P_FILTER, 0, 0, BR_W, 50, h))) tabs(c);
    H(m->f.master), H(m->f.bpm), H(m->f.bpm_on), H(m->f.range);
    if ((c = part(t, P_FILTER + 1, 8, Y(122), 1258, 157, h))) filter_bpm(c, m);
    h = H0, H(m->f.master), H(m->f.master_off), H(m->f.master_fallback), H(m->f.key), H(m->f.key_on), H(m->f.classic);
    if ((c = part(t, P_FILTER + 2, 8, Y(279), 1258, 221, h))) filter_key(c, m);
    h = H0, H(m->f.rating), H(m->f.rating_on), H(m->f.color_on), H(m->f.color);
    if ((c = part(t, P_FILTER + 3, 8, Y(502), 1258, 214, h))) filter_rest(c, m);
}
/* where the chosen name of the open list stands; 0: there is none */
static int name_place(const br_screen *s, const br_model *m, int *x0, int *x1)
{
    int w, x;
    const br_list *l = &m->l[0];
    if (l->sel < l->first || l->sel >= l->first + l->n || !l->row[l->sel - l->first].held) return 0;
    if (m->view == BV_PANES) { *x0 = name_icon(l->kind, l->row[l->sel - l->first].icon) == -1 && !l->row[l->sel - l->first].dot ? 113 : 149, *x1 = 694; return !l->tracks; }
    if (col_field(m, BC_TITLE) || (x = col_x(m, BC_TITLE, &w)) < 0) return 0;
    const int limit = download_at(s, m, 0, l->sel, 0).limit;
    *x0 = x + 41, *x1 = limit ? limit : x + w - 14;
    return *x1 > *x0;
}
/* how far it has rolled now. A second and a half of rest, then once round at 70 px a second; three times, then it stands: nothing is drawn any more */
static int rolled(br_screen *s, const br_model *m)
{
    int x0, x1;
    if (!s->now || (m->view != BV_LIST && m->view != BV_PANES) || !name_place(s, m, &x0, &x1)) { s->roll_is = 0; return 0; }
    const char *n = m->l[0].row[m->l[0].sel - m->l[0].first].title;
    const float w = width(SZ[FT].t, n, -.36f);
    uint64_t h = hs(H0, n);
    H(m->l[0].sel), H(x0), H(x1), H(FT);
    if (w <= (float)(x1 - x0) + .5f) { s->roll_is = 0; return 0; }
    if (h != s->roll_is) { s->roll_is = h, s->roll_t0 = s->now; return 0; }
    const int64_t all = (int)ceilf(w) + ROLL_GAP, turn_ms = 1500 + all * 1000 / 70, at = s->now - s->roll_t0;
    if (at < 0 || at >= 3 * turn_ms) return 0;
    const int64_t in = at % turn_ms - 1500;
    return in <= 0 ? 0 : (int)(in * 70 / 1000);
}
static void paint_lists(turn *t, const br_model *m)
{
    const view *v = t->v;
    const cv *c;
    const int panes = m->view == BV_PANES, no_tags = m->tag && !m->l[0].total;
    uint64_t h = H0;
    if (m->menu_n >= 0) {
        H(m->menu_n), H(m->menu_sel), H(m->menu_top), H(m->entered), H(m->menu), H(m->bank);
        if ((c = part(t, P_LEFT, 6, Y(70), 94, 630, h))) left(c, v), done(t);
    }
    for (int p = 0; p <= panes; p++) {
        const br_list *q = &m->l[p];
        /* the card, and where its scroll bar begins. The parts lie 1 px inside a pane's card; the full list's 2 px outside it, for the finger preview's frame */
        const int x = !panes ? v->cx : p ? 721 : 104, w = !panes ? v->cw : p ? 547 : 612, bar_x = !panes ? (v->end ? v->end : 1260) : q->total <= PAGE ? x + w - 1 : p ? 1260 : 708, x0 = panes ? x + 1 : x - 2;
        h = H0;
        if (panes) {
            const int less = q->tracks && q->filter;
            H(less);
            if (less) H(q->total);
            if ((c = part(t, P_HEAD0 + p, x0, Y(72), w - 2, 57, hs(h, q->head)))) {
                const float e = text(c, H15, p ? 730 : 113, line((float)Y(91), 18, 15), q->head, HEADC, -1, 0, 0);
                if (less) filtered_label(c, e + 11, e + 11, (float)(x0 + w - 5), q->total);
                done(t);
            }
        } else {
            const int sorts = m->win.kind == BW_SORT;
            H(sorts), H(m->col), H(m->field), H(m->ncol), H(q->sort), H(q->desc), H(q->total), H(q->filter), H(v->end);
            if ((c = part(t, P_HEAD0, x0, Y(70), v->end ? v->end - x0 : w + 4, 59, h))) list_head(c, v), done(t);
        }
        const int first = q->top / RH, off = q->top % RH;
        if (!p && (q->sel < first || q->sel > first + PAGE + 1)) t->s->roll_row = 0; /* the chosen row is out of sight: when it is back, all of it is new, not only its name */
        for (int i = 0; i < PAGE + 2; i++) { /* 12 rows show in part when the list stands between two */
            const int y = ROW_Y + i * RH - off, y0 = y < ROW_Y ? ROW_Y : y, end = t->foot < ROW_Y + ROWS_H ? t->foot : ROW_Y + ROWS_H, y1 = y + RH > end ? end : y + RH;
            h = H0;
            H(y), H(y0), H(y1), H(bar_x);
            if (!panes) H(m->col), H(m->field), H(m->x0);
            if (!no_tags) h = row_hash(h, v, p, first + i);
            const download dl = download_at(t->s, m, p, first + i, y);
            if (dl.w) H(dl.x), H(dl.w), H(dl.y), H(dl.mark), H(m->media);
            const int filtered = q->tracks && q->filter && !q->total;
            const int none = !no_tags && (q->empty || filtered) && !q->total && i == PAGE / 2, sel = !p && q->total && first + i == q->sel;
            H(none); if (none) H(filtered);
            uint64_t still = 0; /* the row without its rolling */
            if (sel && y1 <= y0) t->s->roll_row = 0; /* below the last row that shows: as above */
            if (sel) { still = mixh(mixh(h, &t->lay, 8), &t->win, sizeof t->win) | 1; H(v->roll); }
            const int id = (p ? P_ROW1 : P_ROW0) + i;
            const int moved = dl.w && t->s->filled[id] != dl.fill;
            if (!(c = part_or_line(t, id, x0, y0, bar_x - x0, y1 - y0, h, dl.w ? &dl : NULL))) continue;
            if (sel) {
                int a, b;
                if (!moved && !t->fresh && !t->over && !t->popped && t->s->roll_row == still && name_place(t->s, m, &a, &b)) t->out[t->n - 1].x = (short)a, t->out[t->n - 1].w = (short)(b - a); /* only the name has moved */
                t->s->roll_row = t->over || t->popped ? 0 : still;
            }
            if (no_tags) empty_tags(c);
            else if (none && filtered) text(c, E18, x+w*.5f, line((float)y, RH, 18), "No tracks match the filter", HEADC, 0, 0, 0);
            else if (none) empty(c, x, w);
            else if (panes) pane_row(c, v, p, first + i, y, &dl);
            else track_row(c, v, first + i, y, &dl);
#if BR_STEM_MARKS
            int k=first+i-q->first;
            if (k>=0 && k<q->n && q->row[k].held && q->row[k].stem)
                stem_tiles(c,m,p,y,bar_x,q->row[k].stem);
#endif
            if (dl.w) download_line(c, &dl);
            if (y1 > Y(702) - RND_CARD) corners(c, t->s->bg, x, LIST_Y, w, LIST_H, RND_CARD);
            done(t);
        }
        h = H0, H(q->total), H(q->top);
        if ((c = part(t, P_BAR0 + p, bar_x, ROW_Y, v->ib ? 0 : panes ? x + w - 1 - bar_x : 1270 - bar_x, t->foot < ROW_Y + ROWS_H ? t->foot - ROW_Y : ROWS_H, h))) { thumb(c, bar_x, q->total, q->top); if (v->cue_i >= 0) bar(c, x + 2, ROW_Y + v->cue_i * RH - q->top, w - 4, 0); done(t); }
    }
}
#include "innerdraw.h"
int br_paint(br_screen *s, const br_model *is, const br_look look[2][BR_ROWS], const br_deck deck[2], const br_big *big, br_rect *out)
{
    uint64_t h = H0;
    static br_model next, low, other;
    if (is->view != BV_LIST && !br_folder_file(is)) s->ib.on = 0;
    if (is->keys.up && (!is->search || is->win.kind)) other = *is, other.keys.up = 0, is = &other; /* never both, and nowhere else */
    /* the chosen row lies under Select Deck To Load: the list stands higher for so long, that the DJ sees what he loads. (No finger reaches it meanwhile) */
    if (is->win.kind == BW_LOAD && is->view == BV_LIST && is->l[0].sel >= 0) {
        const int top = br_list_top(is, 0);
        if (top != is->l[0].top) low = *is, low.l[0].top = top, is = &low;
    }
    const int beside_list = s->ib.on && is->view == BV_LIST;
    if (beside_list) next = beside(is, s->ib.still);
    const br_model *m = beside_list ? &next : is;
    view v = { .m = m, .ib = beside_list ? 1 + s->ib.still : 0, .end = beside_list && s->ib.still ? BR_IBX + RND_CARD : 0, .look = look, .d = deck, .big = big, .bg = s->bg, .cx = m->x0 ? 104 : 8, .cue_i = -1 };
    turn t = { .s = s, .v = &v, .out = out, .win = win_place(m), .foot = m->keys.up ? Y(BK_Y0) : BR_H };
    v.cw = 1268 - v.cx, RH = br_rowh(m), FT = m->font >= 0 && m->font < 3 ? m->font : 0;
    const int menu = m->menu_n < 0, x0 = m->x0 != 0;
    H(m->view), H(m->frame), H(menu), H(x0), H(RH), H(FT);
    if (m->frame) H(m->tag), H(m->search);
    if (m->view == BV_PANES) H(s->ib.on);
    if (m->view == BV_FILTER) H(m->f.page);
    if ((h | 1) != s->bg_is) { /* another layout: all of it anew */
        s->bg_is = h | 1;
        ground(s, m);
        memcpy(s->px, s->bg, sizeof s->px), memset(s->was, 0, sizeof s->was), s->roll_row = 0;
        t.fresh = 1;
    }
    t.lay = s->bg_is;
    /* the finger preview: only over the full list, with its track in sight */
    const br_list *l = &m->l[0];
    for (int i = 0; m->view == BV_LIST && m->cue_on && m->cue_id && i < l->n; i++) {
        const int num = l->first + i, y = ROW_Y + num * RH - l->top;
        if (l->row[i].id != m->cue_id || y < ROW_Y - RH / 2 || y > ROW_Y + ROWS_H - RH / 2) continue;
        v.cue_i = num, v.cue_h = CUE_H, v.cue_y = y - CUE_H >= 2 ? y - CUE_H : y + RH; /* above the row; where the stock header would be in the way, below it */
        v.cue_0 = v.cue_y < y ? v.cue_y : y, v.cue_1 = v.cue_y < y ? y + RH : v.cue_y + CUE_H;
        if (v.ib) { v.cue_0 = v.cue_1 = -1000; break; } /* INFO is there: the place shows in the row's own wave, as on the stock screen, and in INFO's when it is that track */
        h = H0, H(v.cue_y), H(m->cue_pos), H(m->cue_id), H(look[0][i].wave_n), H(m->medium_rgb), H(v.cx);
        if (big && big->n && big->id == m->cue_id) H(big->n);
        t.cue = h | 1;
        break;
    }
    v.roll = v.cue_i >= 0 || s->pop ? 0 : rolled(s, m);
    card_ground(&t), win_ground(&t);
    paint_decks(&t, m, deck);
    if (m->frame) { /* ground only, including empty control groups */
        if (t.fresh) out[0]=(br_rect){0,0,BR_W,BR_H}, t.n=1;
        return t.n;
    }
#if BR_SHORT
    if (m->view==BV_SHORT) paint_short(&t,&m->shortcut);
    else
#endif
#if BR_SOURCE
    if (m->view==BV_SOURCE) paint_source(&t,&m->source);
    else if (m->view==BV_BEFORE) { /* ground only */ }
    else
#endif
    if (m->view != BV_FILTER) paint_lists(&t, m);
    else if (m->f.page) paint_tags(&t, &m->f.mytag);
    else paint_filter(&t, m);
    info_over(&t);
    win_over(&t, m, deck);
    card_over(&t);
    if (t.fresh) out[0] = (br_rect){ 0, 0, BR_W, BR_H }, t.n = 1;
    return t.n;
}

/* ---- the finger preview's wave from the analysis ---- */
void br_big_make(const ns_track *t, br_big *o)
{
    static const uint32_t MEMC[9] = { 0xff1e1e, 0xff1ecb, 0xff1e1e, 0xff8c1e, 0xffe11e, 0x00e61e, 0x1ee6ff, 0x1f6bff, 0xa020ff };
    memset(o, 0, sizeof *o);
    if (!t || t->n <= 0) return;
    const double len = t->n / COLS_S;
    const nt_wave w = nt_columns(t, NT_RGB);
    o->rgb = w.nov > 0, o->only_rgb = o->rgb && !t->nov;
    if (o->rgb) memcpy(o->color, w.overview, sizeof o->color);
    float top = 1, h[BR_BIG][3];
    memset(h, 0, sizeof h);
    for (int i = 0; i < BR_BIG && t->nov > 0; i++) {
        const int a = (int)((int64_t)i * t->nov / BR_BIG);
        static const float G[3] = { .362f, .170f, .190f }; /* how high the stock overview draws each (cards.c) */
        float s = 0;
        for (int k = 0; k < 3; k++) h[i][k] = s += (float)t->ov[a * 3 + k] * G[k];
        if (s > top) top = s;
    }
    for (int i = 0; i < BR_BIG; i++) for (int k = 0; k < 3; k++) o->h[i][k] = (uint8_t)(h[i][k] * 250 / top + .5f);
    const track_data *td = &t->td;
    cd_marks(t, BR_BIG, o->ph, &o->nph, o->notch, &o->nnotch);
    for (int i = 0; i < 8; i++) if (td->hot >> i & 1 && td->hot_ms[i] / 1000.0 <= len) o->hot[i].on = 1, o->hot[i].loop = t->hot_loop >> i & 1, o->hot[i].rgb = td->hot_rgb[i] ? td->hot_rgb[i] : 0x28e214, o->hot[i].x = (float)(td->hot_ms[i] / 1000.0 / len);
    for (int i = 0; i < t->nmem && i < 32; i++) if (t->mem_ms[i] / 1000.0 <= len) o->mem[o->nmem].x = (float)(t->mem_ms[i] / 1000.0 / len), o->mem[o->nmem++].rgb = MEMC[t->mem_col[i] < 9 ? t->mem_col[i] : 0];
}
