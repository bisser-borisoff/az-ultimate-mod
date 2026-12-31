/* SPDX-License-Identifier: GPL-3.0-only */
#include "scene.h"
#include "stage.h"
#include "ctl.h"
#include "keycode.h"
#include "round.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

const ns_geo *GE = &NS_GEO[0];

typedef struct { unsigned char r, g, b, a; } col;
static unsigned char u8(float v) { return (unsigned char)(v <= 0 ? 0 : v >= 1 ? 255 : v * 255.f + .5f); }
static col hex(uint32_t c, float a) { return (col){ (unsigned char)(c >> 16 & 255), (unsigned char)(c >> 8 & 255), (unsigned char)(c & 255), u8(a) }; }
static void quad(batch *b, float x0, float y0, float x1, float y1, float cx, float cy, float hw, float hh, float r, int kind, col c0, col c1, const float e[4])
{
    if (b->n >= SC_MAXQ) return;
    shape *q = &b->q[b->n++];
    *q = (shape){ { x0, y0, x1, y1 }, { cx, cy }, { hw, hh }, r, (float)kind, { c0.r, c0.g, c0.b, c0.a }, { c1.r, c1.g, c1.b, c1.a }, { 0, 0, 0, 0 } };
    if (e) memcpy(q->e, e, sizeof q->e);
}
static void rect2(batch *b, float x, float y, float w, float h, float r, col top, col bot)
{
    quad(b, x - 1, y - 1, x + w + 1, y + h + 1, x + w / 2, y + h / 2, w / 2, h / 2, r, K_RECT, top, bot, NULL);
}
static void rect(batch *b, float x, float y, float w, float h, float r, col c) { rect2(b, x, y, w, h, r, c, c); }
static void glow(batch *b, float x, float y, float w, float h, float r, float s, col c)
{
    const float e[4] = { s, 0, 0, 0 };
    quad(b, x - s, y - s, x + w + s, y + h + s, x + w / 2, y + h / 2, w / 2, h / 2, r, K_GLOW, c, c, e);
}
/* what stands on a wave that moves by parts of a pixel moves with it: everything drawn while this is set lies so much further left */
static float g_left;
static void image(batch *b, float x, float y, int sx, int sy, int w, int h, col c)
{
    const float e[4] = { (float)sx, (float)sy, 0, g_left };
    x = floorf(x + .5f), y = floorf(y + .5f);
    quad(b, x - (g_left > 0 ? 1 : 0), y, x + (float)w, y + (float)h, x, y, (float)w, 0, 0, K_GLYPH, c, c, e);
}
static void icon(batch *b, int i, float x, float y, col c) { image(b, x, y, ICON[i][0], ICON[i][1], ICON[i][2], ICON[i][3], c); }
/* Each digit has the widest one's room, so that a running number does not shake; "16" then reads as "1 6". While own_steps is set (numbers that stand still) a digit takes its own */
static int own_steps;
static float step_of(const glyph *g, char c) { return own_steps && c >= '0' && c <= '9' && g->adv == floorf(g->adv) ? (float)g->w - 2 : g->adv; }
static float textw(int f, const char *s, float track)
{
    float w = 0;
    for (; *s; s++) if (*s >= 32 && *s < 127) w += step_of(&FONTS[f].g[*s - 32], *s) + track;
    return w;
}
/* al -1 from x, 0 around it, 1 up to it; cy: the capitals' middle */
static void text(batch *b, int f, float x, float cy, const char *s, col c, int al, float track)
{
    if (al >= 0) {
        const float w = textw(f, s, track);
        if (al == 0) x -= w / 2;
        else x -= w;
    }
    const float base = floorf(cy + (float)FONTS[f].cap / 2.f + .5f);
    for (; *s; s++) {
        if (*s < 32 || *s >= 127) continue;
        const glyph *g = &FONTS[f].g[*s - 32];
        const float step = step_of(g, *s);
        if (g->w) image(b, x + (step != g->adv ? -1 : g->dx), base + g->dy, g->x, g->y, g->w, g->h, c);
        x += step + track;
    }
}
static void arc(batch *b, float cx, float cy, float R, float w, float a0, float a1, col c)
{
    const float e[4] = { R, w, a0, a1 }, m = R + w / 2 + 2;
    quad(b, cx - m, cy - m, cx + m, cy + m, cx, cy, 0, 0, 0, K_RING, c, c, e);
}
static const uint32_t ORANGE = 0xff8a2b, WHITE = 0xffffff, SLIP = 0x3f9dff, HEARD = 0x19d94f; /* the green of the place that is listened to (LINK CUE) */

static void low(char *d, const char *s, size_t n) /* "BUILD" -> "Build" */
{
    size_t i = 0;
    for (; s[i] && i + 1 < n; i++) d[i] = (char)(i && s[i] >= 'A' && s[i] <= 'Z' ? s[i] + 32 : s[i]);
    d[i] = 0;
}
static float luma(uint32_t c) { return (.299f * (float)(c >> 16 & 255) + .587f * (float)(c >> 8 & 255) + .114f * (float)(c & 255)) / 255.f; }

static void lane_under(picture *P, const sc_lane *l, int y)
{
    batch *b = &P->under;
    for (int i = 0; i < l->nstore; i++) /* a stored loop: grey */
        rect2(b, l->store[i][0], (float)y + LTOP, l->store[i][1] - l->store[i][0], (LBOT - LTOP) / 2.f, 0, hex(0xbec8d7, .15f), hex(0xbec8d7, .07f)),
        rect2(b, l->store[i][0], (float)y + LMID, l->store[i][1] - l->store[i][0], (LBOT - LTOP) / 2.f, 0, hex(0xbec8d7, .07f), hex(0xbec8d7, .15f));
    if (l->zone) {
        const uint32_t c = l->slip ? SLIP : ORANGE;
        rect2(b, l->zx0, (float)y + LTOP, l->zx1 - l->zx0, (LBOT - LTOP) / 2.f, 0, hex(c, .34f), hex(c, .08f));
        rect2(b, l->zx0, (float)y + LMID, l->zx1 - l->zx0, (LBOT - LTOP) / 2.f, 0, hex(c, .08f), hex(c, .34f));
    }
    for (int i = 0; i < l->nbeat; i++) rect(b, l->beat[i].x, (float)y + LTOP, 1, LBOT - LTOP, 0, l->beat[i].bar ? hex(0xff3c32, .34f) : hex(WHITE, .08f));
}
/* what stands on a lane's wave: one code for both layouts, the sizes differ */
typedef struct {
    float edge, store_a, beat_a;                /* loops' lines: thickness; a stored one's and a beat tick's strength */
    float bar_h, beat_h, gap;                   /* the ticks */
    float voc_y, voc_h;
    float tri_y, line_y, box_w, box_h; int cue_f;
    int count_f, bars_f, loop_f; float count_x, count_y, count_gap, loop_x, loop_y, loop_icon_y, loop_icon_x;
} lane_style;
static const lane_style STYLE2 = { 3, .5f, .5f, 13, 8, 3, 2, 6, 18, 20, 22, 21, F_CUE, F_T20, F_T14, F_T20, 14, 11, 5, 16, 11, 20, 30 };
static const lane_style STYLE4 = { 2, .65f, .58f, 10, 7, 0, 1, 4, 17, 17 /* LTOP */, 18, 17, F_T13, F_T16, F_T13, F_T18, 20, 8.5f, 4, 20, 9, 17, 29 };
/* The needle, C Round: one quad a lane, its whole height; its shape and shadow are the shader's (K_NEEDLE). Its middle is the middle of pixel HEAD, where the
 * cues' lines stand. b.sr, 2026-12-29: nothing passes over it (docs/az-mods-2/needle-2026-12-29) */
