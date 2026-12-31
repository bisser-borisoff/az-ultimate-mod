/* SPDX-License-Identifier: GPL-3.0-only
 * The INFO panel (design I-1b-2, on 4 DECK I-5-2): a card over the right half, drawn by the processor into one picture that the chip then shows and
 * moves. Plain data in, no X, no GL, no threads, no files. Where a finger does what is told here too. */
#ifndef NS_INFO_H
#define NS_INFO_H
#include <stdint.h>
#include "wave_color.h"
#include "../shared.h"
#include "pdb.h"
#define IN_X 637             /* the picture on the screen: the card (from 643) and the dark edge that parts it from the waves */
#define IN_Y 50
#define IN_W 643             /* to the screen's right edge: moved this far it is out of sight */
#define IN_H 374
#define IN_H4 354            /* on 4 DECK its rows end where deck 4's lane begins */
#define IN_COVER 240         /* a cover is kept with at most so many pixels a side */
enum { IN_SAY_NOTHING, IN_SAY_SAVING, IN_SAY_NOT_SAVED, IN_SAY_DRY };
typedef struct {
    int deck, four;          /* whose tab is lit, 0..3 */
    int on;                  /* bit k: deck k + 1 holds a track */
    int have;                /* this one does: the rest is about it. A field that is not known is empty or 0, and takes no room */
    pdb_info t;              /* from the stick's library; of a track that is in none only what the deck itself says */
    char key[12];            /* "4A" */
    int usb;                 /* the port; 0 not known */
    int stars;               /* as the deck has them, 0..5; -1 not known */
    int can;                 /* they can be changed: only then they stand in a frame and take a finger */
    int pick;                /* marked by the DJ, not saved: 0..5; -1 none */
    int say;                 /* IN_SAY_*: in the place of the buttons */
    uint32_t cover_n;        /* the cover's own number, 0 none */
} in_model;
/* px: IN_W x IN_H of 0x00RRGGBB. cover: cw x ch, or NULL */
void in_paint(uint32_t *px, const in_model *m, const uint32_t *cover, int cw, int ch);
enum { IN_HIT_NONE, IN_HIT_TAB /* n: the deck */, IN_HIT_STAR /* n: 1..5 */, IN_HIT_SAVE, IN_HIT_X };
/* x, y on the screen, the panel in its place. Every point of the panel that is nothing is IN_HIT_NONE: it goes nowhere */
int in_tap(const in_model *m, int x, int y, int *n);
static inline int in_over(int four, int x, int y) { return x >= IN_X && y >= IN_Y && y < IN_Y + (four ? IN_H4 : IN_H); }
/* what stands over two places of the stock header while its INFO is open: nothing over EDIT RATING (the first IN_HEAD_W0 columns), and the round X over the
 * stock X, from column IN_HEAD_X1 on. Between them the stock header shows. IN_HEAD_W x IN_HEAD_H at IN_HEAD_X, 0 of the screen (shared.h) */
void in_head(uint32_t *px);
/* ---- INFO over BROWSE (browse.h lays it on the list): the chosen track, from what the deck program itself has of it (brmodel.h, br_info) ---- */
#define IB_W 548
#define IB_H 630
#define IB_COVER 160
typedef struct {
    int have;                /* the deck program's record of the track is there. Without it only what stands in its row is known: title, bpm, key */
    char title[168], artist[256], album[192], genre[96], comment[768], color_name[64], added[12], key[12];
    uint32_t bpm, rate;      /* x 100; kbit/s */
    int len_s, year, color, stars /* -1 not known */, usb, match /* the key goes with the master */;
    int page;                /* which two rows of a comment that has more; -1 at rest, its end cut */
    int wave_rgb;
    uint32_t cover_n, wave_n; int cover_waits, no_wave; /* the pictures' own numbers, 0 none; it is known that a cover is coming, that there is no wave */
} ib_model;
typedef struct { /* the whole track. Places: 0..1 of its length */
    int cols; const uint8_t (*h)[3];  /* how high low, mid and high reach, 0..255 */
    int nph; struct { float x0, x1; uint32_t rgb; char name[12]; } ph[64];
    int nmem; struct { float x; uint32_t rgb; } mem[32];
    struct { uint8_t on, loop; uint32_t rgb; float x; } hot[8];
    const nt_preview *rgb;
    const nt_raster *row;
} ib_wave;
void ib_paint(uint32_t *px, const ib_model *m, const uint32_t *cover, int cw, int ch, const ib_wave *g); /* IB_W x IB_H; g NULL: none */
int ib_pages(const ib_model *m); /* two rows of the comment a page */
float ib_corner(int x, int y);
void ib_x(uint32_t *px); /* the round X over the stock "i", which is blue while INFO is open and closes it: IB_XW x IB_XH at IB_XX, 0 of the screen (shared.h) */
/* a letter of this panel for others who draw (msgcard.h): 21 px high, small: 17. Its coverage, w x h bytes; dx, dy from the pen on the letters' line; adv to the next. 0: there is none */
typedef struct { const uint8_t *b; int w, h; float dx, dy, adv; } in_sign;
int in_letter(int small, unsigned cp, in_sign *o);
/* the stars that a tap on star n marks: n; none when only the first one shines and it is touched again */
static inline int in_mark(const in_model *m, int n) { const int is = m->pick >= 0 ? m->pick : m->stars; return n == 1 && is == 1 ? 0 : n; }
#endif
