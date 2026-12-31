/* SPDX-License-Identifier: GPL-3.0-only
 * Our card for a message of the stock program (design P-2, docs/az-mods-2/panels): over the right half, blue for information, amber for a caution, red for an error, the deck's own words
 * with its own line breaks. Drawn by the processor into one picture with the dark edge that parts it from what lies under it. Plain data in; no memory of EP147, no X,
 * no GL. In msgrun.c, for WAVEFORM and BROWSE alike. */
#ifndef NS_MSGCARD_H
#define NS_MSGCARD_H
#include <math.h>
#include <string.h>
#include "info.h"
#include "msgrun.h"
#include "msg_box.h"
#include "title_text.h"
#if __has_include("round.h")
#include "round.h"
#endif
#ifndef RND_CARD
#define RND_CARD 22
#define RND_KEY 11
#define FINE(now, finer) (now)
#endif
#define MC_TEXT 92    /* the words begin here, in the card */
#define MC_END 605
#define MC_ROWS 6
typedef struct { const char *a, *b; } mc_row;
static float mc_width(int small, const char *a, const char *b) /* -1: a letter is not in the font */
{
    float w = 0;
    in_sign g;
    while (a < b) { const unsigned c = next_cp(&a); if (c < 32 || !in_letter(small, c, &g)) return -1; w += g.adv; }
    return w;
}
/* Japanese and Chinese don't need spaces between words. Break only on
 * character boundaries. Keep closing punctuation with the preceding word. */