static void playhead(batch *b, float Y, uint32_t rgb)
{
    quad(b, HEAD - 12, Y, HEAD + 12, Y + LH, HEAD + .5f, Y + LH / 2.f, 2.5f, LH / 2.f, 0, K_NEEDLE, hex(rgb, 1), hex(rgb, 1), NULL);
}
/* headphones, 21 wide, their right edge at x and their middle at y */
static void phones(batch *b, float x, float y, col c)
{
    arc(b, x - 10.5f, y + 1, 7.5f, 2.2f, 4.712389f, 7.853982f, c);
    for (int i = 0; i < 2; i++) rect(b, x - (i ? 5 : 21), y + 1, 5, 8, 2, c);
}
/* smoked glass under a word: what passes there is still seen */
static void smoke(batch *b, float x, float y, float w, float h, float a) { rect(b, x, y, w, h, RND_KEY, hex(0x0b0e13, a)), rect(b, x + RND_KEY, y, w - 2 * RND_KEY, 1, 0, hex(WHITE, .12f)); }
static void lane_over(picture *P, const sc_lane *l, int y)
{
    const int four = GE->lanes == 4;
    const lane_style *S = four ? &STYLE4 : &STYLE2;
    batch *b = &P->over;
    const float Y = (float)y;
    for (int i = 0; i < l->nstore; i++)
        for (int k = 0; k < 2; k++) rect(b, l->store[i][0], Y + (k ? LBOT : LTOP - S->edge), l->store[i][1] - l->store[i][0], S->edge, 0, hex(0xbec8d7, S->store_a));
    if (l->zone)
        for (int k = 0; k < 2; k++) rect(b, l->zx0, Y + (k ? LBOT : LTOP - S->edge), l->zx1 - l->zx0, S->edge, 0, hex(l->slip ? SLIP : ORANGE, 1));
    for (int i = 0; i < l->nbeat; i++) {
        const float x = l->beat[i].x;
        const float w = l->beat[i].bar ? 2 : 1, h = l->beat[i].bar ? S->bar_h : S->beat_h;
        const col c = l->beat[i].bar ? hex(0xff3b30, 1) : hex(WHITE, S->beat_a);
        rect(b, x, Y + LTOP - S->gap - h, w, h, 0, c);
        rect(b, x, Y + LBOT + S->gap, w, h, 0, c);
    }
    for (int i = 0; l->lines && i < l->nbeat; i++) /* as the stock screen: a beat grey, blue once the grid is moved, a bar red (G-1, G-2) */
        rect(b, l->beat[i].x, Y + LTOP, l->beat[i].bar ? 2 : 1, LBOT - LTOP, 0, l->beat[i].bar ? hex(0xff3b30, .95f) : l->lines == 2 ? hex(0x4cc8ff, .95f) : hex(WHITE, .45f));
    /* A dark ground under the vocals, only where there are any: a loud track's wave reaches up into their rows (b.sr, 2026-12-29). Neighbours share one. */
    for (int i = 0, k; i < l->nvoc; i = k) {
        for (k = i + 1; k < l->nvoc && l->voc[k].x0 - l->voc[k - 1].x1 <= 4; k++) {}
        rect(b, l->voc[i].x0 - 2, Y + LTOP + S->voc_y - 2, l->voc[k - 1].x1 - l->voc[i].x0 + 4, S->voc_h + 4, 2, hex(SC_BG, .86f * (1 - l->vocal_dim)));
    }
    for (int i = 0; i < l->nvoc; i++) rect(b, l->voc[i].x0, Y + LTOP + S->voc_y, l->voc[i].x1 - l->voc[i].x0, S->voc_h, l->voc[i].x1 - l->voc[i].x0 > S->voc_h ? S->voc_h / 2 : 0, hex(0x6cc4ff, (1-l->vocal_dim)*(.30f + .175f * (float)l->voc[i].level)));
    for (int i = 0; i < l->ncue; i++) {
        const sc_cue *c = &l->cue[i];
        const float at = c->x + l->sub; /* a whole pixel again */
        if (c->letter < 0) { g_left = l->sub, icon(b, I_UPO, at - 12, Y + LH - S->tri_y, hex(0x000000, 1)), icon(b, I_UP, at - 12, Y + LH - S->tri_y, hex(0xffb36b, 1)), g_left = 0; continue; }
        const char s[2] = { (char)('A' + c->letter), 0 };
        rect(b, c->x - .5f, Y + S->line_y, 2, LBOT - S->line_y, 0, hex(c->rgb, .75f));
        rect(b, c->x - S->box_w / 2, Y, S->box_w, S->box_h, RND_TAG, hex(c->rgb, 1));
        g_left = l->sub, text(b, S->cue_f, at, Y + S->box_h / 2, s, luma(c->rgb) > .36f ? hex(0x061008, 1) : hex(WHITE, 1), 0, 0), g_left = 0;
    }
    char t[16];
    float to = HEAD - S->count_x + 8; /* where the headphones end */
    if (l->count >= 0) { /* to the next memory cue, as the stock screen counts: bars.beats */
        if (l->count == 0) memcpy(t, "00.0", 5);
        else snprintf(t, sizeof t, "%02d.%d", (l->count - 1) / 4 % 1000, (l->count - 1) % 4 + 1);
        const float digits = HEAD - S->count_x - textw(S->bars_f, "Bars", 0) - S->count_gap;
        to = digits - textw(S->count_f, t, -.2f);
        /* Enough contrast even where a red bar tick passes through the red countdown. */
        const int alert = !(l->heard & 2) && l->count <= 16;
        smoke(b, to - 7, Y + (four ? 0 : 1), HEAD - S->count_x - to + 14, four ? 15 : 20, alert ? .77f : .62f);
        const col c = l->heard & 2 ? hex(HEARD, 1) : l->count <= 16 ? hex(0xff4a40, 1) : hex(WHITE, 1);
        text(b, S->bars_f, HEAD - S->count_x, Y + S->count_y, "Bars", c, 1, 0);
        text(b, S->count_f, digits, Y + S->count_y, t, c, 1, -.2f);
    }
    if (l->heard & 1) phones(b, to - 8, Y + S->count_y, hex(HEARD, 1));
    if (l->loop[0]) {
        const col c = hex(l->slip ? SLIP : 0xff9a45, 1);
        const float w = textw(S->loop_f, l->loop, 0) + S->loop_icon_x;
        smoke(b, HEAD - S->loop_x - w - 7, Y + LH - (four ? 17 : 22), w + 14, four ? 17 : 21, l->slip ? .68f : .62f);
        text(b, S->loop_f, HEAD - S->loop_x, Y + LH - S->loop_y, l->loop, c, 1, 0);
        icon(b, I_LOOP17, HEAD - S->loop_x - w, Y + LH - S->loop_icon_y, c);
    }
}
/* what Phrase Pilot is about to do or did: on the wave, up to the playhead */
static void label(picture *P, const sc_lane *l, int y, float left)
{
    enum { WAITS = 1, DONE, REFUSED, CANCELLED };
    if (l->lb_state < WAITS || l->lb_state > CANCELLED || !l->lb_words[0] || l->heard & 1) return; /* it speaks of the place that plays */
    batch *b = &P->over;
    const col edge = hex(l->lb_state == WAITS ? ORANGE : l->lb_state == DONE ? 0x2ee56b : l->lb_state == REFUSED ? 0xff3b30 : 0x8791a0, 1);
    char num[12] = "", words[64];
    if (l->lb_state == WAITS && l->lb_count >= 0) snprintf(num, sizeof num, "%d", l->lb_count);
    const int ic = l->lb_icon && l->lb_state <= DONE, chip = l->lb_chip != 0xffffffffu && l->lb_chip != 0 && l->lb_state <= DONE;
    const float fixed = 14 + (ic ? 14.f : 0) + (chip ? 17.f : 0) + (l->lb_state >= REFUSED ? 15.f : 0) + (num[0] ? textw(F_T20, num, -.2f) + 12 : 0) + 14, most = HEAD - 12 - left - 8;
    snprintf(words, sizeof words, l->lb_suffix[0] ? "%s, %s" : "%s", l->lb_words, l->lb_suffix);
    if (fixed + textw(F_T16, words, 0) > most) snprintf(words, sizeof words, "%s", l->lb_words);
    for (size_t n = strlen(words); n && fixed + textw(F_T16, words, 0) > most;) words[--n] = 0;
    const float w = fixed + textw(F_T16, words, 0), h = 34, Y = (float)(y + LMID) - h / 2, cy = Y + h / 2;
    float x = HEAD - 12 - w;
    glow(b, x, Y, w, h, RND_KEY, 10, hex(0x000000, .55f));
    const float line = FINE(1.5f, 1);
    rect(b, x - line, Y - line, w + 2 * line, h + 2 * line, RND_KEY + line, edge), rect2(b, x, Y, w, h, RND_KEY, hex(FINE(0x20242c, 0x1d2027), 1), hex(FINE(0x14171c, 0x16191f), 1));
    x += 14;
    if (l->lb_state >= REFUSED) rect(b, x - 2, cy - 4.5f, 9, 9, 4.5f, edge), x += 15;
    if (ic) { /* on or back */
        const float e[4] = { (float)ICON[I_TRI][0], (float)ICON[I_TRI][1], l->lb_icon == 2 || l->lb_icon == 4 ? (float)ICON[I_TRI][2] : 0, 0 };
        const float ix = floorf(x), iy = floorf(cy - 5 + .5f);
        quad(b, ix, iy, ix + ICON[I_TRI][2], iy + ICON[I_TRI][3], ix, iy, 0, 0, 0, K_GLYPH, edge, edge, e), x += 14;
    }
    if (chip) rect(b, x, cy - 5.5f, 11, 11, RND_TAG, hex(l->lb_chip, 1)), x += 17;
    text(b, F_T16, x, cy, words, hex(WHITE, 1), -1, 0);
    if (num[0]) text(b, F_T20, HEAD - 12 - 14, cy, num, hex(l->lb_count <= 4 ? 0xff9a45 : WHITE, 1), 1, -.2f);
}
/* Extend the rounded rectangle one radius beyond the wave-facing edge and
 * crop the quad there. One fill, with square inner corners. */
