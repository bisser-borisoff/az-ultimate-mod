/* SPDX-License-Identifier: GPL-3.0-only
 * The stick's library (rekordbox's export.pdb), by TrackID. Read-only. */
#ifndef NS_PDB_H
#define NS_PDB_H
#include <stddef.h>
/* a plain file to read: a pipe or a device under that name (a stick may be anybody's) would hold the reader for ever */
int plain_open(const char *path);
/* every track of a whole file, by its id: what the Browse screen shows of one that is on no deck. *out: malloc'd, by id; returns how many */
#include <stdint.h>
#include "brtag.h"
/* Shared by Pilot, WAVEFORM and Browse. Each reader holds at most
 * one page window, irrespective of export size. */
#define PDB_LIMIT (128u << 20)
#define PDB_WINDOW (128u << 10)
#define PDB_TITLE 1024 /* room for 255 Unicode scalars, terminator and guards */
typedef struct {
    uint32_t id, bpm;        /* bpm: x 100 */
    uint64_t title, path;    /* anlz_hash of its composed title and its unmodified path */
    uint8_t color;           /* 1..8, 0 none */
    char rel[24];            /* its analysis: the folder under USBANLZ, "P000/00000920"; "" none that can be used */
} pdb_track;
int pdb_tracks(const unsigned char *d, size_t len, pdb_track **out);
/* The companion file belongs to this copy of export.pdb only. */
typedef struct pdb_tags pdb_tags;
pdb_tags *pdb_tags_new(const unsigned char *d, size_t len, const pdb_track *tracks, int n);
void pdb_tags_free(pdb_tags *s);
int pdb_tags_of(const pdb_tags *s, const br_mytag *page, uint32_t id, mt_master *out);
/* the track with this id, if it has this title too: another id is another track, whatever its title (two sticks have an "Intro" each). Only for id 0, not known: the only one with this
 * title and tempo (x 100, 0: any). Else NULL */
const pdb_track *pdb_lookup(const pdb_track *t, int n, uint32_t id, const char *title, uint32_t bpm);
/* all that the INFO panel shows of the track, from a whole file: 1 = found. A field the library does not have is empty or 0 */
typedef struct {
    int have;
    uint32_t id, bpm, rate;          /* bpm: x 100; rate: kbit/s */
    int len_s, year;
    uint8_t stars, color;            /* 0..5; 1..8, 0 none */
    char added[12];                  /* "2026-12-22", "" none or not a date */
    char key[32], color_name[64];    /* a color may have a name of the DJ's own */
    char title[PDB_TITLE], artist[256], album[256], genre[128], label[128], remixer[192], orig[192], comment[768];
    char art[256];                   /* its cover on the stick, "/PIONEER/Artwork/00001/a12.jpg"; "" none, or a path that leads elsewhere */
} pdb_info;
/* Unique track by id, with its complete export path and analysis folder. */
int pdb_source(const unsigned char *d, size_t len, pdb_track *track, pdb_info *o, char source[1024]);
/* the fields a Browse column can be set to show in place of its own (Column Edit of AZ-MODS), those that the library establishes. Not Rating and not DJ Play Count: the deck writes
 * them to its other library (exportLibrary.db) alone (EDIT RATING: seen in the emulator, 2026-12-26), this one keeps the old value until rekordbox writes the stick again, so
 * after any edit, today's or an old one, it would be wrong. Color and comment the deck cannot change */
enum { LF_NONE, LF_ARTIST, LF_ALBUM, LF_GENRE, LF_COMMENT, LF_TIME, LF_REMIXER, LF_LABEL, LF_ORIG, LF_BITRATE, LF_COLOR, LF_ADDED, LF_N };
#define LF_TEXT 256 /* a value is cut here, at a character's end, as the core cuts it */
typedef struct pdb_store pdb_store;
pdb_store *pdb_store_new(const unsigned char *d, size_t len); /* from a whole file; NULL none */
int pdb_source_fd(int fd, size_t len, pdb_track *, pdb_info *, char source[1024], void (*pace)(int), int (*cancel)(void));
int pdb_library_fd(int fd, size_t len, pdb_track **, pdb_store **, void (*pace)(int));
void pdb_store_free(pdb_store *s);
/* the field of the track with this id and title, as the core writes it; dot: 1..8 a color's dot before it, else 0. 1 = established (the text may be empty: the track has none) */
int pdb_value(const pdb_store *s, uint32_t id, const char *title, int field, char out[LF_TEXT], uint8_t *dot);
/* "Bbm" -> "3A", "F" -> "7B"; a Camelot key ("3A", "03A") as it is; anything else as it is */
void key_camelot(const char *in, char *out, size_t n);
#endif
