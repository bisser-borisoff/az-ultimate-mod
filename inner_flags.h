/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef NS_INNER_FLAGS_H
#define NS_INNER_FLAGS_H
/* Build both module and companion with the same option.
 * 0 off, 1 right edge, 2 under the row icon. */
#ifndef BR_STEM_MARKS
#define BR_STEM_MARKS 0
#endif
#if BR_STEM_MARKS < 0 || BR_STEM_MARKS > 2
#error Unsupported BR_STEM_MARKS placement
#endif
#ifndef BR_SHORT
#define BR_SHORT 1
#endif
#ifndef BR_SOURCE
#define BR_SOURCE 1
#endif
/* The same two segments are used for paint and touch. The shared
 * value is zero while disabled, otherwise live | track | search<<1. */
enum { SH_PILOT_LIVE=8, SH_TRACK_X=696, SH_SEARCH_X=977, SH_PILOT_Y=139,
       SH_PILOT_W=242, SH_PILOT_H=58 };
enum { SH_CARD_X=6, SH_CARD_Y=582, SH_CARD_W=631, SH_CARD_H=114,
       SH_BPM_X=341, SH_BPM_Y=611, SH_BPM_W=242, SH_BPM_H=58 };
#define BR_INNER (BR_SHORT || BR_SOURCE)
#endif