static void pane(batch *b, const scene *s, int lane)
{
    const int right = lane < 0, four = GE->lanes == 4;
    const float x = right ? (float)s->fx_x : LX, y = right ? 0 : (float)LY[lane];
    const float w = right ? SG_W : four ? NS4_COL_W : NS_PANEL_W, h = right ? (float)sg_ph(four) : LH;
    const float r = !right && four ? RND_BOX : RND_CARD, hw = (w + r) / 2;
    const float edge = right ? x : x + w - 1;
    const float shadow[4] = { 10 };
    const col shade = hex(0, .45f);
    quad(b, x - 10, y - 10, x + w + 10, right && four ? (float)LY[3] : y + h + 10,
         x + w / 2, y + h / 2, w / 2, h / 2, 0, K_GLOW, shade, shade, shadow);
    quad(b, x, y, x + w, y + h, x + hw - (right ? r : 0), y + h / 2, hw, h / 2, r, K_RECT, hex(0x1b1e25, 1), hex(0x101217, 1), NULL);
    rect(b, right ? x : x + r, y, w - r, 1, 0, hex(WHITE, .14f));
    rect(b, edge, y, 1, h, 0, hex(WHITE, .10f));
}
/* Cache the small, stationary part of the panel. The beat lights, jump
 * size and on-air edge are independent. Same GL batch as the other rings. */
