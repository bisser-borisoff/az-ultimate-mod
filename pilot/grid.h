/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef PILOT_GRID_H
#define PILOT_GRID_H
#include "phrase.h"
#include <limits.h>
#include <math.h>
#define PILOT_GRID_LIMIT 8000
/* The shared file decoder produces unsigned times. A moved downbeat
 * may lie before zero. Keep the 32-bit storage, interpret those times
 * signed everywhere in Pilot, and leave the screen's raw grid alone. */
static inline int grid_move(uint32_t *ms, int n, int from, int to)
{
    if (n < 2 || to < -PILOT_GRID_LIMIT || to > PILOT_GRID_LIMIT ||
        from < -PILOT_GRID_LIMIT || from > PILOT_GRID_LIMIT ||
        (int64_t)(int32_t)ms[0] - from + to < INT32_MIN ||
        (int64_t)(int32_t)ms[n-1] - from + to > INT32_MAX) return 0;
    for (int i = 0; i < n; i++) ms[i] += (uint32_t)(to - from);
    return 1;
}
static inline double grid_pos(const uint32_t *ms, int n, double t)
{
    if (!isfinite(t)) return NAN;
    if (n < 2 || ms[0] <= INT32_MAX) return beat_pos(ms, n, t);
    int lo = 0, hi = n-1;
    while (hi-lo > 1) {
        int mid = lo + (hi-lo)/2;
        if ((int32_t)ms[mid] <= t) lo = mid;
        else hi = mid;
    }
    const double a = (int32_t)ms[lo], b = (int32_t)ms[hi];
    return b > a ? lo + 1 + (t-a)/(b-a) : NAN;
}
#endif
