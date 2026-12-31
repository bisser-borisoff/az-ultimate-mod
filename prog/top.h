/* SPDX-License-Identifier: GPL-3.0-only
 * Our strip over the left part of the stock header (design H-1, b.sr 2026-12-27): x 0 to 914, on WAVEFORM 50 px high, on the BROWSE screens 70. What is right of it
 * (internet, Wi-Fi, Bluetooth, clock or recording time, INFO) stays the stock's. Plain data in, one picture out. No X, no threads, no files. */
#ifndef NS_TOP_H
#define NS_TOP_H
#include <stdint.h>
#include "../shared.h"
#define TP_ICON 50
#define TP_DEVW 95
#define TP_DEVH 70
enum { TP_WAVE = 1, TP_BROWSE };                  /* shared.h: top_show */
/* WAVEFORM's places, left to right; the last is REC and the clock */
enum { TK_2, TK_24, TK_4, TK_SMART, TK_AHOT, TK_ACUE, TK_CONT, TK_REC, TK_N, TK_NONE = -1 };
typedef struct { int8_t on, dis, state; int16_t x, w; } tp_btn; /* on: the stock one is seen. x, w: the stock's own place */
typedef struct {
    int mode;
    /* WAVEFORM */
    int layout;                                    /* 0: 2 DECK, 1: 2/4, 2: 4 DECK */
    int8_t lamp[4];                                /* Smart Cue, Auto Hot Cue, Auto Cue, Continue */
    int rec;                                       /* the deck records: REC, and the time of day, for the recording's stands in its place at the right */
    char clock[20];                                 /* "20:05"; "" not known, or b.sr has it off */
    int press;                                     /* TK_*: asked for, the deck has not answered yet; TK_NONE */
    /* BROWSE */
    tp_btn back, columns, reset, preview, font;
    int usb;                                       /* 1 or 2, negative with service tile, 0 for the stock medium picture */
    uint32_t bar;                                  /* the medium's color */
    int title_x;
    char title[128];
    int find, typing, caret;                       /* SEARCH's field, with title in it; its keyboard is up: lit, with the caret before that letter */
    int icon, sw, sh;                              /* there is one; a streaming service's, 0: none */
    uint8_t mask[TP_ICON * TP_ICON];               /* the category's picture: how much of each pixel is drawn */
    uint32_t stream[32 * 32];
    union {                                        /* mutually exclusive, keep the recorded header size */
        uint8_t device[TP_DEVW * TP_DEVH];
        uint32_t tile[22 * 22];
    };
} tp_model;
/* A missing letter needs stock only if no deck font opened. */
int tp_can(const char *title);
int tp_banner(uint32_t *px, const char *words); /* NS_W x TOP_H */
void tp_paint(uint32_t *px, const tp_model *m);    /* TOP_W x TOP_H of 0x00RRGGBB */
/* WAVEFORM: what a finger there means. The whole height counts, and between two places the nearer one */
int tp_hit(const tp_model *m, int x, int y);
static inline int tp_h(int mode) { return mode == TP_WAVE ? TOP_HW : TOP_H; }
#endif