static void play_ring(batch *b, const ring_view *v, float cx, float cy, float r, int slot)
{
    typedef struct { int n, bars, look; float y, radius; shape q[32]; } saved;
    static saved cache[2];
    saved *s = &cache[slot];
    if (s->n && s->bars == v->played && s->y == cy && s->radius == r && s->look == ns_look) {
        if (b->n + s->n <= SC_MAXQ) {
            memcpy(b->q + b->n, s->q, s->n * sizeof(shape));
            b->n += s->n;
        }
        return;
    }
    if (b->n + 32 > SC_MAXQ) return;
    const int start = b->n;
    const col soft = hex(0xc3cad5, 1);
    for (int i = 0; i < 8; i++) {
        arc(b, cx, cy, r, 4, .7853982f * i + (i % 2 ? 3.2f : 7) / 2 / r,
            .7853982f * (i + 1) - (i % 2 ? 7 : 3.2f) / 2 / r, i < v->lit ? soft : hex(0x3d434e, 1));
        /* Each eighth stays in one quadrant. Skip its other three. */
        shape *q = &b->q[b->n - 1];
        q->at[i < 4 ? 0 : 2] = cx;
        q->at[i >= 2 && i < 6 ? 1 : 3] = cy;
    }
    text(b, F_T15, cx, cy - 25, "Bar", soft, 0, 0);
    text(b, F_T13, cx, cy + 25, "from Play", soft, 0, 0);
    char n[16];
    snprintf(n, sizeof n, "%d", v->played);
    own_steps = ns_look;
    const int f = v->played < 1000 ? F_T35 : v->played < 10000 ? F_T27 : F_T20;
    text(b, f, cx, cy, n, v->played ? hex(WHITE, 1) : soft, 0, -.8f);
    own_steps = 0;
    s->n = b->n - start, s->bars = v->played, s->y = cy, s->radius = r, s->look = ns_look;
    memcpy(s->q, b->q + start, s->n * sizeof(shape));
}
static void panel(picture *P, const sc_lane *l, int y)
{
    batch *b = &P->top;
    const float X = LX, Y = (float)y, cx = X + 66, cy = Y + (float)GE->ring, R = (float)GE->ring_r;
    const ring_view *v = &l->ring;
    char s[24];
    if (l->on_air == 1) glow(b, X, Y + 14, 4, LH - 28, RND_BAR, 10, hex(0xff281e, FINE(.55f, .28f))), rect(b, X, Y + 14, 4, LH - 28, RND_BAR, hex(0xff2a22, 1));
    rect2(b, X + 14, Y + 8, 30, 30, RND_KEY, hex(l->deck < 2 ? FINE(0x4a9dff, 0x3f93fa) : FINE(WHITE, 0xf4f6f9), 1), hex(l->deck < 2 ? FINE(0x2079f0, 0x2a80f1) : FINE(0xd5dae2, 0xdde2e9), 1)); /* 3 and 4 white, as the stock ones */
    snprintf(s, sizeof s, "%d", l->deck + 1);
    text(b, F_T20, X + 29, Y + 23, s, hex(0x04101f, 1), 0, 0);
    if (l->jump[0]) {
        own_steps = ns_look;
        text(b, F_T20, X + 118, Y + 23, l->jump, hex(WHITE, 1), 1, -.3f);
        text(b, F_T14, X + 118 - textw(F_T20, l->jump, -.3f) - 5, Y + 23, "Jump", hex(0xc3cad5, 1), 1, 0);
        own_steps = 0;
    }
    if (v->state == RS_PLAY) play_ring(b, v, cx, cy, R, y == LY[1]);
    else if (v->segs > 0) {
        const float st = 6.2831853f / (float)v->segs, gap = v->segs > 1 ? 3.2f : 0, big = v->segs > 4 && v->segs % 4 == 0 ? 7 : gap;
        const int q = v->segs % 4 == 0 ? v->segs / 4 : 1000, lp = v->state == RS_LOOP || v->state == RS_SLIP_LOOP;
        for (int i = 0; i < v->segs; i++) {
            col c = i >= v->segs - v->lit ? hex(0xeef1f5, 1) : hex(0x3d434e, 1);
            if (lp && i >= v->loop_seg0 && i < v->loop_seg0 + v->loop_segs) c = hex(v->state == RS_LOOP ? ORANGE : SLIP, 1);
            /* A segment at the landing bar within the destination phrase. */
            if (l->target_rgb && i == (int)(l->target_part * v->segs / 1000000u)) c = hex(l->target_rgb, 1);
            arc(b, cx, cy, R, FINE(8, 7), st * (float)i + (i % q == 0 ? big : gap) / 2 / R, st * (float)(i + 1) - ((i + 1) % q == 0 ? big : gap) / 2 / R, c);
        }
    }
    else /* the ring's place is always there: between two tracks only what is inside it goes and comes (b.sr, 2026-12-26) */
        for (int i = 0; i < 8; i++) arc(b, cx, cy, R, FINE(8, 7), .7853982f * (float)i + (i % 2 ? 3.2f : 7) / 2 / R, .7853982f * (float)(i + 1) - (i % 2 ? 7 : 3.2f) / 2 / R, hex(0x2b3038, 1));
    if (v->state == RS_PHRASE || v->state == RS_LOOP || v->state == RS_SLIP_LOOP) {
        low(s, v->name, sizeof s);
        text(b, F_T15, cx, cy - 24, s, hex(v->name_rgb, 1), 0, 0);
        low(s, v->next, sizeof s);
        const float w = textw(F_T15, s, 0) + 11;
        icon(b, I_TRI, cx - w / 2, cy + 20, hex(v->next_rgb, 1));
        text(b, F_T15, cx - w / 2 + 11, cy + 25, s, hex(v->next_rgb, 1), -1, 0);
        if (v->state == RS_PHRASE) {
            snprintf(s, sizeof s, "%d", v->bars_left);
            own_steps = ns_look, text(b, F_T35, cx, cy, s, v->last_bar ? hex(ORANGE, 1) : hex(WHITE, 1), 0, -.8f), own_steps = 0;
        } else {
            const col c = hex(v->state == RS_LOOP ? 0xff9a45 : SLIP, 1);
            if (v->loop_num <= 0) memcpy(s, "LOOP", 5);
            else if (v->loop_den > 1) snprintf(s, sizeof s, "%d/%d", v->loop_num, v->loop_den);
            else snprintf(s, sizeof s, "%d", v->loop_num);
            const int f = textw(F_T27, s, -.6f) > 48 ? F_T20 : F_T27;
            const float lw = textw(f, s, -.6f) + 27;
            icon(b, I_LOOP17, cx - lw / 2, cy - 9, c);
            text(b, f, cx - lw / 2 + 27, cy, s, c, -1, -.6f);
        }
    } else if (v->state == RS_NO_PHRASES) {
        text(b, F_T15, cx, cy - 9, "No", hex(0x8791a0, 1), 0, 0), text(b, F_T15, cx, cy + 9, "phrases", hex(0x8791a0, 1), 0, 0);
    }
    for (int i = 0; i < 4; i++) rect(b, X + 14 + 27 * (float)i, Y + (float)GE->squares + FINE(0, 1), 23, FINE(8, 6), RND_BAR, v->beat == i + 1 ? hex(WHITE, 1) : hex(0x454c58, 1));
}
static const uint32_t FX_RGB[5] = { 0x18a0ff, 0xff8a2b, 0xa9dc3c, 0x3fd05a, 0xc060ff }; /* blue orange lime green purple */

enum { TAB_H = SG_HANDLE_H, TAB_COL = 86 }; /* the names' column and the value's box: the same whatever stands in them, so nothing moves */

/* Keep the whole number, including its ground, clear of the pane. Only one lane has a tab or handle beside its numbers. */
static float num_right(const scene *s, int i)
{
    const int four = GE->lanes == 4, beside = i == four;
    if (four && i == 3) return LX + LW;
    if (s->fx_hole) return NS_FX_HOLE;
    if (!s->fx_x) return beside ? SG_TAB_X - 14 : LX + LW;
    return fminf(LX + LW, (float)s->fx_x - (beside ? SG_HANDLE_W : 0));
}
static void numbers(batch *b, const sc_lane *l, int y, float right, uint32_t ground)
{
    const float top = (float)y + LBOT + 3, h = (float)(LH - LBOT - 3), end = HEAD + (float)l->n / l->k - (float)l->x0;
    own_steps = ns_look;
    for (int k = 1; l->num > 0 && l->numpx > 40 && k < 16; k++) {
        const float x = floorf(HEAD + l->numpx * (float)k + .5f);
        if (x > right || x > end) break;
        char t[16];
        snprintf(t, sizeof t, "%d", l->num * k);
        const float w = textw(F_T15, t, 0) + 10;
        if (x + w / 2 > right) break;
        rect(b, x - w / 2, top, w, h, 0, hex(ground, 1));
        text(b, F_T15, x, top + h / 2, t, hex(0xdfe4ec, 1), 0, 0);
    }
    own_steps = 0;
}
/* ---- the BEAT FX tab (design A, b.sr, 2026-12-27) ---- */
/* where the effect goes, as Beat FX Tab shows it: four places in the order of the CH SELECT buttons, the chosen one as its digit, the others as dots; MST and MIC
 * over all four, A over the left pair, B over the right one */
