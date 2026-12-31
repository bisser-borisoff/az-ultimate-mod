/* SPDX-License-Identifier: GPL-3.0-only */
#include "cards.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "card_fonts.h"
#include "atlas.h"
#include "ctl.h"
#include "keycode.h"
#include "round.h"

/* ---- the lights: a mode button's cell is R, G, B, 0; the cells of the second pages are lime with every other one dark lime ---- */
int pad_mode(const uint8_t *f, int len, int side)
{
    if (!f || side < 0 || side > 1) return PM_UNKNOWN;
    const int o = side ? 0x38 : 0;
    if (len < o + 0x1e) return PM_UNKNOWN;
    f += o;
    static const uint8_t AT[4] = { 0x0e, 0x12, 0x16, 0x1a };
    for (int i = 0; i < 4; i++)
        if (f[AT[i]] == 0x9b && f[AT[i] + 1] == 0xff) return i * 2 + 1;
    if (f[0x0e] == 0x98 && f[0x0f] == 0xff) return PM_HOTCUE;
    if (f[0x12] == 0xd1) return PM_BEATLOOP;
    if (f[0x18] == 0xff) return PM_SLIPLOOP;
    if (f[0x1a] == 0xff) return PM_BEATJUMP;
    return PM_UNKNOWN;
}

/* ---- the painter ---- */
typedef struct { uint32_t (*p)[CD_W]; int x0, y0, x1, y1; } cv; /* a card's picture and the part that may change */
static void put(const cv *c, int x, int y, uint32_t rgb, float a)
{
    if (x < c->x0 || y < c->y0 || x >= c->x1 || y >= c->y1 || a <= 0) return;
    uint32_t *d = &c->p[y][x];
    if (a >= 1) { *d = rgb; return; }
    const int k = (int)(a * 256 + .5f), q = 256 - k;
    const uint32_t rb = (((rgb & 0xff00ff) * (unsigned)k + (*d & 0xff00ff) * (unsigned)q) >> 8) & 0xff00ff, g = (((rgb & 0xff00) * (unsigned)k + (*d & 0xff00) * (unsigned)q) >> 8) & 0xff00;
    *d = rb | g;
}
static uint32_t mix(uint32_t a, uint32_t b, float t) /* t 0: a */
{
    uint32_t o = 0;
    for (int s = 0; s < 24; s += 8) o |= (uint32_t)((float)(a >> s & 255) * (1 - t) + (float)(b >> s & 255) * t + .5f) << s;
    return o;
}
static float luma(uint32_t c) { return (.299f * (float)(c >> 16 & 255) + .587f * (float)(c >> 8 & 255) + .114f * (float)(c & 255)) / 255.f; }
static float box_sd(float x, float y, float cx, float cy, float hw, float hh, float r)
{
    const float dx = fabsf(x - cx) - hw + r, dy = fabsf(y - cy) - hh + r, ax = dx > 0 ? dx : 0, ay = dy > 0 ? dy : 0, m = dx > dy ? dx : dy;
    return sqrtf(ax * ax + ay * ay) + (m < 0 ? m : 0) - r;
}
static float cov(float d) { return d <= -.5f ? 1 : d >= .5f ? 0 : .5f - d; }
static inline uint32_t blend_px(uint32_t dst, uint32_t rgb, unsigned k, unsigned q)
{
    const uint32_t rb = (((rgb & 0xff00ff) * k + (dst & 0xff00ff) * q) >> 8) & 0xff00ff;
    const uint32_t g = (((rgb & 0xff00) * k + (dst & 0xff00) * q) >> 8) & 0xff00;
    return rb | g;
}
/* a rounded box, top to bottom from c0 at a0 to c1 at a1; edge > 0: only its border, that wide */
static void box(const cv *c, float x, float y, float w, float h, float r, uint32_t c0, float a0, uint32_t c1, float a1, float edge)
{
    int X0 = (int)floorf(x), Y0 = (int)floorf(y), X1 = (int)ceilf(x + w), Y1 = (int)ceilf(y + h);
    if (X0 < c->x0) X0 = c->x0;
    if (Y0 < c->y0) Y0 = c->y0;
    if (X1 > c->x1) X1 = c->x1;
    if (Y1 > c->y1) Y1 = c->y1;
    if (X0 >= X1 || Y0 >= Y1) return;
    const float cx = x + w / 2, cy = y + h / 2, hw = w / 2, hh = h / 2;
    const float m_in = (r > edge ? r : edge) + 1.f;
    const int cor_y0 = (int)ceilf(y + r + 1.f), cor_y1 = (int)floorf(y + h - r - 1.f);
    const int in_y0 = (int)ceilf(y + m_in), in_y1 = (int)floorf(y + h - m_in);
    const int in_x0_flat = (int)ceilf(x + (edge > 0 ? edge : 0) + 1.f), in_x1_flat = (int)floorf(x + w - (edge > 0 ? edge : 0) - 1.f);
    const int in_x0_cor = (int)ceilf(x + m_in), in_x1_cor = (int)floorf(x + w - m_in);
    for (int j = Y0; j < Y1; j++) {
        float t = ((float)j + .5f - y) / h;
        t = t < 0 ? 0 : t > 1 ? 1 : t;
        const uint32_t k = c0 == c1 ? c0 : mix(c0, c1, t);
        const float a = a0 + (a1 - a0) * t;
        const int mid_y = j >= in_y0 && j < in_y1;
        const int flat_y = j >= cor_y0 && j < cor_y1;
        const int sx0 = flat_y ? in_x0_flat : in_x0_cor;
        const int sx1 = flat_y ? in_x1_flat : in_x1_cor;
        const int span = mid_y && sx0 < sx1;
        uint32_t *row = c->p[j];
        const float py = (float)j + .5f;
        for (int i = X0; i < X1; i++) {
            if (span && i >= sx0 && i < sx1) {
                const int e = sx1 < X1 ? sx1 : X1;
                if (edge <= 0 && a > 0) {
                    if (a >= 1) {
                        for (; i < e; i++) row[i] = k;
                    } else {
                        const unsigned ak = (unsigned)(int)(a * 256 + .5f), aq = 256 - ak;
                        for (; i < e; i++) row[i] = blend_px(row[i], k, ak, aq);
                    }
                }
                i = e - 1;
                continue;
            }
            const float d = box_sd((float)i + .5f, py, cx, cy, hw, hh, r);
            float v = cov(d);
            if (edge > 0) v -= cov(d + edge);
            put(c, i, j, k, a * v);
        }
    }
}
static void fill(const cv *c, float x, float y, float w, float h, uint32_t k, float a) { box(c, x, y, w, h, 0, k, a, k, a, 0); }
static const cglyph *glyph_of(int f, unsigned cp)
{
    return ns_find(CGLYPH + CFONT[f].first, CFONT[f].n, cp, CFONT[f].px);
}
/* see scene.c: numbers that do not run take each digit's own width, not the widest one's */
static int own_steps;
static float step_of(const cglyph *g) { return own_steps && g->cp >= '0' && g->cp <= '9' && g->w ? g->adv + 2 * (-1 - g->dx) : g->adv; }
static const cglyph *letter(int f, const char **s)
{
    const unsigned c = next_cp(s);
    const cglyph *g = glyph_of(f, c < 32 ? ' ' : c);
    return g ? g : ns_standin(c, CFONT[f].px);
}
static float width(int f, const char *s, float ls)
{
    float w = 0;
    while (*s) { const cglyph *g = letter(f, &s); if (g->adv) w += step_of(g) + ls; }
    return w;
}
static void mask(const cv *c, int x, int y, int w, int h, const unsigned char *b, uint32_t k, float a)
{
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) if (b[j * w + i]) put(c, x + i, y + j, k, a * (float)b[j * w + i] / 255.f);
}
/* al -1 from x, 0 round it, 1 up to it; base: the letters' line; right: nothing begins past it (cut there, with three dots) */
static float text(const cv *c, int f, float x, float base, const char *s, uint32_t k, int al, float ls, float right)
{
    if (al == 0) x -= width(f, s, ls) / 2;
    if (al > 0) x -= width(f, s, ls);
    const cglyph *dot = glyph_of(f, '.');
    const float dots = dot ? 3 * (dot->adv + ls) : 0;
    const int cut = right > 0 && x + width(f, s, ls) > right + .5f;
    const int by = (int)floorf(base + .5f);
    while (*s) {
        const cglyph *g = letter(f, &s);
        if (!g->adv) continue;
        if (cut && x + g->adv + dots > right) {
            for (int i = 0; dot && i < 3; i++) mask(c, (int)floorf(x + dot->dx + .5f), by + (int)dot->dy, dot->w, dot->h, CBITS + dot->off, k, 1), x += dot->adv + ls;
            return x;
        }
        const float step = step_of(g);
        if (g->w) mask(c, (int)floorf(x + (step != g->adv ? -1 : g->dx) + .5f), by + (int)g->dy, g->w, g->h, glyph_bits(g, CBITS), k, 1);
        x += step + ls;
    }
    return x;
}
static void icon(const cv *c, int i, float x, float y, uint32_t k) { mask(c, (int)floorf(x + .5f), (int)floorf(y + .5f), CICON[i].w, CICON[i].h, CBITS + CICON[i].off, k, 1); }
/* the letters' line of a text px high in a line L high whose top is y (Inter) */
static float line(float y, float L, float px) { return y + L / 2 + .3639f * px; }
static void tri(const cv *c, float cx, float cy, float hw, float hh, int dir, uint32_t k) /* dir 0 down, 1 left, 2 right */
{
    for (int j = (int)floorf(cy - hh) - 1; j <= (int)ceilf(cy + hh); j++)
        for (int i = (int)floorf(cx - hw) - 1; i <= (int)ceilf(cx + hw); i++) {
            float n = 0;
            for (int q = 0; q < 16; q++) {
                const float x = (float)i + ((float)(q % 4) + .5f) / 4 - cx, y = (float)j + ((float)(q / 4) + .5f) / 4 - cy;
                const float t = dir == 0 ? (y + hh) / (2 * hh) : dir == 1 ? 1 - (x + hw) / (2 * hw) : (x + hw) / (2 * hw), s = dir == 0 ? fabsf(x) / hw : fabsf(y) / hh;
                n += t >= 0 && t <= 1 && s <= 1 - t;
            }
            put(c, i, j, k, n / 16);
        }
}

/* ---- a map with no wave: all that is drawn on the card's ground there (the lane: load_state in scene.c). A movement, if one is wanted, goes by ms. The large
 * card: the still wave and its words below; 4 DECK's small one: the wave alone, "No waveform" in a gap in its middle ---- */
const unsigned char *cd_atlas;
/* the scene's own letters, placed as scene.c's text() places them: centred at cx, the capitals' middle at cy */
static void words(const cv *c, const char *s, float cx, float cy, uint32_t ink, float w)
{
    const font *f = &FONTS[F_T14];
    float x = cx - w / 2;
    const float base = floorf(cy + (float)f->cap / 2.f + .5f);
    for (; cd_atlas && *s; s++) {
        const glyph *g = &f->g[*s - 32];
        const int X = (int)floorf(x + g->dx + .5f), Y = (int)floorf(base + g->dy + .5f);
        for (int j = 0; j < g->h; j++) for (int i = 0; i < g->w; i++) {
            const unsigned v = cd_atlas[(g->y + j) * ATLAS_W + g->x + i];
            if (v) put(c, X + i, Y + j, ink, (float)v / 255.f);
        }
        x += g->adv;
    }
}
static void load_map(const cv *c, int wait, int ms, int four)
{
    (void)ms;
    if (wait != LD_WORDS && wait != LD_NONE) return; /* ejected: nothing */
    const char *s = !four || wait == LD_NONE ? ns_load_words(wait) : "";
    float w = 0;
    for (const char *p = s; *p; p++) w += FONTS[F_T14].g[*p - 32].adv;
    const int n = four ? 106 : 118, pitch = four ? 4 : 5, bar = four ? 2 : 3, x0 = four ? 50 : 18, high = four ? 26 : 56;
    const float cx = (float)x0 + (four ? 426 : CD_MAPW) / 2.f, cy = four ? 92.5f : 275, gap = four && *s ? w / 2 + LD_GAP : 0;
    for (int i = 0; i < n; i++) {
        const float x = (float)(x0 + pitch * i);
        if (gap > 0 && x + (float)bar > cx - gap && x < cx + gap) continue;
        const int h = ns_still(i, n, high);
        fill(c, x, floorf(cy - (float)h / 2), (float)bar, (float)h, 0xffffff, LD_BAR(wait));
    }
    if (*s) words(c, s, cx, four ? cy : 333, LD_INK(wait), w);
}

