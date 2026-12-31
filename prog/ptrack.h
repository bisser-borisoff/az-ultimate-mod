/* SPDX-License-Identifier: GPL-3.0-only
 *
 * track: one track's beat grid, phrases and loops, loaded from its USBANLZ files.
 * Run it on the mod's reader thread only (it opens files on the stick, read-only).
 */
#ifndef PHRASE_TRACK_H
#define PHRASE_TRACK_H

#include <stdint.h>

#include "anlz.h"
#include "anlz_index.h"

#define TRACK_MAX_BEATS 1400 /* inline capacity and maximum stream page */
#define TRACK_BEAT_LIMIT 360000 /* six hours at up to 999 BPM */
/* Larger immutable grids are shared by the reader's stream snapshots.
 * Their tempo runs have the same lifetime. Only the reader changes refs. */
typedef struct { unsigned refs, capacity; uint32_t times[]; } track_grid;
#define TRACK_MAX_PHRASES 64
#define TRACK_MAX_CUES 64
#define TRACK_WAV_COLS 400

typedef struct {
    int mood, end_beat, nbeats, nphr, ncue;
    uint32_t ms[TRACK_MAX_BEATS];  /* each beat as rekordbox set it; it stands at ms + moved */
    track_grid *extra;
    int moved;                    /* how far the deck moved the grid, ms (anlz.h) */
    uint8_t bar[TRACK_MAX_BEATS]; /* each beat's number in its bar, 1..4 */
    pssi_entry phr[TRACK_MAX_PHRASES];
    cue_entry cue[TRACK_MAX_CUES]; /* loops only: memory loops (list 0), hot cue loops (list 1) */
    uint8_t hot;                   /* bit k: hot cue k + 1 (pad k + 1) is stored, a point or a loop, in either file (1.0.2) */
    uint32_t hot_ms[8];            /* hot cue k + 1's time when bit k of hot is set: DAT PCOB first, then EXT PCOB, then EXT PCO2; a loop by its start */
    uint32_t hot_rgb[8];           /* hot cue k + 1's colour on the deck's screen, 0 = not known */
    int nwav;                      /* the preview waveform's columns, 0 = none */
    uint8_t wav[TRACK_WAV_COLS];   /* ... each column's height, 0..31 */
    char ppth[1024];
} track_data;
static inline const uint32_t *track_ms(const track_data *t) { return t->extra ? t->extra->times : t->ms; }
static inline const uint8_t *track_bars(const track_data *t)
{
    return t->extra ? (const uint8_t *)(t->extra->times + t->extra->capacity) : t->bar;
}
int track_space(track_data *t, int n, uint32_t **ms, uint8_t **bars);

/* The caller owns the verified files and zeroes the track before loading.
 * DAT may have a preview without a usable grid. EXT phrases require that grid. */
int track_read(void *ctx, uint64_t off, void *buf, size_t n);
/* Returns -1 for a grid beyond the caller's capacity. Never read a prefix. */
int track_dat_limit(int fd, uint64_t size, track_data *t, int limit);
static inline void track_dat(int fd, uint64_t size, track_data *t)
{
    track_dat_limit(fd, size, t, TRACK_BEAT_LIMIT);
}
void track_ext(int fd, uint64_t size, track_data *t);

#endif
