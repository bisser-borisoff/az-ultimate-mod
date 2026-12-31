/* SPDX-License-Identifier: GPL-3.0-only
 * What the stock BROWSE screen shows now, as plain data, read from the deck program's memory (browse_map.h). Read only. Everything
 * read is checked; anything not known gives "no view of ours", and why. No X, no threads: br_rd() is the only way out. */
#ifndef NS_BRMODEL_H
#define NS_BRMODEL_H
#include <stddef.h>
#include <stdint.h>
#include "pdb.h"
#include "wave_color.h"
int br_rd(uint64_t a, void *out, size_t n); /* copies n bytes of the deck program from a; 1 = all of them. The user of this file supplies it */
typedef struct { uint64_t at; void *to; uint32_t n; } br_vec;
int br_rdv(const br_vec *v, int n); /* many of them (at most BR_VECS) in one call: how many came whole, counted from the first. There is one here made of br_rd(); the user may supply a quicker one */
#define BR_VECS 192
#define BR_BATCH 1024 /* Linux IOV_MAX, for the optional fault-safe MY TAG reader */
int br_batch(const br_vec *v, int n); /* contiguous destinations. 1 complete, 0 failed, -1 unavailable */
#define BR_ROWS 25   /* the most rows EP147 holds of a list */
#define BR_ROWH 52   /* 44 with small letters: br_rowh() */
#define BR_ROWSH 572 /* the place of the rows */
#define BR_WAVE NT_ROW_W  /* columns of the small wave, as wide as the stock cell */
#define BR_ART 44
#include "brtag.h"
#include "brinner.h"
enum { BV_NONE, BV_LIST, BV_PANES, BV_FILTER, BV_SHORT, BV_SOURCE, BV_BEFORE };
enum { BH_NONE, BH_EMPTY, BH_BEFORE, BH_BARE, BH_MOVES }; /* no rows at all; still the lists of the view before; a count, but none of the rows that show has its text; the cursor's row does not show */
enum { BC_PREVIEW = 1, BC_ART, BC_NUM, BC_STATUS, BC_TITLE, BC_SUB, BC_BPM, BC_KEY }; /* EP147's column ids */
/* the kinds of a list (EP147's own numbers), those that have an icon here */
enum { BK_FOLDER = 1, BK_ALBUM, BK_TRACK, BK_GENRE, BK_ARTIST, BK_PLAYLIST, BK_KEY = 0xc, BK_RELKEY, BK_COLOR = 0x11, BK_HISTORY };
typedef struct {
    uint64_t wave, art;       /* EP147's pictures: where they are (br_wave, br_art), 0 none */
    uint32_t id;              /* rekordbox's id of the track (or of the folder), 0 not known */
    uint8_t held;             /* the row is here; else EP147 has not got it yet */
    uint8_t loaded, played, match, icon, dot; /* icon: EP147's number; dot: 1..8 the color's, 0 none */
    int8_t deck;              /* the deck that holds it, 0..3; -1 none or not known */
    uint8_t downloading;
    char num[8], title[PDB_TITLE], sub[96], bpm[12], key[12];
    float fraction;           /* only while downloading, 0 <= fraction < 1 */
    uint32_t ep_hash;         /* Column Edit keys the original JUCE bytes, before composition */
    uint8_t blocked;          /* a folder the deck will not enter */
#if BR_STEM_MARKS
    uint8_t rec_kind, stem; /* EP page kind, four tiles and style from the core */
#endif
} br_row;
typedef struct {
    int tracks, kind, total, sel, top; /* tracks: 1 rows of tracks, 0 names; sel: -1 none; top: px scrolled off */
    int sort, desc, filter;            /* sort: 0 '#', 1 title, 2 sub, 3 BPM, 4 key, 5 none */
    int first, n;                      /* row[0]'s number, and how many */
    uint8_t empty;                     /* EP147 itself says that there is nothing */
    char head[32];                     /* the pane's heading */
    br_row row[BR_ROWS];
} br_list;
typedef struct { int id, w; char name[32]; } br_col;
enum { BF_RATING = LF_N, BF_COUNT }; /* live only, never ask export.pdb */
#define BR_FCOLS 6 /* the columns that can show a field */
static inline int br_fslot(int id) { return id == BC_PREVIEW ? 0 : id == BC_ART ? 1 : id == BC_NUM ? 2 : id == BC_TITLE ? 3 : id == BC_BPM ? 4 : id == BC_KEY ? 5 : -1; }
/* PLAYLIST's left side. on: the PLAYLIST button is there (a source is chosen), list: it is lit; b: 0 holds a list, 1 none, 2 open; x: bit i: bank i's cross,
 * to delete it; bin: 1 nothing to delete, or the crosses show */