/* ---- eject and the key's arrows (design E-2b), drawn ---- */
static void lip(const cv *c, float x, float y, float w, float h, float r, uint32_t k, float a, int dy) /* a line 1 px inside the top edge (dy 1) or the foot's (-1) */
{
    for (int j = (int)y; j < (int)(y + h + 1); j++) for (int i = (int)x; i < (int)(x + w + 1); i++) {
        const float px = (float)i + .5f, py = (float)j + .5f, v = cov(box_sd(px, py, x + w / 2, y + h / 2, w / 2, h / 2, r)) - cov(box_sd(px, py - (float)dy, x + w / 2, y + h / 2, w / 2, h / 2, r));
        if (v > 0) put(c, i, j, k, a * v);
    }
}
static void button(const cv *c, float x, float y, float w, float h, uint32_t top, uint32_t foot, float hi, float edge)
{
    box(c, x, y, w, h, RND_KEY, top, 1, foot, 1, 0);
    if (edge > 0) box(c, x, y, w, h, RND_KEY, 0xffffff, edge, 0xffffff, edge, 1);
    if (hi > 0) lip(c, x, y, w, h, FINE(13, RND_KEY), 0xffffff, FINE(hi, hi * .5f), 1);
}
static float seg_d(float px, float py, float ax, float ay, float bx, float by)
{
    const float dx = bx - ax, dy = by - ay;
    float t = ((px - ax) * dx + (py - ay) * dy) / (dx * dx + dy * dy);
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    return hypotf(px - ax - t * dx, py - ay - t * dy);
}
static void chevron(const cv *c, float cx, float cy, int dir, uint32_t k, float a) /* 15 x 25, round ends; dir -1 "<", 1 ">" */
{
    for (int j = (int)cy - 13; j <= (int)cy + 13; j++) for (int i = (int)cx - 8; i <= (int)cx + 8; i++) {
        const float x = ((float)i + .5f - cx) * (float)-dir, y = (float)j + .5f - cy;
        const float d = fminf(seg_d(x, y, 3.75f, -8.1f, -3.75f, 0), seg_d(x, y, -3.75f, 0, 3.75f, 8.1f));
        put(c, i, j, k, a * cov(d - 1.65f));
    }
}
static void eject_mark(const cv *c, float cx, float cy, float s, uint32_t k) /* a triangle over a bar, s px wide and high */
{
    const float u = s / 20, x0 = cx - 10 * u, y0 = cy - 10 * u;
    for (int j = (int)y0; j <= (int)(y0 + s); j++) for (int i = (int)x0; i <= (int)(x0 + s); i++) {
        int n = 0;
        for (int q = 0; q < 16; q++) {
            const float x = ((float)i + ((float)(q % 4) + .5f) / 4 - x0) / u, y = ((float)j + ((float)(q / 4) + .5f) / 4 - y0) / u;
            n += y >= 3.5f && y <= 12.25f && fabsf(x - 10) <= (y - 3.5f) * (6.6f / 8.75f);
        }
        put(c, i, j, k, (float)n / 16);
    }
    box(c, x0 + 3 * u, y0 + 14.2f * u, 14 * u, 2.4f * u, 1.2f * u, k, 1, k, 1, 0);
}
/* the shift on its white chip, centred on cx; a true minus, which the letters do not have. Its width: chip_w */
static float sign_w(int f, int shift) { char s[8]; ns_shift_text(shift, s, sizeof s); return width(f, s, 0) + (shift < 0 ? width(f, "+", 0) - width(f, "-", 0) : 0); }
static float chip_w(int f, int shift, float pad) { return floorf(sign_w(f, shift) + 2 * pad + .5f); }
static void chip(const cv *c, int f, float x, float y, int shift, float pad)
{
    const float w = chip_w(f, shift, pad), base = line(y, 20, (float)CFONT[f].px);
    char s[8];
    ns_shift_text(shift, s, sizeof s);
    box(c, x, y, w, 20, RND_TAG, 0xf6f8fb, 1, 0xf6f8fb, 1, 0);
    float at = x + (w - sign_w(f, shift)) / 2;
    if (shift < 0) {
        const float pw = width(f, "+", 0);
        fill(c, at + 1, floorf(base - .36f * (float)CFONT[f].px - .5f), pw - 2, 2, 0x101318, 1);
        at += pw;
    }
    text(c, f, at, base, shift < 0 ? s + 1 : s, 0x101318, -1, 0, 0);
}
#define KEY_FITS 0x35dd62 /* as 4 DECK's key that fits */
/* the two arrows and, between them, the key with its shift: the way back to 0 */
static void key_arrows(const cv *c, const cd_in *in, const cd_track *t, cd_rect minus, cd_rect m, cd_rect plus)
{
    char key[16];
    ns_sounding_key(t ? t->key : "", in->shift_known ? in->shift : 0, in->tone, key, sizeof key);
    const int n = in->shift_known ? in->shift : 0;
    for (int i = 0; i < 2; i++) {
        const cd_rect r = i ? plus : minus;
        const int off = in->shift_known && (i ? n >= CTL_SHIFT_MAX : n <= -CTL_SHIFT_MAX);
        if (off) box(c, r.x, r.y, r.w, r.h, RND_KEY, 0x1d2129, 1, 0x191d24, 1, 0), box(c, r.x, r.y, r.w, r.h, RND_KEY, 0xffffff, .07f, 0xffffff, .07f, 1);
        else button(c, r.x, r.y, r.w, r.h, 0x39414e, 0x282e38, .26f, .13f);
        chevron(c, (float)r.x + (float)r.w / 2, (float)r.y + (float)r.h / 2, i ? 1 : -1, off ? 0x596170 : 0xffffff, in->busy && !off ? .45f : 1);
    }
    const float cx = (float)m.x + (float)m.w / 2;
    if (n) button(c, m.x, m.y, m.w, m.h, 0x262c36, 0x1e232b, .26f, .13f);
    char s[8];
    ns_shift_text(n, s, sizeof s);
    const int wide = strlen(key) + strlen(s) > 5, f = wide ? C15 : C16B;
    const float pad = wide ? 4 : 5, gap = key[0] ? wide ? 4 : 6 : 0, kw = width(C24, key, -.6f), side = !in->shift_known ? 0 : n ? chip_w(f, n, pad) : 22;
    float x = floorf(cx - (kw + (side > 0 ? gap + side : 0)) / 2 + .5f);
    text(c, C24, x, line((float)m.y + 4, 26, 24), key, in->sync ? KEY_FITS : in->mt_off ? KEY_MT_OFF : 0xffffff, -1, -.6f, 0);
    x += kw + gap;
    if (n) chip(c, f, x, (float)m.y + 7, n, pad);
    else if (side > 0) box(c, x, (float)m.y + 7, 22, 20, RND_TAG, 0xffffff, .24f, 0xffffff, .24f, 1), text(c, C15, x + 11, line((float)m.y + 7, 20, 15), "0", 0xc3cad5, 0, 0, 0);
    text(c, C13, cx, line((float)m.y + 31, 16, 13), n ? "Reset" : "Key", n ? 0xffffff : 0xa3abb8, 0, 0, 0);
}
static void ask_buttons(const cv *c, cd_rect u, cd_rect k)
{
    box(c, u.x, u.y, u.w, u.h, RND_KEY, 0xdc2f27, 1, 0xc4201a, 1, 0), lip(c, u.x, u.y, u.w, u.h, RND_KEY, 0xffffff, .42f, 1);
    button(c, k.x, k.y, k.w, k.h, 0x39414e, 0x282e38, .26f, .13f);
    text(c, C19W, (float)u.x + (float)u.w / 2, line(u.y, u.h, 19), "Unload", 0xffffff, 0, 0, 0);
    text(c, C19W, (float)k.x + (float)k.w / 2, line(k.y, k.h, 19), "Cancel", 0xffffff, 0, 0, 0);
}
/* what of the controls lies over the card's parts; each part draws all of it and keeps what is its own */
static void controls(const cv *c, const cd_in *in, const cd_track *t)
{
    if (!in->loaded) return;
    if (in->eject == CTL_EJ_ASK) ask_buttons(c, CTL_UNLOAD, CTL_CANCEL);
    else if (in->key_open) key_arrows(c, in, t, CTL_MINUS, CTL_MID, CTL_PLUS);
}

/* ---- colours ---- */
static const uint32_t MEMC[9] = { 0xff1e1e, 0xff1ecb, 0xff1e1e, 0xff8c1e, 0xffe11e, 0x00e61e, 0x1ee6ff, 0x1f6bff, 0xa020ff };
/* a phrase's colour as the design has it; the families it does not have (Verse, Bridge, Chorus) keep the stock one */
static uint32_t tint_of(const phrase_run *r)
{
    switch (r->fam) {
    case FAM_INTRO: return 0xe5342f;
    case FAM_UP: return 0x8f4bff;
    case FAM_CHORUS: return 0x1fb814;
    case FAM_DOWN: return 0xb98a3a;
    case FAM_OUTRO: return 0x5b95d8;
    }
    return r->rgb;
}

/* From beat times every time, never from rounded columns of the last
 * picture. Signed deltas, with the two edges clipped before narrowing. */
static int grid_x(const track_data *td, int b, double pxs, int width)
{
    if (b < 0 || b >= td->nbeats) return b < 0 ? 0 : width;
    const double x = ((double)track_ms(td)[b] + td->moved) / 1000.0 * pxs;
    return x <= 0 ? 0 : x >= width ? width : (int)lround(x);
}
void cd_marks(const ns_track *t, int width, cd_phrase *ph, int *nph, short *notch, int *nnotch)
{
    const track_data *td = &t->td;
    int n = 0, k = 0;
    const double pxs = t->n > 0 ? width / (t->n / COLS_S) : 0;
    for (int i = 0; i < t->nruns && t->grid && n < TRACK_MAX_PHRASES; i++) {
        const int b0 = t->runs[i].start - 1, b1 = i + 1 < t->nruns ? t->runs[i + 1].start - 1 : td->end_beat - 1;
        const int x0 = i ? grid_x(td, b0, pxs, width) : 0;
        const int x1 = i + 1 < t->nruns ? grid_x(td, b1, pxs, width) : width;
        if (x1 <= x0) continue;
        if (n && ph[n - 1].fam == t->runs[i].fam) {
            ph[n - 1].x1 = (short)x1;
            if (k < 64) notch[k++] = (short)x0;
        } else ph[n++] = (cd_phrase){ (short)x0, (short)x1, t->runs[i].fam, tint_of(&t->runs[i]) };
        for (int b = b0 + 32; b < b1 && b < td->nbeats && b >= 0 && k < 64; b += 32) {
            const int x = grid_x(td, b, pxs, width);
            if (x > 0 && x < width) notch[k++] = (short)x;
        }
    }
    *nph = n, *nnotch = k;
}

/* ---- a track's still things ---- */
#define MX 17.5f                         /* the map's left edge in the card */
enum { W0 = 236, WB = 314, VY = 317, PB = 328, PHH = 21 };
void cd_track_make(const ns_track *t, cd_track *o)
{
    memset(o, 0, sizeof *o);
    if (!t || t->n <= 0) return;
    o->stream = t->stream_ms != 0;
    o->have = 1, o->grid = t->grid, o->len_s = t->stream_ms ? t->stream_ms / 1000.0 : t->n / COLS_S, o->variable = t->ntempo > 1, o->bpm = o->variable ? 0 : t->bpm, o->usb = t->usb;
    const nt_wave w = nt_columns(t, NT_RGB);
    o->rgb = w.nov > 0, o->only_rgb = !t->nov && o->rgb;
    if (o->rgb) memcpy(o->color, w.overview, sizeof o->color);
    const double pxs = CD_MAPW / o->len_s;
    snprintf(o->key, sizeof o->key, "%s", t->key);
    for (int i = 0; i < CD_MAPW && t->nov > 0; i++) {
        const int a = i * t->nov / CD_MAPW, e = (i + 1) * t->nov / CD_MAPW, b = e > a ? e : a + 1;
        float s[3] = { 0, 0, 0 }, h = 0;
        for (int j = a; j < b && j < t->nov; j++) for (int k = 0; k < 3; k++) if ((float)t->ov[j * 3 + k] > s[k]) s[k] = (float)t->ov[j * 3 + k];
        static const float G[3] = { .362f * 1.7f, .170f * 1.7f, .190f * 1.7f }; /* the fit to the stock overview, at the design's height */
        for (int k = 0; k < 3; k++) { h += s[k] * G[k]; o->ov[i][k] = (uint8_t)(h > WB - W0 ? WB - W0 : h + .5f); }
    }
    for (int i = 0; i < CD_MAPW && t->nvoc > 0; i++) {
        const int a = (int)(i / pxs * 1000 / t->voc_ms), b = (int)((i + 1) / pxs * 1000 / t->voc_ms);
        int m = 0;
        for (int j = a; j < b && j < t->nvoc; j++) if (t->voc[j] > m) m = t->voc[j];
        o->voc[i] = (uint8_t)(m ? 60 + 48 * m : 0);
    }
    const track_data *td = &t->td;
    cd_marks(t, CD_MAPW, o->ph, &o->nph, o->notch, &o->nnotch);
    for (int i = 0; i < 8; i++) {
        cd_cue *q = &o->hot[i];
        if (!(td->hot >> i & 1)) continue;
        q->on = 1, q->ms = td->hot_ms[i], q->rgb = td->hot_rgb[i] ? td->hot_rgb[i] : 0x28e214, q->loop = t->hot_loop >> i & 1;
        memcpy(q->name, t->hot_name[i], sizeof q->name), q->name[sizeof q->name - 1] = 0;
        if (!o->nph && !q->name[0])
            snprintf(q->name, sizeof q->name, "%02u:%02u", q->ms / 60000, q->ms / 1000 % 60);
    }
    for (int i = 0; i < t->nmem && i < 32; i++) o->mem[i].x = (short)lround(t->mem_ms[i] / 1000.0 * pxs), o->mem[i].rgb = MEMC[t->mem_col[i] < 9 ? t->mem_col[i] : 0], o->nmem = i + 1;
}

