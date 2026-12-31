/* SPDX-License-Identifier: GPL-3.0-only
 * The first second after the deck starts: our wave opens from the playhead and the name comes under it, until our own screens are there (b.sr, 2026-12-28:
 * "a logo if we need a second to take the screens"). Drawn by the mod itself in the deck program, for the program that draws the rest is not up yet.
 * Plain data and arithmetic: tests/test_splash.c. */
#ifndef NS_SPLASH_H
#define NS_SPLASH_H
#include <math.h>
#include <stdint.h>
#include <string.h>
#include "splash_credit.h"
#include "splash_word.h"
#define SPL_OPEN_MS 800   /* the wave and the name are there */
#define SPL_LEAST_MS 1000 /* it is not taken away before */
#define SPL_BOOT_MS 30000 /* the deck itself has no screen yet (black, some seconds): the logo stands there, so long at most */
#define SPL_NOSTICK_MS 3000 /* the deck has a screen, but no stick with our program: the stock screen */
#define SPL_MOST_MS 5000  /* the deck has a screen: whatever happens, no longer over it */
#define SPL_REACH 430
enum { SPL_OFF, SPL_ON, SPL_DONE };
typedef struct { int is; int64_t t0, seen; } ns_splash;
/* one turn, ms. want: AZ Ultimate is on; screen: the deck stands on a screen it knows by name; stick: our program was found; ours: our picture is up, or our program runs and
 * this screen is the stock's own. 1: shown. Once gone it does not come back */
static inline int spl_step(ns_splash *s, int64_t now, int want, int screen, int stick, int ours)
{
    if (s->is == SPL_DONE) return 0;
    if (!want) { s->is = SPL_DONE; return 0; }
    if (s->is == SPL_OFF) s->is = SPL_ON, s->t0 = now;
    if (screen && !s->seen) s->seen = now ? now : 1;
    const int64_t t = now - s->t0, d = s->seen ? now - s->seen : 0;
    if ((ours && t >= SPL_LEAST_MS) || (!s->seen && t >= SPL_BOOT_MS) || (s->seen && ((!stick && d >= SPL_NOSTICK_MS) || d >= SPL_MOST_MS))) { s->is = SPL_DONE; return 0; }
    return 1;
}
static inline float spl_env(int x) /* half the height of the wave, x px from the playhead */
{
    const float r = (float)(x < 0 ? -x : x) / SPL_REACH;
    if (r >= 1) return 0;
    const float k = 1 - r * r;
    const int m = ((x % 86) + 86) % 86;
    return k * sqrtf(k) * (34 + 88 * expf(-(float)m / 30) * (.75f + .25f * cosf((float)x / 97)));
}
typedef void (*spl_fill)(void *u, int x, int y, int w, int h, uint32_t rgb);
static inline uint32_t spl_mix(uint32_t c, float f)
{
    if (f > 1) f = 1;
    return (uint32_t)((float)(c >> 16 & 255) * f) << 16 | (uint32_t)((float)(c >> 8 & 255) * f) << 8 | (uint32_t)((float)(c & 255) * f);
}
static inline uint32_t spl_lay(uint32_t top, uint32_t under, float f)
{
    return spl_mix(top, f) + spl_mix(under, 1 - f);
}
/* the wave and the playhead at ms, by filled rectangles */
static inline void spl_wave(int ms, int cx, int cy, spl_fill fill, void *u)
{
    static const uint32_t COL[3] = { 0x2a78ff, 0xffa826, 0xfff3e0 };
    static const float PART[3] = { 1, .62f, .26f };
    float t = (float)ms / SPL_OPEN_MS;
    if (t > 1) t = 1;
    if (t < 0) t = 0;
    const float q = t / .75f > 1 ? 0 : 1 - t / .75f;
    const int reach = (int)(SPL_REACH * (1 - q * q * q));
    for (int x = -reach; x < reach; x++) {
        const float e = spl_env(x);
        uint32_t under = 0;
        for (int k = 0; k < 3; k++) {
            const float h = e * PART[k];
            const int n = (int)h;
            const uint32_t c = spl_mix(COL[k], x < 0 ? .38f : 1);
            if (h <= 0) break;
            const uint32_t edge = spl_lay(c, under, h - (float)n);
            fill(u, cx + x, cy - n - 1, 1, 1, edge);
            fill(u, cx + x, cy + n, 1, 1, edge);
            if (n) fill(u, cx + x, cy - n, 1, 2 * n, c);
            under = c;
        }
    }
    const float l = t / .35f > 1 ? 1 : t / .35f;
    const int lh = (int)(40 + 92 * l);
    fill(u, cx - 2, cy - lh, 4, 2 * lh, 0xffffff);
}
/* the name, RGBA; its strength goes with the time. 0: nothing to draw yet */
static inline int spl_word(int ms, unsigned char *rgba)
{
    float a = ((float)ms / SPL_OPEN_MS - .35f) / .45f;
    if (a <= 0) return 0;
    if (a > 1) a = 1;
    int n = 0;
    for (unsigned i = 0; i + 1 < sizeof SPW; i += 2)
        for (int k = 0; k < SPW[i + 1] && n < SPW_W * SPW_H; k++, n++) {
            unsigned char *p = rgba + 4 * n;
            const int blue = n % SPW_W >= SPW_BLUE;
            p[0] = blue ? 90 : 255, p[1] = blue ? 155 : 255, p[2] = 255, p[3] = (unsigned char)((float)SPW[i] * a);
        }
    return n == SPW_W * SPW_H;
}
/* the credit at the bottom right, as strong as the name. It is unpacked anew only when that strength changes: *had is what rgba holds (strength of 255, 0 nothing) */
static inline int spl_credit(int ms, unsigned char *rgba, int *had)
{
    float a = ((float)ms / SPL_OPEN_MS - .35f) / .45f;
    if (a <= 0) return 0;
    if (a > 1) a = 1;
    const int k = (int)(255 * a);
    if (k == 0) return 0;
    if (k == *had) return 1;
    int n = 0;
    for (unsigned i = 0; i < sizeof SPC; i++)
        for (int j = 0; j <= (SPC[i] & 15) && n < SPC_W * SPC_H; j++, n++) {
            unsigned char *p = rgba + 4 * n;
            const int name = n % SPC_W >= SPC_NAME;
            p[0] = name ? 214 : 140, p[1] = name ? 220 : 148, p[2] = name ? 230 : 162, p[3] = (unsigned char)((SPC[i] >> 4) * 17 * k / 255);
        }
    *had = k;
    return n == SPC_W * SPC_H;
}
#endif
