/* SPDX-License-Identifier: GPL-3.0-only
 * The decks' cards under the waveforms (design D3): pads, title, time, key, tempo, the track's map. Drawn by the processor into a
 * picture that X keeps; only the parts that changed are drawn and shown again. No X here. */
#ifndef NS_CARDS_H
#define NS_CARDS_H
#include <math.h>
#include <stdint.h>
#include "view.h"
#include "live_cues.h"
#include "services.h"
#include "stems.h"
#define CD_W 625
#define CD_H 364
#define CD_X0 12
#define CD_X1 643
#define CD_Y  428
enum { PM_PENDING = -2, PM_UNKNOWN = -1, PM_HOTCUE, PM_GATECUE, PM_BEATLOOP, PM_BEATLOOP2, PM_SLIPLOOP, PM_KEYSHIFT, PM_BEATJUMP, PM_BEATJUMP2 };
/* the pads' mode from the lights frame, side 0 or 1; PM_UNKNOWN while it cannot be told */
int pad_mode(const uint8_t *led, int len, int side);
static inline int pad_pick(int raw, const uint8_t *led, int len, int side)
{
    /* PadState has Jump before Slip, the panel has them the other way round. */
    static const int mode[] = { PM_HOTCUE, PM_GATECUE, PM_BEATLOOP, PM_BEATLOOP2, PM_BEATJUMP, PM_BEATJUMP2, PM_SLIPLOOP, PM_KEYSHIFT };
    return raw >= 1 && raw <= 8 ? mode[raw - 1] : pad_mode(led, len, side);
}
typedef struct { uint8_t on, loop; uint32_t rgb, ms; char name[40]; } cd_cue;
static inline cd_cue cd_live_cue(ns_pad p)
{
    return (cd_cue){.on=p.on, .loop=p.loop, .rgb=p.rgb, .ms=p.ms < 0 ? 0 : (uint32_t)p.ms};
}
typedef struct { short x0, x1; int fam; uint32_t rgb; } cd_phrase;
void cd_marks(const ns_track *t, int width, cd_phrase *ph, int *nph, short *notch, int *nnotch);
/* what a card needs of a track, made once when it is loaded */
typedef struct {
    int have, grid; double len_s, bpm;
    uint8_t ov[CD_MAPW][3];      /* the overview's three heights, px, each on top of the one before */
    int rgb, only_rgb;
    nt_preview color[NT_PWV4];
    uint8_t voc[CD_MAPW];        /* the vocals: 0..255 */
    int nph; cd_phrase ph[TRACK_MAX_PHRASES]; /* px of the map */
    int nnotch; short notch[64];
    cd_cue hot[8];
    int nmem; struct { short x; uint32_t rgb; } mem[32];
    char key[12];
    int usb, service;
    const uint32_t *mark; /* immutable 48 x 48 SOURCE pixels, NULL for the word */
    int variable, duration_pending, stream;
} cd_track;
/* One pixel of the immutable 48px SOURCE tile reduced to n x n. */
static inline uint32_t cd_mark_pixel(const uint32_t *mark, int n, int x, int y)
{
    unsigned r = 0, g = 0, b = 0, count = 0;
    for (int j = y * 48 / n; j < (y + 1) * 48 / n; j++)
        for (int i = x * 48 / n; i < (x + 1) * 48 / n; i++) {
            uint32_t k = mark[48 * j + i];
            r += k >> 16, g += k >> 8 & 255, b += k & 255, count++;
        }
    return r/count << 16 | g/count << 8 | b/count;
}
/* Position has already passed ns_position. Returns the millisecond part, or -1 for unknown remaining time. */
int cd_clock(char *out, size_t cap, double pos, int remain, const cd_track *t);
/* A varying grid has no single BPM against which to measure pitch.
 * Use only the rate already sampled by deckplace for that position. */
