/* SPDX-License-Identifier: GPL-3.0-only
 *
 * label: the pill on a deck's big waveform (design §7, decisions D1-D3, D17): the view mode read from the taps on
 * the view buttons, the rows where a pill may sit, its width, and how it is painted. Pure layout and paint code, no
 * state and no services but the core's text and fill calls. phrase-jump.c owns the labels and the surfaces.
 */
#ifndef PJ_LABEL_H
#define PJ_LABEL_H

#include <stdint.h>

#include "azmod-mod.h"
#include "phrase.h"

enum { LB_NONE, LB_WAITS, LB_DONE, LB_REFUSED, LB_CANCELLED };
enum { LI_NONE, LI_TS_NEXT, LI_TS_PREV, LI_S_FWD, LI_S_BACK, LI_PLAY };
typedef struct {
    int state;          /* LB_* */
    int icon;           /* LI_*: WAITS and DONE only */
    uint32_t chip;      /* phrase colour 0xRRGGBB; PHRASE_BAD_RGB = no chip */
    char words[40];     /* "Drop", "Repeat Intro", "Start with deck 2", "No phrase analysis" */
    char suffix[16];    /* "2 phrases" or "" */
    int count;          /* beats to the action, WAITS only; -1 = none */
} pj_label;

/* 1 = the same state, icon, chip, words, suffix and count */
int label_same(const pj_label *a, const pj_label *b);

/* ---- the view mode (D1, D3) ---- */
enum { LV_NONE, LV_TWO, LV_FOUR };
enum { VB_NONE, VB_2, VB_24, VB_4 };

/* The view button a tap at (x, y) hits (the top bar: x 180..377, y 17..49), VB_NONE elsewhere. */
int vm_button_at(int x, int y);
/* The layout the labels use. deck_count() is 4 in both 2/4 DECK and 4 DECK, so with four decks it is the last tap on
 * a view button that tells them apart. LV_NONE (no label): not the DECK view, a theme other than 0, a deck count
 * that is neither 2 nor 4, and four decks before a tap on 2/4 DECK or 4 DECK. */
int vm_layout(int view, int deck_count, int theme, int last_button);

/* ---- the rows (D2) ---- */
typedef struct { int top, h, px, left_min; } label_row;
/* 1 = this deck has a row in the layout, and *out is it. In LV_TWO a deck has a row only when it is the deck its side
 * shows (side_alt[side] is the LED nibble alt, -1 = not known, which reads as the side's first deck, D12). */
int label_row_of(int lv, int pm_on, int deck, const int side_alt[2], label_row *out);
/* The phrase ring (1.3.0) borrows the two label surfaces (surface index = deck) whose decks have no row in lv: in
 * 2 DECK the decks the sides do not show, lowest first ([0] paints side 1's block). Returns 2, or 0 when lv is not
 * LV_TWO. pm_on does not change which. */
int ring_surface_pick(int lv, int pm_on, const int side_alt[2], int out[2]);

#define LABEL_RIGHT 387 /* 8 px left of the playhead */
/* The pill as it will be drawn: words cut (D17: the suffix goes first, then whole characters of the words, no
 * ellipsis, trailing spaces trimmed; the count is never cut) until it fits between left_min and LABEL_RIGHT.
 * Returns the width W of the result. */
int label_fit(const az_core_v1 *C, const label_row *r, const pj_label *in, pj_label *out);
az_rect label_rect(const label_row *r, int w); /* { LABEL_RIGHT - w, r->top, w, r->h } */
/* Paints a fitted label into its own rect a = label_rect(r, W). No input, no state. */
void label_paint(const az_core_v1 *C, az_draw *d, az_rect a, const label_row *r, const pj_label *l);

/* colours */
#define LB_FILL 0x232323u
#define LB_ORANGE 0xFF7323u
#define LB_GREY 0xB4B4B4u
#define LB_STOP 0xD72828u
#define LB_WHITE 0xFFFFFFu

/* exact texts (design §7, D4) */
#define LBT_FIRST "First phrase"
#define LBT_LAST "Last phrase"
#define LBT_LOOP "In a loop"
#define LBT_NOANALYSIS "No phrase analysis"
#define LBT_NOTRACK "No track"
#define LBT_NOTREADY "Not ready"
#define LBT_OFF "Jumping is off"
#define LBT_MISSED "Jump missed"
#define LBT_SEARCHOFF "SEARCH is off"
#define LBT_NOPLAYING "No playing deck"
#define LBT_NOMASTER "No master deck"
#define LBT_NA "Not available"
#define LBT_STARTMISSED "Start missed"
#define LBT_CANCELLED "Cancelled"
#define LBT_CUEUNKNOWN "Cue not known"
/* 1.1.2: which cause, for the deck the press or the arm is for */
#define LBT_READING "Reading track"
#define LBT_NOTFOUND "Track not found"
#define LBT_NOGRID "No beat grid"
#define LBT_PASTGRID "Past the grid"
#define LBT_NOBAR "No bar line"
/* 1.2.0 (loop-arm): why a playing deck cannot arm a cue in its loop (13 characters at most, they fit 4 DECK) */
#define LBT_QLOOP "Q off in loop"
#define LBT_LOOPGRID "Loop off grid"
#define LBT_SHORTLOOP "Short loop"
#define LBT_WAITLOOP "Wait a loop"
#define LBT_SAMELOOP "Same loop"
#define LBT_CUEARMED "Cue armed" /* loop roll §3.7: a press that would make the loop too short was kept from the deck */
/* 1.1.2: which cause, for the reference deck (the deck a start or an armed cue is timed against); %d = its number */
#define LBT_REF_READING "Deck %d: reading"
#define LBT_REF_NOTFOUND "Deck %d: not found"
#define LBT_REF_NOGRID "Deck %d: no grid"
#define LBT_REF_NOPHRASES "Deck %d: no phrases"
#define LBT_REF_NOTREADY "Deck %d: not ready"
#define LBT_REF_NOBAR "Deck %d: no bar line"

#endif
