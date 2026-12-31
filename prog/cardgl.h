/* SPDX-License-Identifier: GPL-3.0-only
 * The card of msgcard.h over our WAVEFORM: a part of main.c, the drawing thread's. Its picture goes to the chip in two frames at most and then shows at once, over everything, INFO too.
 * Where: the right half, never the playhead, the ring, the times or the tempo. The upper lane's top; a message about one deck: in that deck's lane, away from the BEAT FX tab. */
#ifndef NS_CARDGL_H
#define NS_CARDGL_H
static struct { GLuint tex[2]; int at; uint32_t n, on; int rows, up, x, y, h, deck, touch; uint64_t box; uint32_t asked; } K; /* tex[at] shows picture `on`, the other one takes picture n, so many rows so far: words that
                                                    * change (a count of seconds) do not blink; up: it is on the screen, its dark edge at y of the live part; asked: the press that closes it */
static void rect(GLuint p, float x, float y, float w, float h);
static void card_init(void)
{
    static const uint8_t row[MC_W * 4];
    if (!S->whole) return;
    glGenTextures(2, K.tex);
    for (int i = 0; i < 2; i++) {
        opaque_texture(K.tex[i]), glTexImage2D(0x0DE1, 0, 0x8058 /* RGBA8 */, MC_W, MC_H, 0, 0x1908, 0x1401, NULL);
        glTexSubImage2D(0x0DE1, 0, 0, 0, MC_W, 1, 0x1908, 0x1401, row); /* the memory is taken here */
    }
}
static void card_away(void) { K.up = 0; }
/* the top edge of the card (without its dark one) in the live part */
static int card_y(int deck, int h)
{
    const int four = GE->lanes == 4, strip = __atomic_load_n(&S->msg, __ATOMIC_ACQUIRE) == 1 ? NS_BWY - GE->y + 2 : 0; /* a warning of the stock program lies over our top rows */
    int lane = -1;
    for (int i = 0; i < GE->lanes; i++) if (deck >= 0 && (four ? ns_lanes(ns_straight(S))[i] : S->shown[i]) == deck) lane = i;
    if (lane <= 0) return strip;
    if (!four || lane == 3) return LY[lane] + LH - h;             /* at its foot: the tab hangs over its top */
    return lane == 2 ? LY[3] - 4 - h : LY[1] - 4;
}
/* the next rows of a new picture; the last ones make it the one that shows */
static void card_take(const mc_pic *p)
{
    const uint32_t n = p->n;
    if (n == K.on) return;
    if (n != K.n) K.n = n, K.rows = 0;
    const int h = p->h, left = h - K.rows, r = left < MC_ROWS_ONE ? left : MC_ROWS_ONE, deck = p->deck, touch = p->touch;
    const uint64_t box = p->box;
    if (!n || h < 1 || h > MC_H || r < 1) return;
    g_upload = 1;
    glBindTexture(0x0DE1, K.tex[!K.at]), glTexSubImage2D(0x0DE1, 0, 0, K.rows, MC_W, r, 0x1908, 0x1401, p->px[K.rows]);
    K.rows += r;
    if (K.rows == h) K.at = !K.at, K.on = n, K.h = h, K.deck = deck, K.touch = touch, K.box = box;
}
/* the press on the stock box did not close it, or there are no presses: then the DJ needs the stock screen */
static void card_asked(void)
{
    pr_req r;
    if (!K.asked || !pr_try(NULL, &r) || (r.n == K.asked && r.state == PR_WORKING)) return;
    if (r.n == K.asked && (r.state == PR_FAILED || r.why == PW_OFF)) ms_stock(K.on);
    K.asked = 0;
}
static void card_again(void);
static void card_draw(void)
{
    card_asked();
    const mc_pic *p = S->whole ? ms_upload() : NULL;
    if (!p) { K.up = 0; return; }
    const int was = K.up;
    card_take(p);
    if (!was && K.on != p->n) return; /* never an old one first */
    K.y = card_y(K.deck, K.h - 2 * MC_EDGE) - MC_EDGE, K.up = 1;
    /* Leave the playhead free and the message whole beside the FX handle, including during a slide. */
    K.x = F.s.ph == IN_SHUT || K.y >= sg_ph(GE->lanes == 4) ? MC_X : SG_X - SG_HANDLE_W - MC_EDGE - MC_W;
    card_again();
}
static void card_again(void)
{
    const GLuint g = G.pic;
    glDisable(0x0BE2);
    use_prog(g), glBindTexture(0x0DE1, K.tex[K.at]);
    glUniform1i(U(g, "t"), 0), glUniform2f(U(g, "at"), (float)K.x, (float)K.y);
    rect(g, (float)K.x, (float)K.y, MC_W, (float)K.h);
    glEnable(0x0BE2);
}
/* a tap at x, y of the screen: on the card it is the card's, and nothing under it gets it. One that a touch closes is closed by a press of ours on the stock box (press.h), which looks first */
static int card_touch(int x, int y)
{
    const int v = y - GE->y - K.y;
    if (!K.up || x < K.x || x >= K.x + MC_W || v < 0 || v >= K.h) return 0;
    if (K.touch && !K.asked && !(K.asked = pr_box(K.box))) { pr_req r; pr_get(NULL, &r); if (r.state != PR_WORKING) ms_stock(K.on); } /* 0: another press is at work, or they are switched off */
    return 1;
}
#endif