/* ---- the parts ---- */
const cd_rect CD_PART[CP_N] = { { 0, 0, 625, 97 }, { 0, 97, 458, 62 }, { 8, 159, 300, 53 }, { 308, 159, 146, 53 }, { 456, 100, 162, 112 }, { 6, 212, 613, 142 } };
const cd_gap CD_GAP[CD_NGAP] = { { 1, { 0, 159, 6, 205 } }, { 1, { 6, 159, 2, 53 } }, { 1, { 454, 159, 2, 53 } },
                                { 2, { 619, 97, 6, 267 } }, { 2, { 618, 97, 1, 115 } }, { 2, { 458, 97, 160, 3 } }, { 2, { 0, 354, 625, 10 } } };
/* nearly black, without the blue it had (0x1a1d24 to 0x111419): in a dark room the cards shone (b.sr, 2026-12-27) */
#define CARD_TOP 0x17191e
#define CARD_FOOT 0x0e1014
/* The map part is restored from bg before its moving ink is drawn.
 * Put the ruler there once, including for the off-screen load cell. */
static void minutes(const cv *v, int x, int y, int w, int h, double seconds, int small)
{
    if (!(seconds > 0 && seconds <= 36000)) return;
    box(v, x, y, w, h, small ? 3 : FINE(7, 4), 0x1b2027, 1, 0x1b2027, 1, 0);
    fill(v, x, y, w, small ? 4 : 10, 0x1b2027, 1);
    const int font = small ? C13 : C14B;
    const float per = (float)(w * 60 / seconds);
    const float gap = width(font, seconds >= 600 ? "00:00" : "0:00", 0) + 7;
    const int every = per >= gap ? 1 : 2 * per >= gap ? 2 : 5;
    const float ls = every * per < gap ? -1.2f : 0;
    const float base = y + (small ? 14 : 26);
    float right = x, first = x + w;
    for (int tick = 1; tick * 10 < seconds; tick++) {
        int at = x + (int)lround(tick * (double)w * 10 / seconds);
        if (at >= x + w) break;
        const int major = tick % 6 == 0;
        fill(v, at, y, major && !small && at + 1 < x + w ? 2 : 1,
             major ? (small ? 4 : 10) : (small ? 2 : 5), major ? 0xdfe5ee : 0x6b7480, 1);
        if (!major || tick / 6 % every) continue;
        char label[16];
        snprintf(label, sizeof label, "%d:00", tick / 6);
        const float half = width(font, label, ls) / 2;
        if (at - half < right + 3 || at + half > x + w - 3) continue;
        if (right == x) first = at - half;
        text(v, font, at, base, label, 0xeef2f7, 0, ls, 0);
        right = at + half;
    }
    const float left = x + (small ? 4 : 15), spacing = small ? -.6f : 0;
    if (left + width(C13, "No phrases", spacing) + 4 <= first)
        text(v, C13, left, base, "No phrases", 0x8c96a5, -1, spacing, 0);
}
/* Card-local pixels. Change LARGE_MARK from 0 to 1 to choose B.
 * The small cards have no artist row. */
enum { LARGE_MARK = 0, SMALL_MARK = 2 };
typedef struct { int x, y, size, word_width, band, baseline; } mark_place;
static const mark_place placement[] = {
    { 30, 131, 19, 42, 130, 126 }, /* A2, 25 blue + 21 dark */
    { 102, 133, 20, 0, 0, 0 },     /* B, in place of the note */
    { 9, 69, 19, 30, 66, 62 }       /* 4 DECK and 2/4 */
};
#define MARK_BAND 0x07080a

static void service_mark(const cv *v, const cd_track *t, mark_place p, uint32_t ink)
{
    if (!t->mark) {
        const char *word = cd_service_name(t->service);
        if (!*word) return;
        /* Fit even Beatport in the narrow spine. Average the covered
         * columns of the same font used for USB. */
        uint32_t row[17][CD_W] = { 0 };
        const cv mask = { row, 0, 0, 80, 17 };
        int w = (int)ceilf(text(&mask, C13B, 0, 12, word, 0xffffff, -1, -.3f, 0));
        int n = p.word_width;
        if (n > w) n = w;
        for (int y = 0; y < 17; y++) for (int x = 0; x < n; x++) {
            int a = x * w / n, b = (x + 1) * w / n, sum = 0;
            for (int j = a; j < b; j++) sum += row[y][j] & 255;
            put(v, p.x + (p.size - n) / 2 + x, p.y + (p.size - 17) / 2 + y, ink, sum / (255.f * (b - a)));
        }
        return;
    }
    const int n = p.size;
    for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) {
        const float h = n * .5f;
        put(v, p.x + x, p.y + y, cd_mark_pixel(t->mark, n, x, y),
            cov(box_sd(x + .5f, y + .5f, h, h, h, h, 4)));
    }
}
static void tile(const cv *c, int alt)
{
    cv left = *c;
    if (left.x1 > 62) left.x1 = 62;
    box(&left, 16, 105, 60, 46, RND_KEY, alt ? FINE(0xffffff, 0xf4f6f9) : FINE(0x4a9dff, 0x3f93fa), 1, alt ? FINE(0xd5dae2, 0xdde2e9) : FINE(0x2079f0, 0x2a80f1), 1, 0);
}
static int marked_tile(const cd_track *t)
{
    return t && t->service && (!LARGE_MARK || !t->mark);
}
static void ground(cd_card *c, const cd_track *t)
{
    static const uint32_t OUT = 0x050608;
    cv v = { c->bg, 0, 0, CD_W, CD_H };
    for (int y = 0; y < CD_H; y++) for (int x = 0; x < CD_W; x++) c->bg[y][x] = OUT;
    box(&v, 0, 0, CD_W, CD_H, RND_CARD, CARD_TOP, 1, CARD_FOOT, 1, 0);
    if (t && !t->nph) minutes(&v, 18, WB + 2, CD_MAPW, PB + PHH - WB - 2, t->len_s, 0);
    if (t && t->nph) { /* the song lights its own panel: the phrases' colours, blurred */
        static float col[CD_W + 200][3]; /* -100 .. */
        float ker[91], sum = 0;
        for (int i = -90; i <= 90; i += 2) sum += ker[(i + 90) / 2] = expf(-(float)(i * i) / (2 * 30.f * 30.f));
        for (int x = 0; x < CD_W; x++) {
            float s[3] = { 0, 0, 0 };
            for (int i = -90; i <= 90; i += 2) {
                const float mx = (float)(x + i) - MX;
                int p = 0;
                if (x + i < -40 || x + i > 665) continue;
                while (p < t->nph - 1 && mx >= t->ph[p].x1) p++;
                const uint32_t k = t->ph[p].rgb;
                for (int q = 0; q < 3; q++) s[q] += ker[(i + 90) / 2] * (float)(k >> (16 - 8 * q) & 255);
            }
            for (int q = 0; q < 3; q++) col[x][q] = s[q] / sum;
        }
        for (int y = 100; y < CD_H; y++) {
            const float up = (403.f - (float)y) / 270.f; /* the design's mask, from the bottom */
            const float m = up < .4f ? 1 - up : up < .82f ? .6f * (.82f - up) / .42f : 0, edge = .5f + .5f * erff((403.f - (float)y) / 42.4f);
            const float base_a = .16f * m * edge;
            if (base_a <= 0) continue;
            const int flat_row = y < CD_H - 23;
            const int ak_in = (int)(base_a * 256 + .5f), aq_in = 256 - ak_in;
            uint32_t *row = c->bg[y];
            for (int x = 0; x < CD_W; x++) {
                const uint32_t rgb = (uint32_t)col[x][0] << 16 | (uint32_t)col[x][1] << 8 | (uint32_t)col[x][2];
                if (flat_row && x >= 1 && x < CD_W - 1) {
                    row[x] = blend_px(row[x], rgb, (unsigned)ak_in, (unsigned)aq_in);
                } else if (!flat_row && x >= 23 && x < CD_W - 23 && y < CD_H - 1) {
                    row[x] = blend_px(row[x], rgb, (unsigned)ak_in, (unsigned)aq_in);
                } else {
                    const float in = cov(box_sd((float)x + .5f, (float)y + .5f, CD_W / 2.f, CD_H / 2.f, CD_W / 2.f, CD_H / 2.f, RND_CARD));
                    put(&v, x, y, rgb, base_a * in);
                }
            }
        }
    }
    if (marked_tile(t)) {
        const mark_place p = placement[0];
        cv top = v, band = v;
        top.y1 = band.y0 = p.band;
        band.x1 = 62;
        tile(&top, 0);
        box(&band, 16, 105, 60, 46, RND_KEY, MARK_BAND, 1, MARK_BAND, 1, 0);
        service_mark(&band, t, p, 0xeef2f7);
    }
    box(&v, 0, 0, CD_W, CD_H, RND_CARD, 0xffffff, FINE(.24f, .15f), 0xffffff, FINE(.24f, .15f), 1);
}
static uint32_t ink(uint32_t c) { return luma(c) > .36f ? mix(c, 0x000000, .87f) : 0xffffff; }
static const cd_cue *card_cue(const cd_in *in, const cd_track *t, int i, cd_cue *live)
{
    const cd_cue *q = t && in->loaded ? &t->hot[i] : NULL;
    if (!in->bank.checked) return q;
    const ns_pad p = in->bank.pad[i];
    *live = cd_live_cue(p);
    if (!in->loaded) live->on = 0;
    if (q && q->on && p.ms >= 0 && q->ms == live->ms && q->loop == live->loop)
        memcpy(live->name, q->name, sizeof live->name);
    return live;
}
static int cue_order(const cd_in *in, const cd_track *t, int ord[8], cd_cue live[8], const cd_cue *hot[8])
{
    int n = 0;
    for (int i=0; i<8; i++) {
        hot[i] = card_cue(in,t,i,&live[i]);
        if (!hot[i] || !hot[i]->on) continue;
        int j = n++;
        while (j > 0 && hot[ord[j-1]]->ms > hot[i]->ms) ord[j] = ord[j-1], j--;
        ord[j] = i;
    }
    return n;
}
static const uint32_t STEM_INK[] = {0x22e022,0xff3030,0xff33cc,0x4060ff};
/* Proposal 1. Both layouts use this one drawing. No press echo here:
 * a refused effect stays dark and a quick release can leave it on. */
