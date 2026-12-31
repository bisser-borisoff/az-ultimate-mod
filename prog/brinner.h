/* SPDX-License-Identifier: GPL-3.0-only
 * The plain page models. Never persist or log a SOURCE model. */
#ifndef NS_BRINNER_H
#define NS_BRINNER_H
#include "../inner_flags.h"
#include <stdint.h>
#include <string.h>
enum { BP_NAME = 96 };
typedef struct { int x,y,w,h; } src_panel;
#if BR_SHORT
enum { SH_QUANTIZE, SH_MODE, SH_TIME, SH_POSITION, SH_DIVISIONS, SH_JOG_IMAGE,
       SH_PAD_INFO, SH_MAIN, SH_JOG, SH_COUNT };
typedef struct {
    uint8_t raw, choice, disabled; /* setting, zero-based position on screen, bit per button */
} br_short_value;
typedef struct {
    uint64_t view;
    br_short_value item[SH_COUNT];
    uint8_t knob, gear_off, pilot;
    uint8_t fine; /* AZ-MODS' Fine Vinyl draws its own bar in the place of the five times: that place stays the deck's */
    uint8_t two;  /* UI choice sampled with the deck strips */
    uint64_t message;
    src_panel native;
} br_short;
#endif
#if BR_SOURCE
enum { SRC_MAX = 16, SRC_LIBS = 7 };
enum { SRC_USB = 1, SRC_DJ_APP, SRC_SKIP, SRC_MOD, SRC_LINK, SRC_SD, SRC_INTERNAL };
enum { SRC_LIST, SRC_INFO, SRC_SETTINGS };
enum { SRC_COLORS=9, SRC_COLOR_X=278, SRC_COLOR_Y=72, SRC_COLOR_W=358, SRC_COLOR_H=52 };
static const char *const src_colors[SRC_COLORS]={"Default","Pink","Red","Orange","Yellow","Green","Aqua","Blue","Purple"};
/* DeviceLibraryListWidgetController, not the MediaID type numbers. */
enum { SL_USB, SL_SD, SL_SKIP, SL_APPLE, SL_BEATPORT, SL_SPOTIFY, SL_TIDAL };
enum { SS_OFFLINE, SS_CONNECTING, SS_CANCEL, SS_CONNECTED, SS_BLOCKED };
/* English BrowseView only, after validating BrowseDispData and the current
 * generation. A missing read must never be supplied as a zero MediaID. */
static inline int br_source_prompt(uint64_t media, int tab, int busy, int total, const char *title)
{
    return !(media & 0xffffffffffffull) && !tab && !busy && !total && title &&
           !strcmp(title,"Please select a source.");
}
typedef struct {
    uint64_t media;
    uint8_t kind, port, icon, enabled, checked, flags[5];
    char label[BP_NAME]; /* local volume only, never for the log */
} br_source_row;
typedef struct { uint8_t type, active, selected, status; } br_library;
typedef struct {
    uint64_t view, table, root, providers, target[5]; /* i, gear, Local, unused, Streaming */
    uint64_t load_button;
    unsigned load_image, load_images;
    int n, cursor, chosen, blue, top, dragging, right, pane;
    int hole; /* the list is ours, what stands beside it is the deck's: MOD MENU, another medium, a pane that is not known */
    br_source_row row[SRC_MAX];
    int libraries, lib_top, lib_dragging;
    br_library lib[SRC_LIBS];
    uint64_t total, free_bytes;
    uint32_t songs, playlists;
    uint8_t tab_visible, tab_off, info_off, gear_off, load_off, wave, background, wave_off, background_off;
    uint8_t no_library, chooser;
    uint64_t message; /* topmost, full-view message owner. Never a touch target */
    src_panel native; /* validated panel in screen coordinates, only for missing glyphs */
    char date[BP_NAME], info[5][BP_NAME]; /* private, for the visible cell only */
} br_source;
typedef struct { uint32_t px[4][48*48]; unsigned mask; } br_marks;
#endif
#endif
