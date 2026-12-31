/* SPDX-License-Identifier: GPL-3.0-only
 * The thread that checks for stock messages on WAVEFORM and every other view under our window (msg_map.h) and tells the mod (shared.h: msg), which takes
 * our window away or, for the header's strip, lets the program cut its top off. A box without anything to press is ours: our card has its words, and the mod is told
 * nothing. EP147's memory is only read */
#ifndef NS_MSGRUN_H
#define NS_MSGRUN_H
#include "../shared.h"
#include "live_cues.h"
typedef struct { ns_shared *S; void (*say)(const char *f, ...); volatile int *quit; int (*asks)(void); /* our press engine works on an EJECT */ } ms_host;
int ms_start(const ms_host *h);
/* our card in the place of a message box that has nothing to press (msg_box.h, msgcard.h): the picture, its dark edge included, at MC_X of the screen */
#define MC_X 637
#define MC_W 643
#define MC_H 172
#define MC_EDGE 6
#define MC_CW 625
#define MC_ROWS_ONE 76   /* rows given to the chip in one frame (192 KB, as INFO's when it is waited for): two frames for any of them */
typedef struct { uint32_t n; int h, deck, touch; uint64_t box; uint32_t px[MC_H][MC_W]; } mc_pic; /* n: a number of its own; deck: whose, 0..3, -1 not known; touch: a touch closes the box */
const mc_pic *ms_card(void);                     /* presence only while the writer runs */
const mc_pic *ms_upload(void);                   /* GL thread only, valid until its next call */
void ms_stock(uint32_t n);                       /* picture n was touched and its box could not be closed for the DJ: from here on the stock screen shows it, so that he can */
void ms_cues(int deck, ns_bank *out, int64_t since_ms);
int ms_quantize(int deck); /* 1 on, 0 off, -1 not known */
int ms_private(int deck);
int ms_key(int deck, int *sync, int *mt_off); /* sounding Camelot code 1..24, 0 unknown */
int ms_detached(int deck, uint32_t gen);
int ms_numeric(void);
const char *ms_banner(void); /* recognised header line, or NULL for native */
int ms_remain(int deck);
void ms_toggle_time(int deck);
void ms_footer(int deck, char out[64], char other[64]); /* selected deck and its other layer */
int ms_error(int deck, char out[64]);            /* the error that stands in this deck's field: 1; else 0 and "". Any thread's */
int ms_card_of(uint64_t box, uint32_t sum, mc_pic *o); /* for BROWSE: the box there as our card. 0: it is the stock screen's; -1 not sure */
/* the same thread looks at the BEAT FX and the pads too (fxrun.h) */
uint64_t fxr_word(const ns_shared *S);          /* the word for the BEAT FX tab now (fx_decode.h), 0: nothing is known for sure, nothing may show. One thread */
uint8_t fxr_pads(int side, uint8_t n[8]);       /* the pads down now, by EP147's memory, and how often each went down */
/* and at the stock overview waveforms and what is listened to there (heardrun.h) */
/* one word for the drawing: bit 63 it is listened to now, bit 62 there is a place, 31 bits the place in ms, 31 the track's length */
#define HS_ON   (1ull << 63)
#define HS_MARK (1ull << 62)
static inline double hs_at(uint64_t w) { return (double)(w >> 31 & 0x7fffffff) / 1000; }
static inline double hs_len(uint64_t w) { return (double)(w & 0x7fffffff) / 1000; }
uint64_t hr_word(int deck);                     /* deck 0..3; 0: nothing is known */
#define HR_PLAYS 1   /* .opt 32768: only a deck that plays */
#define HR_THROUGH 2 /* .opt 65536: way A, the finger itself goes through our window (0.12.0); else we take it and press the stock overview for it (press.c: hear()) */
void hr_opt(int mode);
int hr_mode(void);
#endif
