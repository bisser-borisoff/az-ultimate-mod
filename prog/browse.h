/* SPDX-License-Identifier: GPL-3.0-only
 * The Browse screen in design A, drawn by the processor into one picture. Only the parts that changed are drawn again. No X, no
 * threads, no files: what it shows comes in as plain data. */
#ifndef NS_BROWSE_H
#define NS_BROWSE_H
#include <stdint.h>
#include "brmodel.h"
#include "brkeys.h"
#include "keycode.h"
#include "brwin.h"
#include "cards.h"
#include "info.h"
#define BR_W 1280
#define BR_Y 70    /* the window's place: the stock header stays above it */
#define BR_H 730
/* what a row needs besides its text */
typedef struct {
    uint8_t color;                   /* rekordbox's color of the track, 1..8; 0 none or not known */
    uint32_t wave_n, art_n;          /* a number of its own for each picture; 0 there is none */
    const uint8_t (*wave)[3];        /* BR_WAVE columns: how high low, mid and high reach, 0..255 */
    const uint32_t *art;             /* BR_ART x BR_ART */
    const nt_raster *rgb;            /* EP147 bitmap, when in colour */
} br_look;
/* the finger preview's wave, from the track's analysis */
#define BR_BIG 1020
typedef struct {
    uint32_t n;                      /* a number of its own; 0: nothing here */
    uint32_t id;                     /* the track */
    uint8_t h[BR_BIG][3];            /* heights, 0..255 */
    int nph; cd_phrase ph[TRACK_MAX_PHRASES];
    int nnotch; short notch[64];
    struct { uint8_t on, loop; uint32_t rgb; float x; } hot[8];
    int nmem; struct { float x; uint32_t rgb; } mem[32];
    nt_preview color[NT_PWV4]; int rgb, only_rgb;
} br_big;
void br_big_make(const ns_track *t, br_big *o); /* sets all but n and id */
/* a deck at the bottom */
typedef struct {
    int deck, loaded, master, remain, sync, detached;
    double pos_s, bpm;
    char title[128];
    uint32_t n;                      /* the track's own number: up with each new cd_track */
    int hundredths;                  /* same as cd_in, in the padding before t */
    const cd_track *t;               /* its map; NULL not here yet */
    int wave_rgb;
    float rate;
    int mt_off;
    stem_map stems;
} br_deck;
/* One UI sample for the switch and both strips. Keep the same rounding
 * and small dead band as the cards, with history local to this painter. */
static inline void br_precision(br_model *m,br_deck d[2],cd_readout history[4],int two)
{
#if BR_SHORT
    if (m->view==BV_SHORT) m->shortcut.two=(uint8_t)two;
#else
    (void)m;
#endif
    for (int i=0;i<2;i++) {
        cd_in in={.loaded=d[i].loaded,.bpm=d[i].bpm};
        cd_precision(&in,&history[d[i].deck],d[i].n,two);
        d[i].hundredths=in.hundredths;
    }
}
/* the big letter while the knob jumps: the stock screen's own picture of it, colors multiplied by alpha (0xAARRGGBB). n: a number of its own, 0 none; x, y on the screen */
typedef struct { uint32_t n; int x, y; uint32_t px[BR_POP * BR_POP]; } br_pop;
typedef struct { short x, y, w, h; } br_rect; /* in the picture */
/* our card of a stock message (msgcard.h), w x h at x, y of the picture, a part of it may lie outside; n: a number of its own, 0 none. It lies over everything, and within BR_CARD_X.. and ..BR_CARD_Y1 */
typedef struct { uint32_t n; int x, y, w, h; const uint32_t *px; } br_card;
#define BR_CARD_X 637
#define BR_CARD_Y1 176
#define BR_PARTS 56
/* INFO over the full-width list (design N-1): its picture (info.h: IB_W x IB_H), laid over the list's right end; it comes from the right and goes there. While it is there the list has
 * other columns: the small wave, BPM, Key, then the names, for what stands right of BR_IBX is hidden */
#define BR_IBX 720 /* its place on the screen */
#define BR_IBY 71
#define BR_IBOUT (BR_W - BR_IBX) /* so far right of it nothing of it is seen */
typedef struct {
    int on;                          /* 0: no panel, the list as ever */
    int dx, still;                   /* how far right of its place; it is in its place, and stays: the list is drawn up to it, no further */
    const uint32_t *px; uint32_t n;  /* n: up with each change of the picture */
    short x0, y0, x1, y1;            /* what is new in it since the n before (in the panel) */
    int head;                        /* LINK CUE on this very track: the place in its wave, 0..IB_W, -1 none */
} br_ib;
typedef struct {
    uint32_t px[BR_H][BR_W], bg[BR_H][BR_W];
    uint64_t bg_is, was[BR_PARTS];
    uint8_t filled[BR_PARTS];         /* download pixels, separate from the rest of each row */
    br_card card; uint32_t card_was; /* set by the user before each br_paint(); what is drawn */
    const br_pop *pop;               /* over everything; NULL none. The user sets it before each br_paint() */
    int64_t now;                     /* ms, set by the user as well: the chosen name rolls when it has no room, three times round. 0: it does not */
    br_ib ib, ib_was; uint32_t ib_card, ib_pop; /* set by the user before each br_paint(); as it lies there */
    uint32_t under[IB_H + 2][BR_W - BR_IBX + 20]; /* the list under it, and 20 px beside it for its shadow */
    char other_error[2][64]; /* decks on the other layer of a four-player footer */
    char who[4][128];                /* set by the user: the names of the decks' tracks (Select Deck To Load) */
#if BR_SOURCE
    br_marks marks;
#endif
    mt_screen tags; /* MY TAG only: scroll, master and presses in flight */
    int held;                        /* set by the user: the button (BT_*) that a finger is on, or that is being pressed; 0 none */
    struct { uint8_t up, page, off; uint32_t down; uint64_t at[2]; } keys; /* SEARCH's keyboard as it is drawn; at: the decks in its corners */
    uint64_t win_is; br_rect win_at; /* a small window (brwin.h): what is drawn of it, and where */
    uint64_t roll_is, roll_row; int64_t roll_t0; /* which name, its row as it was drawn, since when */
} br_screen;
/* Draws what differs from what the picture shows; the changed places in out, at least BR_PARTS of them. Returns how many.
 * look[k]: for m->l[k]'s rows. big: NULL or the finger preview's */
#if BR_SOURCE
int br_source_letters(const br_source *p);
#endif
int br_mt_letters(const br_mytag *p); /* fail closed before painting, even for an off-screen name */
int br_list_letters(const br_model *m); /* visible rows, both panes, after filling columns */
int br_paint(br_screen *s, const br_model *m, const br_look look[2][BR_ROWS], const br_deck deck[2], const br_big *big, br_rect *out);
/* where the heading that sorts by title lies on the screen while INFO is there: ours, as far as the stock one of the same meaning lies under it. *x1 <= *x0: nowhere */
void br_ib_heading(const br_model *m, int *x0, int *x1);
/* the keys that go with key k (1..24: 1A 1B 2A ..): 0 not, 1 the same, 2 it goes with it */
int br_key_goes(int k, int with);
#endif
