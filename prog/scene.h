/* SPDX-License-Identifier: GPL-3.0-only
 * The picture of one frame, as plain data: what the waveform shader needs for each lane, and quads for one shader that
 * draws every shape and letter. No GL here, so the tests can draw the same picture on a computer. */
#ifndef NS_SCENE_H
#define NS_SCENE_H
#include <stdint.h>
#include "../shared.h"
#include "atlas.h"
#include "fx_decode.h"
#include "ringmodel.h"

#define SC_BG 0x05070a /* under everything: the caller clears to it (a layer over the whole window costs the chip a millisecond) */
#define LX 12
#define LW 1256
extern const ns_geo *GE; /* the picture's sizes */
#define LH (GE->lh)
#define HEAD 396
#define LTOP (GE->top)
#define LBOT (GE->bot)
#define LMID ((GE->top + GE->bot) / 2)
#define LGAIN ((float)((GE->bot - GE->top) / 2 - 2) / 127.f)
#define LY (GE->ly)
#define LDEEP (GE->lanes == 4 ? 43.f : 76.f) /* how far from the middle a wave's colour is at its lightest */

typedef struct { float at[4], c[2], half[2], r, kind; unsigned char c0[4], c1[4]; float e[4]; } shape; /* one a shape, its corners are made by the chip: at the corners' x0 y0 x1 y1, c the middle */
/* What a deck's two waves (its lane and its card's map) show while a track is not whole yet. main.c decides it for both, by one clock; each draws it in one
 * function: load_state() in scene.c, load_map() in cards.c, given the milliseconds since the change. LD_HOLD: the card's map is not to be touched */
enum { LD_LIVE, LD_WORDS, LD_NONE, LD_EMPTY, LD_HOLD }; /* WORDS and NONE: sc_lane.wait's 1 and 2 */
/* the still wave that stands there meanwhile (b.sr, 2026-12-27: docs/az-mods-2/fine-2026-12-27, loading-2.png, L-D2): grey, the same for every track, nothing of it
 * moves. Its 118 heights, of 255: Roadie's placeholder wave (seed 3) as the sketch has it */
#define NS_STILL_N 118
static const unsigned char NS_STILL[NS_STILL_N] = {
    127, 132, 132, 113, 140, 126, 155, 147, 162, 154, 167, 179, 203, 177, 191, 202, 194, 216, 205, 233,
    228, 228, 233, 246, 247, 248, 245, 241, 218, 243, 226, 234, 253, 217, 235, 217, 229, 239, 227, 204,
    223, 222, 195, 203, 218, 180, 196, 194, 175, 178, 166, 159, 168, 150, 148, 142, 125, 120, 118, 106,
    106, 139, 113, 134, 130, 159, 154, 171, 182, 184, 161, 198, 198, 192, 185, 214, 205, 196, 208, 213,
    208, 234, 234, 238, 232, 244, 224, 217, 221, 220, 243, 219, 243, 250, 216, 232, 215, 228, 203, 232,
    194, 210, 201, 208, 193, 177, 170, 169, 176, 174, 153, 139, 159, 124, 119, 142, 137, 134 };
/* bar i of n, at most high px */
static inline int ns_still(int i, int n, int high) { return (NS_STILL[i * NS_STILL_N / n] * high + 127) / 255; }
#define LD_BAR(wait) ((wait) == LD_NONE ? .08f : .15f)         /* white, this much of it: "No waveform" dimmer */
#define LD_INK(wait) ((wait) == LD_NONE ? 0xa3abb8 : 0xc3cad5) /* the words' colour; their letters: F_T14 */
#define LD_GAP 17 /* on 4 DECK the words stand in the wave: so far from them the bars end */
static inline const char *ns_load_words(int wait) { return wait == LD_WORDS ? "Loading waveform" : wait == LD_NONE ? "No waveform for this track" : ""; }

enum { K_RECT, K_GLYPH, K_RING, K_GLOW, K_CORNER, K_NEEDLE };
#define SC_MAXQ 8192 /* four lanes of the vocals below, and the rest */
#define SC_VOCALS (LX + LW) /* stretches of vocals in one picture: each is a pixel wide or more, so there are never more. With 64 the strip ended short of the right edge and crept there (b.sr, 2026-12-28) */
#define SC_BEATS 256 /* the furthest zoom at twice the tempo shows 161 bars */
typedef struct { shape q[SC_MAXQ]; int n; } batch;

