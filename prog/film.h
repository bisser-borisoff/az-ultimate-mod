/* SPDX-License-Identifier: GPL-3.0-only
 * Optional taps. No storage, calls or runtime switch in a normal build. */
#ifndef NS_FILM_H
#define NS_FILM_H
#ifndef NS_FILM
#define FILM(...)
#else
#include "browse.h"
#include "stage.h"
#include "top.h"
#include "msgrun.h"
#include "fine.h"
#include "../film_input.h"
#define FILM(...) do { if (film_on) { __VA_ARGS__; } } while (0)
extern int film_on;
void film_start(int64_t epoch);
void film_stop(void);

/* NSF2 is local to this drawing revision, little endian, LP64. All pointers
 * are cleared. The sender follows these independent single-writer logs up
 * to the exact publication counts sampled by the swap thread. */
enum { FL_TRACK, FL_INFO, FL_FX, FL_MSG, FL_BMSG, FL_TOP, FL_CARDS, FL_LIST, FL_HANDS, FL_FRAME, FL_CHANNELS };
enum { FT_TRACK=1, FT_INFO, FT_FX, FT_SHEET, FT_MSG, FT_BMSG, FT_TOP, FT_REC,
       FT_MAP, FT_CARD, FT_IB, FT_ROW, FT_BIG, FT_POP, FT_LIST, FT_SOURCE, FT_STREAM, FT_HAND, FT_FRAME, FT_LOSS, FT_END };
typedef struct {
    int64_t stamp, period;
    uint64_t through[FL_FRAME];
    uint32_t gen[4], info, msg, modes, tone, opt, soft, soft3;
    uint32_t series[4];
    int prefix[4];
    int rows[4], decks, look, screen, header, warning, sheet, dx, fx, fdx, mx, my;
    int reveal[4];  /* shelf cell + 1 in each visible slot */
    char beat[16];
    unsigned char tail[sizeof(scene)-offsetof(scene,shown)];
} film_frame;
enum { FS_STOCK, FILM_WAVE, FS_LIST };
typedef struct { int deck, n, bands, rgb, blue; uint32_t gen, series; int first; } film_track;
typedef struct { in_model m; unsigned id; int w,h; } film_info;
typedef struct { int ticket; sg_model m; } film_fx;
typedef struct { int n, error, deck; uint32_t id; char lines[8][208]; } film_msg;
typedef struct { int64_t stamp; int on; } film_rec;
typedef struct { int deck; cd_track map; } film_map;
enum { FC_LARGE, FC_SMALL, FC_PADS, FC_CELL };
typedef struct { cd_in in; int form, slot, most, details, reset, hold; } film_card;
typedef struct { ib_model m; ib_wave g; int heights, rgb, row, cover; } film_ib;
typedef struct { int pane, i, rgb, wave, art; } film_row;
typedef struct {
    br_model model;
    mt_screen tags;
    br_deck deck[2];
    int maps[2], held, pop, big;
    br_card card;
    br_ib ib;
    int64_t now;
    char who[4][128];
    struct { uint32_t wave,art,color; } look[2][BR_ROWS];
} film_list;
void film_hand_batch(const void *p, size_t n);
void film_listen(hi_page *p);
void film_quiet(void);
void film_picture(film_frame *f, const scene *s);
void film_columns(int deck, unsigned gen, ns_track *t);
void film_panel(unsigned id, const in_model *m, const uint32_t *cover, int w, int h);
void film_effect(int ticket, const sg_model *m);
void film_sheet(const sg_sheet *m);
void film_message(int browse, unsigned id, int n, const char lines[][208], int error, int deck);
void film_top(const tp_model *m);
void film_recording(int64_t stamp, int on);
void film_step(int form, int slot, const cd_in *in, const cd_track *t, int most, int reset);
void film_hold(int hold);
void film_cards_done(void);
void film_list_info(const ib_model *m, const ib_wave *g, const uint32_t *cover);
void film_browse(const br_screen *p, const br_model *m, const br_look look[2][BR_ROWS], const br_deck deck[2], const br_big *big, const br_rect *damage, int n);
#endif
#endif
