/* SPDX-License-Identifier: GPL-3.0-only
 * next-screen: what the mod (inside EP147) and its program share, in RAM only (/dev/shm). */
#ifndef NS_SHARED_H
#define NS_SHARED_H
#include "inner_flags.h"
#include <stdint.h>
#define NS_SHM   "/dev/shm/next-screen.shm"
#define NS_STAT  "/dev/shm/next-screen.stat"
#define NS_LOG   "/dev/shm/next-screen.log"
#define NS_BIN   "/dev/shm/next-screen.bin"
#define NS_NEXT  "/dev/shm/next-screen.next" /* a newer program to try, if someone put one there (test days) */
#define NS_TITLE "next-screen-window"
#define NS_BTITLE "next-screen-browse" /* the Browse screen's own window (brrun.h): from under its stock header, 70 px high, to the bottom */
#define NS_BWY 70
/* a small window over the stock header while the stock INFO panel is open under our picture: it hides EDIT RATING (x 792 to 902, a finger there is the
 * mod's) and draws our X where the stock X is (1224 to 1272, a finger there is the deck's own). Two places of it are seen, the rest is the stock header */
#define NS_ITITLE "next-screen-info"
#define IN_HEAD_X 792
#define IN_HEAD_W 488
#define IN_HEAD_H 50
#define IN_HEAD_W0 110
#define IN_HEAD_X1 432
/* the same X over BROWSE's stock header, where the "i" stands that opened INFO and closes it (28 x 28 at 1234,20: seen in the emulator, 2026-12-27): a finger there is the deck's own */
#define NS_XTITLE "next-screen-x"
#define IB_XX 1224
#define IB_XW 56
#define IB_XH 60
/* our strip over the left part of the stock header (top.h, toprun.h), a window of its own; the shape says which part of it is seen: TOP_HW rows on WAVEFORM, all on BROWSE */
#define NS_TTITLE "next-screen-top"
#define TOP_W 915
#define TP_BANNER 3 /* full-width, display-only header warning */
#define TOP_H 70
#define TOP_HW 50
#define NS_MAGIC 0x4e534339u
enum { NS_ST_NONE, NS_ST_STARTING, NS_ST_RUNNING, NS_ST_FAILED };
/* the window: WAVEFORM from under the header to above the hot cue names */
#define NS_W 1280
/* two pictures: [0] the upper part, over the stock screen's own waveforms; [1] all of design D under the stock
 * header: the waveforms, and the decks' cards below them (cards.h). The header stays the stock one: with it covered, all
 * that EP147 paints lies hidden, and the deck's X server then takes a slow way through the processor (70 % of a core, 28 frames a second instead
 * of 59; b.sr's deck, 2026-12-26). The lanes and
 * what follows count from the live part's top */
/* [2] WAVEFORM 4 DECK, the whole screen: four lanes and four small cards. The window is [1]'s own, so the program changes
 * between [1] and [2] while it runs; the live part is taller */
typedef struct {
    int wy, wh;                  /* the window on the screen: x 0, NS_W wide */
    int y, h;                    /* its live part, drawn anew each frame (rows of the screen) */
    int ly[4], lh, top, bot;     /* the lanes, top to bottom; the waveform's zone in a lane */
    int ring, ring_r, squares;   /* in the side panel, from the lane's top */
    int tempo, handle0, handle1, fx;
    int lanes;                   /* 2 or 4 */
} ns_geo;
static const ns_geo NS_GEO[3] = {
    { 72, 412, 72, 412, { 2, 208 }, 200, 24, 176, 108, 51, 179, 191, 175, 236, 183, 2 },
    { 50, 750, 50, 374, { 0, 189 }, 184, 23, 161, 101, 47, 163, 172, 156, 217, 164, 2 },
    { 50, 750, 50, 476, { 0, 118, 236, 354 }, 114, 17, 95, 0, 0, 0, 0, 204, 264, 212, 4 },
};
/* The screen's layout, ns_shared.decks: 2 on 2 DECK, 4 on 4 DECK, NS_24 on 2/4 DECK: [1]'s two lanes and its pads, and under them [2]'s four small cards. */
#define NS_24 3
/* the four small cards are there (in the whole picture) */
static inline int ns_small(int decks) { return decks == 4 || decks == NS_24; }
/* which picture: whole as asked in the menu, decks as the screen shows */
static inline int ns_pic(int whole, int decks) { return whole != 1 ? 0 : decks == 4 ? 2 : 1; }
/* 4 DECK: the deck's column in a lane (its number's block and, with the panel open, key, jump, loop) */
#define NS4_SPINE_W 36
#define NS4_COL_W 134
static const int NS4_ORDER[4] = { 2, 0, 1, 3 }; /* the decks from the top, as the stock screen has them: 3 1 2 4 */
/* 4 DECK: the cards, deck 1 and 2 above 3 and 4; screen pixels */
#define NS4_CARD_W 625
#define NS4_CARD_H 130
static const int NS4_CARD_X[4] = { 12, 643, 12, 643 }, NS4_CARD_Y[4] = { 526, 526, 662, 662 };
/* Remain / Time on a 4 DECK card: a tap here (in the card) is the program's */
#define NS4_REMAIN_X0 180
#define NS4_REMAIN_X1 305
#define NS4_REMAIN_Y0 26
#define NS4_REMAIN_Y1 56
#define NS_FX_HOLE 1050 /* the stock BEAT FX panel, its handle included: x from here */
/* our panel's handle (design D), in window coordinates: panel open, closed */
#define NS_PANEL_W 132
#define NS_HANDLE_W 34
#define NS_ZOOMS 6
/* pixels in each of the panel's frames: with 5, 5/2, 5/4 ... 5/32 a pixel is 1/2, 1, 2, 4, 8, 16 columns (1/150 s), as on the stock screen, to
 * 1.3 %. (3 and 1 for the second and third were whole pixels, but 20 % off, and b.sr saw it at once, 2026-12-26.) */