typedef struct { float x; int bar; } sc_beat;
typedef struct { float x; uint32_t rgb; int letter; } sc_cue;   /* letter 0..7 a hot cue, -1 a memory cue */
typedef struct { float x0, x1; int level; } sc_voc;
typedef struct {
    int deck, on, playing;                    /* on: a waveform is there */
    int n, x0, fine; float sub, k; /* fine: x0 + sub, moving by parts of a pixel */                       /* the wave shader's: columns, the track's pixel at the playhead, columns a pixel */
    int nbeat; sc_beat beat[SC_BEATS];
    int ncue; sc_cue cue[40];
    int zone; float zx0, zx1; int slip;       /* the running loop */
    int nstore; float store[8][2];            /* stored loops that do not run */
    int count;                                /* beats to the next memory cue, -1 none */
    int lines;                                /* GRID ADJUST is about this deck: its beats go through the whole wave; 2: the grid is moved */
    int heard;                                /* LINK CUE preview: 1 the wave is the place that is listened to, 2 count goes to that place */
    char loop[12];                            /* "32", "1/2", "" none */
    char jump[12];
    int num; float numpx; /* beats ahead of the playhead: a number every num beats, numpx apart (0: none) */
    int bare;                  /* no track, and not only between two */
    int on_air, loaded, wait; /* wait: no waveform to show: 1 still loading, 2 the track has none */
    int wait_ms;              /* since that change of track */
    ring_view ring;
    /* 4 DECK */
    int sel, master;                          /* the deck its side shows; the tempo master */
    int tone, sync, mt_off;
    char key[12]; int key_fit;                /* the track's; 1: it goes with the master's */
    int key_open, shift, shift_known, busy;   /* 4 DECK's column (ctl.h); all 0: as without them */
    uint32_t target_rgb, target_part;
    int lb_state, lb_icon, lb_count; uint32_t lb_chip; char lb_words[40], lb_suffix[16]; /* Phrase Pilot's label (shared.h), state 0 none */
    float vocal_dim; /* 0 today, .72 when silenced */
    int nvoc; sc_voc voc[SC_VOCALS]; /* the last: what is not used of it is not cleared for each picture */
} sc_lane;
typedef struct {
    sc_lane l[4];                             /* from the top; GE->lanes of them hold */
    int shown[2]; /* the sides in this frame, also for the controls */
    int master_kept;                          /* 4 DECK: the master deck + 1 as last told, 0 none (ns_master) */
    int panel;                                /* our side panel: 1 open */
    int nudge, dx, ms;                        /* the pill between the waves: NG_*; the difference in px and in ms */
    int fx_hole;                              /* the stock BEAT FX panel shows at the right */
    int fx_x;                                /* left edge while visible, 0 none */
    fxd_state fx;
} scene;
enum { NG_NONE, NG_DIFFER, NG_MATCH, NG_APART, NG_PHASE };
/* under: below the waveforms. over: above them. top: panels, handles, labels and arrows. */
typedef struct { batch under, over, top; } picture;
void scene_draw(const scene *s, picture *out);
/* where the waveforms begin, after the deck's column */
static inline int sc_left(int panel) { return LX + (GE->lanes == 4 ? (panel ? NS4_COL_W : NS4_SPINE_W) : panel ? NS_PANEL_W : 0); }
/* the lights tell MASTER only for the deck a side shows: kept (deck + 1) until it is told otherwise */
static inline int ns_master(int kept, const int32_t shown[2], const int32_t master[2])
{
    for (int s = 0; s < 2; s++) {
        if (master[s] && shown[s] >= 0 && shown[s] < 4) kept = shown[s] + 1;
        else if (!master[s] && kept == shown[s] + 1) kept = 0;
    }
    return kept;
}
/* two Camelot keys that mix: the same, one step round the wheel, or the other letter of the same number */
static inline int ns_keys_fit(const char *a, const char *b)
{
    int n[2] = { 0, 0 };
    char m[2] = { 0, 0 };
    const char *k[2] = { a, b };
    for (int i = 0; i < 2; i++) {
        const char *p = k[i];
        while (*p >= '0' && *p <= '9' && n[i] < 100) n[i] = n[i] * 10 + *p++ - '0';
        m[i] = *p;
        if (n[i] < 1 || n[i] > 12 || (m[i] != 'A' && m[i] != 'B')) return 0;
    }
    const int d = (n[0] - n[1] + 12) % 12;
    return m[0] == m[1] ? d == 0 || d == 1 || d == 11 : d == 0;
}
#endif