static void stem_pads(const cv *c, const cd_in *in, int up)
{
    static const char *const name[] = {"Vocal","Inst","Bass","Drums"};
    static const char *const solo[] = {"Vocal Solo","Inst Solo","Bass Solo","Drums Solo"};
    static const char *const effect[] = {"Vocal Echo","Inst Echo","Inst Brake","Drums Echo"};
    static const int target[] = {0,1,1,3};
    const unsigned pads = in->stem_pads, present = pads >> NS_SP_PRESENT_SHIFT;
    const int fx = pads & NS_SP_FX;
    const float w = 148.5f, h = 32, y = up ? 5 : 7;
    for (int i=0;i<4;i++) {
        const float x = 8 + 153.5f*i;
        const int on = (in->stems.tag >> i & 1) && (!present || (present >> i & 1));
        const uint32_t k = STEM_INK[i], top = mix(0x12151c,k,on ? .26f : .042f);
        const uint32_t border = mix(0x11151c,k,on ? .72f : .15f);
        box(c,x,y,w,h,RND_TAG,top,1,top,1,0);
        box(c,x,y,w,h,RND_TAG,border,1,border,1,1);
        cv bar = *c;
        bar.x1 = (int)(x+6.5f);
        box(&bar,x,y,w,h,RND_TAG,k,on ? 1 : .18f,k,on ? 1 : .18f,0);
        text(c,C15,x+w/2,line(y,h,15),name[i],on ? 0xffffff : 0x757e8e,0,0,0);

        const int lit = pads >> i & 1, missing = present && !(present >> (fx ? target[i] : i) & 1);
        const uint32_t bg = lit ? (fx ? 0x16831d : 0xe7ebf1) : missing ? 0x12151c : 0x1f2229;
        const uint32_t edge = lit ? (fx ? 0x26dc25 : 0xffffff) : missing ? 0x222630 : 0x373d48;
        const uint32_t word = lit ? (fx ? 0xffffff : 0x11151c) : missing ? 0x686f7c : 0xcbd3df;
        box(c,x,y+36,w,h,RND_TAG,bg,1,bg,1,0);
        box(c,x,y+36,w,h,RND_TAG,edge,1,edge,1,1);
        text(c,C15,x+w/2,line(y+36,h,15),fx ? effect[i] : solo[i],word,0,0,0);
    }
}
static void pads(const cv *c, const cd_in *in, const cd_track *t, int up) /* up: 2/4 DECK's strip, its rows 2 px higher and the mode's name 6 */
{
    if (in->mode == PM_PENDING) return;
    static const char *const NAME[] = { "Hot Cue", "Gate Cue", "Beat Loop", "Beat Loop 2", "Slip Loop", "Key Shift", "Beat Jump", "Beat Jump 2" };
    static const char *const WORD[6][8] = { /* as the stock screen names them */
        { "1/4", "1/2", "1", "2", "4", "8", "16", "32" }, { "3/4", "1", "3/2", "3", "5", "6", "7", "9" }, { "1/16", "1/8", "1/4", "1/2", "1", "2", "1/3", "3/4" },
        { "Key Sync", "Semitone Up", "+7", "+12", "Key Reset", "Semitone Down", "-5", "-12" }, { "1/2", "1/2", "1", "1", "2", "2", "4", "4" }, { "8", "8", "16", "16", "32", "32", "64", "64" } };
    static const uint32_t TINT[6] = { 0xff9a45, 0xb3eb5a, 0x5a8cff, 0xb48cff, 0xff6a52, 0xff6a52 };
    const int m = in->mode < 0 ? PM_HOTCUE : in->mode;
    /* the mode's name under the pads: it parts them from the title */
    const int stems = cd_stem_live(in,t);
    own_steps = !stems && ns_look;
    const char *title = stems ? "Stems" : NAME[m];
    const float w = width(C15, title, 0), half = w / 2 + 12, thin = FINE(.20f, .12f);
    text(c, C15, CD_W / 2.f, line(up ? 73 : 79, 18, 15), title, 0xdfe4ec, 0, 0, 0);
    fill(c, 16, up ? 82 : 88, CD_W / 2.f - half - 16, 1, 0xffffff, thin), fill(c, CD_W / 2.f + half, up ? 82 : 88, CD_W / 2.f - half - 16, 1, 0xffffff, thin);
    if (stems) { stem_pads(c,in,up); return; }
    for (int i = 0; i < 8; i++) {
        const float x = 8 + 153.5f * (float)(i % 4), y = (i > 3 ? 43 : 7) - (up ? 2 : 0), W = 148.5f, H = 32, mid = line(y, H, 15);
        char s[8] = { (char)('A' + i), 0 };
        const int hit = in->down >> i & 1;
        if (m > PM_GATECUE) {
            const uint32_t k = TINT[m - 2];
            const int bank = m >= PM_BEATJUMP && in->jump2_first ? (m ^ 1) : m;
            const char *q = WORD[bank - 2][i];
            /* a pressed pad glows in its mode's colour; the running loop's own pad stays half lit */
            int num = 0, den = 1;
            if (m == PM_BEATLOOP || m == PM_BEATLOOP2 || m == PM_SLIPLOOP) if (sscanf(q, "%d/%d", &num, &den) < 2) den = 1;
            const int runs = in->loop && num > 0 && in->lp_num > 0 && num * (in->lp_den > 0 ? in->lp_den : 1) == den * in->lp_num;
            const float a = hit ? .72f : runs ? .34f : .06f, e = hit ? 1 : runs ? .85f : FINE(.45f, .30f);
            box(c, x, y, W, H, RND_KEY, mix(FINE(0x2b3039, 0x272b33), k, a), 1, mix(0x21252d, k, a * .8f), 1, 0), box(c, x, y, W, H, RND_KEY, hit ? mix(k, 0xffffff, .45f) : k, e, hit ? mix(k, 0xffffff, .45f) : k, e, 1);
            const float qw = width(C15, q, 0);
            text(c, C15, x + W / 2, mid, q, hit && luma(k) > .62f ? 0x101318 : 0xf4f6f9, 0, 0, 0);
            if (m >= PM_BEATJUMP) { const uint32_t k = hit ? 0xffffff : TINT[m - 2]; if (i & 1) tri(c, x + W / 2 + qw / 2 + 14, y + H / 2, 5, 5.5f, 2, k); else tri(c, x + W / 2 - qw / 2 - 14, y + H / 2, 5, 5.5f, 1, k); }
            continue;
        }
        cd_cue live;
        const cd_cue *q = card_cue(in, t, i, &live);
        if (!q || !q->on) {
            box(c, x, y, W, H, RND_KEY, hit ? 0x4a515e : 0x101318, 1, hit ? 0x3a404b : 0x101318, 1, 0), box(c, x, y, W, H, RND_KEY, 0xffffff, hit ? .4f : FINE(.085f, .07f), 0xffffff, hit ? .4f : FINE(.085f, .07f), 1);
            text(c, C15, x + W / 2, mid, s, hit ? 0xffffff : 0x6d7583, 0, 0, 0);
            continue;
        }
        const uint32_t k = luma(q->rgb) < .28f ? mix(q->rgb, 0xffffff, .28f) : q->rgb; /* a dark cue colour, lighter for the edge */
        /* an armed one goes with the unit's light: all in its colour, then nearly out; its name always stays */
        const int out = !hit && in->armed >> i & in->dark >> i & 1, bright = hit || (in->armed >> i & 1 && !out);
        const uint32_t tab = out ? mix(0x15181d, q->rgb, .22f) : q->rgb;
        if (out) box(c, x, y, W, H, RND_KEY, 0x101318, 1, 0x101318, 1, 0);
        else box(c, x, y, W, H, RND_KEY, mix(FINE(0x2b3039, 0x272b33), k, bright ? .62f : .08f), 1, mix(0x21252d, k, bright ? .5f : .06f), 1, 0);
        { cv b = *c; const int e = (int)x + 30; if (b.x1 > e) b.x1 = e; box(&b, x, y, W, H, RND_KEY, tab, 1, tab, 1, 0); }
        if (out) box(c, x, y, W, H, RND_KEY, 0xffffff, .10f, 0xffffff, .10f, 1);
        else box(c, x, y, W, H, RND_KEY, mix(k, 0xffffff, bright ? .5f : .15f), bright ? 1 : FINE(.60f, .36f), mix(k, 0xffffff, bright ? .5f : .15f), bright ? 1 : FINE(.60f, .36f), 1);
        text(c, C16B, x + 15, line(y, H, 16), s, out ? 0xa3abb8 : ink(q->rgb), 0, 0, 0);
        const float right = x + W - (q->loop ? 32 : 8);
        if (q->name[0]) text(c, C15, x + 39, mid, q->name, 0xf4f6f9, -1, -.22f, right);
        else { char b[16]; snprintf(b, sizeof b, "%02u:%02u", q->ms / 60000, q->ms / 1000 % 60); text(c, C15, x + 39, mid, b, 0xa3abb8, -1, 0, right); }
        if (q->loop) icon(c, CI_LOOP, x + W - 28, y + 9.5f, 0xc3cad5);
    }
    own_steps = 0;
}
#define QUANTIZE_INK 0xff8a2b
#define ERROR_INK 0xff5a4d /* the deck's own error, as on BROWSE's strip */
static const char *card_usb(const cd_track *t)
{
    return !t ? NULL : t->usb == 1 ? "USB 1" : t->usb == 2 ? "USB 2" : NULL;
}
/* EJECT in a key of its own: always there, bright only when a finger does something */
static void eject_key(const cv *c, float x, float y, float w, float h, int state)
{
    if (state == CTL_EJ_ASK) box(c, x, y, w, h, RND_KEY, 0xf6f8fb, 1, 0xf6f8fb, 1, 0);
    else {
        const int can = state == CTL_EJ_CAN;
        box(c, x, y, w, h, RND_KEY, can ? 0x2a303a : 0x1d2129, 1, can ? 0x1f242c : 0x191d24, 1, 0);
        box(c, x, y, w, h, RND_KEY, 0xffffff, can ? .30f : .08f, 0xffffff, can ? .22f : .08f, 1);
    }
}
static uint32_t eject_ink(int state) { return state == CTL_EJ_ASK ? 0x101318 : state == CTL_EJ_CAN ? 0xffffff : 0x5b6371; }
/* A small amber badge replaces the first 23 pixels of title only
 * while EP147 is showing its detached-media icon. */
static float title_start(const cv *c, float x, float y, int detached)
{
    if (!detached) return x;
    box(c, x, y-9, 18, 18, RND_TAG, 0xffa826, 1, 0xff941f, 1, 0);
    fill(c, x+8, y-6, 2, 7, 0x171b23, 1);
    fill(c, x+8, y+3, 2, 2, 0x171b23, 1);
    return x + 23;
}
/* The left edge is square. Sample the rounded right corners and
 * the three 1.5 px seams at quarter pixels, as in the chosen proof. */
