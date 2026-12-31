/* SPDX-License-Identifier: GPL-3.0-only
 * What the stock BEAT FX panel says for each effect: the row of its beats, and what the X-PAD does. Both are in EP147 as pictures; taken from its panel in the emulator, one frame of the mixer
 * for every effect and beat index (2026-12-27). Asked of EP147's own code in tests/stage_ep.c. Effects 0..13 in the order of the knob (fx_decode.h) */
#ifndef NS_FX_ROWS_H
#define NS_FX_ROWS_H
#include <string.h>
enum { FXR_REVERB = 5, FXR_MOBIUS = 13 };
/* the index of a value: from[i] is the first index that shows val[i]; the last one goes on to the end */
typedef struct { int n, round; const char *val[24]; unsigned char from[24]; } fxr_row;
static const fxr_row FXR_ROW[5] = {
    { 12, 0, { "1/16", "1/8", "1/4", "1/3", "1/2", "2/3", "3/4", "1", "2", "4", "8", "16" }, { 0x01, 0x03, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0c, 0x0e, 0x10, 0x11 } },
    { 9, 0, { "1/16", "1/8", "1/4", "1/2", "1", "2", "4", "8", "16" }, { 0x01, 0x03, 0x05, 0x07, 0x0a, 0x0c, 0x0e, 0x10, 0x11 } },
    { 11, 0, { "1/16", "1/8", "1/4", "1/2", "1", "2", "4", "8", "16", "32", "64" }, { 0x01, 0x03, 0x05, 0x07, 0x0a, 0x0c, 0x0e, 0x10, 0x11, 0x12, 0x13 } },
    { 7, 0, { "1/12", "1/6", "1/3", "2/3", "4/3", "8/3", "12/3" }, { 0x02, 0x04, 0x06, 0x08, 0x0b, 0x0d, 0x0f } },
    { 22, 1, { "1/16", "1/8", "1/4", "1/2", "1", "2", "4", "8", "16", "32", "64", "-64", "-32", "-16", "-8", "-4", "-2", "-1", "-1/2", "-1/4", "-1/8", "-1/16" },
      { 0x01, 0x03, 0x05, 0x07, 0x0a, 0x0c, 0x0e, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e } },
};
static const signed char FXR_OF[14] = { 0, 0, 0, 0, 1, -1, 2, 2, 2, 3, 1, 1, 3, 4 };
/* the value and those beside it, "" none; 0: not one that we know */
static inline int fxr_beat(int type, int idx, const char *v[3])
{
    v[0] = v[1] = v[2] = "";
    if (type < 0 || type > 13 || FXR_OF[type] < 0) return 0;
    const fxr_row *r = &FXR_ROW[(int)FXR_OF[type]];
    int k = -1;
    while (k + 1 < r->n && idx >= r->from[k + 1]) k++;
    if (k < 0 || idx > 0x7f) return 0;
    v[1] = r->val[k];
    v[0] = k ? r->val[k - 1] : r->round ? r->val[r->n - 1] : "", v[2] = k + 1 < r->n ? r->val[k + 1] : r->round ? r->val[0] : "";
    return 1;
}
/* the X-PAD: six fields, or a line that goes with the finger between two ends (with a sign at each: FXI_*). The stock panel has a small tape reel beside some of the words; b.sr's picture has none */
enum { FXI_NONE, FXI_BARS, FXI_BARS2, FXI_LOW, FXI_HIGH, FXI_FAST, FXI_SLOW, FXI_SQUARE, FXI_SAW, FXI_TRI };
typedef struct { const char *what, *f[6], *a, *b; unsigned char ia, im, ib; } fxr_pad; /* f[0] NULL: a line */
#define SIXTH { "1/16", "1/8", "1/4", "1/2", "3/4", "1" }
#define TIMES { "Time", { 0 }, "Short", "1 Beat", FXI_FAST, 0, FXI_SLOW }
static const fxr_pad FXR_PAD[14] = {
    { "Beat", SIXTH }, { "Beat", SIXTH }, { "Beat", SIXTH }, { "Time", { 0 }, "Short", "1 Beat", FXI_BARS, 0, FXI_BARS2 }, { "Time", { 0 }, "1/16", "1/1", FXI_BARS, 0, FXI_BARS2 },
    { "Filter", { 0 }, "LPF", "HPF", FXI_LOW, 0, FXI_HIGH }, TIMES, TIMES, TIMES, TIMES, { "Beat", SIXTH }, { "Beat", SIXTH }, { "Beat", { "1/6", "1/4", "1/3", "1/2", "2/3", "1" } },
    { "Shape", { 0 }, "Sqr", "Tri", FXI_SQUARE, FXI_SAW, FXI_TRI },
};
#undef SIXTH
#undef TIMES
#endif
