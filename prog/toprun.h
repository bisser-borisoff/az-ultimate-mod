/* SPDX-License-Identifier: GPL-3.0-only
 * The strip over the stock header while it runs (top.h): a thread with its own window and its own way to the X server. It reads the stock header (top_map.h, read only) 60 times a
 * second, draws when something changed and only then, and gives a finger's wish to the press engine. Off until the mod puts the window up (shared.h: top_up) */
#ifndef NS_TOPRUN_H
#define NS_TOPRUN_H
#include "../shared.h"
typedef struct {
    ns_shared *S;
    void (*say)(const char *fmt, ...);
    volatile int *quit;
    unsigned long head;     /* the small window over the stock INFO header: while the strip shows, only its X does */
    int (*browse)(void);    /* our BROWSE is what is seen */
    const char *(*banner)(void); /* only the two known header notices */
} tp_host;
extern struct tp_pair tp_strip;
int tp_start(const tp_host *h); /* 0 = the thread runs */
void tp_finger(int x, int y, int64_t at);   /* a tap on WAVEFORM's strip, from the drawing thread; does not wait */
#endif
