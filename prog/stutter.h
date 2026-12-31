/* SPDX-License-Identifier: GPL-3.0-only
 * The detector observes completed pictures. Only a remedy can change the
 * next turn. Keep it separate from 0.20.2's scheduling arithmetic. */
#ifndef NS_STUTTER_H
#define NS_STUTTER_H
#include "pace.h"

enum { PC_OK, PC_DRAIN, PC_REMAP };
#define PC_RUN_NS 250000000LL
#define PC_COOLDOWN_NS 5000000000LL
typedef struct {
    int run;
    int64_t first, draw, cpu, peak;
    int64_t rest, until, probe, relapse, remap[2], dropped;
} pc_watch;

/* Only after a fresh stamp. Count elapsed motion from the discarded
 * picture, without learning a period across the reset. That picture
 * also cost a panel turn, but the wave already advanced for it. */
static inline int pc_resume_frames(pc_watch *w, ns_pace *p, int64_t vt)
{
    p->lastv = w->dropped;
    p->lasttold = 0;
    w->dropped = 0;
    const int frames = pc_frames(p, vt);
    p->slow++, p->skipped++;
    return frames;
}

/* A real hide or a load ends the incident. Neither buys another reset. */
static inline void pc_break(pc_watch *w)
{
    w->run = 0;
    w->probe = w->relapse = 0;
}

/* Wall from swap return to before send, CPU on this thread alone.
 * A triple inside the first second arms a remap only while triples keep
 * coming. Require a live triple when the cooldown actually expires. */
static inline int pc_stuck(pc_watch *w, const ns_pace *p, int64_t end,
                           int64_t sw, int64_t draw, int64_t cpu, int busy)
{
    if (busy) { pc_break(w); return PC_OK; }
    if (cpu < 0 || cpu > 4500000 || draw < 7000000 || draw - cpu < 5000000) {
        w->run = 0;
        return PC_OK;
    }
    if (!w->run || end - w->first > PC_RUN_NS) {
        w->run = 0;
        w->first = sw;
        w->draw = w->cpu = w->peak = 0;
    }
    w->draw += draw, w->cpu += cpu;
    if (draw > w->peak) w->peak = draw;
    if (++w->run < 3) return PC_OK;
    w->run = 0;
    if (w->probe && (end <= w->probe || (w->relapse && end - w->relapse <= PC_RUN_NS)))
        w->relapse = end;
    if (end < w->until) return PC_OK;

    const int reset = w->relapse == end && (!w->remap[0] || end - w->remap[0] >= 60000000000LL);
    if (reset) w->remap[0] = w->remap[1], w->remap[1] = end;
    w->until = end + PC_COOLDOWN_NS;
    w->probe = reset ? 0 : end + 1000000000LL;
    w->relapse = 0;

    /* xwd coincided with a 52 ms draw. One empty turn alone can give
     * much less. Count time already spent drawing, then take a fresh
     * blank. On remap we drop this picture and redraw on that blank. */
    w->rest = end + pc_period(p);
    const int64_t target = sw + 52000000 - (p->late ? HAND_NS : 0);
    if (!reset && target > w->rest) w->rest = target;
    return reset ? PC_REMAP : PC_DRAIN;
}
#endif
