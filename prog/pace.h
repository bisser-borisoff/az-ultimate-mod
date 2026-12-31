/* SPDX-License-Identifier: GPL-3.0-only
 * Which of the panel's frames a picture is for, worked out from its clock's stamps and from the time at hand. Plain arithmetic, so that the
 * tests run it with a clock of their own (tests/flysim.c). While nothing is late each step gives what the panel says. */
#ifndef NS_PACE_H
#define NS_PACE_H
#include <stdint.h>
#include <stdlib.h>
#define FRAME_NS 16880000LL /* the panel: 59.24 Hz */
#define LATE_NS 6000000LL   /* a picture begun or finished so late is still shown at the panel's next turn */
/* When a picture is handed to the X server, after the panel's stamp. X turns what it has and gives it to the panel right at the stamp (done 2 ms after it in the middle, 5.2 at the
 * latest). Handed over in that very moment ours sometimes came first: then a picture was never seen, and 50 ms later another was seen twice, 25 times a minute on b.sr's deck
 * (2026-12-27, perf on X's ioctls beside our flight recorder). In the quiet middle of the frame there is one order only, and it is the usual one: the picture is seen in the same turn as before */
#define HAND_NS 6000000LL
#define HAND_LATE_NS 11000000LL /* LATE_NS with it: X has to have it some ms before the panel's next stamp */
typedef struct {
    double period;       /* the panel's frame, s, measured */
    int64_t lastv;       /* the last picture's frame, 0: none yet */
    int told, lasttold;  /* the time is the panel's own stamp */
    int caught;          /* pictures begun a little late, without waiting */
    int skipped, slow;   /* the panel's frames without a new picture: so far; before this one */
    int64_t late;        /* so late a picture may be begun or finished and still be shown at the panel's next turn; 0: LATE_NS */
} ns_pace;
static inline int64_t pc_period(const ns_pace *p) { return (int64_t)(p->period * 1e9); }
/* the loop comes round: a frame that began a moment ago is taken at once (its time), else 0: wait for the next. After a stall of more than a
 * frame too: there one more was lost by waiting */
static inline int64_t pc_late(ns_pace *p, int64_t was)
{
    p->told = p->slow = 0;
    if (!p->lastv) return 0;
    const int64_t per = pc_period(p);
    int64_t nv = p->lastv + per;
    if (was >= nv + per) nv += (was - nv) / per * per;
    if (was <= nv || was >= nv + (p->late ? p->late : LATE_NS)) return 0;
    p->caught++;
    return nv;
}
/* the wait is over: vt what the clock said, asked: when it was asked, t: now. The answer is the frame's time.
 * A stamp from before the question, or from later than now, is none: the frame is counted on from the last one. */
static inline int64_t pc_stamp(ns_pace *p, int64_t vt, int64_t asked, int64_t t, int clock)
{
    p->told = clock;
    if (vt >= asked - 2000000 && vt <= t) return vt;
    p->told = 0;
    if (!clock || !p->lastv) return t;
    const int64_t per = pc_period(p), n = (t - p->lastv + 2000000) / per;
    const int64_t v = p->lastv + (n > 0 ? n : 1) * per;
    return n > 60 || v > t ? t : v;
}
/* how many of the panel's frames since the last picture; the period is learned here */
static inline int pc_frames(ns_pace *p, int64_t vt)
{
    int frames = p->lastv ? (int)((vt - p->lastv + FRAME_NS / 2) / FRAME_NS) : 1;
    if (vt > p->lastv && p->lastv) {
        const int64_t e = vt - p->lastv, fr = (e + FRAME_NS / 2) / FRAME_NS;
        /* only from two stamps, and only a likely one: a single wrong one bent the period, and the waves crept off by a pixel now and then */
        if (p->told && p->lasttold && fr >= 1 && fr < 4 && llabs(e - fr * FRAME_NS) < 40000 * fr) p->period += ((double)e * 1e-9 / (double)fr - p->period) * 0.002;
        if (fr > 1) p->slow = (int)fr - 1, p->skipped += p->slow;
    }
    if (frames < 1 || frames > 60) frames = 1;
    p->lastv = vt, p->lasttold = p->told;
    return frames;
}
/* the picture is about to be worked out: did the steps before it (the swap, a new track) take so long that it can no longer be shown in the panel's
 * turn it was begun for? Then it is made for the later one it will be seen in. The answer is by how many frames; vt goes with them. */
#define DRAW_NS 4000000LL /* what the rest of a picture takes: with less than LATE_NS after the turn it is still in time */
static inline int pc_more(ns_pace *p, int64_t *vt, int64_t now)
{
    const int64_t per = pc_period(p), n = (now - *vt - ((p->late ? p->late : LATE_NS) - DRAW_NS)) / per;
    if (n < 1 || n > 600) return 0;
    *vt += n * per, p->lastv = *vt, p->told = p->lasttold = 0, p->slow += (int)n, p->skipped += (int)n;
    return (int)n;
}
#endif
