/* SPDX-License-Identifier: GPL-3.0-only
 * From the decks' reports and their tracks' analysis to one frame's scene. No X, no GL. */
#ifndef NS_VIEW_H
#define NS_VIEW_H
#include <sys/stat.h>
#include "clockf.h"
#include "placeat.h"
#include "ptrack.h"
#include "scene.h"
#include "pdb.h"
#include "wave_color.h"
#define GT_TEX_W 2048
#define GT_TEXTURE_COLS (GT_TEX_W * 256) /* unchanged GL allocation */
#define GT_MAX_COLS (GT_TEX_W * 1600) /* six hours plus rounding */
#define COLS_S 150.0
#define VOC_MAX 65536
#define TEMPOS TRACK_BEAT_LIMIT
typedef struct { uint32_t ms; float bpm; } ns_tempo; /* from this beat on */
typedef struct { int i0, i1; uint8_t lv; } ns_vrun;  /* columns i0 up to i1 of one level */
/* Immutable columns in file order. A memory source need only supply this
 * view, with its own lifetime, and the same zero padding to a texture row. */
typedef struct { int kind, n; const uint8_t *cols; int nov; const nt_preview *overview; int resident; } nt_wave;
typedef struct ns_track {
    int n, rows; uint8_t *rgb;               /* PWV7: low, mid, high a 1/150 s */
    uint8_t *pwv5, *pwv3;                  /* RGB: 2 bytes, Blue: 1 byte */
    int ncolor; nt_preview color[NT_PWV4];         /* decoded PWV4 */
    int avg_rows; uint8_t *avg;              /* the averages of 8 columns, for the glass */
    struct ns_track *next;                   /* the program's list of tracks to free */
    int nvoc; double voc_ms; uint8_t *voc;   /* PVDI: a level 0..4 each voc_ms */
    int nvoc_r; ns_vrun *voc_r;              /* its stretches that are not silence; NULL: not worked out */
    int grid;                                /* track_ms, track_bars and td.nbeats hold */
    int nruns; phrase_run runs[TRACK_MAX_PHRASES];
    int nmem; uint32_t mem_ms[32];           /* memory cues, in time */
    uint8_t mem_col[32];                     /* their colour numbers (0 none, 1..8) */
    char hot_name[8][40]; uint8_t hot_loop;  /* the hot cues' names; bit k: it is a loop */
    int nov; uint8_t ov[1200 * 3];           /* PWV6: the whole track in 1200 columns of low, mid, high */
    char key[12]; int usb;                   /* "3A"; the port, 0 not known */
    double bpm;                              /* the grid's own tempo */
    double solo; int ntempo; ns_tempo *tempo; /* a grid of one tempo: that, also when it is too long for td; else its tempos along the track */
    pdb_info info; char root[300];           /* its place in the stick's library (info.have) and that stick, for the INFO panel */
    struct ns_track *owner; unsigned refs; /* reader only: immutable storage shared by doubles */
    track_data td;
    void *grid_build; /* reader only, raw stream pages until a complete grid */
    int stream_ms; /* memory only: duration of the whole track, n is the published prefix */
    uint32_t phrase_picture; /* the inferred map on this immutable lane */
#ifdef NS_FILM
    unsigned film_series;
    int film_sent; /* reader only, on an immutable-prefix owner */
#endif
} ns_track;
static inline nt_wave nt_columns(const ns_track *t, int kind)
{
    if (!t) return (nt_wave){ 0 };
    if (kind == NT_BANDS && !t->rgb) kind = NT_RGB;
    if (kind == NT_RGB && !t->pwv5) kind = NT_BLUE;
    if (kind == NT_BLUE && !t->pwv3) kind = t->rgb || !t->pwv5 ? NT_BANDS : NT_RGB;
    return (nt_wave){ kind, t->n, kind == NT_BANDS ? t->rgb : kind == NT_RGB ? t->pwv5 : t->pwv3, t->ncolor, t->color, 0 };
}
nt_color nt_point(nt_wave wave, int i);
nt_preview nt_overview(const uint8_t p[6]);
int nt_pwv5(const uint8_t *d, size_t len, const uint8_t **data, int *n);
void nt_color_far(nt_wave wave, int x, float k, int m, nt_color *out);
int  nt_pwv7(const uint8_t *d, size_t len, const uint8_t **data, int *n);
int  nt_pvdi(const uint8_t *d, size_t len, uint8_t *out, int cap, double *ms);
/* Browse already knows the analysis folder and path hash. */
int  nt_load(const char *root, const char *rel, uint64_t path_hash, ns_track *t, void (*pace)(int));
typedef struct { char dir[IDX_ROOT_MAX]; uint64_t dev, ino; unsigned mount; int port; } nt_root;
typedef struct { int n, incomplete; nt_root root[IDX_ROOTS]; } nt_media;
void nt_mounts(nt_media *m, const char *base);
const nt_root *nt_source(const nt_media *m, const ns_order *p);
/* 1 verified, 0 proven conflict, -1 temporarily unreadable. */
int nt_verify(const nt_media *m, const ns_order *p, const ns_track *t);
int nt_bound(const nt_media *m, const ns_order *p, const ns_track *t);
/* The last required file attempted, for distinguishing a changing file
 * from the same failed read. An absent file has an all-zero stamp. */
