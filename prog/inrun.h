/* SPDX-License-Identifier: GPL-3.0-only
 * The INFO panel while it runs: a thread that reads the stock INFO panel (read only, info_map.h), the decks' tracks and their covers, answers the
 * fingers and paints. A picture for each deck is made as soon as its content changes, long before anybody opens INFO, and handed over as a job; the
 * drawing thread gives it to the chip and moves it. While the panel moves nothing is handed over. */
#ifndef NS_INRUN_H
#define NS_INRUN_H
#include "../shared.h"
#include "info.h"
typedef struct {
    int loaded, done;        /* done: the sticks have been looked through for it */
    uint32_t n;              /* up with each change of all this */
    char title[128], artist[128]; /* as the deck program says them */
    double len_s, bpm;       /* the same; below 0, 0: not known */
    pdb_info t;              /* t.have: it is in a stick's library */
    char root[300];          /* that stick */
    char key[12];
    int usb;
} in_deck;
typedef struct {
    ns_shared *S;
    void (*say)(const char *fmt, ...);
    void (*deck)(int k, in_deck *o); /* what deck k holds */
    volatile int *quit;
} in_host;
int in_start(const in_host *h);      /* 0 = the thread runs */
void in_opt(int off, int rate_off, int rate_dry); /* off: the window goes while INFO is open, as before. rate_off: the stars only show */

/* ---- for the drawing thread; none of it waits ---- */
typedef struct {
    int deck, four;
    unsigned version;
#ifdef NS_FILM
    unsigned film_id;
#endif
    int x0, y0, x1, y1;      /* what of it changed since the last one of this deck and layout; all of it when that was never handed over */
    uint32_t px[IN_H][IN_W];
} in_job;
const in_job *in_take(void);         /* a picture for the chip, or NULL; it stays until in_done() */
void in_done(void);
int in_wants(int four, int *deck);   /* 1: the panel is to be there, on this deck's picture */
int in_owes(int deck);               /* a newer picture of this deck is still on its way */
void in_moves(int on);               /* the panel moves: hand nothing over */
void in_ready(int on);               /* the chip can show pictures; without it the panel is never offered */
void in_fail(void);                  /* it could not be shown in time: the stock one has to, this once */
void in_finger(int x, int y, int64_t at);        /* a tap on the panel in its place */
void in_shut(void);                  /* the DJ turned to something else of ours: the stock panel is to be closed */
#endif
