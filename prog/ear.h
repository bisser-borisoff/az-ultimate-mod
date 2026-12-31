/* SPDX-License-Identifier: GPL-3.0-only
 * What INFO's wave over BROWSE can listen to (LINK CUE): brrun.c answers, press.c asks when a finger landed there, before the press and before every move */
#ifndef NS_EAR_H
#define NS_EAR_H
#include <stdint.h>
/* the track whose wave is on the screen. n: one more each time it is offered anew, so that what was taken back in between is known; since: from when it is seen (CLOCK_MONOTONIC, ns) */
typedef struct { uint64_t media; uint32_t id, n; int64_t since; } br_ear_t;
/* 1: INFO stands in its place with that wave, over a list with small waves of its own (PREVIEW is on), nothing lies over it, and the reader saw the screen so a moment ago */
__attribute__((weak)) int br_ear(br_ear_t *e);
#endif
