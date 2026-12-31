/* SPDX-License-Identifier: GPL-3.0-only
 * How round a corner is: one scale for all that is ours, built on the BPM box in the decks' cards (b.sr, 2026-12-27: nothing may look like a pill). Each step is
 * about 0.63 of the one before. Round for a reason, and not in it: the phrase ring, eject and X (signs alone), colour dots, the filter's switches and slider. */
#ifndef NS_ROUND_H
#define NS_ROUND_H
#include "fine.h"
#define RND_CARD FINE(22, 14) /* 150 px high and more: the cards, INFO, the lists, 2 DECK's lanes */
#define RND_BOX  FINE(14, 10) /* 60 to 150: the BPM box; 4 DECK's cards and lanes; a deck's strip in BROWSE; INFO's tabs */
#define RND_KEY  FINE(9, 6) /* 24 to 60: all that is touched or read as one thing: the BEAT FX tab, the nudge sign, the handles, pads, keys, rows */
#define RND_TAG  FINE(5, 4) /* less than 24, and what lies in a 9: MASTER, ON AIR, cue letters, the tab's value */
#define RND_BAR  FINE(2, 1) /* thin strips */
#endif
