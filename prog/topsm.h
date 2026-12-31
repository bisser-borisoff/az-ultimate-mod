/* SPDX-License-Identifier: GPL-3.0-only
 * What a finger on our strip becomes, step by step. Plain data, no clock of its own, for the tests. One tap at a time: the last one that came waits for the press engine, at most TOP_WAIT;
 * while the stock INFO panel is open under our picture the stock header has other buttons, so INFO is closed first. A tap is done once or not at all, never twice */
#ifndef NS_TOPSM_H
#define NS_TOPSM_H
#include <stdint.h>
#include "top.h"
#define TOP_WAIT 1500 /* ms */
#define TOP_SHUTS 1200
enum { TA_NOTHING, TA_SHUT, TA_PRESS };
typedef struct {
    int want;        /* TK_*, not given to the engine yet */
    int64_t since;
    int shut;        /* INFO's X was asked for, for this tap */
    int asked;       /* TK_*, at the engine */
    uint32_t n;      /* its request */
} top_sm;
static inline void top_sm_clear(top_sm *s) { *s = (top_sm){ TK_NONE, 0, 0, TK_NONE, 0 }; }
static inline void top_sm_tap(top_sm *s, int k, int64_t now) { if (k == TK_NONE) return; s->want = k, s->since = now, s->shut = 0; }
/* info: the stock INFO is open; busy: the engine has something to do; n: its last request, over: that one is over. What to do now, with *k; the engine's number comes back through top_sm_asked() */
static inline int top_sm_step(top_sm *s, int64_t now, int info, int busy, uint32_t n, int over, int *k)
{
    if (s->asked != TK_NONE && (n != s->n || over)) s->asked = TK_NONE;
    if (s->want == TK_NONE) return TA_NOTHING;
    if (now - s->since > TOP_WAIT) { s->want = TK_NONE; return TA_NOTHING; }
    if (busy || s->asked != TK_NONE) return TA_NOTHING;
    if (info) {
        if (s->shut) return TA_NOTHING; /* once: it did not close, so nothing is pressed */
        s->shut = 1;
        return TA_SHUT;
    }
    *k = s->want, s->want = TK_NONE;
    return TA_PRESS;
}
static inline void top_sm_asked(top_sm *s, int k, uint32_t n) { if (n) s->asked = k, s->n = n; }
static inline int top_sm_shows(const top_sm *s) { return s->want != TK_NONE ? s->want : s->asked; } /* which place is seen pressed */

/* Which picture of ours is to be seen, 0 none. main: our WAVEFORM is up; browse: our BROWSE is; msg: a message of the stock program, or a warning in its strip: all of the stock header
 * shows then. good[m]: how long ago (ms) the header of picture m was read whole, -1 never or something in it is not known */
#define TOP_OLD 400   /* a load, or a view on its way: what was read last holds so long */
#define TOP_GAP 50    /* from one of our screens to the other there may be a moment when neither says that it shows. Longer: they are gone. none: how long it is so, ms */
static inline int top_sees(int lies, int msg, int main_, int browse, int none, int is, const int64_t good[3])
{
    if (!lies || msg) return 0;
    const int want = browse ? TP_BROWSE : main_ ? TP_WAVE : 0;
    if (!want) return is && none <= TOP_GAP && good[is] >= 0 && good[is] <= TOP_OLD ? is : 0;
    if (good[want] >= 0 && good[want] <= TOP_OLD) return want;
    /* BROWSE is there and its header not read yet: the picture that was, no longer than that one is good for */
    return is && is != want && good[is] >= 0 && good[is] <= TOP_OLD ? is : 0;
}
#endif