static void stem_tag(const cv *c, int x0, int y0, int w, unsigned tag)
{
    if (!tag) return;
    for (int y=0;y<46;y++) for (int x=0;x<w;x++) {
        unsigned n=0, seam=0;
        for (int j=0;j<4;j++) {
            int yy=8*y+2*j+1, dy=yy<40 ? 40-yy : yy>328 ? yy-328 : 0;
            int edge=yy%92;
            int gap=(yy>92 && edge<6) || (yy<276 && edge>86);
            for (int i=0;i<4;i++) {
                int dx=8*(x-w+5)+2*i+1;
                if (dx>0 && dx*dx+dy*dy>1600) continue;
                n++, seam+=gap;
            }
        }
        if (!n) continue;
        int k=(4*y+2)/46;
        uint32_t *p=&c->p[y0+y][x0+x], rgb=0;
        for (int shift=0;shift<=16;shift+=8) {
            float v=(float)(STEM_INK[k]>>shift&255);
            if (!(tag>>k&1)) v=v*.16f+14;
            float total=(*p>>shift&255)*(16-n)+(0x08090cu>>shift&255)*seam+v*(n-seam);
            rgb|=(unsigned)(total/16+.5f)<<shift;
        }
        *p=rgb;
    }
}
static void head(const cv *c, const cd_in *in, const cd_track *t)
{
    char s[24];
    const float tx = CTL_TITLE_X;
    stem_tag(c,1,105,12,in->stems.tag);
    /* the number's tile and EJECT, joined: one box, whose left part is the deck's colour. Also with no track: nothing moves at a load */
    const int ej = in->loaded ? in->eject : CTL_EJ_NONE;
    { cv right = *c; if (right.x0 < 62) right.x0 = 62; eject_key(&right, 16, 105, CTL_EJ_X1 - 16, 46, ej); }
    eject_mark(c, CTL_EJ_CX, CTL_EJ_CY, 18, eject_ink(ej));
    const int marked = in->loaded && marked_tile(t) && (in->wait == LD_LIVE || in->wait == LD_HOLD);
    if (!marked) tile(c, in->deck > 1);
    snprintf(s, sizeof s, "%d", in->deck + 1);
    const char *usb = card_usb(t);
    if (marked) text(c, C24, 39, placement[0].baseline, s, 0x04101f, 0, 0, 0);
    else if (in->loaded && usb) {
        text(c, C26, 39, 121 + .364f * 26, s, 0x04101f, 0, 0, 0), text(c, C13B, 39, 142 + .364f * 12.8f, usb, 0x04101f, 0, -.4f, 0);
    } else text(c, C30B, 39, 128 + .364f * 30, s, 0x04101f, 0, 0, 0);
    if (!in->loaded) { text(c, in->error[0] ? C19W : C24, tx, line(114, 28, in->error[0] ? 19 : 24), in->error[0] ? in->error : "Not loaded", in->error[0] ? ERROR_INK : 0x6d7583, -1, in->error[0] ? -.28f : -.43f, 452); return; }
    if (in->error[0]) text(c, C15, tx, line(102, 28, 15), in->error, ERROR_INK, -1, 0, 452);
    else text(c, C24, title_start(c, tx, 116, in->detached), line(102, 28, 24), in->title, 0xf4f6f9, -1, -.43f, 452);
    if (in->eject == CTL_EJ_ASK) { text(c, C19W, tx, line(132, 24, 19), "Unload track?", 0xffffff, -1, -.2f, 0); return; }
    if (in->error[0]) return;
    /* Q begins with the key's box under it, ON AIR ends with it. Both have their places whether they are lit or not: the artist never moves */
    const float base = 143 + .364f * 14, air = width(C13B, "ON AIR", .25f) + 18, ax = 453 - air, qx = (float)CTL_KEY_TOUCH.x + 1;
    if (LARGE_MARK && t && t->service && t->mark) service_mark(c, t, placement[LARGE_MARK], 0xc3cad5);
    else icon(c, CI_NOTE, tx, 136, 0xc3cad5);
    text(c, C14, tx + 17, base, in->artist[0] ? in->artist : "Unknown artist", 0xc3cad5, -1, 0, qx - 10);
    if (in->quantize == 1) text(c, C19W, qx, 143 + .364f * 19, "Q", QUANTIZE_INK, -1, 0, 0);
    if (in->on_air == 1) box(c, ax, 133, air, 20, RND_TAG, 0xe01414, 1, 0xe01414, 1, 0), text(c, C13B, ax + air / 2, 143 + .364f * 12.8f, "ON AIR", 0xffffff, 0, .25f, 0);
}
int cd_clock(char *out, size_t cap, double pos, int remain, const cd_track *t)
{
    if (cd_unknown_time(1, remain, pos, t)) { snprintf(out, cap, "--:--"); return -1; }
    if (!(pos >= -NS_LEAD_S && pos < 36000)) pos = 0;
    /* Time counts up through zero. Remain includes the silence still to play. */
    const double s = remain && t && t->have ? fmax(0, t->len_s - pos) : pos;
    const int ms = (int)(fmin(fabs(s), 35999) * 1000);
    snprintf(out, cap, "%s%02d:%02d", s < 0 ? "-" : "", ms / 60000, ms / 1000 % 60);
    return ms % 1000;
}
static void time_part(const cv *c, const cd_in *in, const cd_track *t)
{
    char a[16], b[8];
    const int ms = cd_clock(a, sizeof a, in->loaded ? in->pos_s : 0, in->remain && in->loaded, t);
    if (ms < 0) strcpy(b, ".---");
    else snprintf(b, sizeof b, ".%03d", ms);
    const uint32_t on = in->loaded ? 0xf4f6f9 : 0x6d7583;
    const int font = strlen(a) > 5 ? C39 : C50;
    const float base = line(162, 48, CFONT[font].px), x = text(c, font, 14, base, a, on, -1, -2, 0);
    text(c, C25, x + 1, base, b, in->loaded ? 0xc3cad5 : 0x5a616d, -1, -.5f, 0);
    if (in->loaded && (in->key_open || in->eject == CTL_EJ_ASK)) return; /* the buttons stand there */
    fill(c, 226, 168, 2, 36, 0xffffff, .14f);
    text(c, in->remain ? C14B : C14, 240, line(168, 18, 14), "Remain", in->remain ? 0xffffff : 0x8791a0, -1, 0, 0);
    text(c, in->remain ? C14 : C14B, 240, line(186, 18, 14), "Time", in->remain ? 0x8791a0 : 0xffffff, -1, 0, 0);
}
static void key_part(const cv *c, const cd_in *in, const cd_track *t)
{
    if (!in->loaded || in->key_open || in->eject == CTL_EJ_ASK) return;
    const int n = in->shift_known ? in->shift : 0;
    if (!in->shift_known && !in->tone && !(t && t->key[0])) return;
    char key[16];
    ns_sounding_key(t ? t->key : "", n, in->tone, key, sizeof key);
    const float base = line(166, 40, 33), w = width(C33, key, -1);
    int f = C33;
    if (in->shift_known) { /* there, but quiet: it can be touched. As wide for "8A" as for "10B", with a shift or without (b.sr, 2026-12-28) */
        const cd_rect r = CTL_KEY_TOUCH;
        box(c, r.x, r.y, r.w, r.h, RND_KEY, 0xffffff, .045f, 0xffffff, .045f, 0), box(c, r.x, r.y, r.w, r.h, RND_KEY, 0xffffff, .095f, 0xffffff, .095f, 1), lip(c, r.x, r.y, r.w, r.h, RND_KEY, 0xffffff, .10f, 1);
        const float mid = (float)r.x + 23;
        if (n) {
            const int small = chip_w(C16B, n, 5) > 31; /* "+12" */
            if (446 - w < mid + chip_w(small ? C13B : C16B, n, small ? 3 : 5) / 2 + 7) f = C24; /* "G#m" beside "+11" */
            text(c, C14, mid, line(164, 17, 14), "Key", in->fits ? KEY_FITS : 0xa3abb8, 0, 0, 0);
            chip(c, small ? C13B : C16B, floorf(mid - chip_w(small ? C13B : C16B, n, small ? 3 : 5) / 2 + .5f), 183, n, small ? 3 : 5);
        } else text(c, C14, (float)r.x + 11, base, "Key", in->fits ? KEY_FITS : 0xa3abb8, -1, 0, 0);
    }
    text(c, f, 446, base, key, in->sync ? KEY_FITS : in->mt_off ? KEY_MT_OFF : 0xf4f6f9, 1, f == C33 ? -1 : -.6f, 0);
    if (!in->shift_known && key[0]) text(c, C14, 446 - w - 7, base, "Key", in->fits ? KEY_FITS : 0xa3abb8, 1, 0, 0);
}
static void range_pill(const cv *c, int g, float right, float y, float h) /* the fader's range, in the stock screen's colours */
{
    if (g <= 0) return;
    const int wide = g > 16;
    char s[8];
    snprintf(s, sizeof s, wide ? "WIDE" : "\xc2\xb1%d", g & 31);
    const uint32_t k = g == 6 ? 0x19d94f : g == 10 ? 0xff5a36 : 0xf6f8fb, w = wide ? 48 : g == 6 ? 38 : 44;
    if (wide) box(c, right - (float)w, y, (float)w, h, RND_TAG, 0xff5a36, .16f, 0xff5a36, .16f, 0), box(c, right - (float)w, y, (float)w, h, RND_TAG, 0xff5a36, 1, 0xff5a36, 1, 1.5f);
    else box(c, right - (float)w, y, (float)w, h, RND_TAG, k, 1, k, 1, 0);
    text(c, wide ? C14B : C15, right - (float)w / 2, line(y, h, wide ? 14 : 15), s, wide ? 0xff7a5a : 0x07120a, 0, 0, 0);
}
static void bpm_digits(const cd_in *in, char a[16], char b[8])
{
    if (in->hundredths) {
        snprintf(a, 16, "%d", in->hundredths / 100);
        snprintf(b, 8, ".%02d", in->hundredths % 100);
    } else {
        const int q = cd_tenths(in->bpm);
        snprintf(a, 16, "%d", q / 10);
        snprintf(b, 8, ".%d", q % 10 & 15);
    }
}
/* the fader's cap held in brackets, at m, n: it lands on whole BPMs (b.sr's C1, 2026-12-28: small and quiet). Green while it does, grey when not */
#ifndef CD_SIGN /* a test holds all the rest beside the card before it */
#define CD_SIGN 1
#endif
static void landing(const cv *c, float m, float n, int small, int on)
{
    if (!CD_SIGN) return;
    const uint32_t k = on ? 0x4ac974 : 0x5c6471;
    const float bw = small ? 11 : 18, bh = small ? 12 : 15, h = small ? 13 : 15, stub = small ? 5 : 6, w = small ? 6 : 10, t = small ? 4 : 6, a = .8f, dim = on ? .47f : .55f;
    fill(c, m - .5f, n - h, 1, stub, k, dim), fill(c, m - .5f, n + h - stub, 1, stub, k, dim);
    for (int q = 0; q < 2; q++) {
        const float x = q ? m + bw / 2 - 1.2f : m - bw / 2, s = small ? 2.4f : 3.6f;
        fill(c, x, n - bh / 2, 1.2f, bh, k, a);
        for (int j = 0; j < 2; j++) fill(c, q ? x - s + 1.2f : x, j ? n + bh / 2 - 1.2f : n - bh / 2, s, 1.2f, k, a * .9f);
    }
    box(c, m - w / 2, n - t / 2, w, t, 1.8f, k, 1, k, 1, 0);
    if (!small) fill(c, m - 3, n - .5f, 6, 1, on ? 0x0a2814 : 0x1e2127, 1);
}
static void bpm_part(const cv *c, const cd_in *in, const cd_track *t)
{
    const float X = CD_BPM_BOX.x, Y = CD_BPM_BOX.y, rim = .20f;
    /* the same box on both decks; the master's frame, digits and label are orange, not its ground (b.sr, 2026-12-26) */
    box(c, X, Y, CD_BPM_BOX.w, CD_BPM_BOX.h, RND_BOX, 0xffffff, FINE(.075f, .055f), 0xffffff, .03f, 0);
    if (in->master == 1) box(c, X, Y, CD_BPM_BOX.w, CD_BPM_BOX.h, RND_BOX, 0xff8a2b, 1, 0xff8a2b, 1, 2);
    else box(c, X, Y, CD_BPM_BOX.w, CD_BPM_BOX.h, RND_BOX, 0xffffff, rim, 0xffffff, rim, FINE(2, 1));
    text(c, C13, X + 13, line(Y + 9, 16, 13), "BPM", 0xe0e5ec, -1, 0, 0);
    if (in->master == 1) { const float w = width(C13B, "MASTER", .25f) + 16; box(c, X + 146 - w, Y + 8, w, 20, RND_TAG, 0xff8a2b, 1, 0xff8a2b, 1, 0), text(c, C13B, X + 146 - w / 2, Y + 18 + .364f * 12.8f, "MASTER", 0x1c0d00, 0, .25f, 0); }
    if (!in->loaded || !(in->bpm > 1 && in->bpm < 1000)) return;
    char a[16], b[8];
    bpm_digits(in, a, b);
    const uint32_t k = in->master == 1 ? 0xffa04e : 0xffffff;
    landing(c, X + 136, Y + 52, 0, in->land);
    own_steps = ns_look;
    const float base = line(Y + 27, 48, 39), x = text(c, C39, X + 11, base, a, k, -1, -1.37f, 0);
    text(c, C26, x, base, b, k, -1, -.9f, 0);
    const double rate = cd_rate(t, in->bpm, in->rate);
    if (rate > 0) {
        double p = (rate - 1) * 100;
        if (fabs(p) < .005) p = 0;
        char s[16];
        snprintf(s, sizeof s, fabs(p) < 99.995 ? "%+.2f" : "%+.0f", fabs(p) < 999 ? p : 999); /* WIDE goes to 100 */
        const float bl = line(Y + 74, 22, 19), e = text(c, C19, X + 13, bl, p == 0 ? "0.00" : s, 0xffffff, -1, -.19f, 0);
        text(c, C14, e + 2, bl, "%", 0xe0e5ec, -1, 0, 0);
    }
    own_steps = 0;
    range_pill(c, in->range, X + 146, Y + 74, 22);
}
#define HEARD 0x19d94f /* the place that is listened to (LINK CUE), as in scene.c */
static void map(const cv *c, const cd_in *in, const cd_track *t, uint32_t bg[CD_H][CD_W])
{
    const int L = 18, R = L + CD_MAPW;
    if (!in->loaded) return;
    if (in->wait) { load_map(c, in->wait, in->wait_ms, 0); return; }
    if (!t || !t->have) return;
    const int P = in->pos_s >= 0 ? (int)lround(in->pos_s / t->len_s * CD_MAPW) : -9;
    const int end = t->nph ? PB + PHH : WB + 2;
    for (int y = W0; y < end; y++) for (int x = L; x < R; x++) c->p[y][x] = 0x07080b;
    for (int i = 0; i < t->nph; i++) fill(c, (float)(L + t->ph[i].x0), W0, (float)(t->ph[i].x1 - t->ph[i].x0), PB - W0, t->ph[i].rgb, .23f), fill(c, (float)(L + t->ph[i].x0), PB, (float)(t->ph[i].x1 - t->ph[i].x0), PHH, t->ph[i].rgb, 1);
    for (int i = 1; i < t->nph; i++) fill(c, (float)(L + t->ph[i].x0) - .75f, W0, 1.5f, PB + PHH - W0, 0x000000, .55f);
    for (int i = 0; i < t->nnotch; i++) fill(c, (float)(L + t->notch[i]), PB + PHH - 4, 1, 4, 0x000000, .55f);
    if (t->rgb && (in->wave_rgb || t->only_rgb))
        nt_stem_map((nt_canvas){ &c->p[0][0], CD_W, c->x0, c->y0, c->x1, c->y1 }, L, WB, CD_MAPW, WB - W0, P, t->color, in->stems.scaled ? in->stems.scale : NULL);
    else for (int i = 0; i < CD_MAPW; i++) {
        static const uint32_t OC[2][3] = { { 0x1767ff, 0xffad24, 0xffffff }, { 0x123a80, 0x7d5a22, 0x7b8088 } };
        const uint32_t k[3] = { nt_dim(OC[i < P][0]), nt_dim(OC[i < P][1]), nt_dim(OC[i < P][2]) };
        const uint8_t *h = t->ov[i];
        uint8_t audible[3];
        if (in->stems.scaled) {
            for (int q=0;q<3;q++) audible[q]=(uint8_t)stem_scale(h[q],in->stems.scale[i]);
            for (int y=WB-h[2]; y<WB-audible[2]; y++) c->p[y][L+i]=STEM_GREY;
            h=audible;
        }
        for (int y = WB - h[2]; y < WB; y++) c->p[y][L + i] = y < WB - h[1] ? k[2] : y < WB - h[0] ? k[1] : k[0];
    }
    if (t->nph) {
        if (P > 0) fill(c, (float)L, PB, (float)(P < CD_MAPW ? P : CD_MAPW), PHH, 0x08090c, .55f);
        fill(c, (float)L, WB + 1, CD_MAPW, PB - WB - 1, 0x040508, .72f);
        for (int i = 0; i < CD_MAPW; i++) if (t->voc[i]) fill(c, (float)(L + i), VY, 1, 8, 0x8ad6ff, (float)t->voc[i] / 255.f * (in->stems.tag && !(in->stems.tag&1) ? .28f : 1.f));
    }
    if (in->loop && in->lp_out_s > in->lp_in_s) {
        const float a = (float)(in->lp_in_s / t->len_s * CD_MAPW), b = (float)(in->lp_out_s / t->len_s * CD_MAPW);
        if (a < CD_MAPW && b > 0) box(c, (float)L + (a > 0 ? a : 0), W0, (b < CD_MAPW ? b : CD_MAPW) - (a > 0 ? a : 0) < 4 ? 4 : (b < CD_MAPW ? b : CD_MAPW) - (a > 0 ? a : 0), WB - W0 + 1, 4, 0xff8a2b, 1, 0xff8a2b, 1, 2);
    }
    /* the map's round corners */
    for (int y = W0; y < end; y++) for (int x = L; x < R; x++) {
        if (y > W0 + 7 && y < PB + PHH - 8) continue;
        const float d = box_sd((float)x + .5f, (float)y + .5f, (float)(L + R) / 2, (W0 + PB + PHH) / 2.f, CD_MAPW / 2.f, (PB + PHH - W0) / 2.f, FINE(7, 4));
        if (d > -.5f) put(c, x, y, bg[y][x], 1 - cov(d));
    }
    for (int i = 0; i < t->nph; i++) { /* the whole name, or the colour alone */
        const int from = t->ph[i].x0 < P && t->ph[i].x1 > P ? P + 3 : t->ph[i].x0, room = t->ph[i].x1 - from;
        char n[16];
        snprintf(n, sizeof n, "%s", phrase_name(t->ph[i].fam));
        for (int q = 1; n[0] && n[q]; q++) if (n[q] >= 'A' && n[q] <= 'Z') n[q] = (char)(n[q] + 32);
        const float w = width(C13B, n, 0), x = (float)(L + from) + (room < 48 ? ((float)room - w) / 2 : 7), bl = line(PB, PHH - 1, 13);
        if (w + 7 > (float)room) continue;
        text(c, C13B, x, bl + 1, n, 0x101010, -1, 0, 0), text(c, C13B, x, bl, n, 0xffffff, -1, 0, 0);
    }
    for (int i = 0; i < t->nmem; i++) tri(c, (float)(L + t->mem[i].x) + .5f, W0 + 4.5f, 8.2f, 6.6f, 0, 0x000000), tri(c, (float)(L + t->mem[i].x) + .5f, W0 + 4.5f, 6.5f, 5, 0, t->mem[i].rgb);
    if (in->heard_ms > 0 && in->heard_ms - 1 <= t->len_s * 1000) { const float X = (float)(L + (int)lround((in->heard_ms - 1) / 1000.0 / t->len_s * CD_MAPW)); fill(c, X - 3, W0 - 4, 6, WB + 1 - W0 + 4, 0x000000, 1), fill(c, X - 1.5f, W0 - 4, 3, WB + 1 - W0 + 4, HEARD, 1); }
    if (P >= 0 && P <= CD_MAPW) fill(c, (float)(L + P) - 3, W0 - 4, 6, WB + 1 - W0 + 4, 0x000000, 1), fill(c, (float)(L + P) - 1.5f, W0 - 4, 3, WB + 1 - W0 + 4, 0xffffff, 1);
    if (in->target_ms && in->target_ms - 1 <= t->len_s * 1000 && t->len_s > 0) {
        float x = L + (float)((in->target_ms-1) / (1000.*t->len_s) * CD_MAPW);
        fill(c,x-3,W0,6,WB-W0,0,1);
        fill(c,x-1.5f,W0,3,WB-W0,in->target_rgb,1);
    }
    /* the hot cues' letters, in time; close ones side by side */
    int ord[8];
    cd_cue live[8];
    const cd_cue *hot[8];
    const int n = cue_order(in, t, ord, live, hot);
    float at[8];
    for (int j = 0; j < n; j++) at[j] = (float)L + (float)(hot[ord[j]]->ms / 1000.0 / t->len_s * CD_MAPW);
    for (int turn = 0; turn < 12; turn++) for (int j = 1; j < n; j++) if (at[j] - at[j - 1] < 19) { const float d = (19 - at[j] + at[j - 1]) / 2; at[j] += d, at[j - 1] -= d; }
    for (int j = 0; j < n; j++) { const float lo = j ? at[j - 1] + 19 : 17; if (at[j] < lo) at[j] = lo; }
    for (int j = n - 1; j >= 0; j--) { const float hi = j < n - 1 ? at[j + 1] - 19 : 608; if (at[j] > hi) at[j] = hi; }
    for (int j = 0; j < n; j++) {
        const cd_cue *q = hot[ord[j]];
        const char s[2] = { (char)('A' + ord[j]), 0 };
        const float x = at[j];
        box(c, x - 9, 215, 18, 18, RND_TAG, q->rgb, 1, q->rgb, 1, 0), text(c, C13B, x, 224 + .364f * 13, s, ink(q->rgb), 0, 0, 0);
    }
}