static inline double cd_rate(const cd_track *t, double live, float rate)
{
    if (!t) return 0;
    if (t->variable) return rate > 0 && rate <= 2 ? rate : 0;
    return t->bpm > 1 ? live / t->bpm : 0;
}
static inline int cd_unknown_time(int loaded, int remain, double pos, const cd_track *t)
{
    return loaded && remain && (!(pos >= -NS_LEAD_S && pos < 36000) || !t || !t->have || t->duration_pending || !(t->len_s > 0 && t->len_s <= 36000));
}
void cd_track_make(const ns_track *t, cd_track *o);
typedef struct {
    int deck, loaded, master, on_air, quantize, mode, remain;
    int wave_rgb;
    int tone, sync, detached;
    int fits;                    /* its key goes with the other deck's, as the deck's own BROWSE has it: the word "Key" is green */
    uint32_t target_ms, target_rgb; /* milliseconds +1, or zero in the dark half */
    int armed, dark;             /* the pads that blink (shared.h), and which of them are in their dark half now */
    int range;                   /* the tempo fader's: 6, 10, 16, 100 (WIDE), 0 not known */
    double pos_s, bpm;
    float rate; /* same position report, zero if unavailable */
    int loop; double lp_in_s, lp_out_s;
    int lp_num, lp_den;          /* its length in beats, 0 not known */
    int heard_ms;                /* the place on the map that is or was listened to (LINK CUE), + 1; 0 none */
    int jump2_first;            /* official switch swaps jump lengths, never the active page */
    ns_bank bank;                  /* checked in live rendering, zero for offline file previews */
    unsigned down;               /* the pads that are pressed, bit k: pad k + 1 */
    char title[128], artist[128];
    char error[64];              /* what the deck itself says in this one's field: "E-8302: CANNOT PLAY TRACK"; "" nothing */
    int sel;                     /* 4 DECK, 2/4 DECK: the deck its side shows */
    int mid;                     /* 2/4 DECK's small card: with the key and ON AIR, of Remain and Time only the one that runs */
    int wait, wait_ms;           /* LD_*: what the map shows instead of the track's (scene.h); and since when */
    /* eject and key shift (ctl.h); all 0: nothing of them shows. 4 DECK's card takes only eject: its key is in the wave's column */
    int eject;                   /* 0 not shown, 1 can, 2 cannot (greyed), 3 asking */
    int key_open;                /* 1: the arrows left and right of the key */
    int shift, shift_known;      /* the deck's key shift in semitones; known: the key can be touched */
    int busy;                    /* a press is on its way: the arrows a little dimmed */
    int land;                    /* the fader lands on whole BPMs: the sign beside the digits is green, else grey */
    int hundredths;              /* 0: original one-decimal painter. Otherwise the live BPM in hundredths, for the number alone. */
    int mt_off;                 /* verified MASTER TEMPO off, never inferred from missing data */
    stem_map stems;
    unsigned stem_pads;
} cd_in;
/* EP147 154f3a4 -> BpmState +a8 -> 1f185cc..63c. The widget rounds
 * from integer hundredths, so 126 at +4.80% shows 132.1. */
static inline int cd_tenths(double bpm)
{
    return ((int)lrint(bpm * 100) + 5) / 10;
}
/* Cache the displayed digit as well as the live tempo used for pitch.
 * A half-even hundredth can flip within the same thousandth. */
static inline uint64_t cd_bpm_key(double bpm)
{
    return bpm > 0 && bpm < 1000 ? (uint64_t)(bpm * 1000) << 16 | (unsigned)cd_tenths(bpm) : 0;
}
/* Require a real PadState. The fallback LEDs can be recoloured by the
 * core and a remembered button does not identify a page. */
static inline unsigned cd_stem_page(stem_view v, int raw)
{
    const int page = v.pads & NS_SP_PAGE2 ? PM_BEATLOOP2 : PM_BEATLOOP;
    return raw == page+1 ? v.pads : 0;
}
static inline int cd_stem_live(const cd_in *in, const cd_track *t)
{
    return in->loaded && t && t->have && !t->service && !t->stream && in->wait == LD_LIVE &&
           in->stems.tag && (in->stem_pads & NS_SP_ON) &&
           in->mode == (in->stem_pads & NS_SP_PAGE2 ? PM_BEATLOOP2 : PM_BEATLOOP);
}
/* On restart PadState can already say Beat Loop while card_details
 * still withholds this track. Either loop page can belong to Stems.
 * Let the shelf and waves progress, with just the pads left blank. */