static int mc_cjk(unsigned c)
{
    return (c>=0x3000 && c<=0x9fff) || (c>=0xac00 && c<=0xd7a3) ||
           (c>=0xf900 && c<=0xfaff) || (c>=0xff01 && c<=0xffef);
}
static int mc_line(int small, const char *a, float room, mc_row *r, int most)
{
    const char *end = a + strlen(a);
    int k = 0;
    while (a < end) {
        if (k == most) return 0;
        const char *b = a, *p = a;
        unsigned prev = 0;
        float w = 0;
        while (p < end) {
            const char *before = p;
            const unsigned cp = next_cp(&p);
            in_sign g;
            if (cp < 32 || !in_letter(small, cp, &g)) return 0;
            if (!g.adv) { if (p == end) b = end; continue; }
            if (cp == ' ' || ((mc_cjk(prev) || mc_cjk(cp)) && prev != 0x300c && prev != 0xff08 &&
                cp != 0x3001 && cp != 0x3002 && cp != 0x300d && cp != 0xff09 && cp != 0xff0c &&
                cp != 0xff01 && cp != 0xff1f && cp != '.' && cp != ',')) b = before;
            w += g.adv;
            if (w > room) break;
            if (p == end) b = end;
            prev = cp;
        }
        while (b > a && b[-1] == ' ') b--;
        if (b == a) return 0;
        r[k++] = (mc_row){ a, b };
        for (a = b; *a == ' ';) a++;
    }
    return k;
}
/* the deck's lines, as they are; one that has no room in rows of about the same length, so that no word stands alone. 0: it cannot be shown so */
static int mc_wrap(int small, int n, const char line[][MB_LEN], float room, mc_row r[MC_ROWS])
{
    int k = 0;
    for (int i = 0; i < n; i++) {
        mc_row t[MC_ROWS];
        const int m = mc_line(small, line[i], room, &r[k], MC_ROWS - k);
        if (!m) return 0;
        for (float w = room - 8; m > 1 && mc_line(small, line[i], w, t, m) == m; w -= 8) memcpy(&r[k], t, sizeof *t * (size_t)m);
        k += m;
    }
    return k;
}
static void mc_put(uint32_t *d, uint32_t k, float a)
{
    if (a <= 0) return;
    const unsigned s = (unsigned)(a >= 1 ? 256 : a * 256 + .5f), q = 256 - s;
    *d = ((((k & 0xff00ff) * s + (*d & 0xff00ff) * q) >> 8) & 0xff00ff) | ((((k & 0xff00) * s + (*d & 0xff00) * q) >> 8) & 0xff00);
}
static uint32_t mc_mix(uint32_t a, uint32_t b, float t)
{
    uint32_t o = 0;
    for (int s = 0; s < 24; s += 8) o |= (uint32_t)((float)(a >> s & 255) * (1 - t) + (float)(b >> s & 255) * t + .5f) << s;
    return o;
}
static float mc_cov(float d) { return d <= -.5f ? 1 : d >= .5f ? 0 : .5f - d; }
static float mc_box(float x, float y, float w, float h, float r) /* how far outside a rounded box from 0,0 */
{
    const float dx = fabsf(x - w / 2) - w / 2 + r, dy = fabsf(y - h / 2) - h / 2 + r, ax = dx > 0 ? dx : 0, ay = dy > 0 ? dy : 0, m = dx > dy ? dx : dy;
    return sqrtf(ax * ax + ay * ay) + (m < 0 ? m : 0) - r;
}
static float mc_seg(float px, float py, float ax, float ay, float bx, float by)
{
    const float dx = bx - ax, dy = by - ay;
    float t = ((px - ax) * dx + (py - ay) * dy) / (dx * dx + dy * dy);
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    return hypotf(px - ax - t * dx, py - ay - t * dy);
}
static void mc_text(mc_pic *o, int small, float x, int base, const char *a, const char *b, uint32_t k)
{
    in_sign g;
    while (a < b) {
        if (!in_letter(small, next_cp(&a), &g)) return;
        const int X = (int)floorf(x + g.dx + .5f), Y = base + (int)g.dy;
        for (int j = 0; j < g.h; j++) for (int i = 0; i < g.w; i++)
            if (g.b[j * g.w + i] && X + i >= 0 && X + i < MC_W && Y + j >= 0 && Y + j < MC_H) mc_put(&o->px[Y + j][X + i], k, (float)g.b[j * g.w + i] / 255.f);
        x += g.adv;
    }
}
/* deck: 0..3 it is about this one, and says so; -1. 0: our letters cannot show it, or it has no room: the stock screen has to */
static int mc_draw(mc_pic *o, int n, const char raw[][MB_LEN], int kind, int deck)
{
    /* Keep the original box and its checksum intact. All wrap trials and
     * the final blit share this one display copy. */
    char line[MB_LINES][MB_LEN];
    if (n < 1 || n > MB_LINES) return 0;
    for (int i = 0; i < n; i++) {
        size_t len = strnlen(raw[i], MB_LEN);
        if (len == MB_LEN) return 0;
        memcpy(line[i], raw[i], len+1);
        title_compose(line[i]);
    }
    const int x0 = deck >= 0 ? MC_TEXT + 52 : MC_TEXT;
    mc_row r[MC_ROWS];
    int small = 0, k = mc_wrap(0, n, line, (float)(MC_END - x0), r);
    if (!k || k > 3) small = 1, k = mc_wrap(1, n, line, (float)(MC_END - x0), r);
    const int lh = small ? 22 : 28, all = k * lh + 28, H = all < 92 ? 92 : all;
    if (!k || H + 2 * MC_EDGE > MC_H) return 0;
    const uint32_t top = kind==MB_INFO ? 0x287ce8 : kind==MB_ERROR ? 0xd92c24 : 0xffb43a;
    const uint32_t foot = kind==MB_INFO ? 0x1857bc : kind==MB_ERROR ? 0xc4201a : 0xf79a1c;
    const uint32_t ink = kind==MB_CAUTION ? 0x1b1000 : 0xffffff;
    o->h = H + 2 * MC_EDGE, o->deck = deck;
    for (int y = 0; y < o->h; y++) for (int x = 0; x < MC_W; x++) {
        uint32_t *d = &o->px[y][x];
        *d = 0x05070a; /* SC_BG */
        const float fx = (float)(x - MC_EDGE) + .5f, fy = (float)(y - MC_EDGE) + .5f, t = fy / (float)H, s = mc_box(fx, fy, MC_CW, (float)H, RND_CARD), in = mc_cov(s);
        if (in <= 0) continue;
        if (fx < 72) mc_put(d, mc_mix(top, foot, t), in);
        else mc_put(d, mc_mix(0x17191e, 0x0e1014, t), in);
        mc_put(d, 0xffffff, FINE(.24f, .15f) * (in - mc_cov(s + 1)));
        if (fx < 72 && kind==MB_INFO) {
            const float v = fy - H*.5f;
            float e = fminf(mc_seg(fx,v,23,0,32,9), mc_seg(fx,v,32,9,50,-10));
            mc_put(d, ink, mc_cov(e-2.4f));
        } else if (fx < 72) { /* the triangle, 36 px */
            const float u = (fx - 18) / 1.5f, v = (fy - ((float)H - 36) / 2) / 1.5f;
            const float e = fminf(fminf(mc_seg(u, v, 12, 4, 21.5f, 20), mc_seg(u, v, 21.5f, 20, 2.5f, 20)), fminf(mc_seg(u, v, 2.5f, 20, 12, 4), fminf(mc_seg(u, v, 12, 10, 12, 14.5f), hypotf(u - 12, v - 17.3f))));
            mc_put(d, ink, mc_cov((e - 1.1f) * 1.5f));
        } else if (deck >= 0) { /* its number, as on its card */
            const float by = ((float)H - 36) / 2, q = mc_cov(mc_box(fx - MC_TEXT, fy - by, 36, 36, RND_KEY)), g = (fy - by) / 36;
            mc_put(d, deck > 1 ? mc_mix(FINE(0xffffff, 0xf4f6f9), FINE(0xd5dae2, 0xdde2e9), g) : mc_mix(FINE(0x4a9dff, 0x3f93fa), FINE(0x2079f0, 0x2a80f1), g), q);
        }
    }
    if (deck >= 0) { const char c[2] = { (char)('1' + deck), 0 }; mc_text(o, 0, (float)(MC_EDGE + MC_TEXT + 18) - mc_width(0, c, c + 1) / 2, MC_EDGE + H / 2 + 8, c, c + 1, 0x04101f); }
    for (int i = 0; i < k; i++) mc_text(o, small, (float)(MC_EDGE + x0), MC_EDGE + (H - k * lh) / 2 + i * lh + (small ? 17 : 22), r[i].a, r[i].b, 0xffffff);
    return 1;
}
#endif