static uint64_t mixh(uint64_t h, const void *p, size_t n) { const uint8_t *b = p; while (n--) h = (h ^ *b++) * 1099511628211ull; return h; }
#define H(v) h = mixh(h, &(v), sizeof(v))
static uint64_t pad_hash(uint64_t h, const cd_in *in, const cd_track *t)
{
    H(in->mode);
    if (cd_stem_live(in,t)) {
        H(in->stem_pads), H(in->stems.tag);
    } else {
        H(in->jump2_first), H(in->down), H(in->armed), H(in->dark);
        if (in->mode <= PM_GATECUE) H(in->bank);
        if (in->mode >= PM_BEATLOOP && in->loop) H(in->lp_num), H(in->lp_den);
    }
    return h;
}
static double sane(double v, double lo, double hi, double other) { return v >= lo && v <= hi ? v : other; }
unsigned cd_step(cd_card *c, const cd_in *told, const cd_track *t, int most)
{
    cd_in is = *told, *in = &is;
    is.pos_s = sane(is.pos_s, -NS_LEAD_S, 36000, 0), is.bpm = sane(is.bpm, 0, 1000, 0), is.lp_in_s = sane(is.lp_in_s, 0, 36000, 0), is.lp_out_s = sane(is.lp_out_s, 0, 36000, 0);
    static const int ORDER[CP_N] = { CP_PADS, CP_TIME, CP_MAP, CP_HEAD, CP_BPM, CP_KEY };
    static const int ANEW[CP_N] = { CP_MAP, CP_HEAD, CP_PADS, CP_TIME, CP_BPM, CP_KEY }; /* a new ground: the map and the name over it together */
    const int have = in->loaded && t && t->have, usb = t ? t->usb : 0;
    if (!have || t->stream || t->service || in->wait != LD_LIVE) in->stems.tag=in->stems.scaled=0;
    uint64_t h0 = 14695981039346656037ull, h;
    unsigned done = 0;
    /* the track, as its analysis is (its ground, its map, its cues). While its wave is loading the ground is a bare one: the track's colours
     * come with its map; what else is known of it (name, cues, key) is drawn at once */
    h = h0;
    if (have) h = mixh(h, t, sizeof *t);
    const int live = have && (in->wait == LD_LIVE || in->wait == LD_HOLD);
    const uint64_t th = h | 1, gh = live ? th : h0 | 1;
    int key = (int)(uint32_t)(gh >> 1);
    if (!key) key = 1;
    c->gaps = 0;
    if (key != c->bg_ok) {
        const int first = !c->bg_ok;
        ground(c, live ? t : NULL); /* into bg, which is not shown */
        c->bg_ok = key;
        memset(c->was, 0, sizeof c->was);
        if (!first) { c->owed = 3; return 0; } /* shown from the next call on, a little at a time */
        memcpy(c->px, c->bg, sizeof c->px);
        c->owed = 0;
        done |= 1u << CP_N; /* the whole card */
        most = CP_N;
    }
    /* the controls lie over three parts: when they change, those are drawn first and in this call, so they come and go whole */
    const uint32_t ctl = in->loaded ? (uint32_t)(in->eject & 3) | (uint32_t)(in->key_open != 0) << 2 | (uint32_t)(in->shift_known != 0) << 3 | (uint32_t)(in->busy != 0) << 4 | (uint32_t)(in->shift & 255) << 8 : 0;
    static const int TAPPED[CP_N] = { CP_HEAD, CP_TIME, CP_KEY, CP_PADS, CP_MAP, CP_BPM };
    const int *order = !c->was[CP_MAP] || !c->was[CP_HEAD] ? ANEW : ORDER;
    static const int STEM[CP_N] = { CP_HEAD, CP_MAP, CP_TIME, CP_PADS, CP_BPM, CP_KEY };
    static const int TOGGLES[CP_N] = { CP_PADS, CP_HEAD, CP_MAP, CP_TIME, CP_BPM, CP_KEY };
    if (c->tag != in->stems.tag && ctl == c->ctl)
        order = c->stem_page || cd_stem_live(in,t) ? TOGGLES : STEM;
    if (ctl != c->ctl && order == ORDER) order = TAPPED, most = most < 3 ? 3 : most;
    c->ctl = ctl;
    for (int o = 0; o < CP_N && most > 0; o++) {
        const int p = order[o];
        if (p == CP_MAP && in->wait == LD_HOLD) continue;
        h = th;
        H(in->deck), H(in->loaded);
        const uint64_t bpm_key = cd_bpm_key(in->bpm);
        const int px = have && in->pos_s >= 0 ? (int)lround(in->pos_s / t->len_s * CD_MAPW) : -9, ms = (int)(in->pos_s * 1000);
        switch (p) {
        case CP_PADS: h = pad_hash(h,in,t); break;
        case CP_HEAD: H(in->stems.tag), H(in->detached), H(ctl), H(in->on_air), H(in->quantize), H(usb), h = mixh(h, in->error, strlen(in->error)), h = mixh(h, in->title, strlen(in->title)), h = mixh(h, in->artist, strlen(in->artist)); break;
        case CP_TIME: H(ms), H((int){in->pos_s < 0}), H(in->remain); if (in->key_open || in->eject == CTL_EJ_ASK) H(ctl); if (in->key_open) H(in->tone), H(in->sync), H(in->mt_off); break;
        case CP_KEY: H(ctl), H(in->fits), H(in->tone), H(in->sync), H(in->mt_off); break;
        case CP_BPM: H(bpm_key), H(in->master), H(in->range), H(in->land); if (t && t->variable) H(in->rate); if (in->hundredths) H(in->hundredths); break;
        case CP_MAP: H(px), H(in->bank.pad), H(in->bank.checked), H(in->wave_rgb), H(nt_soft3), H(in->loop), H(in->heard_ms), H(in->target_ms), H(in->target_rgb), H(in->wait); if (in->loop) H(in->lp_in_s), H(in->lp_out_s); break;
        }
        if (p == CP_MAP && in->wait) h = h0, H(in->deck), H(in->loaded), H(in->wait);
        if (p == CP_MAP) { H(in->stems.tag), H(in->stems.scaled); if (in->stems.scaled) H(in->stems.scale); }
        h |= 1;
        if (h == c->was[p]) continue;
        const cd_rect r = CD_PART[p];
        const cv v = { c->px, r.x, r.y, r.x + r.w, r.y + r.h };
        for (int y = r.y; y < r.y + r.h; y++) memcpy(&c->px[y][r.x], &c->bg[y][r.x], (size_t)r.w * 4);
        switch (p) {
        case CP_PADS: c->stem_page=cd_stem_live(in,t), pads(&v, in, t, 0); break;
        case CP_HEAD: c->tag=in->stems.tag, head(&v, in, t), controls(&v, in, t); break;
        case CP_TIME: time_part(&v, in, t), controls(&v, in, t); break;
        case CP_KEY: key_part(&v, in, t), controls(&v, in, t); break;
        case CP_BPM: bpm_part(&v, in, t); break;
        case CP_MAP: map(&v, in, t, c->bg); break;
        }
        c->was[p] = h, done |= 1u << p, most--;
    }
    for (int half = 1; half <= 2 && most > 0; half <<= 1) {
        if (!(c->owed & half)) continue;
        for (int g = 0; g < CD_NGAP; g++)
            if (CD_GAP[g].half == half) {
                const cd_rect r = CD_GAP[g].r;
                for (int y = r.y; y < r.y + r.h; y++) memcpy(&c->px[y][r.x], &c->bg[y][r.x], (size_t)r.w * 4);
            }
        c->owed &= (uint8_t)~half, c->gaps |= (uint8_t)half, done |= 1u << CP_N, most--;
    }
    return done;
}

