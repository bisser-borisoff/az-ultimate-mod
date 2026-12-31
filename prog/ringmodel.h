/* SPDX-License-Identifier: GPL-3.0-only
 *
 * ringmodel: what one phrase ring block shows (design: docs/phrase-countdown/ring/design.md), from the deck's
 * position, its phrases and its state. Pure.
 */
#ifndef PJ_RINGMODEL_H
#define PJ_RINGMODEL_H

#include <stdint.h>

#include "phrase.h"
#include "strip.h"

enum { RS_HIDDEN, RS_PHRASE, RS_LOOP, RS_SLIP_LOOP, RS_NO_PHRASES, RS_EMPTY, RS_PLAY };

#define RING_MAX_SEGS 32

enum { RU_NONE, RU_USB1, RU_USB2, RU_USB }; /* the track's stick; RU_USB: on one, which is not known */

typedef struct {
    const phrase_run *r; int nr, end_beat;      /* nr 0: no phrases */
    const uint8_t *bar; int nbeats;             /* each beat's number in its bar; nbeats 0: no grid (beats unlit) */
    double p;                                   /* 1-based beat position, NAN unknown */
    int playing, loop_kind;                     /* LOOP_* (loopsm.h) */
    double loop_start_beat, loop_len_beats;     /* 1-based; when loop_kind != LOOP_NONE */
    int loop_num, loop_den;                     /* the deck's own size (num > 0); 0 from the length; -1 none (LOOP) */
    int quantize;                               /* 1 on, 0 off, -1 unknown (drawn as off) */
    int master, on_air;                         /* on_air -1 unknown */
    int bj_ok, bj_num, bj_den;
    int deck, usb, stems;                       /* the title row: deck 1..4; RU_*; the track has stems */
    int played;                                 /* complete bars since Play */
} ring_in;

typedef struct {
    int state;                 /* RS_* */
    int segs, lit, seg_bars;   /* lit from the end for a phrase, from the start for RS_PLAY */
    int played;
    int loop_seg0, loop_segs;  /* loop-coloured segments (0-based clockwise from 12); loop_segs 0 = none */
    char name[12];             /* the phrase's name in capitals, "" in RS_EMPTY / RS_NO_PHRASES */
    uint32_t name_rgb;
    char next[12];             /* the next phrase's name, END after the last; its colour */
    uint32_t next_rgb;
    int deck, usb, stems;      /* the title row, in every state */
    int bars_left;             /* incl. the bar now playing */
    int last_bar;              /* bars_left == 1: the number is orange */
    int loop_num, loop_den;    /* loop length num/den beats; loop_num 0 = a manual loop ("LOOP") */
    int beat;                  /* 1..4 lit square; 0 none (paused, no grid) */
    int q, master, on_air, bj_ok, bj_num, bj_den;
    strip_view strip;          /* the track strip on the left (strip_build; ring_build leaves it zeroed) */
} ring_view;

void ring_build(const ring_in *in, ring_view *out);
/* The label colour of a phrase colour (tools/gen_ring_rgb.py); 0xB4B4B4 for a colour phrase_rgb never returns. */
uint32_t ring_label_rgb(uint32_t phrase_rgb);

#endif
