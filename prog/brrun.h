/* SPDX-License-Identifier: GPL-3.0-only
 * The Browse screen while it runs: a window of its own and three threads. The reader (normal priority) looks at the deck program's
 * list, read only; the painter draws what changed; the library thread reads the stick (colors, a track's analysis). The mod shows
 * the window only while br_beat moves (shared.h). */
#ifndef NS_BRRUN_H
#define NS_BRRUN_H
#include "../shared.h"
#include "browse.h"
#include <stddef.h>
typedef struct {
    ns_shared *S;
    const char *media;                             /* where the sticks are mounted */
    void (*say)(const char *fmt, ...);
    void (*deck)(int side, br_deck *d, cd_track *t); /* the deck a side shows; t: where to put its map when d->n is not the one asked with */
    void (*track)(int deck, char *name, size_t n);   /* the name of the track on deck 0..3 */
    volatile int *quit;
    unsigned long wave;                            /* our WAVEFORM's window: nothing of it shows while this one does */
    struct tp_pair *strip;                         /* optional, shared only inside nextscreen */
} br_host;
void br_grid_changed(void); /* a saved grid may have moved under a cached preview */
const uint32_t *br_deck_mark(int service); /* file reader only, outside g_mu */
int br_start(const br_host *h);                    /* 0 = the threads run */
extern int br_shows;                               /* this window shows (main.c's hole()) */
extern unsigned br_wave_cut;                       /* invalidate even a cut between two WAVEFORM ticks */
int br_take(void);                                 /* 1: this window waits to go with our WAVEFORM's next picture: main.c's gl_swap() takes it away, and says br_given() */
void br_given(void);
extern unsigned long br_window;
int br_x_error(void *display);                     /* an X error: 1 = it was only a question, and is answered */
#endif