/* ---- 4 DECK: the small card (the mockup redesign-D-4deck) ---- */
const cd_rect CD4_PART[C4_ALL] = { { 184, 0, 302, 52 }, { 40, 0, 144, 52 }, { 487, 6, 132, 118 }, { 40, 52, 446, 76 }, { 0, 0, NS4_SPINE_W, NS4_CARD_H } };
#define M4X 50
#define M4W 426
enum { M4_TOP = 75, M4_BASE = 110, M4_BAR = 112, M4_BARH = 11 };
static void ground4(cd_card *c, const cd_in *in, const cd_track *t)
{
    static const uint32_t OUT = 0x050608;
    cv v = { c->bg, 0, 0, NS4_CARD_W, NS4_CARD_H };
    for (int y = 0; y < NS4_CARD_H; y++) for (int x = 0; x < NS4_CARD_W; x++) c->bg[y][x] = OUT;
    box(&v, 0, 0, NS4_CARD_W, NS4_CARD_H, RND_BOX, CARD_TOP, 1, CARD_FOOT, 1, 0);
    if (t && !t->nph) minutes(&v, M4X, M4_BASE + 1, M4W, 17, t->len_s, 1);
    if (t && t->nph) { /* the phrases' colours behind the card, blurred, strongest at the bottom */
        float ker[34], sum = 0;
        for (int i = 0; i <= 33; i++) ker[i] = expf(-(float)((i * 2 - 33) * (i * 2 - 33)) / (2 * 22.f * 22.f)), sum += ker[i];
        for (int x = 0; x < NS4_CARD_W; x++) {
            float s[3] = { 0, 0, 0 };
            for (int i = 0; i <= 33; i++) {
                const float mx = ((float)(x + i * 2 - 33)) * CD_MAPW / NS4_CARD_W; /* the whole song across the card */
                int p = 0;
                while (p < t->nph - 1 && mx >= t->ph[p].x1) p++;
                for (int q = 0; q < 3; q++) s[q] += ker[i] * (float)(t->ph[p].rgb >> (16 - 8 * q) & 255);
            }
            const uint32_t k = (uint32_t)(s[0] / sum) << 16 | (uint32_t)(s[1] / sum) << 8 | (uint32_t)(s[2] / sum);
            const int flat_x = x >= 19 && x < NS4_CARD_W - 19;
            for (int y = 32; y < NS4_CARD_H; y++) {
                const float m = y >= 92 ? .6f + .4f * (float)(y - 92) / 68 : .6f * (float)(y - 32) / 60;
                const float a = .14f * m;
                if ((flat_x && y < NS4_CARD_H - 1) || (x >= 1 && x < NS4_CARD_W - 1 && y < NS4_CARD_H - 19)) {
                    const unsigned ak = (unsigned)(int)(a * 256 + .5f), aq = 256 - ak;
                    c->bg[y][x] = blend_px(c->bg[y][x], k, ak, aq);
                } else {
                    put(&v, x, y, k, a * cov(box_sd((float)x + .5f, (float)y + .5f, NS4_CARD_W / 2.f, NS4_CARD_H / 2.f, NS4_CARD_W / 2.f, NS4_CARD_H / 2.f, RND_BOX)));
                }
            }
        }
    }
    /* the deck's block, as at the left of its wave: blue when its side shows it */
    const int marked = t && t->service;
    const mark_place p = placement[SMALL_MARK];
    cv spine = { c->bg, 0, 0, NS4_SPINE_W, marked ? p.band : NS4_CARD_H };
    box(&spine, 0, 0, 60, NS4_CARD_H, RND_BOX, in->sel ? FINE(0x4a9dff, 0x3f93fa) : FINE(0x454c58, 0x3f4651), 1, in->sel ? FINE(0x2079f0, 0x2a80f1) : 0x353b45, 1, 0);
    char s[4];
    snprintf(s, sizeof s, "%d", (in->deck & 3) + 1);
    text(&v, marked ? C24 : C30B, NS4_SPINE_W / 2.f, marked ? p.baseline : NS4_CARD_H / 2.f + .364f * 30, s, in->sel ? 0x04101f : 0xffffff, 0, 0, 0);
    if (marked) {
        spine.y0 = p.band, spine.y1 = NS4_CARD_H;
        box(&spine, 0, 0, 60, NS4_CARD_H, RND_BOX, MARK_BAND, 1, MARK_BAND, 1, 0);
        service_mark(&spine, t, p, 0xeef2f7);
    }
    if (in->sel) box(&v, 0, 0, NS4_CARD_W, NS4_CARD_H, RND_BOX, 0x4a9dff, FINE(.85f, .75f), 0x4a9dff, FINE(.85f, .75f), FINE(1.5f, 1));
    else box(&v, 0, 0, NS4_CARD_W, NS4_CARD_H, RND_BOX, 0xffffff, FINE(.19f, .13f), 0xffffff, FINE(.19f, .13f), 1);
}
/* 2/4 DECK: the key, ending at a fixed place; with a shift its chip stands where the word was */
static void key24(const cv *c, const cd_in *in, const cd_track *t)
{
    const int n = in->shift_known ? in->shift : 0;
    char key[16];
    ns_sounding_key(t ? t->key : "", n, in->tone, key, sizeof key);
    const float w = key[0] ? width(C19W, key, 0) : 0;
    if (key[0]) text(c, C19W, CTL24_KEY_R, line(30, 20, 19), key, in->sync ? KEY_FITS : in->mt_off ? KEY_MT_OFF : 0xf4f6f9, 1, 0, 0);
    if (n) chip(c, C15, CTL24_KEY_R - (key[0] ? w + 6 : 0) - chip_w(C15, n, 4), 30, n, 4);
    else if (key[0] || in->shift_known) text(c, C14, CTL24_KEY_R - (key[0] ? w + 6 : 0), line(31, 18, 14), "Key", in->fits ? KEY_FITS : 0xa3abb8, 1, 0, 0);
}
static void eject4(const cv *c, int state) { eject_key(c, CTL4_EJ_CX - 18, CTL4_EJ_CY - 17, 36, 34, state), eject_mark(c, CTL4_EJ_CX, CTL4_EJ_CY, 16, eject_ink(state)); }
static void head4(const cv *c, const cd_in *in, const cd_track *t)
{
    if (in->error[0]) {
        text(c, C15, 187, line(7, 23, 15), in->error, ERROR_INK, -1, 0, in->loaded ? CTL4_TITLE_R : 482);
        if (in->loaded) eject4(c, in->eject);
        return;
    }
    if (in->mid && in->loaded && in->key_open && in->eject != CTL_EJ_ASK) { /* the arrows lie over the name and what is under it */
        key_arrows(c, in, t, CTL24_MINUS, CTL24_MID, CTL24_PLUS);
        eject4(c, in->eject);
        return;
    }
    if (!in->loaded) { text(c, C19W, 187, line(7, 23, 19), "Not loaded", 0x6d7583, -1, -.29f, 0); return; }
    text(c, C19W, title_start(c, 187, 18, in->detached), line(7, 23, 19), in->title, 0xf4f6f9, -1, -.29f, CTL4_TITLE_R);
    eject4(c, in->eject);
    const float base = line(31, 18, 14), g = 11;
    if (in->mid) {
        text(c, C14B, 188, base, in->remain ? "Remain" : "Time", 0xffffff, -1, 0, 0);
        if (in->quantize == 1) fill(c, 252, 34, 1, 13, 0xffffff, .2f);
        if (in->quantize == 1) text(c, C16B, 264, base, "Q", QUANTIZE_INK, -1, 0, 0);
        key24(c, in, t);
        return;
    }
    float x = text(c, in->remain ? C14B : C14, 188, base, "Remain", in->remain ? 0xffffff : 0x8791a0, -1, 0, 0) + 7;
    x = text(c, in->remain ? C14 : C14B, x, base, "Time", in->remain ? 0x8791a0 : 0xffffff, -1, 0, 0) + g;
    fill(c, x, 34, 1, 13, 0xffffff, .2f), x += 1 + g;
    const char *usb = card_usb(t);
    if (usb) text(c, C14, x, base, usb, 0xc3cad5, -1, 0, 0);
    if (in->quantize == 1) text(c, C16B, 352, base, "Q", QUANTIZE_INK, -1, 0, 0);
}
static void time4(const cv *c, const cd_in *in, const cd_track *t)
{
    char a[16];
    cd_clock(a, sizeof a, in->loaded ? in->pos_s : 0, in->remain && in->loaded, t);
    const int font = strlen(a) > 5 ? C39 : C50;
    text(c, font, 46, line(9, 38, font == C39 ? 39 : 48), a, in->loaded ? 0xf4f6f9 : 0x6d7583, -1, -2.1f, 0);
}
static void bpm4(const cv *c, const cd_in *in, const cd_track *t)
{
    const float X = CD4_BPM_BOX.x, Y = CD4_BPM_BOX.y;
    const int m = in->master == 1;
    if (m) box(c, X, Y, CD4_BPM_BOX.w, CD4_BPM_BOX.h, RND_KEY, 0xff8a2b, 1, 0xff8a2b, 1, 2); /* the master: frame, digits and label, no ground */
    text(c, C13, X + 11, line(Y + 9, 16, 13), "BPM", 0xe0e5ec, -1, 0, 0);
    if (m) { const float w = width(C13B, "MASTER", .1f) + 12; box(c, X + 119 - w, Y + 8, w, 19, RND_TAG, 0xff8a2b, 1, 0xff8a2b, 1, 0), text(c, C13B, X + 119 - w / 2, Y + 17.5f + .364f * 13, "MASTER", 0x1c0d00, 0, .1f, 0); }
    if (!in->loaded || !(in->bpm > 1 && in->bpm < 1000)) return;
    char a[16], b[8];
    bpm_digits(in, a, b);
    const uint32_t k = m ? 0xffa04e : 0xffffff;
    landing(c, X + 118, Y + 53.5f, 1, in->land);
    own_steps = ns_look;
    const float base = line(Y + 31, 46, 44), x = text(c, in->hundredths ? C39 : C44, X + FINE(8, 10), base, a, k, -1, -1.76f, 0);
    text(c, C26, x, base, b, k, -1, -.9f, 0);
    const double rate = cd_rate(t, in->bpm, in->rate);
    if (rate > 0) {
        double p = (rate - 1) * 100;
        if (fabs(p) < .005) p = 0;
        char s[16];
        snprintf(s, sizeof s, fabs(p) < 99.995 ? "%+.2f" : "%+.0f", fabs(p) < 999 ? p : 999); /* WIDE goes to 100 */
        const float bl = line(Y + 83, 20, 17), e = text(c, C19, X + 11, bl, p == 0 ? "0.00" : s, 0xffffff, -1, -.3f, 0);
        text(c, C13, e + 1, bl, "%", 0xe0e5ec, -1, 0, 0);
    }
    own_steps = 0;
    range_pill(c, in->range, X + 119, Y + 83, 20);
}
static void map4(const cv *c, const cd_in *in, const cd_track *t, uint32_t bg[CD_H][CD_W])
{
    const int L = M4X, R = L + M4W, END = M4_BAR + M4_BARH;
    if (in->loaded && in->eject == CTL_EJ_ASK) { /* the question takes the small map's place */
        /* Hide the cached ruler. On a card without phrase colours each
         * row here is the same shade as the margin beside it. */
        if (t && t->have && !t->nph && !in->wait)
            for (int y = M4_BASE + 1; y < c->y1; y++)
                for (int x = L; x < R; x++) c->p[y][x] = bg[y][L-1];
        text(c, C19W, 50, line(62, 54, 19), "Unload track?", 0xffffff, -1, -.2f, 0);
        ask_buttons(c, CTL4_UNLOAD, CTL4_CANCEL);
        return;
    }
    if (!in->loaded) return;
    if (in->wait) { load_map(c, in->wait, in->wait_ms, 1); return; }
    if (!t || !t->have) return;
    const float sc = (float)M4W / CD_MAPW; /* what cd_track_make worked out is for the large card's map */
    const int P = in->pos_s >= 0 ? (int)lround(in->pos_s / t->len_s * M4W) : -9;
    const int end = t->nph ? END : M4_BASE + 1;
    for (int y = M4_TOP; y < end; y++) for (int x = L; x < R; x++) c->p[y][x] = 0x07080b;
    for (int i = 0; i < t->nph; i++) {
        const float x0 = (float)L + (float)t->ph[i].x0 * sc, w = (float)(t->ph[i].x1 - t->ph[i].x0) * sc;
        fill(c, x0, M4_TOP, w, M4_BAR - M4_TOP, t->ph[i].rgb, .24f), fill(c, x0, M4_BAR, w, M4_BARH, t->ph[i].rgb, 1);
    }
    for (int i = 1; i < t->nph; i++) fill(c, (float)L + (float)t->ph[i].x0 * sc - .5f, M4_TOP, 1, END - M4_TOP, 0x000000, .55f);
    for (int i = 0; i < t->nnotch; i++) fill(c, (float)L + (float)t->notch[i] * sc, M4_BAR, 1, M4_BARH, 0x000000, .55f);
    if (t->rgb && (in->wave_rgb || t->only_rgb))
        nt_stem_map((nt_canvas){ &c->p[0][0], CD_W, c->x0, c->y0, c->x1, c->y1 }, L, M4_BASE, M4W, M4_BASE - M4_TOP, P, t->color, in->stems.scaled ? in->stems.scale : NULL);
    else for (int i = 0; i < M4W; i++) {
        static const uint32_t OC[2][3] = { { 0x1767ff, 0xffad24, 0xffffff }, { 0x123a80, 0x7d5a22, 0x7b8088 } };
        const uint32_t k[3] = { nt_dim(OC[i < P][0]), nt_dim(OC[i < P][1]), nt_dim(OC[i < P][2]) };
        const int a = i * CD_MAPW / M4W, b = (i + 1) * CD_MAPW / M4W;
        int h[3] = { 0, 0, 0 };
        for (int j = a; j < b || j == a; j++) for (int q = 0; q < 3; q++) if (t->ov[j][q] > h[q]) h[q] = t->ov[j][q];
        for (int q = 0; q < 3; q++) h[q] = (h[q] * (M4_BASE - M4_TOP) + 39) / 78;
        if (in->stems.scaled) {
            const int full=h[2];
            for (int q=0;q<3;q++) h[q]=stem_scale(h[q],in->stems.scale[a]);
            for (int y=M4_BASE-full; y<M4_BASE-h[2]; y++) c->p[y][L+i]=STEM_GREY;
        }
        for (int y = M4_BASE - h[2]; y < M4_BASE; y++) c->p[y][L + i] = y < M4_BASE - h[1] ? k[2] : y < M4_BASE - h[0] ? k[1] : k[0];
    }
    if (t->nph && P > 0) fill(c, (float)L, M4_BAR, (float)(P < M4W ? P : M4W), M4_BARH, 0x08090c, .55f);
    if (in->loop && in->lp_out_s > in->lp_in_s) {
        float a = (float)(in->lp_in_s / t->len_s * M4W), b = (float)(in->lp_out_s / t->len_s * M4W);
        if (a < M4W && b > 0) {
            if (a < 0) a = 0;
            if (b > M4W) b = M4W;
            box(c, (float)L + a, M4_TOP, b - a < 4 ? 4 : b - a, M4_BASE - M4_TOP + 1, 3, 0xff8a2b, 1, 0xff8a2b, 1, 2);
        }
    }
    for (int y = M4_TOP; y < end; y++) for (int x = L; x < R; x++) { /* the map's round corners */
        if (y > M4_TOP + 5 && y < END - 6) continue;
        const float d = box_sd((float)x + .5f, (float)y + .5f, (float)(L + R) / 2, (M4_TOP + END) / 2.f, M4W / 2.f, (END - M4_TOP) / 2.f, FINE(5, 3));
        if (d > -.5f) put(c, x, y, bg[y][x], 1 - cov(d));
    }
    for (int i = 0; i < t->nmem; i++) tri(c, (float)L + (float)t->mem[i].x * sc + .5f, M4_TOP + 3.5f, 6.4f, 5.2f, 0, 0x000000), tri(c, (float)L + (float)t->mem[i].x * sc + .5f, M4_TOP + 3.5f, 5, 4, 0, t->mem[i].rgb);
    if (in->heard_ms > 0 && in->heard_ms - 1 <= t->len_s * 1000) { const float X = (float)(L + (int)lround((in->heard_ms - 1) / 1000.0 / t->len_s * M4W)); fill(c, X - 2.5f, 71, 5, M4_BASE - 71, 0x000000, 1), fill(c, X - 1.5f, 71, 3, M4_BASE - 71, HEARD, 1); }
    if (P >= 0 && P <= M4W) fill(c, (float)(L + P) - 2.5f, 71, 5, M4_BASE - 71, 0x000000, 1), fill(c, (float)(L + P) - 1.5f, 71, 3, M4_BASE - 71, 0xffffff, 1);
    if (in->target_ms && in->target_ms - 1 <= t->len_s * 1000 && t->len_s > 0) {
        float x = L + (float)((in->target_ms-1) / (1000.*t->len_s) * M4W);
        fill(c,x-3,M4_TOP,6,M4_BASE-M4_TOP,0,1);
        fill(c,x-1.5f,M4_TOP,3,M4_BASE-M4_TOP,in->target_rgb,1);
    }
    int ord[8];
    cd_cue live[8];
    const cd_cue *hot[8];
    const int n = cue_order(in, t, ord, live, hot);
    float at[8];
    for (int j = 0; j < n; j++) at[j] = (float)L + (float)(hot[ord[j]]->ms / 1000.0 / t->len_s * M4W);
    for (int turn = 0; turn < 12; turn++) for (int j = 1; j < n; j++) if (at[j] - at[j - 1] < 18) { const float d = (18 - at[j] + at[j - 1]) / 2; at[j] += d, at[j - 1] -= d; }
    for (int j = 0; j < n; j++) { const float lo = j ? at[j - 1] + 18 : 49; if (at[j] < lo) at[j] = lo; }
    for (int j = n - 1; j >= 0; j--) { const float hi = j < n - 1 ? at[j + 1] - 18 : 476; if (at[j] > hi) at[j] = hi; }
    for (int j = 0; j < n; j++) {
        const cd_cue *q = hot[ord[j]];
        const char s[2] = { (char)('A' + ord[j]), 0 };
        box(c, at[j] - 8.5f, 56, 17, 17, RND_TAG, q->rgb, 1, q->rgb, 1, 0), text(c, C13B, at[j], 64.5f + .364f * 13, s, ink(q->rgb), 0, 0, 0);
    }
}
unsigned cd4_step(cd_card *c, const cd_in *told, const cd_track *t, int most)
{
    cd_in is = *told, *in = &is;
    is.pos_s = sane(is.pos_s, -NS_LEAD_S, 36000, 0), is.bpm = sane(is.bpm, 0, 1000, 0), is.lp_in_s = sane(is.lp_in_s, 0, 36000, 0), is.lp_out_s = sane(is.lp_out_s, 0, 36000, 0);
    static const int ORDER[C4_ALL] = { C4_TIME, C4_MAP, C4_BPM, C4_HEAD, C4_AIR };
    const int have = in->loaded && t && t->have, usb = t ? t->usb : 0;
    if (!have || t->stream || t->service || in->wait != LD_LIVE) in->stems.tag=in->stems.scaled=0;
    uint64_t h0 = 14695981039346656037ull, h;
    unsigned done = 0;
    h = h0;
    if (have) h = mixh(h, t, sizeof *t);
    const uint64_t th = h | 1;
    const int live = have && (in->wait == LD_LIVE || in->wait == LD_HOLD);
    h = live ? th : h0; /* the ground, as in cd_step */
    H(in->sel), H(in->deck);
    int key = (int)(uint32_t)((h | 1) >> 1);
    if (!key) key = 1;
    c->gaps = 0;
    if (key != c->bg_ok) {
        ground4(c, in, live ? t : NULL);
        c->bg_ok = key, c->owed = 0;
        memset(c->was, 0, sizeof c->was);
        memcpy(c->px, c->bg, sizeof c->px[0] * NS4_CARD_H);
        done |= 1u << CP_N;
        most = C4_ALL;
    }
    const uint32_t ctl = in->loaded ? (uint32_t)(in->eject & 3) : 0; /* over the head and the map; the key's are in the head alone */
    const uint32_t keys = in->loaded && in->mid ? 1u | (uint32_t)(in->key_open != 0) << 2 | (uint32_t)(in->shift_known != 0) << 3 | (uint32_t)(in->busy != 0) << 4 | (uint32_t)(in->shift & 255) << 8 : 0;
    static const int TAPPED[C4_ALL] = { C4_HEAD, C4_MAP, C4_TIME, C4_BPM, C4_AIR };
    static const int STEM[C4_ALL] = { C4_AIR, C4_MAP, C4_TIME, C4_BPM, C4_HEAD };
    const int edge = c->tag != in->stems.tag;
    const int *order = edge ? STEM : ORDER;
    if ((ctl | keys << 4) != c->ctl && !(done >> CP_N & 1)) order = TAPPED, most = most < 2 ? 2 : most;
    c->ctl = ctl | keys << 4;
    for (int o = 0; o < (in->mid || edge || c->tag ? C4_ALL : C4_N) && most > 0; o++) {
        const int p = order[o];
        if (p == C4_MAP && in->wait == LD_HOLD) continue;
        h = th;
        H(in->sel), H(in->deck), H(in->loaded);
        const uint64_t bpm_key = cd_bpm_key(in->bpm);
        const int px = have && in->pos_s >= 0 ? (int)lround(in->pos_s / t->len_s * M4W) : -9, sec = (int)(in->remain && have ? t->len_s - in->pos_s : in->pos_s);
        switch (p) {
        case C4_AIR: H(in->stems.tag); if (in->mid) H(in->on_air); break;
        case C4_HEAD: H(in->detached), H(ctl), H(keys), H(in->tone), H(in->sync), H(in->mt_off), H(in->fits), H(in->quantize), H(usb), H(in->remain), h = mixh(h, in->error, strlen(in->error)), h = mixh(h, in->title, strlen(in->title)); break;
        case C4_TIME: H(sec), H((int){in->pos_s < 0}), H(in->remain); break;
        case C4_BPM: H(bpm_key), H(in->master), H(in->range), H(in->land); if (t && t->variable) H(in->rate); if (in->hundredths) H(in->hundredths); break;
        case C4_MAP: H(px), H(in->bank.pad), H(in->bank.checked), H(in->wave_rgb), H(nt_soft3), H(in->loop), H(in->heard_ms), H(in->target_ms), H(in->target_rgb), H(in->wait); if (ctl == CTL_EJ_ASK) H(ctl); if (in->loop) H(in->lp_in_s), H(in->lp_out_s); break;
        }
        if (p == C4_MAP && in->wait) { h = h0, H(in->sel), H(in->deck), H(in->loaded), H(in->wait); if (ctl == CTL_EJ_ASK) H(ctl); }
        if (p == C4_MAP) { H(in->stems.tag), H(in->stems.scaled); if (in->stems.scaled) H(in->stems.scale); }
        h |= 1;
        if (h == c->was[p]) continue;
        const cd_rect r = CD4_PART[p];
        const cv v = { c->px, r.x, r.y, r.x + r.w, r.y + r.h };
        for (int y = r.y; y < r.y + r.h; y++) memcpy(&c->px[y][r.x], &c->bg[y][r.x], (size_t)r.w * 4);
        switch (p) {
        case C4_HEAD: head4(&v, in, t); break;
        case C4_AIR:
            c->tag=in->stems.tag;
            if (in->mid && in->on_air) {
                cv e = v; e.x1 = 4;
                box(&e, 0, 0, 60, NS4_CARD_H, RND_BOX, 0xff2a22, 1, 0xff2a22, 1, 0);
            }
            if (c->tag) {
                /* In the 36 px spine leave 4 px for ON AIR and move the
                 * digit five pixels right. Keep its original baseline. */
                cv e=v; e.x0=4; e.y0=40; e.y1=90;
                box(&e,0,0,60,NS4_CARD_H,RND_BOX,in->sel ? FINE(0x4a9dff,0x3f93fa) : FINE(0x454c58,0x3f4651),1,
                    in->sel ? FINE(0x2079f0,0x2a80f1) : 0x353b45,1,0);
                char num[2]={(char)('1'+(in->deck&3)),0};
                text(&e,C30B,23,NS4_CARD_H/2.f+.364f*30,num,in->sel ? 0x04101f : 0xffffff,0,0,0);
                stem_tag(&v,in->mid ? 4 : 1,42,in->mid ? 8 : 10,c->tag);
            }
            break;
        case C4_TIME: time4(&v, in, t); break;
        case C4_BPM: bpm4(&v, in, t); break;
        case C4_MAP: map4(&v, in, t, c->bg); break;
        }
        c->was[p] = h, done |= 1u << p, most--;
    }
    return done;
}

