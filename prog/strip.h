/* SPDX-License-Identifier: GPL-3.0-only
 *
 * strip: the whole track beside the phrase ring (docs/phrase-countdown/ring/v5 and v6, b.sr 2026-12-25), top = its start:
 * rekordbox's preview waveform a row at a time in the colours of its phrases, the played part dimmed, a triangle and a
 * line at the playhead and at the place a waiting jump lands, a frame round a long loop, the hot cues. Pure.
 */
#ifndef PJ_STRIP_H
#define PJ_STRIP_H

#include <stdint.h>

#include "phrase.h"

#define STRIP_MAX_ROWS  122 /* STRIP_ROWS */
#define STRIP_IMG_MAX_H (STRIP_MAX_ROWS + 12)

typedef struct {
    const uint8_t *wav; int nwav;               /* heights 0..31 over the whole track; nwav 0: none, plain blocks */
    const phrase_run *r; int nr, end_beat;      /* nr 0: no phrases, one grey */
    const uint32_t *ms; int nbeats;             /* the beat grid; with nr > 0 */
    double len_ms;                              /* the track's length; not above 0: unknown, an empty strip */
    double pos_ms, target_ms;                   /* NAN: not known / none now */
    double loop_in_ms, loop_out_ms;             /* the running loop's span, with loop_kind; NAN: not known */
    int loop_kind;                              /* LOOP_* (loopsm.h): the playhead's colour */
    uint32_t target_rgb;                        /* the target's colour; 0: green */
    int cues;                                   /* the hot cues: 0 not drawn, 1 a line each, 2 and its letter */
    double cue_ms[8];                           /* NAN: no such cue */
    uint32_t cue_rgb[8];                        /* 0: not known */
    int armed;                                  /* the armed cue's pad + 1, 0 none: its letter in a tile, also with cues 0 */
} strip_in;

typedef struct {
    int n;                                      /* rows */
    int pos, target;                            /* rows of the playhead and of the target, -1 none */
    uint32_t mark;                              /* the playhead triangle's colour */
    uint32_t target_rgb;
    int armed;
    int cue[8], let[8];                         /* each hot cue's row and its letter's middle row, -1 not drawn */
    uint32_t cue_rgb[8];
    uint32_t rgb[STRIP_MAX_ROWS];               /* each row's colour, dimmed when played */
    uint8_t len[STRIP_MAX_ROWS];                /* each row's length in columns */
    int fr0, fr1;                               /* the loop's first row and the one after its last; fr1 0: no frame */
} strip_view;

/* The time of the 1-based (fractional) beat b on the grid, beyond its ends by the nearest interval; NAN without a grid. */
double strip_beat_ms(const uint32_t *ms, int n, double b);
void strip_build(const strip_in *in, int pm_on, strip_view *out);
/* Rows for the letters of m cues at rows want[] (ascending): at least STRIP_LET_STEP apart, each group of close ones
 * centred on its own cues, all inside 0..n-1. */
void strip_letters(const int *want, int m, int n, int *row);
/* STRIP_IMG_W x (n + 2 * STRIP_PAD) pixels, RGBA, opaque. The target is drawn over the playhead (b.sr, 2026-12-25): where
 * the two overlap they take turns with the blink. */
void strip_raster(const strip_view *v, uint8_t *rgba);

#endif
