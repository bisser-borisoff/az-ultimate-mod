/* SPDX-License-Identifier: GPL-3.0-only
 * The open BEAT FX panel and the GRID ADJUST sheet of WAVEFORM (P5, P6 of 2026-12-28 and G-1, G-2 of 2026-12-27): how they look and what lies where a finger is.
 * No threads, no memory of EP147: the tests draw every state */
#ifndef NS_STAGE_H
#define NS_STAGE_H
#include <stdint.h>
#include "../shared.h"
/* what the deck program says (stage_map.h) */
enum { SG_LEFT, SG_RIGHT, SG_RESET, SG_SNAP, SG_SHIFT, SG_BACK, SG_FORTH, SG_CLOSE, SG_D1, SG_D2, SG_D3, SG_D4, SG_BTNS }; /* the menu's buttons, as they lie in it from +0xc8 on */
typedef struct {
    int type, beat, off;     /* the effect 0..13, its beat's index, the TIME knob was turned off the beat */
    int ms, len;             /* TIME; REVERB: LENGTH, % */
    int bpm10, tap;          /* x 10; TAP, else AUTO */
    int q;                   /* the Q: 0 none, 1 grey, 2 red */
    int on, at, zone;        /* it sounds; the finger on the X-PAD: a place 1..127 or a field 1..6, 0 none */
} sg_fx;
typedef struct {
    int open;                /* the panel: 1 open, 0 closed, 2 it slides, -1 not known */
    int fx_ok; sg_fx fx;
    int grid;                /* GRID ADJUST: 1 on the screen, 0 not, -1 not known */
    int grid_can;            /* the panel's GRID button is alive */
    int deck;                /* whom the menu is about while it is there, 0..3, -1 not known */
    uint32_t track;         /* deck identity when the menu was read */
    uint16_t live;           /* while it is there: bit SG_*: that button is there and can be pressed */
    uint32_t moved_track[4]; /* identity before the first read, even with the menu closed */
    int moved_ok[4], moved[4]; /* each deck's grid: known; how far it is moved, ms */
} sg_now;
/* Only the ink inside the pane travels to the chip. Screen coordinates throughout. */
#define SG_W NS_PANEL_W
#define SG_X (NS_W - 12 - SG_W)
#define SG_T 50
#define SG_PW SG_W
#define SG_PH 373
#define SG_PH4 350
static inline int sg_ph(int four) { return four ? SG_PH4 : SG_PH; } /* 4 DECK: over the first three lanes */
#define SG_HANDLE_W 30
#define SG_HANDLE_H 45
#define SG_HEADER_H 38
#define SG_KEY_H 44
#define SG_TAB_X 1076
static inline int sg_handle_y(int four) { return SG_T + NS_GEO[1 + four].fx; }
static inline int sg_ink_h(int four) { return sg_ph(four) - (four ? 8 : 10); }
static inline int sg_keys_y(int four) { return SG_T + sg_ink_h(four) - SG_KEY_H; }
typedef struct {
    int four, known;     /* known 0: the effect is not known: only the head's name, Zoom and Grid */
    int type, on, ch;    /* 0..13; it sounds; FXD_CH_* */
    int beat, off;       /* the beat's index; the TIME knob was turned off the beat */
    int ms, len, bpm10, tap, q;
    int at, zone;        /* the finger on the X-PAD (stage_map.h) */
    int grid, grid_can;  /* GRID ADJUST is open; its button is alive */
} sg_model;
void sg_paint(uint32_t px[SG_PH][SG_PW], const sg_model *m);
enum { SG_HIT_NONE = -1, SG_HIT_PANEL, SG_HIT_HANDLE, SG_HIT_ZOOM, SG_HIT_GRID }; /* PANEL: on it, but on nothing */
#define SG_AWAY (NS_W - SG_X + SG_HANDLE_W + 9) /* include the shadow */
/* Shared by the mod (landing) and the painter (dispatch). Only the handle reaches into the wave. */
static inline int sg_tab_hit(int four, int x, int y)
{
    const int hy = sg_handle_y(four);
    return x >= SG_TAB_X - 14 && x < NS_W && y >= hy - 8 && y < hy + SG_HANDLE_H + 8;
}
static inline int sg_hit(int four, int x, int y)
{
    if (x >= SG_X - SG_HANDLE_W - 14 && x < SG_X + 8 && sg_tab_hit(four, x, y)) return SG_HIT_HANDLE;
    if (x < SG_X || x >= NS_W || y < SG_T || y >= SG_T + sg_ph(four)) return SG_HIT_NONE;
    if (y >= sg_keys_y(four) - 12) return /* as high for a finger as when the keys were 50 */ x < SG_X + SG_W / 2 ? SG_HIT_ZOOM : SG_HIT_GRID;
    return SG_HIT_PANEL;
}
/* the sheet: over the pads on 2 and 2/4 DECK, on 4 DECK over the two lower cards. In its window's own rows (cards.h: the window begins at NS_GEO.wy) */
#define SG_SX 12
#define SG_SW 1256
static inline int sg_sheet_y(int four) { return four ? 662 : 428; }
static inline int sg_sheet_h(int four) { return four ? 130 : 94; }
typedef struct { int four, deck; uint16_t live; int down; } sg_sheet; /* deck 0..3; live: bit SG_*; down: 1 + the button that is being pressed (SG_*), 0 none */
/* px: the picture stride wide, whose left top corner is at x0, y0 of the screen; only what lies in it is drawn */
void sg_sheet_paint(uint32_t *px, int stride, int x0, int y0, int w, int h, const sg_sheet *m);
int sg_sheet_hit(const sg_sheet *m, int x, int y); /* which button (SG_*), also a dead one; -1 none; -2 beside the sheet */
#endif