static void channel_row(batch *t, float cx, float cy, int ch, col lit, col dim)
{
    static const int ORDER[4] = { FXD_CH_3, FXD_CH_1, FXD_CH_2, FXD_CH_4 };
    static const char *const DIGIT[4] = { "3", "1", "2", "4" };
    const float x0 = cx - 30, step = 20;
    if (ch == FXD_CH_MST || ch == FXD_CH_MIC) { text(t, F_T15, cx, cy, ch == FXD_CH_MST ? "MST" : "MIC", lit, 0, 0); return; }
    const int a = ch == FXD_CH_CFA, b = ch == FXD_CH_CFB;
    if (a || b) text(t, F_T15, a ? x0 + step / 2 : x0 + step * 2.5f, cy, a ? "A" : "B", lit, 0, 0);
    for (int k = 0; k < 4; k++) {
        if ((a && k < 2) || (b && k >= 2)) continue;
        if (ch == ORDER[k]) text(t, F_T15, x0 + step * (float)k, cy, DIGIT[k], lit, 0, 0);
        else rect(t, x0 + step * (float)k - 2.5f, cy - 2.5f, 5, 5, 2.5f, dim);
    }
}
/* what stands in the value's place, and its unit; 0: it is a time, not a beat (the deck's BPM is not known) */
static int fx_value(const scene *s, char *v, size_t n, const char **unit)
{
    *unit = "", v[0] = 0;
    if (s->fx.xpad) snprintf(v, n, "X-PAD"); /* the pad's own beat sounds, not the one of the BEAT buttons */
    else if (s->fx.valid && s->fx.percent >= 0) snprintf(v, n, "%d", s->fx.percent), *unit = "%";
    else if (s->fx.valid) snprintf(v, n, "%s", s->fx.beat ? s->fx.beat : "");
    else if (s->fx.ms >= 10000) { snprintf(v, n, "%d.%d", s->fx.ms / 1000, s->fx.ms % 1000 / 100), *unit = "s"; return 0; } /* longer than any TIME seen on the deck */
    else if (s->fx.ms >= 1000) { snprintf(v, n, "%d.%02d", s->fx.ms / 1000, s->fx.ms % 1000 / 10), *unit = "s"; return 0; }
    else if (s->fx.ms > 0) { snprintf(v, n, "%d", s->fx.ms), *unit = "ms"; return 0; }
    return 1;
}
/* The nudge sign, the unlit tab and the two handles: a smoked plate in a thin frame, the wave is seen through it (b.sr, 2026-12-28). open: the side where it goes on
 * into what is beside it, square and with no frame */
