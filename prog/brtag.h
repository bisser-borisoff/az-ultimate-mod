/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef NS_BRTAG_H
#define NS_BRTAG_H
#include <stdint.h>
/* Bounds for our copy, not limits on a library. Never publish a partial page. */
enum { BR_MT_GROUPS = 4, BR_MT_ITEMS = 128, BR_MT_NAME = 256 };
typedef struct { uint32_t id; uint8_t chosen; char name[BR_MT_NAME]; } br_mt_item;
typedef struct {
    uint64_t state, heading, rule[2], viewport, items; /* stock controls and list of this slot */
    uint32_t id;
    int n, chosen, top; /* items, chosen (even when off), pixels scrolled off */
    uint8_t on, any, dragging; /* any: 0 AND, 1 OR */
    char name[BR_MT_NAME];
    br_mt_item item[BR_MT_ITEMS];
} br_mt_group;
typedef struct {
    uint64_t view, page, bar, reset;
    uint64_t catalog; /* ordered group and row IDs and UTF-8 bytes through NUL */
    int tracks; /* header's last count, -1 unknown. While waiting it shows Please Wait... */
    uint8_t waiting, reset_off;
    br_mt_group group[BR_MT_GROUPS]; /* fixed slots, including empty ones */
} br_mytag;
typedef struct {
    uint8_t on[BR_MT_GROUPS], any[BR_MT_GROUPS], chosen[BR_MT_GROUPS][BR_MT_ITEMS];
} mt_choices;
typedef struct {
    uint32_t track, play, gen;
    int deck;
    uint8_t mark[BR_MT_GROUPS][BR_MT_ITEMS];
} mt_master;
typedef struct {
    int scroll, reset_ms;
    int64_t landed; /* time of a new contact consumed for this frame */
    mt_master master;
    int preview;
    mt_choices want;
} mt_screen;
#endif