typedef struct { uint8_t on, list, b[4], x, bin; } br_bank;
/* INFO over a list of tracks: the chosen one. on: it is open. have: the deck program's record of just this track is here (its id is checked): the rest is from it, "" or 0 what it has not */
typedef struct {
    uint8_t on, have, color;  /* 1..8, 0 none */
    int8_t stars;             /* 0..5, -1 none: a streaming track has no rating */
    uint32_t id, bpm, rate, art; /* the chosen row's id; when that row is scrolled out of the rows that are held, the record's: EP147 empties the record before it chooses another one; bpm: x 100; kbit/s; art: not 0: it has a cover */
    int len_s, year;
    uint64_t cover;           /* EP147's picture of it (br_cover), 0 not here (yet) */
    char title[PDB_TITLE], artist[256], album[192], genre[96], comment[768], color_name[64], added[12], key[12];
} br_info;
/* a small window of the stock program over the list (browse_map.h). LOAD: Select Deck To Load; SORT: what the second column shows; MENU: stock items and optionally Stems; ASK: its question */
enum { BW_NONE, BW_LOAD, BW_SORT, BW_MENU, BW_ASK };
enum { BM_TRACK, BM_TAGS, BM_NAMES, BM_N };                         /* MENU: Played, Unplayed; Remove All Tracks, Create Playlist; All Delete, Delete (of playlists or histories) */
enum { BQ_NONE, BQ_DELETE, BQ_ALL, BQ_REMOVE, BQ_CREATE };          /* ASK */
/* SEARCH's keyboard (brkeys.h). down: a bit for each key that is pressed, by the stock key's own state. off: the whole of it is switched off (no source is chosen) */
typedef struct { uint8_t up, page, off, pad; uint32_t down; } br_keys;
#define BR_SORTS 32
typedef struct {
    uint8_t kind, menu, ask, history; /* history: ASK is about histories, not playlists */
    uint8_t off;                      /* the buttons that are switched off: LOAD a bit for each deck, MENU bits 0,1 for B1,B2 and bit 2 for Stems */
    int8_t cur;                       /* LOAD: what the knob stands on: a deck 0..3, 4 the X, -1 nothing */
    uint8_t air, have, comes, play, lock; /* LOAD, a bit for each deck: ON AIR as the stock window marks it; a track is on it; one is on its way; it plays; LOAD LOCK is on */
    uint8_t stems; /* BW_STEMS_* layout, or zero for stock */
    short x, y, w, h;                 /* SORT: its rows on the screen, 52 px each */
    int n, sel, top;                  /* SORT: how many, the chosen one (-1 none), px scrolled off */
    uint64_t at;                      /* the stock program's component */
    union {
        char item[BR_SORTS][32];
        struct {
            uint64_t stem_at, stem_face; /* live button and normal image for this offer */
            uint8_t stem_label;          /* BW_STEM_* from the actual image set */
        };
    };
} br_win;
typedef struct {
    int view;                 /* BV_* */
    int frame;                /* ground only, no row, value or grant */
    int tag;                  /* the Tag List */
    int search;               /* SEARCH's list */
    br_keys keys;             /* br_read gives its layout. br_keys_now follows presses even while results are changing */
    int entered;              /* 0: the knob is in the left menu */
    int menu_n, menu_sel, menu_top; uint16_t menu[32]; /* the left menu: n 0 = the playlist banks (PLAYLIST), -1 = none (Tag List) */
    br_bank bank;
    int rowh, font;           /* a row's height, 0: BR_ROWH; the letters, 0 as ever, 1 small, 2 large */
    char caution[2][64];      /* what stands on a deck's strip in place of a track: "E-8306: NO FILE" */
    int ncol; br_col col[10]; /* of the full-width list, from its left edge x0 */
    uint8_t field[10];        /* PF_*: what col[i] shows in place of its own; 0 its own */
    int x0;
    int cue_on; uint32_t cue_id; float cue_pos; /* LINK CUE: the track and the place in it, 0..1 */
    struct {
        uint8_t master, range, bpm_on, key, key_on, rating, rating_on, color_on;
        uint16_t bpm, color; /* color: bit 0..7 for color 1..8, any number of them */
        uint8_t classic; /* the keys are called Am, not 8A */
        uint8_t page; /* 0 BPM / KEY, 1 MY TAG */
        uint8_t master_off; /* JUCE disabled, independent of the selected image */
        uint8_t master_fallback; /* only the adapter is known, use the pre-77 face */
        br_mytag mytag;
    } f;
    int hollow;               /* BH_*: what is about to come, or is not there at all */
    struct { int on, x, y; uint32_t mark; uint64_t img; } pop; /* the big letter while the knob jumps: the stock one's picture (br_letter), BR_POP a side */
    uint64_t box; uint32_t box_sum; /* a message box lies over it whose words we have (msg_box.h): where, and what tells it from another; 0 none */
    uint64_t media;
    int medium_rgb;            /* selected media setting for a preview without a bitmap */
    uint32_t deck_id[4];      /* the tracks on the decks, those from this stick */
    br_list l[2];             /* [0] the open list (or the left pane), [1] the right pane */
    br_info info;
    br_win win;
    uint8_t at[2];            /* where br_sig has each list's scroll */
    uint64_t gen;
    /* what l[0]'s rows show in the columns with a field, from the list or library (brvals.h), by br_fslot(); br_read() leaves it empty */
    uint8_t vdot[BR_ROWS][BR_FCOLS]; /* 1..8: a color's dot before it */
    char val[BR_ROWS][BR_FCOLS][LF_TEXT];
#if BR_INNER
    uint32_t inner_id;
    union {
#if BR_SHORT
        br_short shortcut;
#endif
#if BR_SOURCE
        br_source source;
#endif
    };
#endif
} br_model;
/* The detail pane replaces the children only for a track icon. */
static inline int br_folder_file(const br_model *m)
{
    const br_list *l = &m->l[0];
    const int k = l->sel - l->first;
    return m->view == BV_PANES && l->kind == BK_FOLDER && !m->l[1].total &&
        l->sel >= 0 && k >= 0 && k < l->n && l->row[k].held &&
        l->row[k].icon >= 4 && l->row[k].icon <= 12;
}
static inline int br_inner(int view)
{
    return (BR_SHORT && view == BV_SHORT) || (BR_SOURCE && (view == BV_SOURCE || view == BV_BEFORE));
}
static inline int br_inner_same(const br_model *a, const br_model *b)
{
    if (a->view != b->view) return 0;
#if BR_SOURCE
    if (a->view == BV_SOURCE) return (!a->source.message || a->box_sum==b->box_sum) &&
        !memcmp(&a->source, &b->source, sizeof a->source);
    if (a->view == BV_BEFORE) return a->gen == b->gen;
#endif
#if BR_SHORT
    if (a->view == BV_SHORT) return a->box_sum==b->box_sum && !memcmp(&a->shortcut, &b->shortcut, sizeof a->shortcut);
#endif
    return 0;
}
/* What can change without a new generation; cheap enough to look at each frame. 0: nothing can be read */
typedef struct { uint64_t w[20]; } br_sig;
/* Flags in w[16]. Only a transport miss may retry the same read. */
enum { BR_FOREIGN_MENU = 2, BR_MENU_MISS = 4, BR_MENU_BUILD = 8, BR_MENU_CLOSE = 16,
       BR_MENU_GAP = BR_MENU_BUILD | BR_MENU_CLOSE, BR_MENU_STOP = BR_FOREIGN_MENU | BR_MENU_GAP };