enum { P_WHOLE, P_RIGHT, P_LEFT };
static void plate(batch *t, float x, float y, float w, float h, int open)
{
    const float r = RND_KEY, q = 1.5707963f, x0 = open == P_LEFT ? x : x + r, along = w - (open ? r : 2 * r), mid = x + w / 2, more = open == P_LEFT ? -r : open == P_RIGHT ? r : 0;
    const col c = hex(0xc3cad5, .26f), smoke = hex(0x0f1218, .74f);
    if (open) quad(t, x - (open == P_RIGHT), y - 1, x + w + (open == P_LEFT), y + h + 1, mid + more / 2, y + h / 2, (w + r) / 2, h / 2, r, K_RECT, smoke, smoke, NULL);
    else rect(t, x, y, w, h, r, smoke);
    rect(t, x0, y, along, 1, 0, c), rect(t, x0, y + h - 1, along, 1, 0, c);
    if (open != P_LEFT) rect(t, x, y + r, 1, h - 2 * r, 0, c), arc(t, x + r, y + r, r - .5f, 1, 3 * q, 4 * q, c), arc(t, x + r, y + h - r, r - .5f, 1, 2 * q, 3 * q, c);
    if (open != P_RIGHT) rect(t, x + w - 1, y + r, 1, h - 2 * r, 0, c), arc(t, x + w - r, y + r, r - .5f, 1, 0, q, c), arc(t, x + w - r, y + h - r, r - .5f, 1, q, 2 * q, c);
}
static void fx_tab(const scene *s, picture *P)
{
    /* the group's colour, deep enough for white letters (4.7 to 1 and more), and light enough to be seen on that */
    static const uint32_t DEEP[5] = { 0x0b6fbf, 0xa8560e, 0x637f16, 0x1c7f33, 0x8a3fc4 }, LIGHT[5] = { 0x7accff, 0xffc089, 0xd6f58f, 0x8cf0a0, 0xe3b8ff };
    batch *t = &P->top;
    const int four = GE->lanes == 4, named = s->fx.valid || s->fx.named, on = named && s->fx.on, group = fxd_group(s->fx.effect);
    /* on 4 DECK the ground is what lies between the two waves, 40 px: neither they nor the vocals under it are cut */
    const float x = SG_TAB_X, right = LX + LW, nx = x + 8, vr = right - 24, y = (float)GE->fx - (four ? 2 : 0), top = four ? (float)LY[1] + LBOT : y, h = four ? (float)LY[2] + LTOP - top : TAB_H, cx = nx + TAB_COL / 2.f, cy = y + TAB_H / 2.f;
    if (on) { /* as the glass of the tab before it had it, to a step of 255: 88 % of the colour over the blurred ground, and in the upper half light, 6 % at the top */
        const float half = floorf(h / 2), up[3] = { (float)(DEEP[group] >> 16 & 255), (float)(DEEP[group] >> 8 & 255), (float)(DEEP[group] & 255) }, under[3] = { .75f, .96f, 1.4f };
        col c[3];
        for (int i = 0; i < 3; i++) {
            const float add = i == 0 ? 15.3f : i == 1 ? 0 : -15.3f * 8 / half; /* the top edge, the lower half, and 8 px under the middle, where the upper box ends unseen */
            c[i] = (col){ u8((up[0] * .88f + under[0] + add) / 255), u8((up[1] * .88f + under[1] + add) / 255), u8((up[2] * .88f + under[2] + add) / 255), 255 };
        }
        quad(t, x, top, right, top + half, (x + right) / 2, top + (half + 8) / 2, (right - x) / 2, (half + 8) / 2, RND_KEY, K_RECT, c[0], c[2], NULL);
        quad(t, x, top + half, right, top + h, (x + right) / 2, top + h / 2, (right - x) / 2, h / 2, RND_KEY, K_RECT, c[1], c[1], NULL);
    } else plate(t, x, top, right - x, h, P_RIGHT);
    icon(t, I_CHEV2, right - 14, cy - 7, hex(WHITE, on ? 1 : .62f));
    if (!named) { text(t, F_T16, cx, cy, "BEAT FX", hex(0x8d95a2, 1), 0, 0); return; } /* nothing is known: nothing old stands there */
    text(t, F_T16, cx, y + 12, fxd_short_name(s->fx.effect), hex(WHITE, 1), 0, 0);
    rect(t, nx, y + 22, TAB_COL, 2, 0, hex(on ? LIGHT[group] : FX_RGB[group], 1));
    channel_row(t, cx, y + 34.5f, s->fx.ch, hex(on ? WHITE : 0xdfe4ec, 1), hex(on ? WHITE : 0x7d8592, on ? .60f : 1));
    char v[16];
    const char *unit;
    const int sure = fx_value(s, v, sizeof v, &unit);
    if (!v[0]) return;
    const col k = sure || on ? hex(WHITE, 1) : hex(0xb4bbc6, 1);
    const float mid = (nx + TAB_COL + 10 + vr) / 2;
    if (s->fx.xpad) { text(t, F_T15, mid, cy, v, k, 0, 0); return; }
    const float vw = textw(F_V21, v, -.2f), uw = unit[0] ? textw(F_T13, unit, 0) + 2 : 0, x0 = floorf(mid - (vw + uw) / 2 + .5f);
    text(t, F_V21, x0, cy, v, k, -1, -.2f);
    if (unit[0]) text(t, F_T13, x0 + vw + 2, cy + 3, unit, k, -1, 0);
}
/* The nudge sign lies between the waves. The ticks already drawn beneath it show through the smoke. */
static void nudge_sign(const scene *s, batch *t)
{
    const float x = 418, w = 124, y = (float)GE->tempo, h = 29, cy = y + h / 2;
    const int good = s->nudge == NG_MATCH || s->nudge == NG_PHASE;
    const col on = hex(0x2ee56b, 1), say = hex(good ? 0x7dfaa6 : 0xc3cad5, 1);
    plate(t, x, y, w, h, P_WHOLE); /* as high as its signs need: the white ticks over and under it stay free (b.sr, 2026-12-28) */
    if (s->nudge == NG_APART) { /* deck 1's tick stands, deck 2's below it is where its beat is: 1 px a millisecond */
        char n[16];
        rect(t, x + 35, y + 4, 3, 10, 0, hex(WHITE, 1)), rect(t, x + 35 + (float)s->dx, y + 15, 3, 10, 0, hex(WHITE, 1));
        snprintf(n, sizeof n, "%d", s->ms);
        own_steps = 1, text(t, F_T16, x + 88, cy, n, hex(WHITE, 1), 1, 0), own_steps = 0; /* up to here, so that "ms" stands still */
        text(t, F_T13, x + 91, cy + 1.5f, "ms", say, -1, 0);
    } else if (s->nudge == NG_PHASE) { /* Nudge Indicator's sign: a thick bar crossed by two thin lines */
        rect(t, x + 22, y + 5, 5, 19, 0, on), rect(t, x + 13, y + 11, 23, 2, 0, on), rect(t, x + 13, y + 16, 23, 2, 0, on);
        text(t, F_T16, x + 45, cy, "In phase", say, -1, 0);
    } else { /* two rings, one over the other */
        const col c = good ? on : hex(0x8791a0, 1);
        for (int i = 0; i < 2; i++) arc(t, x + 25.5f + 9 * (float)i, cy, 6.5f, 2, -1, 7.5f, c);
        text(t, F_T16, x + 50, cy, "Tempo", say, -1, 0);
    }
}
static void handles(const scene *s, picture *P, float left)
{
    batch *t = &P->top;
    int under = 0; /* 4 DECK: the open arrows of the third lane reach under it, and every tap is theirs then */
    for (int i = 0; GE->lanes == 4 && i < 4; i++) under |= s->l[i].loaded && s->l[i].key_open && LY[i] < GE->handle1 && LY[i] + CTL4_OPEN.y + CTL4_OPEN.h > GE->handle0;
    if (!under) { /* the panel's handle */
        const float mid = (float)(GE->handle0 + GE->handle1) / 2;
        const int chev = FINE(I_CHEV, I_CHEV2), cw = ICON[chev][2], ch = ICON[chev][3];
        const float ax = left + (float)(s->panel ? FINE(7, 10) : FINE(9, 12)), ay = floorf(mid - (float)ch / 2 + (s->panel ? .5f : 0)), e[4] = { (float)ICON[chev][0], (float)ICON[chev][1], s->panel ? 0 : (float)cw, 0 }; /* closed: the same arrow, turned */
        plate(t, left, (float)GE->handle0 + 8, NS_HANDLE_W - 4, (float)(GE->handle1 - GE->handle0) - 16, P_LEFT);
        quad(t, ax, ay, ax + (float)cw, ay + (float)ch, ax, ay, 0, 0, 0, K_GLYPH, hex(WHITE, FINE(1, .85f)), hex(WHITE, FINE(1, .85f)), e);
    }
    if (s->fx_x) { /* the open BEAT FX panel's handle: the other one's twin, mirrored; the panel itself lies over its right half (main.c) */
        const float px = (float)s->fx_x, mid = (float)(GE->handle0 + GE->handle1) / 2;
        const int chev = FINE(I_CHEV, I_CHEV2), cw = ICON[chev][2], ch = ICON[chev][3];
        const float ax = px - FINE(9, 12) - (float)cw, ay = floorf(mid - (float)ch / 2), e[4] = { (float)ICON[chev][0], (float)ICON[chev][1], (float)cw, 0 };
        plate(t, px - SG_HANDLE_W, (float)GE->handle0 + 8, SG_HANDLE_W, (float)(GE->handle1 - GE->handle0) - 16, P_RIGHT);
        quad(t, ax, ay, ax + (float)cw, ay + (float)ch, ax, ay, 0, 0, 0, K_GLYPH, hex(WHITE, FINE(1, .85f)), hex(WHITE, FINE(1, .85f)), e);
    }
    if (s->fx_x) pane(t, s, -1);
    if (!s->fx_hole && !s->fx_x) fx_tab(s, P);
}
/* ---- the key and its arrows in 4 DECK's column (design E-4) ---- */
static void frame_box(batch *b, float x, float y, float w, float h, float r, col edge, col top, col bot) /* a box with a 1 px edge */
{
    rect(b, x, y, w, h, r, edge);
    rect2(b, x + 1, y + 1, w - 2, h - 2, r - 1, top, bot);
}
/* 2.6 px strokes as rows 1 px high, each smoothed at its ends; dir -1 "<", 1 ">" */
static void chevron4(batch *b, float cx, float cy, int dir, col c)
{
    for (int j = -10; j < 10; j++) {
        const float at = fabsf((float)j + .5f), off = fminf(at, 8.1f) * (7.5f / 8.1f);
        const float x = dir < 0 ? cx - 3.75f + off : cx + 3.75f - off;
        const float half = at <= 8.1f ? 2.35f : 2.35f * sqrtf(fmaxf(0, 1 - (at - 8.1f) * (at - 8.1f) / 3.6f));
        rect(b, x - half, cy + (float)j, 2 * half, 1, 0, c);
    }
}
/* the shift on its white chip from x; a true minus. Its width: */
static float chip4_w(int f, int shift) { char s[8]; ns_shift_text(shift, s, sizeof s); return floorf(textw(f, s, 0) + (shift < 0 ? textw(f, "+", 0) - textw(f, "-", 0) : 0) + 8.5f); }
static void chip4(batch *b, int f, float x, float y, int shift)
{
    char s[8];
    ns_shift_text(shift, s, sizeof s);
    const float w = chip4_w(f, shift), cy = y + 10;
    rect(b, x, y, w, 20, RND_TAG, hex(0xf6f8fb, 1));
    float at = x + 4;
    if (shift < 0) {
        const float pw = textw(f, "+", 0);
        rect(b, at + 1, floorf(cy - .5f), pw - 2, 2, 0, hex(0x101318, 1));
        at += pw;
    }
    text(b, f, at, cy, shift < 0 ? s + 1 : s, hex(0x101318, 1), -1, 0);
}
static void arrows4(batch *b, const sc_lane *l, const char *key, int y)
{
    const float Y = (float)y;
    const cd_rect p = CTL4_OPEN;
    const col line1 = hex(WHITE, .16f);
    glow(b, p.x, Y + p.y, p.w, p.h, RND_BOX, 14, hex(0x000000, .55f));
    /* only its lower right corner is round: the box reaches past the quad up and to the left */
    quad(b, p.x, Y + p.y, p.x + p.w, Y + p.y + p.h, p.x + p.w / 2.f - 8, Y + p.y + p.h / 2.f - 8, p.w / 2.f + 8, p.h / 2.f + 8, RND_BOX, K_RECT, line1, line1, NULL);
    quad(b, p.x, Y + p.y, p.x + p.w - 1, Y + p.y + p.h - 1, p.x + p.w / 2.f - 8.5f, Y + p.y + p.h / 2.f - 8.5f, p.w / 2.f + 7.5f, p.h / 2.f + 7.5f, RND_BOX - 1, K_RECT, hex(0x262b34, 1), hex(0x1b1f27, 1), NULL);
    const int n = l->shift_known ? l->shift : 0;
    for (int i = 0; i < 2; i++) {
        const cd_rect r = i ? CTL4_PLUS : CTL4_MINUS;
        const int off = l->shift_known && (i ? n >= CTL_SHIFT_MAX : n <= -CTL_SHIFT_MAX);
        frame_box(b, r.x, Y + r.y, r.w, r.h, RND_KEY, off ? hex(0x2b2f37, 1) : hex(0x4a525f, 1), hex(off ? 0x1d2129 : 0x39414e, 1), hex(off ? 0x191d24 : 0x282e38, 1));
        if (!off) rect(b, r.x + 12, Y + r.y + 1, r.w - 24, 1, 0, hex(WHITE, .16f));
        chevron4(b, r.x + r.w / 2.f, Y + r.y + r.h / 2.f, i ? 1 : -1, off ? hex(0x596170, 1) : hex(WHITE, l->busy ? .45f : 1));
    }
    const cd_rect m = CTL4_MID;
    const float cx = m.x + m.w / 2.f;
    if (n) frame_box(b, m.x, Y + m.y, m.w, m.h, RND_KEY, hex(0x3d434d, 1), hex(0x262c36, 1), hex(0x1e232b, 1));
    char s[8];
    ns_shift_text(n, s, sizeof s);
    const int wide = strlen(key) + strlen(s) > 5, f = wide ? F_T18 : F_T21, cf = wide ? F_T13 : F_T15;
    const float gap = key[0] ? wide ? 3 : 6 : 0, kw = textw(f, key, -.4f), side = !l->shift_known ? 0 : n ? chip4_w(cf, n) : 22;
    float x = floorf(cx - (kw + (side > 0 ? gap + side : 0)) / 2 + .5f);
    text(b, f, x, Y + m.y + 15, key, hex(l->sync ? 0x35dd62 : l->mt_off ? KEY_MT_OFF : WHITE, 1), -1, -.4f);
    x += kw + gap;
    if (n) chip4(b, cf, x, Y + m.y + 5, n);
    else if (side > 0) frame_box(b, x, Y + m.y + 5, 22, 20, RND_TAG, hex(0x555b66, 1), hex(0x222730, 1), hex(0x222730, 1)), text(b, F_T15, x + 11, Y + m.y + 15, "0", hex(0xc3cad5, 1), 0, 0);
    text(b, F_T14, cx, Y + m.y + 37, n ? "Reset" : "Key", n ? hex(WHITE, 1) : hex(0xa3abb8, 1), 0, 0);
}
/* the key as it sounds now */
static void key4_now(const sc_lane *l, char *out, size_t n) { ns_sounding_key(l->key, l->shift_known ? l->shift : 0, l->tone, out, n); }
/* fit: the key goes with the master's, both as they sound now */
static void column4(batch *b, const sc_lane *l, int y, int open, int fit)
{
    const float Y = (float)y, X = LX + NS4_SPINE_W, W = NS4_COL_W - NS4_SPINE_W;
    char t[8];
    if (open) {
        const int n = l->loaded && l->shift_known ? l->shift : 0;
        char key[16];
        key4_now(l, key, sizeof key);
        if (l->loaded && l->shift_known) { /* there, but quiet: it can be touched */
            const cd_rect r = CTL4_KEY;
            frame_box(b, r.x, Y + r.y, r.w, r.h, RND_KEY, hex(0x32353b, 1), hex(0x25272d, 1), hex(0x1f2127, 1));
        }
        if (!n) { if (key[0]) text(b, F_T25, X + 12, Y + 29, key, hex(fit ? 0x35dd62 : l->mt_off ? KEY_MT_OFF : WHITE, 1), -1, -.5f); }
        else {
            char s[8];
            ns_shift_text(n, s, sizeof s);
            /* F_T25 has only a Camelot key's letters */
            const int wide = strlen(key) + strlen(s) > 5, f = wide ? F_T18 : strspn(key, "0123456789ABm#b") != strlen(key) ? F_T21 : F_T25, cf = strlen(s) > 2 ? F_T13 : F_T15;
            text(b, f, X + (wide ? 12 : 13), Y + 29, key, hex(fit ? 0x35dd62 : l->mt_off ? KEY_MT_OFF : WHITE, 1), -1, -.5f);
            chip4(b, cf, X + (wide ? W - 9 : W - 10) - chip4_w(cf, n), Y + 19, n);
        }
        if (l->jump[0]) {
            text(b, F_T14, X + 12, Y + 67, "Jump", hex(0xc3cad5, 1), -1, 0);
            text(b, F_T20, X + W - 10, Y + 67, l->jump, hex(WHITE, 1), 1, -.3f);
        }
        if (l->loop[0]) { /* a running loop's length */
            const col c = hex(l->slip ? SLIP : 0xff9a45, 1);
            text(b, F_T14, X + 12, Y + 93, "Loop", c, -1, 0);
            text(b, F_T20, X + W - 10, Y + 93, l->loop, c, 1, -.3f);
        }
    }
    if (open && l->loaded && l->key_open) {
        char key[16];
        key4_now(l, key, sizeof key);
        arrows4(b, l, key, y);
    }
    /* the deck's block: blue when its side shows it */
    rect2(b, LX, Y, NS4_SPINE_W, LH, 0, hex(l->sel ? FINE(0x4a9dff, 0x3f93fa) : FINE(0x454c58, 0x3f4651), 1), hex(l->sel ? FINE(0x2079f0, 0x2a80f1) : 0x353b45, 1));
    rect(b, LX, Y, NS4_SPINE_W, 1, 0, hex(WHITE, l->sel ? FINE(.4f, .2f) : FINE(.18f, .10f)));
    snprintf(t, sizeof t, "%d", l->deck + 1);
    text(b, F_T27, LX + NS4_SPINE_W / 2.f, Y + LH / 2.f, t, l->sel ? hex(0x04101f, 1) : hex(WHITE, 1), 0, 0);
    if (l->master) rect(b, LX + NS4_SPINE_W - 5, Y, 5, LH, 0, hex(ORANGE, 1));
    if (l->on_air == 1) {
        /* This now sits above the panel. Clip its glow to the lane as the old gutter masks did. */
        const float e[4] = { 8, 0, 0, 0 };
        const col c = hex(0xff281e, FINE(.55f, .28f));
        quad(b, LX, Y, LX + 12, Y + LH, LX + 2, Y + LH / 2.f, 2, LH / 2.f, 0, K_GLOW, c, c, e);
        rect(b, LX, Y, 4, LH, 0, hex(0xff2a22, 1));
    }
}
/* the lane's blue frame: its side shows this deck */
static void frame4(picture *P, int y, float left)
{
    /* The column's frame stands above its panel. The rest passes under the handles and the FX pane. */
    const float Y = (float)y, R = RND_BOX, w = FINE(1.5f, 1), q = 1.5707963f;
    const col c = hex(0x4a9dff, FINE(.85f, .75f));
    for (int k = 0; k < 2; k++) {
        const float edge = k ? Y + LH - w : Y;
        rect(&P->top, LX + R, edge, left - LX - R, w, 0, c);
        rect(&P->over, left, edge, LX + LW - R - left, w, 0, c);
    }
    rect(&P->top, LX, Y + R, w, LH - 2 * R, 0, c);
    rect(&P->over, LX + LW - w, Y + R, w, LH - 2 * R, 0, c);
    for (int k = 0; k < 4; k++)
        arc(k < 2 ? &P->over : &P->top, k < 2 ? LX + LW - R : LX + R, k == 0 || k == 3 ? Y + R : Y + LH - R, R - w / 2, w, q * (float)k, q * (float)(k + 1), c);
}
/* a lane with no wave: all that is drawn on it (the card's map: load_map in cards.c). A movement, if one is wanted, goes by l->wait_ms. The still wave lies under
 * everything else; on 2 DECK its words stand below it, on 4 DECK it has none, "No waveform" its own in a gap in the middle */