/* ---- 2/4 DECK: the pads' strip ---- */
unsigned cdp_step(cd_card *c, const cd_in *in, const cd_track *t)
{
    const int have = in->loaded && t && t->have;
    uint64_t h = 14695981039346656037ull;
    unsigned done = 0;
    if (!c->bg_ok) {
        const cv g = { c->bg, 0, 0, CD_W, CDP_H };
        for (int y = 0; y < CDP_H; y++) for (int x = 0; x < CD_W; x++) c->bg[y][x] = 0x050608;
        box(&g, 0, 0, CD_W, CDP_H, RND_BOX, CARD_TOP, 1, CARD_FOOT, 1, 0), box(&g, 0, 0, CD_W, CDP_H, RND_BOX, 0xffffff, FINE(.24f, .15f), 0xffffff, FINE(.24f, .15f), 1);
        c->bg_ok = 1, c->was[CP_PADS] = 0, done = 1u << CP_N;
    }
    c->gaps = 0;
    if (have) h = mixh(h, t, sizeof *t);
    H(in->deck), H(in->loaded);
    h = pad_hash(h,in,t);
    h |= 1;
    if (h == c->was[CP_PADS]) return done;
    const cv v = { c->px, 0, 0, CD_W, CDP_H };
    c->stem_page = cd_stem_live(in,t);
    memcpy(c->px, c->bg, sizeof c->px[0] * CDP_H), pads(&v, in, t, 1);
    c->was[CP_PADS] = h;
    return done | 1u << CP_PADS;
}

void cd_map_cell(cd_card *c, const cd_in *told, const cd_track *t, int four)
{
    cd_in is = *told, *in = &is;
    is.pos_s = sane(is.pos_s, -NS_LEAD_S, 36000, 0), is.lp_in_s = sane(is.lp_in_s, 0, 36000, 0), is.lp_out_s = sane(is.lp_out_s, 0, 36000, 0);
    if (in->wait) t = NULL;
    const int have = in->loaded && t && t->have;
    if (four) ground4(c, in, have ? t : NULL);
    else ground(c, have ? t : NULL);
    const cd_rect r = four ? CD4_PART[C4_MAP] : CD_PART[CP_MAP];
    const cv v = { c->px, r.x, r.y, r.x + r.w, r.y + r.h };
    for (int y = r.y; y < r.y + r.h; y++) memcpy(&c->px[y][r.x], &c->bg[y][r.x], (size_t)r.w * 4);
    if (four) map4(&v, in, t, c->bg);
    else map(&v, in, t, c->bg);
    c->bg_ok = 0; /* not a card: nothing is to be built on it */
}