typedef struct { void (*pace)(int); int (*cancel)(void); struct stat file; int spare; /* a track without a readable .2EX will do: its colours from the .EXT alone */ } nt_io;
int nt_same_file(const struct stat *a, const struct stat *b);
/* 0 waveform, 1 valid row explicitly without analysis, negative unresolved. */
int nt_read(const nt_media *m, const ns_order *p, ns_track *t, nt_io *io);
void nt_grid_release(ns_track *t);
void nt_free(ns_track *t);
int  nt_avg(ns_track *t); /* fills avg from rgb; 0 = no memory */
/* A track goes to the graphics chip in small pieces, one a frame: piece k = 0, 1.. of a track with that many rows of columns and of
 * averages is rows y .. y + h - 1 of the columns (avg 0) or of the averages (avg 1). 0: there is no piece k. */
#define UP_ROWS 8 /* at most in a piece: 48 KB */
int  nt_piece(int rows, int avg_rows, int k, int *avg, int *y, int *h);
/* Owned by the transport, across layout changes and new prefixes of the same load. */
typedef struct { double start, end, laps, in, out; } play_span;
typedef struct {
    double beats, last, stop;
    int64_t at, report;
    int seen, playing, interval, pending;
    play_span span[16]; /* before the first grid, one per seek or change of loop */
} play_count;
typedef struct { ns_deck d; const ns_track *t; play_count play; clockf c; lockst lk; speedf v; int hand, held; double still; int64_t none, off; /* since when: no waveform yet; no track */ double k; double was, wrapped; int wrap; double beat; /* 0..1 in the beat, below 0 not known */
    int64_t look, turn, odd; uint32_t seq; double tiny; /* when the mod last looked at the deck; the present, last time; the report that leapt away; the short loop's length */
    double rep; int64_t rep_ns; int aged, coarse; /* the last report; it had stood long; this deck's come in big pieces */
    struct { int64_t t; double p, ea, eb, rate; int n, whole; } w; /* wander(), learn() */
    int heard; /* the last picture showed the place that is listened to */
    ns_place pl; int direct; double at, tempo, cand, glue; int64_t cand_ns, moved; /* the deck's place by the deck program's memory (pl.way 0: the core's word); so was the last picture made; the last
                                                          * place drawn; the tempo it goes by and one that may be the next; what a change between the two ways still has to make up for; since when a standing deck is where it was last shown */
    double own; int why; /* the grid's tempo here; what moved the picture otherwise than by its even step (FW_*), for the flight recorder */ } ns_lane; /* one a deck */
enum { FW_NONE, FW_NEW, FW_STANDS, FW_STARTS, FW_HAND, FW_SCALE, FW_TINY, FW_SNAP, FW_FAR, FW_QUICK, FW_STEP, FW_HEARD }; /* the first picture of a track; no movement; the first after standing; a hand's; another tempo or
    * zoom; a loop too short for the filters; the reports leapt; the picture was too far off; brought back fast, slowly; the place that is listened to, or back from it */
/* the far zooms: for m pixels from the track's pixel x its low, mid, high and a spare byte, then the next pixel's. As on the stock screen a
 * pixel shows ONE of its columns, the first, and skips the rest (seen by laying a stock picture over the track's own data,
 * 2026-12-26). The highest of all its columns made the picture white: every hi-hat shows in every pixel. */
/* Match FS_WAVE's multiply, including at rounded integer boundaries.
 * Both callers reject out-of-range values before truncating to a
 * column, so the cast takes the floor. Long lanes retain double. */
static inline double nt_column_at(int x, float k, int resident)
{
    return resident ? (double)((float)x*k) : (double)x*k;
}
void nt_band_strip(const ns_track *t, int x, float k, int m, uint8_t (*out)[8], int resident);
static inline void nt_far(const ns_track *t, int x, float k, int m, uint8_t (*out)[8])
{
    nt_band_strip(t,x,k,m,out,0);
}
#define VIEW_AHEAD_NS (3 * 16880000LL) /* a picture is for this long after it is begun: drawn in one of the panel's frames, copied by X in
                                         * the next, on the panel after that */
/* in: d, t; period: the panel's frame, s; now: the picture's time (the present + VIEW_AHEAD_NS) */
void view_play(ns_lane *l, int64_t now); /* transport only, also while the window is hidden */
void view_lane(ns_lane *l, int deck, int side, const ns_shared *s, double period, int frames, int64_t now, sc_lane *out);
#include "phase.h"
typedef struct { pl_sm sm; int64_t shown; int dx, ms; } ns_nudge;
void view_nudge(ns_nudge *g, const ns_lane *a, const ns_lane *b, int64_t now, scene *out);
void view_labels(const ns_shared *p, int64_t now, scene *out); /* p may be NULL */
/* LINK CUE preview of a deck (heardrun.h). 1: a finger is on its small wave, and *at is the place that is listened to; 2: *mark is the last such place, and the stock screen
 * still shows it. Seconds of the track. NULL: there is none */
extern int (*view_heard)(int deck, double *at, double *mark);
extern uint64_t (*view_fx)(const ns_shared *s); /* the program's own word for the BEAT FX tab (msgrun.h); NULL: the mod's */
void view_build(ns_lane l[4], const ns_shared *s, double period, int frames, int64_t now, uint64_t *fx_kept, scene *out);
#endif