static inline int cd_first_mode(int *known, int mode, int wait, int pending)
{
    if (!*known) {
        if (mode == PM_UNKNOWN ||
            ((mode == PM_BEATLOOP || mode == PM_BEATLOOP2) && (wait == LD_WORDS || wait == LD_HOLD || pending)))
            return PM_PENDING;
        *known = 1;
    }
    return mode;
}
/* One history per deck, owned by the cards thread. Around a rounding
 * boundary keep the previous digit for another 0.0005 BPM on each side.
 * The percentage and the wave still have the original live double. */
typedef struct { uint32_t gen; int value; } cd_readout;
static inline void cd_precision(cd_in *in, cd_readout *r, uint32_t gen, int two)
{
    int q = 0;
    if (two && in->loaded && in->bpm > 1 && in->bpm < 1000) {
        const double scaled = in->bpm * 100;
        if (r->gen == gen && r->value && scaled > r->value - .55 && scaled < r->value + .55)
            q = r->value;
        else q = (int)(scaled + .5);
    }
    r->gen = gen;
    r->value = in->hundredths = q;
}
enum { CP_PADS, CP_HEAD, CP_TIME, CP_KEY, CP_BPM, CP_MAP, CP_N };
typedef struct { short x, y, w, h; } cd_rect;
#define CD_BPM_BOX  ((cd_rect){ 459, 105, 154, 103 })
#define CD4_BPM_BOX ((cd_rect){ 489, 9, 127, 112 })
extern const cd_rect CD_PART[CP_N];
/* what lies outside the parts, in two halves (bits of cd_card.gaps): copied from the new ground when the track changes */
typedef struct { uint8_t half; cd_rect r; } cd_gap;
#define CD_NGAP 7
extern const cd_gap CD_GAP[CD_NGAP];
typedef struct { uint32_t px[CD_H][CD_W], bg[CD_H][CD_W]; int bg_ok; uint64_t was[CP_N];
                 uint32_t ctl;   /* what of the controls is drawn: a change of it is drawn in one call */
                 uint8_t tag;
                 uint8_t stem_page; /* actually painted, including during incremental loads */
                 uint8_t owed;   /* halves still to be copied */
                 uint8_t gaps;   /* set by cd_step: with bit CP_N, the halves copied now; 0: the whole card */
} cd_card;
/* draws the parts that differ from what the card shows; bit p of the result: part p changed; bit CP_N: see gaps. most: at most so
 * many parts (the rest at the next call), time first. A new ground on a card already drawn takes a call of its own, which shows
 * nothing; a half of the gaps counts as a part. Only a card never drawn is drawn whole at once. */
unsigned cd_step(cd_card *c, const cd_in *in, const cd_track *t, int most);
/* 4 DECK: the small card, NS4_CARD_W x NS4_CARD_H, in the top rows of a cd_card. The same answer as cd_step, with its own
 * parts; a new track (or selection) is drawn whole at once (bit CP_N, gaps 0): a third of the large card, one area */
enum { C4_HEAD, C4_TIME, C4_BPM, C4_MAP, C4_N, C4_AIR = C4_N /* only with in->mid: the number's block, with ON AIR at its edge */, C4_ALL };
extern const cd_rect CD4_PART[C4_ALL];
unsigned cd4_step(cd_card *c, const cd_in *in, const cd_track *t, int most);
/* 2/4 DECK: a side's pads, on a strip of their own above the small cards, in the top rows of a cd_card. Bit CP_PADS: they changed; CP_N: never drawn before, all of it */
#define CDP_H 94
unsigned cdp_step(cd_card *c, const cd_in *in, const cd_track *t);
/* for a change of track, out of sight: the map's part of a card, ready to be shown in one go. in->wait LD_LIVE: the map of t; else that state, t not used */
void cd_map_cell(cd_card *c, const cd_in *in, const cd_track *t, int four);
extern const unsigned char *cd_atlas; /* the scene's letters (atlas_bits.h), for load_map's words: the very same ones as on the lane */
#endif