static void load_state(picture *P, float left, float y, const sc_lane *l)
{
    const int four = GE->lanes == 4;
    const float cx = left + (LX + LW - left) / 2, cy = y + LMID;
    if (l->bare && !l->loaded) { text(&P->over, F_T16, cx, cy, "Not loaded", hex(0x6d7583, 1), 0, 0); return; }
    if (!l->wait) return;
    const char *s = !four || l->wait == LD_NONE ? ns_load_words(l->wait) : "";
    const float gap = four && *s ? textw(F_T14, s, 0) / 2 + LD_GAP : 0;
    const int n = (int)(LX + LW - left) / 9;
    const col bar = hex(WHITE, LD_BAR(l->wait));
    for (int i = 0; i < n; i++) {
        const float x = left + 4 + 9 * (float)i;
        if (gap > 0 && x + 5 > cx - gap && x < cx + gap) continue;
        const int h = ns_still(i, n, four ? 52 : 84);
        rect(&P->under, x, floorf(cy - (float)h / 2), 5, (float)h, 0, bar);
    }
    if (*s) text(&P->over, F_T14, cx, four ? cy : y + LBOT + 12, s, hex(LD_INK(l->wait), 1), 0, 0);
}
/* the last of what lies over the waves, so call it after all of that: only panels and handles (`top`) stand over a needle */
static void needles(const scene *s, picture *P)
{
    for (int i = 0; i < GE->lanes; i++) {
        const sc_lane *l = &s->l[i];
        if (l->on) playhead(&P->over, (float)LY[i], l->heard & 1 ? HEARD : WHITE);
        else if (!l->bare && l->wait != 2) playhead(&P->over, (float)LY[i], WHITE); /* between two tracks it stays */
    }
}
static void scene4(const scene *s, picture *P, float left)
{
    const sc_lane *master = NULL;
    for (int i = 0; i < 4; i++) if (s->l[i].master) master = &s->l[i];
    for (int i = 0; i < 4; i++) {
        const sc_lane *l = &s->l[i];
        const int y = LY[i];
        /* black, the waveform's zone faintly lit: three bands side by side, no pixel painted twice (four lanes are a lot) */
        rect(&P->under, LX, (float)y, LW, LTOP, 0, hex(0x000000, 1));
        rect(&P->under, LX, (float)(y + LTOP), LW, LBOT - LTOP, 0, hex(l->sel ? 0x050b13 : 0x070707, 1));
        rect(&P->under, LX, (float)(y + LBOT), LW, LH - LBOT, 0, hex(0x000000, 1));
        if (l->on) lane_under(P, l, y), lane_over(P, l, y), numbers(&P->over, l, y, num_right(s, i), 0), label(P, l, y, left);
        if (!l->on) load_state(P, left, (float)y, l);
        int fit = l->key_fit;
        if (l->tone || (l->shift_known && l->shift) || (master && (master->tone || (master->shift_known && master->shift)))) { /* told anew, with what is shifted */
            char a[16], m[16] = "";
            key4_now(l, a, sizeof a);
            if (master) key4_now(master, m, sizeof m);
            fit = master && master != l && ns_keys_fit(a, m);
        }
        if (s->panel) pane(&P->top, s, i);
        column4(&P->top, l, y, s->panel, l->sync || (fit && !l->mt_off));
        for (int k = 0; k < 4; k++) { /* the lane's round corners */
            static const float e[4] = { 0, 0, 0, 0 };
            const float x0 = k & 1 ? LX + LW - RND_BOX : LX, y0 = (float)y + (k & 2 ? LH - RND_BOX : 0);
            quad(k & 1 ? &P->over : &P->top, x0, y0, x0 + RND_BOX, y0 + RND_BOX, LX + LW / 2.f, (float)y + LH / 2.f, LW / 2.f, LH / 2.f, RND_BOX, K_CORNER, hex(SC_BG, 1), hex(SC_BG, 1), e);
        }
    }
    /* what glowed past the lanes; then the frames, on top of that */
    rect(&P->over, 0, -4, NS_W, 4 + (float)LY[0], 0, hex(SC_BG, 1));
    for (int i = 0; i < 4; i++) {
        const int y = LY[i], end = i < 3 ? LY[i + 1] : GE->h;
        rect(&P->over, 0, (float)(y + LH), NS_W, (float)(end - y - LH), 0, hex(SC_BG, 1));
        rect(&P->over, 0, (float)y, LX, LH, 0, hex(SC_BG, 1));
        if (s->l[i].sel) frame4(P, y, left);
    }
    needles(s, P);
}
void scene_draw(const scene *s, picture *P)
{
    P->under.n = P->over.n = P->top.n = 0;
    const float left = (float)sc_left(s->panel);
    if (GE->lanes == 4) { scene4(s, P, left), handles(s, P, left); return; }
    for (int i = 0; i < 2; i++) {
        const sc_lane *l = &s->l[i];
        const int y = LY[i];
        if (l->on) lane_under(P, l, y);
        if (l->on) lane_over(P, l, y), numbers(&P->over, l, y, num_right(s, i), SC_BG), label(P, l, y, left);
        if (!l->on) load_state(P, left, (float)y, l);
        if (s->panel) pane(&P->top, s, i), panel(P, l, y);
        else {
            char t[4];
            rect2(&P->over, 50, (float)y, 22, 21, RND_TAG, hex(l->deck < 2 ? FINE(0x4a9dff, 0x3f93fa) : FINE(WHITE, 0xf4f6f9), 1), hex(l->deck < 2 ? FINE(0x2079f0, 0x2a80f1) : FINE(0xd5dae2, 0xdde2e9), 1));
            snprintf(t, sizeof t, "%d", l->deck + 1);
            text(&P->over, F_T15, 61, (float)y + 10.5f, t, hex(0x04101f, 1), 0, 0);
            if (l->on_air == 1) glow(&P->over, LX, (float)y, 4, LH, 0, 10, hex(0xff281e, FINE(.55f, .28f))), rect(&P->over, LX, (float)y, 4, LH, 0, hex(0xff2a22, 1));
        }
        /* what glowed past the lane */
        rect(&P->over, -2, (float)y - 2, LX + 2, LH + 4, 0, hex(SC_BG, 1));
        if (i) rect(&P->over, 0, LY[1] + LH, NS_W, 8, 0, hex(SC_BG, 1));
        rect(&P->over, 0, i ? LY[0] + LH : -4, NS_W, i ? LY[1] - LY[0] - LH : 4 + LY[0], 0, hex(SC_BG, 1));
        const float e[4] = { 0, 0, 0, 0 };
        for (int k = 0; k < 4; k++) { /* the lane's round corners */
            const float x0 = k & 1 ? LX + LW - RND_CARD : LX, y0 = (float)y + (k & 2 ? LH - RND_CARD : 0);
            quad(&P->over, x0, y0, x0 + RND_CARD, y0 + RND_CARD, LX + LW / 2.f, (float)y + LH / 2.f, LW / 2.f, LH / 2.f, RND_CARD, K_CORNER, hex(SC_BG, 1), hex(SC_BG, 1), e);
        }
    }
    needles(s, P);
    batch *t = &P->top;
    if (s->nudge != NG_NONE) nudge_sign(s, t);
    handles(s, P, left);
}