static const uint8_t NS_ZOOM_NUM[NS_ZOOMS] = { 5, 5, 5, 5, 5, 5 }, NS_ZOOM_DEN[NS_ZOOMS] = { 1, 2, 4, 8, 16, 32 };
typedef struct {
    uint32_t seq;      /* odd while the mod writes (seqlock, one writer) */
    int32_t loaded, playing;
    double pos_s, bpm;
    int64_t pos_ns;    /* CLOCK_MONOTONIC when pos_s was first seen */
    int32_t lp_ok, lp_active, lp_slip, lp_num, lp_den;
    int32_t on_air, bj_ok, bj_num, bj_den, lead; /* companion only: negative position from validated direct memory */
    double lp_in_ms, lp_out_ms;
    double len_s;      /* -1 not known */
    int32_t pad_mode; /* PadState + 1, 0 unknown */
    int32_t range; /* range: the tempo fader's, % (100 = WIDE), 0 not known */
    char file[256];    /* the loaded file's name without its extension */
    char title[128], artist[128];
} ns_deck;
#define NS_LEAD_S 300 /* Extended Lead-In, core spin_back.c */
static inline int ns_position(const ns_deck *d)
{
    /* The SDK's -1 is unknown. A direct -1 is exactly one second before the start. */
    return d->loaded == 1 && d->pos_s >= (d->lead ? -NS_LEAD_S : 0) && d->pos_s < 36000;
}
/* a tap: how many so far, screen y, x, in one word */
static inline uint64_t ns_tap(uint32_t n, int x, int y) { return (uint64_t)n << 32 | (uint64_t)(uint16_t)y << 16 | (uint16_t)x; }
static inline uint32_t ns_tap_n(uint64_t t) { return (uint32_t)(t >> 32); }
#define NS_TAP_PIC 0x4000 /* in x: the finger landed on our WAVEFORM picture, with nothing over it (land(), route 2): only such a one may open or press what lies there (the BEAT FX tab and panel, GRID ADJUST) */
static inline int ns_tap_pic(uint64_t t) { return (int)(t >> 14 & 3) == 1; }
static inline int ns_tap_x(uint64_t t) { return ns_tap_pic(t) ? (int)(t & 0x3fff) : (int16_t)(t & 0xffff); }
static inline int ns_tap_y(uint64_t t) { return (int16_t)(t >> 16 & 0xffff); }
/* Where a deck was lately, by the deck program's own memory: one spot a block of its sound (64 samples, 1.45 ms), as far as the mod's thread saw them. ns: when that place is told, on the same
 * footing as pos_ns above: what the two say differs by less than half a pixel while a deck plays (deckplace.h, DP_LATE_NS) */
typedef struct { int64_t ns; double pos_s; float v, tempo; } ns_spot; /* v: the speed the deck goes FOR: under a hand it runs ahead of the one it has. tempo: the fader's (or SYNC's): 1.02 = +2 % */
#define NS_SPOTS 64 /* 93 ms at the least: the picture is for 50 ms before the present at the most (Waveform delay 100 ms) */
typedef struct {
    uint32_t seq;      /* a seqlock of its own, as ns_deck's */
    int32_t way;       /* 1: to be believed. 0: it cannot be read now, or not on this firmware: the core's word (ns_deck) */
    uint32_t n, pad;   /* how many spots so far, the newest is at[(n - 1) % NS_SPOTS]. 0: the deck holds no track */
    double pos_s; int64_t pos_ns; /* the newest place, and since when it is that */
    ns_spot at[NS_SPOTS];
} ns_place;
/* A finger belongs to the picture that it touched. Each picture with places for a finger has a word here, its identity: its painter takes it away (0) BEFORE anything that a finger could mean
 * there changes, and gives the next number AFTER the X server has shown the new one, also for A -> B -> A. The mod copies the word beside the landing; who acts asks whether it is still so.
 *
 * WAVEFORM has one for each deck (NS_WAVE + deck): the places that are about that deck. A track that comes on deck 2, a deck that starts, are nothing to a finger on deck 1's card.
 * Bits 4..16: which places there are (ns_layout, NS_PANEL ..). Bits 17..31, NS_SAYS: what its buttons said, for whoever reads the tap; a change of those alone takes nothing away: "+" is one step
 * up after another step too.
 *
 * NS_TOOK is no picture: a tap that was taken from the picture it landed on, on its way to the stock button. Our own answer to it (the panel slides, the question closes) changes that picture at
 * once, for the DJ must not wait, and must not cancel it. It holds as long as the layout, our screen and the deck's track do; what EP147 itself has under the pointer the engine asks before each press */
enum { NS_WAVE = 1 /* .. 4 */, NS_LIST = 5, NS_KEYS, NS_GRID, NS_TOP, NS_GL, NS_FACES, NS_TOOK = NS_FACES };
#define NS_SAYS 0xfffe0000u
typedef struct { uint64_t word, id; int64_t at; } ns_contact;
#define NS_TAPS 32
typedef struct {
    uint32_t in, out, lost;
    /* Former alignment gap. Only touch.stock uses these. The reader
     * recognises SOURCE, the painter confirms the core's docked preview. */
    uint8_t source, preview;
    ns_contact q[NS_TAPS];
} ns_queue;
typedef struct {
    uint64_t face[NS_FACES], cards[4]; /* WAVE has two painters: the drawing thread and the cards' */
    int64_t since[NS_FACES], cards_at[4], uncovered, play_at[4];
    ns_queue taps, stock;
    uint64_t id;
    int64_t at;
    uint32_t lights; /* both sides from one LED frame */
    uint32_t tracks[4], wave_tracks[4], grid_tracks; /* the loader counts each deck's; those that the cards, and GRID ADJUST of its deck, are about */
    uint32_t play[4]; /* changes on every observed play transition. Low bit playing, bit 1 known */
    uint32_t writing, ready, cover; /* BROWSE has begun to show, through the handover */
    uint32_t relay; /* the engine can give a finger on to the stock screen (press.c, stock_finger()). 0: what our picture shows of it is the deck's own, as before 0.13 */
    uint32_t glass; /* a finger of the stock screen's may be down: Browse does not begin to show (brrun.c). Whoever comes first of the two: each says it (this, cover) before it looks at the other */
    uint32_t over; /* a message card of ours lies over WAVEFORM, from before it is seen until it is gone */
    uint32_t fingers[3]; /* for the log: how many landed that the core offered us; of those, that the stock screen got; that nobody got. None at all for minutes: the core has lost the panel */
    uint32_t pilot; /* former tail padding, SHORTCUT row values from the UI thread */
} ns_touch;
static inline int ns_kind(uint64_t id) { return (int)(id & 15); }
static inline uint64_t ns_picture(int kind, uint32_t n, unsigned places)
{
    return (uint64_t)n << 32 | (uint64_t)places << 4 | (unsigned)kind;
}
/* One producer, one consumer. A full queue loses the new tap, never part of
 * another tap. The consumer sees the break before accepting any more. */
