/* SPDX-License-Identifier: GPL-3.0-only
 * The BEAT FX panel and GRID ADJUST at work. The looks are msgrun.c's (sg_turn: with its own, 60 a second); a thread here draws the panel's picture and the sheet's window and asks the press
 * engine; the drawing thread only takes a picture that is ready and slides it. Closed, all of it costs the drawing thread nothing but one word to read */
#ifndef NS_STAGERUN_H
#define NS_STAGERUN_H
#include <stdint.h>
#include "../shared.h"
#include "stage.h"
typedef struct { ns_shared *S; void (*say)(const char *f, ...); volatile int *quit; unsigned long window; void (*shape)(void *, unsigned long, int, int, int, void *, int, int, int); } sg_host; /* window: ours; the sheet is a child of it. shape: XShapeCombineRectangles */
int sg_start(const sg_host *h); /* 0: the thread runs */
/* Read on the first tap on the closed panel. */
int sg_present(sg_now *n, int *ch);
/* msgrun.c: at the start of the look, in ns. NULL: still closed. ch: FXD_CH_* */
void sg_seen(const sg_now *n, int64_t at, int ch);
int sg_get(sg_now *o);      /* any thread: 1 it is known, and not old */
/* the drawing thread's, each picture: how far deck's grid is moved now, ms: 1 it is known, before the deck writes it into the file too. sg_lines: the deck that GRID ADJUST of ours is about, -1 none */
int sg_moved(int deck, uint32_t track, int *ms);
int sg_lines(void);
/* the stock GRID ADJUST is on the screen, and we can show it: no reason for the stock screen (msgrun.c) */
int sg_grid_ours(void);
/* the drawing thread's. 0 closed, else the ticket required before opening */
int sg_want(void);
/* a picture that waits: the rows y0 up to y1 of px are new for the texture tex (0, 1), made for the layout four; NULL none. sg_done: it is on the chip, that texture shows from now on */
typedef struct { const uint32_t (*px)[SG_PW]; int tex, four, y0, y1, ticket; unsigned buttons; } sg_job;
const sg_job *sg_take(void);
void sg_done(void);
void sg_moves(int on);      /* the panel moves: no new picture is begun */
void sg_wake(void);        /* our screen is back: nothing else may have changed that would tell */
int sg_touch(ns_contact c, int there); /* a finger landed: 1 it is the panel's, the tab's or the sheet's. there: our panel is on the screen */
#endif