int br_quick(br_sig *s);
/* which view is on EP147's screen, by its own word, as br_quick() found it (when it gave 0 too) */
enum { BS_NONE, BS_OTHER, BS_WAVE, BS_BROWSE, BS_PLAYLIST, BS_TAGS, BS_FILTER, BS_SEARCH, BS_SHORT, BS_SOURCE, BS_N }; /* BS_NONE: cannot be told now */
int br_screen_of(const br_sig *s);
uint64_t br_media_of(const br_sig *s); /* the stick whose lists these are */
#define BS_OURS(s) ((s) >= BS_BROWSE)
/* BR_GOOD: o is a whole, checked picture of a view we know (read twice, the same both times). BR_NOTYET: nothing to be sure of: half made, half gone,
 * changing. BR_STOCK: something is there that only the stock screen can show. why: which and what (at least 96 bytes) */
enum { BR_STOCK = -1, BR_NOTYET, BR_GOOD };
int br_read(br_model *o, char *why);
/* Reader only. Keep the checked ring addresses out of the picture, the
 * touch comparison and film. A scroll (br_follow) keeps the same ring. */
typedef struct {
    uint64_t gen_at;
    struct { uint64_t line, title; } row[BR_ROWS];
} br_lines;
int br_read_live(br_model *o, char *why, br_lines *lines);
int br_downloads(br_model *m, const br_lines *lines, const br_model *last, int64_t now_ms, int64_t *next_ms);
int br_key_live(unsigned page); /* 1 ABC, 2 numbers. As br_read, independent of the result rows */
int br_playing(int d); /* after BR_GOOD on LOAD, same thread. -1 unknown */
int br_keys_now(const br_sig *s, br_keys *o, char *why); /* s: of this very look, BS_SEARCH. As br_read() answers */
/* EP147's own pictures of a row. wave: per column how high low, mid and high reach, 0..255 of the cell. art: 44 x 44, 0xRRGGBB.
 * 1 = read */
unsigned br_wave_modes(void);
int br_wave_read(uint64_t at, uint8_t h[BR_WAVE][3], nt_raster *color); /* 0 missing, 1 bands, 2 colour */
int br_wave(uint64_t at, uint8_t h[BR_WAVE][3]);
int br_art(uint64_t at, uint32_t px[BR_ART * BR_ART]);
#define BR_COVER 160
int br_cover(uint64_t at, uint32_t px[BR_COVER * BR_COVER]); /* the chosen track's, its middle square, 0xRRGGBB */
#define BR_POP 150
int br_letter(uint64_t at, uint32_t px[BR_POP * BR_POP]); /* 0xAARRGGBB, the color multiplied already */
/* the finger moved, on the list or on a wave, and nothing else changed between was and s: o is brought up to it without a reading. 0: read it */
int br_follow(br_model *o, const br_sig *was, const br_sig *s);
static inline int br_rowh(const br_model *m) { return m->rowh ? m->rowh : BR_ROWH; }
const char *br_kind_name(int kind); /* "" for one without a name */
/* test days: do not step aside for a component that is not known (popups that are known still count) */
extern int br_trust;
#endif