static inline void ns_send(ns_queue *q, ns_contact c)
{
    const uint32_t i = __atomic_load_n(&q->in, __ATOMIC_RELAXED);
    if (i - __atomic_load_n(&q->out, __ATOMIC_ACQUIRE) >= NS_TAPS) {
        __atomic_fetch_add(&q->lost, 1, __ATOMIC_RELEASE);
        return;
    }
    q->q[i % NS_TAPS] = c;
    __atomic_store_n(&q->in, i + 1, __ATOMIC_RELEASE);
}
static inline int ns_next(ns_queue *q, ns_contact *c, uint32_t *lost)
{
    const uint32_t i = __atomic_load_n(&q->out, __ATOMIC_RELAXED);
    const uint32_t end = __atomic_load_n(&q->in, __ATOMIC_ACQUIRE);
    const uint32_t gap = __atomic_load_n(&q->lost, __ATOMIC_ACQUIRE);
    if (*lost != gap) {
        *lost = gap;
        __atomic_store_n(&q->out, end, __ATOMIC_RELEASE);
        return -1;
    }
    if (i == end) return 0;
    *c = q->q[i % NS_TAPS];
    __atomic_store_n(&q->out, i + 1, __ATOMIC_RELEASE);
    return 1;
}
/* Two queues with a producer each, the earlier one first. One whose turn is over (its thread was away while a later one was taken) is thrown away: rather a letter
 * less than two that have changed places */
typedef struct { uint32_t lost_a, lost_b; int64_t last; } ns_turns;
static inline int ns_head(const ns_queue *q, ns_contact *c)
{
    const uint32_t i = __atomic_load_n(&q->out, __ATOMIC_RELAXED);
    if (i == __atomic_load_n(&q->in, __ATOMIC_ACQUIRE)) return 0;
    *c = q->q[i % NS_TAPS];
    return 1;
}
static inline int ns_either(ns_queue *a, ns_queue *b, ns_turns *t, ns_contact *c)
{
    ns_contact x, y;
    while (ns_head(b, &y) && !(ns_head(a, &x) && x.at <= y.at)) {
        if (ns_next(b, c, &t->lost_b) != 1) return -1;
        if (c->at < t->last) continue;
        t->last = c->at;
        return 1;
    }
    const int r = ns_next(a, c, &t->lost_a);
    if (r == 1) t->last = c->at;
    return r;
}

/* LoadState is independent of the SDK deck cache. The feeder only
 * publishes changes, under a separate sequence counter. gate is the
 * one-word veto for the picture and for a late press. */
#define NS_NOT_FAILED UINT32_MAX /* ns_load.failed: the deck's own words are gone */
#define NS_SOUND 256u
#define NS_NATIVE 0x80000000u
/* Fixed mailboxes, one writer (the feeder). A bucket packs V/M/B/D in
 * ascending bytes. seq covers replacement, never a knob or pad change.
 * No azstem address crosses the process boundary. */
#define NS_PEAKS 65536
/* High 16 bits of mix, zero without a verified stems page. Low nibble
 * lights pads 5-8, bits 8-11 are the stems present on this track. */
enum { NS_SP_ON = 16, NS_SP_PAGE2 = 32, NS_SP_FX = 64, NS_SP_PRESENT_SHIFT = 8 };
typedef struct {
    uint64_t mix;
    int64_t checked;
    uint32_t seq, load, count, track;
    uint32_t peak[NS_PEAKS];
} ns_stems;
typedef struct { uint64_t media; uint32_t id, tail; } ns_tid;
enum { ID_EMPTY, ID_WAIT, ID_ROW, ID_COPY, ID_TRACK, ID_NAME, ID_FAILED, ID_BLIND };
typedef struct {
    uint32_t gen, phase;
    int64_t at, ready;
    ns_tid tid;
    char file[192 + 1024]; /* TrackID's path if known, or ID_NAME's file */
    uint32_t oversized; /* core returned a cut path, never a source */
    uint32_t copy;  /* the reader may sleep through the entire ID gap */
} ns_order;
typedef struct {
    uint64_t gate;
    uint32_t seq, failed, wave, sdk, conflict, uncertain, retry;
    uint32_t faults; /* failed LoadState or TrackID samples, in the old padding */
    union { ns_order order; uint64_t words[sizeof(ns_order)/8]; };
} ns_load;

/* A second, in-process reader also consumes these orders. The payload
 * is published atomically so a racing copy is safe to discard. */
static inline unsigned ns_order_get(const ns_load *l, ns_order *p)
{
    const unsigned q = __atomic_load_n(&l->seq, __ATOMIC_ACQUIRE);
    if (!q || (q & 1)) return 0;
    for (unsigned j = 0; j < sizeof *p/8; j++) {
        uint64_t word = __atomic_load_n(&l->words[j], __ATOMIC_RELAXED);
        __builtin_memcpy((char *)p + j*8, &word, 8);
    }
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    return q == __atomic_load_n(&l->seq, __ATOMIC_RELAXED) ? q : 0;
}

/* The UI publishes one snapshot per deck. Readers never infer a cue
 * from the wording of a label. All payload words are atomic too. */
#define NS_PILOT_REFUSAL 3u
typedef struct {
    uint32_t gen, state, icon, chip;
    int32_t count;
    char words[40], suffix[16];
    uint32_t pad, since, target_ms, target_rgb, part; /* pad and ms +1, part in millionths of destination phrase */
} ns_pilot_view;
typedef struct { uint32_t seq, word[sizeof(ns_pilot_view)/4]; } ns_pilot_slot;
static inline void ns_pilot_put(ns_pilot_slot *p, const ns_pilot_view *v)
{
    const unsigned q = __atomic_load_n(&p->seq,__ATOMIC_RELAXED);
    __atomic_store_n(&p->seq,q+1,__ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    for (unsigned i=0;i<sizeof *v/4;i++) {
        uint32_t w;
        __builtin_memcpy(&w,(const char *)v+4*i,4);
        __atomic_store_n(&p->word[i],w,__ATOMIC_RELAXED);
    }
    __atomic_store_n(&p->seq,q+2,__ATOMIC_RELEASE);
}
/* Optional, fileless phrase map for Phrase Pilot. No program pointers or
 * weights in the mod. Beat numbers start at 1, ms include the live offset.
 * The first entry is the origin. jump marks the higher-confidence subset
 * for diagnostics. A manual press follows the displayed starts in order.
 * confidence is for an exact start, drop for a Build/Break -> Drop. */
#define NS_WAVE_RUNS 64
#define NS_WAVE_BEATS 1400
static inline int sw_remote(unsigned m) { return m == 4 || m == 6 || m == 7 || m == 8 || m == 11; }
/* Provider addresses are equality tokens only. Never dereference a word
 * from the shared page. Re-discover the live owners independently. */
typedef struct {
    uint64_t uso, content, data, bars;
    int64_t offset;
    uint32_t version, rate;
    int count, nbar;
} ns_wave_provider;
typedef struct {
    ns_tid id;
    uint64_t info, stamp;
    uint32_t serial, media;
    int duration;
    uint32_t reserved;
    ns_wave_provider grid, bands;
} ns_wave_source;
typedef struct {
    uint32_t ms;
    uint16_t beat;
    uint8_t fam, jump;
    float confidence, drop;
} ns_wave_edge;
typedef struct {
    uint32_t n, end_beat;
    ns_wave_edge edge[NS_WAVE_RUNS];
    uint32_t version, order, picture, reserved;
    ns_wave_source source;
    uint32_t ms[NS_WAVE_BEATS];
    uint8_t bar[NS_WAVE_BEATS];
} ns_wave_map;
typedef struct {
    uint32_t seq, gen;
    int64_t checked;
    uint32_t words[sizeof(ns_wave_map) / 4];
    uint32_t shown; /* drawing thread: the lane's displayed picture */
    uint32_t declined; /* reader: load generation with a completed rejection, for the label only */
} ns_wave_slot;

/* CurrentCues has one writer in the drawing process. Both the cards and
 * Pilot read the same deck, load and pad assignments without locking. */
typedef struct {
    uint32_t seq, order;
    uint64_t gate;
    int64_t at_ms;
    uint64_t pad[8];
    int32_t end_ms[8]; /* zero if there is no verified loop span */
} ns_bank_slot;

typedef struct {
    uint32_t magic, size;
    int64_t beat_ns;   /* the mod's heartbeat: the program ends when it stops */
    int32_t visible, lag_ms, zoom; /* zoom: 0..5, nearest first, the deck's own six levels (NS_ZOOM_*) */
    int32_t whole;     /* which picture (NS_GEO), fixed while the program runs */
    int32_t shown[2];  /* the deck each side shows, 0..3 */
    int32_t master[2];
    int32_t panel;     /* our side panel: 1 open, 0 closed */
    int32_t fx_open;   /* the stock BEAT FX panel: 1 open, 0 closed, -1 not known (then the stock one shows too) */
    int32_t scans, scanning; /* walks through the deck program's memory: how many so far, one runs now (for the log) */
    int32_t info_open; /* TRACK INFO is up: our own INFO panel shows (in_ready), or nothing of ours */
    int32_t decks;     /* the screen's layout: 2, NS_24, 4 (it took the padding before fx) */
    uint64_t fx;       /* the mixer's Beat FX report (fx_decode.h), as the frame filter told it last; see fx_n */
    /* the last lights frame as the deck program sent it (erp.h; a seqlock of its own) */
    uint32_t led_seq; int32_t led_len; uint8_t led[128];
    /* the performance pads, left and right: which are down (bit k: pad k + 1), and how often each was pressed so far */
    uint8_t pads[2];
    /* the Browse screen (they took the padding): want, the mod's: 0 the menu's row is off or it is a firmware we do not know, 1 yes, 2 keep up with it, but nothing
     * may show (the Mod Menu, TRACK INFO). Which view it is, the program sees by itself. beat, the program's: it moves while its window shows a picture, 0: the
     * window is there but nothing of it shows (its shape is empty) */
    uint8_t br_want, br_beat;
    int32_t br_pid;    /* the deck program's process */
    uint8_t pad_n[2][8];
    /* a tap on our window that is the program's to answer: ns_tap() */
    uint64_t tap;
    uint32_t fx_n;     /* how many of the mixer's frames the mod was given so far: fx is as good as they are, for the core may switch our filter off and not say so
                        * (prog/fx_src.h). 0: none, or an older mod that does not count (it took the padding) */
    uint32_t alive;    /* the program's heartbeat: counts its turns. It stands still: the program hangs, the mod gives the stock screen back */
    uint32_t gen;      /* one more each time the program starts, also when it starts itself anew: then its window is another one */
    uint32_t frames;   /* pictures shown so far (after the swap): the stock screen is held back only while this moves */
    ns_deck deck[4];
    int32_t state;     /* the program's: NS_ST_* */
    char err[112];
    uint8_t ctl_open;  /* the program's: arrows or a question are open on it, so every tap is for it, those on the panel's handle too */
    uint8_t in_ready;  /* the program's: it counts while the program can show the INFO panel in the place of the stock one (inrun.h). 0, or it stands
                        * still: our window goes while TRACK INFO is up, as it always did */
    /* the Browse screen again (they took the padding). view: which stock view the program finds on the screen, by the deck program's own word, which comes sooner
     * than the core's: 1 WAVEFORM, 2 one that our Browse is about to draw, 4 it does (with br_beat: it is on the screen), 3 the same, but the stock screen has to show there,
     * 0 another or not known; look moves with each look at it, so a view told long ago is not believed. up, the mod's: the window is where it can be seen */
    uint8_t br_view, br_look, br_up;
    /* a message of the stock program (the program's word, msgrun.h): 0 none, 1 a warning in the header's strip: the program cuts the top off its
     * window, 2 something else that the DJ is meant to see: the mod takes our window away. beat counts observations. No fresh observation means stock */
    uint8_t msg, msg_beat;
    uint8_t look;      /* how it is drawn (prog/fine.h): 0 as always, 1 finer; fixed while the program runs, as whole is */
    /* for the presses on the stock program's own buttons (prog/press.h); they took the padding at the end, so an older mod leaves them 0: nothing
     * is pressed then. finger: 0 not told (an older mod, or a firmware whose memory we do not know), 1 none, 2 one is on the screen and
     * the mod holds it; pass: how many landed that the deck program got (those it sees itself: stock_map.h); up: our window is up;
     * hold: the program's, it moves while a press is under way: no new finger goes to the deck program meanwhile */
    uint8_t pr_finger, pr_pass, pr_up, pr_hold;
    /* our strip over the stock header. up, the mod's: its window lies there; show, the program's: what of it is seen: 0 nothing, 1 WAVEFORM's (a finger on it is the program's),
     * 2 BROWSE's (each button lies on the stock's own: the finger is the deck's); beat, the program's: moves while show is true */
    uint8_t top_up, top_show, top_beat, slow; /* slow, the mod's: touches that took too long, of this EP147 (next-screen.c: SLOW_NS) */
    /* INFO lies over the list of our BROWSE (ns_ib(), the program's word): a finger on it is nobody's, and of the headings, which are not the stock ones there, only the part x0..x1 is the
     * deck's: there ours and the stock one mean the same. 0: it does not */
    uint32_t br_ib;
    /* LINK CUE preview: the stock overview waveforms that lie under ours on 2 DECK, left and right (ns_box; the program's word, heardrun.h). A finger that lands in one
     * is the deck's (land() in next-screen.c). at: when the program last saw them there; older than NS_BOX_NS it is not believed. 0: there is none */
    uint64_t box[2];
    int64_t box_at;
    /* a finger that the mod holds, for the stock overview under our small waves (prog/fingers.h, press.c: hear()): where it landed and where it is now, one word each: 16 bits which landing,
     * bit 31 down, y, x. n moves with each word (the program sleeps on it: a futex); beat: while it is down, the mod's threads turn */
    uint64_t landed, finger;
    uint32_t finger_n, finger_beat;
    /* A stock button held by the program. Release 1 (overview) in place,
     * 2 (ordinary), 3 (MY TAG stroke) and 4 (Reset) away from the target.
     * 5 (SOURCE) releases in place, like an overview. */
    uint8_t pr_down, pr_rescued;
    /* Former padding. A held list is visible but takes no gestures.
     * SEARCH can still have an independently verified keyboard. */
    uint8_t br_block;
    uint8_t jump2_first; /* last byte of padding, core toggle, read-only */
    /* a small window of the stock program over the list of our BROWSE, drawn by us (prog/brwin.h; ns_win(), the program's word): the rows of the screen in which a finger is the program's. 0: none */
    uint32_t br_win;
    uint8_t sheet; /* the program's: GRID ADJUST of ours lies over the pads (1) or over 4 DECK's lower cards (2): what is under it takes no finger */
    uint8_t bpm_two, bpm_taps, bpm_land; /* formerly padding. Mod publishes the saved choice, and a bit for each deck whose fader now lands on whole BPMs. Program counts accepted taps for the UI thread. */
    /* Former padding. header_epoch: a new view of the deck retires older touches on its header. */
    uint16_t pr_stroke; /* serial, high bit locks out new presses during rescue */
    uint8_t header_epoch;
    uint8_t msg_gap; /* former padding. Page walk alive but incomplete. */
    ns_place place[4]; /* where each deck is, straight from the deck program's memory (deckplace.h); deck[].pos_s stays the core's word */
    ns_touch touch;
    ns_load load[4];
    ns_queue thumbs; /* the letters of second thumbs on SEARCH's keyboard, from the mod's feeder; touch.stock has the first fingers', from the touch thread. ns_either() */
    ns_queue mytag; /* all events of a MY TAG finger, not just its landing */
    uint32_t pilot_call; /* worker: 1..4 only inside a firmware call */
    uint32_t pilot_slow[2]; /* the core counts each input filter separately */
    ns_pilot_slot pilot[4];
    uint8_t msg_banner; /* former padding. Verified WAVEFORM warning for the full-width card */
    /* Former padding. UI asks for Design A, renderer confirms after XSync.
     * Bit 7 of welcome_up blocks touches during map/unmap, alone = declined.
     * welcome_room is fixed at launch for the upper-only window. */
    uint8_t welcome, welcome_up, welcome_room;
    ns_wave_slot phrases[4]; /* reader publishes, renderer alone writes shown */
    /* Appended so every earlier offset stays put. The module and companion
     * check the size before use. msg_sample = monotonic ns | severity.
     * Each modal edge retires older landings, even across open-close. */
    int64_t msg_sample, revoked, core_guard;
    uint8_t straight; /* latched by the painter for all consumers of this frame */
    uint8_t pilot_external; /* stand-alone labels may be available */
    /* Former padding. The UI acknowledges each X window independently
     * for found_gen. The program confirms the first complete swap. */
    uint8_t window_found, picture_ready;
    uint32_t found_gen;
    ns_bank_slot bank[4];
    uint64_t br_values; /* read-only Column Edit cache, 0 on unknown cores */
    ns_stems stems[4];
#if BR_STEM_MARKS
    uint64_t br_stem_base; /* verified released core, 0 otherwise */
#endif
} ns_shared;
enum { NS_MODAL = 1, NS_CUTOFF = 2 };
#define NS_MSG_NS 400000000LL
static inline int64_t ns_guard(const ns_shared *s) { return __atomic_load_n(&s->core_guard,__ATOMIC_ACQUIRE); }
static inline int ns_message(const ns_shared *s, int64_t t)
{
    const int64_t sample = __atomic_load_n(&s->msg_sample,__ATOMIC_ACQUIRE);
    const int64_t age = t - (sample & ~3LL);
    if (!sample || !__atomic_load_n(&s->msg_beat,__ATOMIC_ACQUIRE) || age >= NS_MSG_NS) return 2;
    return (int)(sample & 3);
}
static inline void ns_revoke(ns_shared *s, int64_t t)
{
    int64_t old = __atomic_load_n(&s->revoked, __ATOMIC_ACQUIRE);
    while (old < t && !__atomic_compare_exchange_n(&s->revoked,&old,t,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) {}
}
static inline int ns_blocked(const ns_shared *s)
{
    if ((ns_guard(s) & 3) || __atomic_load_n(&s->msg_gap,__ATOMIC_ACQUIRE) || __atomic_load_n(&s->msg,__ATOMIC_ACQUIRE) >= 2) return 1;
    return __atomic_load_n(&s->msg_sample,__ATOMIC_ACQUIRE) &&
        ns_message(s,__atomic_load_n(&s->beat_ns,__ATOMIC_ACQUIRE)) == 2;
}
static inline int ns_live_contact(const ns_shared *s, int64_t at)
{
    const int64_t g = ns_guard(s), r = __atomic_load_n(&s->revoked,__ATOMIC_ACQUIRE);
    return !(g & 3) && (!g || at > g) && (!r || at > r) && !ns_blocked(s);
}
static inline uint64_t ns_gate(const ns_shared *s, int i) { return __atomic_load_n(&s->load[i].gate, __ATOMIC_ACQUIRE); }
static inline uint32_t ns_generation(const ns_shared *s, int i) { return (uint32_t)(ns_gate(s, i) >> 32); }
static inline int ns_confirmed(uint64_t gate) { return (uint32_t)gate == (ID_TRACK | NS_SOUND); }
static inline int ns_wave_current(const ns_shared *s, int i)
{
    if ((unsigned)i >= 4) return 0;
    const uint32_t wave = __atomic_load_n(&s->load[i].wave, __ATOMIC_ACQUIRE);
    const uint64_t gate = ns_gate(s, i);
    return wave != UINT32_MAX && (!(wave & NS_NATIVE) ? !gate :
           ns_confirmed(gate) && wave == (uint32_t)(gate >> 32));
}
static inline int ns_uncertain(const ns_shared *s, int i)
{
    return __atomic_load_n(&s->load[i].uncertain, __ATOMIC_ACQUIRE);
}
static inline int ns_pilot_get(const ns_shared *s,int d,ns_pilot_view *v)
{
    if ((unsigned)d>=4) return 0;
    const ns_pilot_slot *p=&s->pilot[d];
    unsigned q=__atomic_load_n(&p->seq,__ATOMIC_ACQUIRE);
    if (!q || (q&1)) return 0;
    for (unsigned i=0;i<sizeof *v/4;i++) {
        uint32_t w=__atomic_load_n(&p->word[i],__ATOMIC_RELAXED);
        __builtin_memcpy((char *)v+4*i,&w,4);
    }
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    const uint64_t gate=ns_gate(s,d);
    /* A current "Wait" or "Empty" can be the only feedback before
     * sound is confirmed. Never admit a destination on that basis. */
    const int reason = v->state==NS_PILOT_REFUSAL && !v->pad && !v->target_ms;
    return q==__atomic_load_n(&p->seq,__ATOMIC_RELAXED) && v->gen==(uint32_t)(gate>>32) &&
           (!gate || ns_confirmed(gate) || reason) && !ns_uncertain(s,d) && v->pad<=8;
}
static inline int ns_pilot_lit(const ns_pilot_view *v, int64_t now)
{
    unsigned half = ((uint32_t)(now/1000000)-v->since)/200;
    return (half&1u) == !!v->pad; /* pad starts dark, ordinary target lit */
}
/* One nonblocking read. Call again before using a queued target. Supply
 * the expected load generation and CLOCK_MONOTONIC ns. Ignore out on 0.
 * A dead/stalled reader cannot keep granting targets indefinitely. */
static inline int ns_wave_phrases(const ns_shared *s, int deck, uint32_t gen, int64_t now, ns_wave_map *out)
{
    if (!s || !out || (unsigned)deck >= 4 || !(gen & NS_NATIVE)) return 0;
    const ns_wave_slot *p = &s->phrases[deck];
    const ns_load *load = &s->load[deck];
    const uint32_t order = __atomic_load_n(&load->seq, __ATOMIC_ACQUIRE);
    const uint64_t gate = ns_gate(s, deck);
    const uint32_t seq = __atomic_load_n(&p->seq, __ATOMIC_ACQUIRE);
    const int64_t at = __atomic_load_n(&p->checked, __ATOMIC_ACQUIRE);
    if (!seq || !order || ((seq | order) & 1) || !ns_confirmed(gate) || gate >> 32 != gen || ns_uncertain(s, deck) ||
        at <= 0 || now < at || now - at > 4000000000LL ||
        __atomic_load_n(&p->gen, __ATOMIC_RELAXED) != gen) return 0;
    for (unsigned j = 0; j < sizeof *out / 4; j++) {
        uint32_t word = __atomic_load_n(&p->words[j], __ATOMIC_RELAXED);
        __builtin_memcpy((uint8_t *)out + 4*j, &word, 4);
    }
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if (out->version != seq || out->order != order ||
        out->end_beat > NS_WAVE_BEATS+1 || out->source.grid.count > NS_WAVE_BEATS ||
        seq != __atomic_load_n(&p->seq, __ATOMIC_RELAXED) || !__atomic_load_n(&p->checked, __ATOMIC_ACQUIRE) ||
        __atomic_load_n(&s->state, __ATOMIC_ACQUIRE) != NS_ST_RUNNING ||
        __atomic_load_n(&load->seq, __ATOMIC_RELAXED) != order ||
        __atomic_load_n(&load->conflict, __ATOMIC_ACQUIRE) == gen ||
        __atomic_load_n(&load->failed, __ATOMIC_ACQUIRE) == gen ||
        ns_gate(s, deck) != gate || ns_uncertain(s, deck) || out->n > NS_WAVE_RUNS) return 0;
    return (int)out->n;
}
static inline int ns_overview(const ns_shared *s, int i)
{
    if (!ns_wave_current(s, i) || ns_uncertain(s, i)) return 0;
    const uint32_t retry = __atomic_load_n(&s->load[i].retry, __ATOMIC_ACQUIRE);
    return !retry || retry != ns_generation(s, i);
}
static inline void ns_publish(ns_shared *s, int k, uint64_t id) { __atomic_store_n(&s->touch.face[k], id, __ATOMIC_RELEASE); }
/* The callback itself can be descheduled after sampling its clock.
 * Never grant it a picture completed after that sample. One writer
 * grants each face, and always revokes it before changing the pixels. */
static inline void ns_grant(ns_shared *s, uint64_t id, int64_t at)
{
    const int k = ns_kind(id);
    __atomic_store_n(&s->touch.since[k], at, __ATOMIC_RELEASE);
    ns_publish(s, k, id);
}
static inline uint64_t ns_face(const ns_shared *s, int k) { return __atomic_load_n(&s->touch.face[k], __ATOMIC_ACQUIRE); }
/* the low bits of WAVE, GL, GRID and TOOK */
static inline unsigned ns_layout(int decks, int a, int b)
{
    return (unsigned)(decks & 7) | (unsigned)(a & 3) << 3 | (unsigned)(b & 3) << 5;
}
/* Layout code 5 is the same four decks, in numerical order. It travels
 * with the frame, so even an in-flight tap cannot switch owners. */
static inline int ns_straight(const ns_shared *s) { return __atomic_load_n(&s->straight, __ATOMIC_ACQUIRE) == 1; }
static inline unsigned ns_layout_for(const ns_shared *s, int decks, int a, int b)
{
    return ns_layout(decks == 4 && ns_straight(s) ? 5 : decks, a, b);
}
static inline const int *ns_lanes(int straight)
{
    static const int numeric[4] = {0, 1, 2, 3};
    return straight ? numeric : NS4_ORDER;
}
static inline int ns_decks(uint64_t id) { const int n = (int)(id >> 4 & 7); return n == 5 ? 4 : n; }
static inline int ns_side(uint64_t id, int s) { return (int)(id >> (7 + 2 * s) & 3); }
enum { NS_PANEL = 1 << 7, NS_CTL = 1 << 8, NS_INFO = 1 << 9, NS_FX = 1 << 10, NS_BOX = 1 << 11, NS_SLIDE = 1 << 12, /* what the buttons said: */ NS_SAY = 1 << 13 };
enum { NS_BPM_READY = 1 << 9 }; /* WAVE only. Changing from loading to interactive requires a fresh picture, even on the same track. */
enum { NS_HEADER = 1 << 12, NS_HEADER_LIST = 1 << 11 }; /* of NS_TOOK: the stock header, which no picture of ours covers: what is seen there is what is there */
enum { NS_KEYED = NS_SAY /* the key has a place */, NS_KEY0 = NS_SAY << 1 /* no shift: the middle closes, else it resets */, NS_KEYLOW = NS_SAY << 2, NS_KEYHIGH = NS_SAY << 3 /* no step further */ };
static inline unsigned ns_said(uint64_t id) { return (unsigned)id >> 17; }
static inline int ns_same(uint64_t a, uint64_t b) { return a && !((a ^ b) & ~(uint64_t)NS_SAYS); }
static inline int ns_has(uint64_t id, unsigned flag) { return (id >> 4 & flag) != 0; }
static inline void ns_lights(const ns_shared *s, int shown[2], int master[2])
{
    const unsigned f = __atomic_load_n(&s->touch.lights, __ATOMIC_ACQUIRE);
    for (int i = 0; i < 2; i++) {
        shown[i] = f ? i + 2 * (int)(f >> i & 1) : __atomic_load_n(&s->shown[i], __ATOMIC_ACQUIRE);
        master[i] = f ? (int)(f >> (i + 2) & 1) : __atomic_load_n(&s->master[i], __ATOMIC_ACQUIRE);
    }
}
static inline int ns_fits(const ns_shared *s, uint64_t id)
{
    int shown[2], master[2];
    ns_lights(s, shown, master);
    return (id >> 4 & 127) == ns_layout_for(s, __atomic_load_n(&s->decks, __ATOMIC_ACQUIRE), shown[0], shown[1]);
}
static inline uint32_t ns_u32(const uint32_t *p) { return __atomic_load_n(p, __ATOMIC_ACQUIRE); }
static inline int ns_covered(const ns_shared *s)
{
    return __atomic_load_n(&s->br_up, __ATOMIC_ACQUIRE) && ns_u32(&s->touch.cover);
}
/* a tap taken from picture id, about deck (-1: none) */
static inline uint64_t ns_took(const ns_shared *s, uint64_t id, int deck)
{
    /* The load can start between checking a landing and taking it. Carry the
     * track the painter certified, never the incoming one. */
    const uint32_t track = deck < 0 ? 0 : ns_kind(id) == NS_GRID ? ns_u32(&s->touch.grid_tracks) :
        ns_kind(id) == NS_WAVE + deck ? ns_u32(&s->touch.wave_tracks[deck]) : ns_u32(&s->touch.tracks[deck]);
    return ns_picture(NS_TOOK, track, ((unsigned)id >> 4 & 127) | (unsigned)(deck + 1) << 7);
}
static inline int ns_track_is(const ns_shared *s, int d, uint32_t track)
{
    /* A feeder paused between the gate and the track count grants nothing. */
    return !(ns_u32(&s->load[d].seq) & 1) && !ns_uncertain(s, d) && ns_u32(&s->touch.tracks[d]) == track;
}
enum { NS_BLOCK_LIST = 1, NS_BLOCK_KEYS = 2, NS_BLOCK_ALL = 4 };
static inline int ns_current(const ns_shared *s, uint64_t id)
{
    const int k = ns_kind(id), took = k == NS_TOOK;
    if (ns_blocked(s) || !k || k > NS_TOOK || (!took && !ns_same(ns_face(s, k), id))) return 0;
    if (k == NS_LIST || k == NS_KEYS) return __atomic_load_n(&s->br_up, __ATOMIC_ACQUIRE) && __atomic_load_n(&s->br_beat, __ATOMIC_ACQUIRE) &&
        !(__atomic_load_n(&s->br_block, __ATOMIC_ACQUIRE) & (k == NS_LIST ? NS_BLOCK_LIST : NS_BLOCK_KEYS));
    if ((k == NS_TOP || (took && ns_has(id, NS_HEADER))) && __atomic_load_n(&s->msg,__ATOMIC_ACQUIRE)) return 0;
    if (took && ns_has(id, NS_HEADER)) {
        const int list=ns_has(id,NS_HEADER_LIST);
        if ((id>>32) != __atomic_load_n(&s->header_epoch,__ATOMIC_ACQUIRE)) return 0;
        return list ? __atomic_load_n(&s->br_up,__ATOMIC_ACQUIRE) && __atomic_load_n(&s->br_view,__ATOMIC_ACQUIRE)>=2 :
                      __atomic_load_n(&s->pr_up,__ATOMIC_ACQUIRE) && __atomic_load_n(&s->br_view,__ATOMIC_ACQUIRE)<2;
    }
    if (k == NS_TOP) return __atomic_load_n(&s->top_up, __ATOMIC_ACQUIRE);
    if (!__atomic_load_n(&s->pr_up, __ATOMIC_ACQUIRE) || !ns_fits(s, id)) return 0;
    if (ns_covered(s)) return 0;
    if (k == NS_GL) return 1;
    if (ns_u32(&s->touch.over)) return 0;
    if (took) { const int d = (int)(id >> 11 & 7) - 1; return d < 0 || (d < 4 && ns_track_is(s, d, (uint32_t)(id >> 32))); }
    if (k == NS_GRID) {
        const int d = (int)(id >> 11 & 3);
        if (!ns_track_is(s, d, ns_u32(&s->touch.grid_tracks)) || __atomic_load_n(&s->sheet, __ATOMIC_ACQUIRE) != 1 + (ns_decks(id) == 4)) return 0;
    } else {
        const int d = k - NS_WAVE;
        if (!ns_track_is(s, d, ns_u32(&s->touch.wave_tracks[d])) || !ns_same(__atomic_load_n(&s->touch.cards[d], __ATOMIC_ACQUIRE), id)) return 0;
    }
    return ns_same(ns_face(s, k), id); /* it may have gone while we asked */
}
static inline int ns_seen(const ns_shared *s, uint64_t id, int64_t at)
{
    if (!ns_live_contact(s,at) || !ns_current(s, id)) return 0;
    const int k = ns_kind(id);
    if (k >= NS_FACES || __atomic_load_n(&s->touch.since[k], __ATOMIC_ACQUIRE) > at) return 0;
    return k == NS_LIST || k == NS_KEYS || k == NS_TOP || k == NS_GL || (__atomic_load_n(&s->touch.uncovered, __ATOMIC_ACQUIRE) <= at && (k == NS_GRID || __atomic_load_n(&s->touch.cards_at[k - NS_WAVE], __ATOMIC_ACQUIRE) <= at));
}
/* The latest gesture has two readers (BROWSE and LINK CUE). Never the place of one with the picture of the next. Neither reader waits */
static inline ns_contact ns_landing(const ns_shared *s)
{
    const unsigned n = __atomic_load_n(&s->touch.writing, __ATOMIC_ACQUIRE);
    ns_contact c = { __atomic_load_n(&s->landed, __ATOMIC_RELAXED), __atomic_load_n(&s->touch.id, __ATOMIC_RELAXED), __atomic_load_n(&s->touch.at, __ATOMIC_RELAXED) };
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if ((n & 1) || n != __atomic_load_n(&s->touch.writing, __ATOMIC_RELAXED)) return (ns_contact){ 0 };
    return c;
}

static inline uint32_t ns_win(int y0, int y1) { return 1u << 31 | (uint32_t)(y0 & 0xfff) << 12 | (uint32_t)(y1 & 0xfff); }
static inline int ns_win_takes(uint32_t w, int y) { return w >> 31 && y >= (int)(w >> 12 & 0xfff) && y < (int)(w & 0xfff); }
static inline uint64_t ns_finger(unsigned n, int down, int x, int y) { return (uint64_t)(n & 0xffff) << 32 | (uint64_t)(down != 0) << 31 | (uint64_t)(y < 0 ? 0 : y & 0xfff) << 12 | (uint64_t)(x < 0 ? 0 : x & 0xfff); }
#define NS_BOX_NS 100000000LL
#define NS_BOX_PLAYS 1u /* only while its deck plays (a test: .opt's bit 32768); else on a deck that stands too, and there the stock program moves the track to the place (needle search) */
/* one word, so that it is never read half: the deck 0..3, x0 y0 inside, x1 y1 outside */
static inline uint64_t ns_box(int deck, int x0, int y0, int x1, int y1, unsigned how) { return 1ull << 63 | (uint64_t)(how & 1) << 50 | (uint64_t)(deck & 3) << 48 | (uint64_t)(x0 & 0xfff) << 36 | (uint64_t)(y0 & 0xfff) << 24 | (uint64_t)(x1 & 0xfff) << 12 | (uint64_t)(y1 & 0xfff); }
#define NS_IB_X 720 /* INFO's place, and the list's: rows of the screen */
#define NS_IB_Y 70
#define NS_IB_ROWS 129
#define NS_IB_Y1 702
/* NS_KEYS lives across result changes. NS_LIST must never lend its grant to
 * the keyboard while the page is changing or the keys are disabled. */
#define NS_LIST_KEYS (1u << 4)
#define NS_LIST_TAGS (1u << 5) /* NS_SAYS: scroll offset in the picture at landing */
#define NS_MT_LAND (1ull << 28) /* in mytag only */
#define NS_MT_AWAY_Y 260 /* gap above the rows: cancelling must travel >5 px vertically */
static inline unsigned ns_key_page(uint64_t id) { return (unsigned)(id >> 4) & 3; } /* 1 ABC, 2 numbers, 0 none */
#define NS_IB_KEYS (1u << 28) /* SEARCH's keyboard lies over its lower part, and is the deck's, each key */
#define NS_IB_KEYS_Y 518
#define NS_IB_PASS (1u << 29) /* a message of the stock program lies over all of it, and is for every finger */
static inline uint32_t ns_ib(int from_edge, int x0, int x1) { return 1u << 31 | (uint32_t)(from_edge != 0) << 30 | (uint32_t)(x0 & 0xfff) << 12 | (uint32_t)(x1 & 0xfff); } /* from_edge: the list has no menu at its left (TAG LIST) */
static inline int ns_ib_takes(uint32_t w, int x, int y) /* 1: a finger that lands there goes nowhere */
{
    if (!w || w & NS_IB_PASS || y < NS_IB_Y || y >= NS_IB_Y1 || x < (w >> 30 & 1 ? 0 : 103) || (w & NS_IB_KEYS && y >= NS_IB_KEYS_Y)) return 0;
    return x >= NS_IB_X || (y < NS_IB_ROWS && !(x >= (int)(w >> 12 & 0xfff) && x < (int)(w & 0xfff)));
}
static inline int ns_in_box(uint64_t b, int x, int y) { return b >> 63 && x >= (int)(b >> 36 & 0xfff) && y >= (int)(b >> 24 & 0xfff) && x < (int)(b >> 12 & 0xfff) && y < (int)(b & 0xfff); }
static inline int ns_box_deck(uint64_t b) { return (int)(b >> 48 & 3); }
static inline unsigned ns_box_how(uint64_t b) { return (unsigned)(b >> 50 & 1); }
#endif
