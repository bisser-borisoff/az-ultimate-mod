/* SPDX-License-Identifier: GPL-3.0-only
 *
 * next-screen: a new WAVEFORM screen for the XDJ-AZ, design D (docs/az-mods-2), its upper part. A program of ours
 * (prog/) draws it on the deck's graphics chip in a window over the deck program's screen; this mod starts it, tells it
 * what the decks do, and keeps the stock screen's own panels usable.
 *
 * The screen adjusts the fader with two decimals on (whole_run.h). Independently, pilot/ handles phrase jumps and armed cues. It reads the lights and
 * the mixer's report through the core, and, on the firmware it knows, each deck's place (deckplace.h), the loops, ON AIR and the BEAT JUMP size from the
 * deck program's memory (tabscan, as Phrase Pilot). The core's word on the place stands beside it, and is taken where the memory cannot be. RAM only (/dev/shm). Off at every start.
 *
 * Touches: our window hides stock controls, so a tap on it must not reach them (a hidden eject!). The mod takes every tap on
 * the window but those on the BEAT FX tab, which sits where the stock one is. 4 DECK is the other way round (on_touch4): the
 * touches go through, but those on our own handle and Remain / Time, and on a stock control hidden where we show another thing.
 * On 2 DECK a finger on the small wave of a card goes through as well: the stock overview lies under it, and does what it always did (heard()).
 * While the program presses one of the stock program's buttons (prog/press.h) no new finger goes through either, so that none comes between.
 * The stock TRACK INFO (INFO) stays under our window while the program shows its own INFO panel in the place of it (in_ready): every touch on our window is
 * ours then as well, on the panel and beside it. Of the stock header, that is seen above, EDIT RATING is covered by a small window of the program and a
 * finger there is taken; the stock X lies under our round one and is pressed by the finger itself. Without in_ready our window goes, as it always did.
 * BROWSE: every touch goes through; what we draw there stands where the stock controls are. But for INFO over the list (br_ib): its panel and the headings beside it, which are not
 * the stock ones, take the finger, and it goes nowhere; the rows, the header with the "i" (under our round X) and all else stay the deck's. The program has a window of its own for it, which
 * it shows and hides by its shape, for it sees the stock view change before the core does; a count that moves tells that it lives (browse_tick).
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <dlfcn.h>
#include <limits.h>
#include <pthread.h>
#ifdef __linux__
#include <linux/futex.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#endif
#include <sys/syscall.h>

#include "az2-screen.h" /* our fork of the core only */
#include "azmod-mod.h"
#include "deckplace.h"
#include "direct.h"
#include "erp.h"
#include "letgo.h"
#include "geometry.h"
#include "panel_track.h"
#include "playlist_hold.h"
#include "extras.h"
#include "prog/fx_decode.h"
#include "prog/fingers.h"
#include "prog/stage.h"
#include "shared.h"
#include "window.h"
#include "ns_image.h"
#ifdef NS_HOST_PAGE
#undef NS_SHM
#define NS_SHM getenv("NS_HOST_PAGE")
#endif
#include "stem_feed.h"
#include "loglinks.h"
#ifdef __linux__
/* Released 1.2.9 and local symbol build. The column cache and the four
 * atomic g_bl_vpage2 flags are independent, read-only data ranges. */
static int core_image(struct dl_phdr_info *lib, size_t size, void *arg)
{
    (void)size;
    const char *path = lib->dlpi_name;
    const char *name = path ? strrchr(path,'/') : NULL;
    char id[41];
    if (!path || strcmp(name ? name+1 : path,"azmod.so") || !ns_build(lib,id)) return 0;
    uintptr_t off = 0, vpage = 0;
    if (!strcmp(id,"30f92a16b84cffec56f672c4e987a26e5bb8861f")) off = 0x3c86d0, vpage = 0x1f4e28;
    if (!strcmp(id,"e2632e33193a404b0362428dda20b4bc19f8c672")) off = 0x3ca8a0, vpage = 0x1f7b40;
#if BR_STEM_MARKS
    if (off==0x3c86d0 && ns_segment(lib,0x1f14c8,0x623898-0x1f14c8,PF_R|PF_W))
        ((ns_shared *)arg)->br_stem_base=lib->dlpi_addr;
#endif
    if (off) ((ns_shared *)arg)->br_values = ns_segment(lib,off,512*288,PF_R|PF_W);
    if (vpage) stem_menu.vpage2 = (const unsigned *)ns_segment(lib,vpage,16,PF_R|PF_W);
    return 1;
}
#endif
#include "inner_touch.h"
#include "splash.h"
#include "welcome.h"
enum { FI_BACK=1, FI_ACK=2, FI_PLAY=4, FI_LOAD=8, FI_VIEW=16 };
static _Atomic unsigned first_input;
static _Atomic int s_spl_up;
#include "tabscan.h"
#include "tabwatch.h"
#include "thumbs.h"
#include "trackinfo.h"
#include "whole_bpm.h"
#include "whole_run.h"
#include "pilot/pilot.h"

#define MOD_ID "next-screen"
#define QUIET_MS 2500      /* after a track load no memory walk starts, and one that runs ends (as Phrase Pilot) */
#define FIRST_WALK_MS 8000
static const az_core_v1 *C;
static ns_shared *S;
#ifdef NS_FILM
#include "film_input.h"
static hi_page *hands;
static int on_jog(int bus, unsigned char *f, int len, void *u)
{
    (void)u;
    if (bus == AZ_BUS_DECK_IN) hi_frame(hands, HI_A, f, len, 0);
    return AZ_FRAME_OK;
}
#endif
/* the page is written by four threads here and by the program: every field of it goes whole, by these two */
#define GET(f) __atomic_load_n(&S->f, __ATOMIC_ACQUIRE)
#define PUT(f, v) __atomic_store_n(&S->f, v, __ATOMIC_RELEASE)
static int g_row_whole = -1, g_row_look = -1;
static ns_extras g_extras;
static int g_shift_grab = -1;
static _Atomic long g_knob_press_at, g_knob_back_at;
static _Atomic int g_knob, g_shift;
static int g_grab_stock;
static int g_row_decimals = -1, g_jump2 = -1;
#if BR_SHORT
static ns_queue bpm_choices;
#endif
static int g_row = -1, g_row_lag = -1, g_row_browse = -1;
/* the deck's own zoom, one ratio of two u16 for all decks (AZ-MODS wave_zoom.h): so the knob works here as on the stock screen */
#define FW_ZOOM 0x3f92028u
static _Atomic int g_zoom = 2;
static const int LAG[] = { 0, 20, 40, 60, 70, 80, 90, 100 };
static int have_program;
static _Atomic int g_run;                 /* the threads work while this is set */
static _Atomic int g_shown;               /* our window is up: taps on it are ours */
static _Atomic int g_msg;                 /* a message of the stock program (shared.h) */
static _Atomic int g_head;                /* the small window over the stock INFO header is up: EDIT RATING is not to be seen */
static _Atomic int g_top;                 /* the window of our strip over the header lies there; what of it is seen, the program says (top_show) */
static _Atomic int g_decks4;              /* the screen's layout is 4 DECK */
static _Atomic int g_fx_open = PT_UNKNOWN;
static _Atomic int g_panel = 1;
static _Atomic int g_alt[2]; /* from the lights */
static _Atomic uint64_t g_fx;             /* what the frame filters brought: the last word for the BEAT FX tab, how many frames; the pads down, each one's presses, how many frames */
static _Atomic uint32_t g_fx_n, g_pads, g_pads_n;
static _Atomic uint8_t g_pad_n[2][8];
static _Atomic long g_quiet_until, g_zone_ms = -100000;
static int g_fw;                          /* the firmware whose memory we know */
static tw_watch g_tw;
static _Atomic int g_way;                 /* to the loops, jump sizes, ON AIR and tempo ranges: 0 not found yet, 1 fixed pointers (direct.h), -1 still waiting */
static ti_watch g_ti;

#ifndef NS_CLOCK /* a test has its own */
static int64_t now_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000000LL + t.tv_nsec;
}
#endif
static long now_ms(void) { return (long)(now_ns() / 1000000); }
/* what the stock WAVEFORM screen shows, by the deck program's memory (watcher): the layout, 2 or 4, 0 not known; when it was last read; the BEAT FX panel is known */
static _Atomic int g_mem_decks, g_mem_fx;
static _Atomic int g_pad_mode[4];
static _Atomic long g_mem_ms = -100000;
#define MEM_MS 2000 /* the watcher can be kept off the processor for a while, in a load; the layout and the panel change by a finger only */
static int mem_fresh(void) { return now_ms() - atomic_load(&g_mem_ms) < MEM_MS; }
/* 2, NS_24, 4. The core tells 4 DECK from the others by the screen's pixels, up to a second late (mod_menu_overlay.c), and does not know 2/4 DECK from 2 DECK. So where the memory cannot
 * be read just now, what it said last holds as long as the core does not contradict it. 0: it is one of those two, and nobody knows which: the stock screen shows. (Another firmware, whose
 * memory we do not know at all: 2 DECK then, as ever) */
static int deck_layout(void)
{
    const int d = atomic_load(&g_mem_decks);
    if (d && mem_fresh()) return d;
    if (C->deck_count() == 4) return 4;
    return !g_fw ? 2 : d == 4 ? 0 : d;
}

/* ---- what the deck's own threads bring: quick, no locks ---- */
static int on_frame(int bus, unsigned char *f, int len)
{
    pilot_frame(bus, f, len);
    if (!S || bus != AZ_BUS_ERP_LED || !f || len <= 0) return AZ_FRAME_OK;
#ifdef NS_FILM
    hi_frame(hands, HI_LED, f, len, 0);
#endif
    /* one thread brings the lights: the only writer */
    const uint32_t q = S->led_seq;
    __atomic_store_n(&S->led_seq, q + 1, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    S->led_len = len < (int)sizeof S->led ? len : (int)sizeof S->led;
    memcpy(S->led, f, (size_t)S->led_len);
    PUT(led_seq, q + 2);
    const int l = erp_led_side_alt(f, len, 0), r = erp_led_side_alt(f, len, 1);
    if (l >= 0 && r >= 0) {
        PUT(touch.lights, (unsigned)(16 | l | r << 1 | erp_led_master(f, len, 0) << 2 | erp_led_master(f, len, 1) << 3));
        atomic_store(&g_alt[0], l), atomic_store(&g_alt[1], r);
    }
    return AZ_FRAME_OK;
}
/* An edge lasts even if play or a load also ended between UI ticks.
 * Only cancel an existing request. Never change a hardware frame. */
static void first_interrupt(unsigned why)
{
    if (S && GET(welcome)) {
        atomic_fetch_or(&first_input,why);
        PUT(welcome,0);
    }
}
/* The two filters live only until the core switches them off (below, SLOW_NS: eight slow calls in all, and the mixer's frames come all the time: it took 50 minutes on
 * b.sr's deck, 2026-12-27). So they are the second source only: the program reads the same in EP147's memory (prog/fx_map.h). They count their frames, so that one can
 * tell a filter that is quiet because it is dead (prog/fx_src.h), and do nothing else here: each is the only writer of its words, the feeder tells the program */
static int on_mixer(int bus, unsigned char *f, int len, void *u)
{
    (void)u;
#ifdef NS_FILM
    if (bus == AZ_BUS_MIXER_IN) hi_frame(hands, HI_MIX, f, len, 0);
#endif
    const uint64_t p = bus == AZ_BUS_MIXER_IN && f ? fxd_pack(f, len) : 0;
    /* Before the core swallows BACK or a drop (bus_interpose.c).
     * Timestamp edges only. A stationary knob need not send another frame. */
    if (bus == AZ_BUS_MIXER_IN && f && len >= 98) {
        if (f[32]&0xf8) first_interrupt(FI_VIEW); /* screen keys before the next view sample */
        const int bits = (f[31] & 1) | ((f[33] & 0x80) >> 6);
        const int old = atomic_load_explicit(&g_knob, memory_order_relaxed);
        if (bits != old) {
            if (bits & ~old & 1) {
                atomic_store(&g_knob_press_at, now_ms());
                if (S && GET(welcome) && GET(welcome_up)==GET(welcome)) atomic_fetch_or(&first_input,FI_ACK);
            }
            if (bits & ~old & 2) { atomic_store(&g_knob_back_at, now_ms()); first_interrupt(FI_BACK); }
            atomic_store(&g_knob, bits);
        }
    }
    if (p) atomic_store_explicit(&g_fx, p, memory_order_relaxed), atomic_store_explicit(&g_fx_n, atomic_load_explicit(&g_fx_n, memory_order_relaxed) + 1, memory_order_release);
    return AZ_FRAME_OK;
}
/* the buttons' frames, seen as the panel sends them and passed on untouched (Phrase Pilot may hold a pad back after this) */
static int on_buttons(int bus, unsigned char *f, int len, void *u)
{
    (void)u;
    if (bus != AZ_BUS_ERP_IN || !f || len <= 0x16) return AZ_FRAME_OK;
#ifdef NS_FILM
    hi_frame(hands, HI_ERP, f, len, 0);
#endif
    /* Both physical PLAY keys, including the 3/4 layers. Never edit a frame. */
    if ((f[10]|f[18])&2) first_interrupt(FI_PLAY);
    atomic_store_explicit(&g_shift, ((f[0x09] | f[0x11]) & 0x80) != 0, memory_order_relaxed);
    const uint32_t now = f[0x0e] | (uint32_t)f[0x16] << 8, up = now & ~atomic_load_explicit(&g_pads, memory_order_relaxed);
    if (up) for (int k = 0; k < 16; k++) if (up >> k & 1) atomic_fetch_add_explicit(&g_pad_n[k >> 3][k & 7], 1, memory_order_relaxed);
    atomic_store_explicit(&g_pads, now, memory_order_relaxed), atomic_store_explicit(&g_pads_n, atomic_load_explicit(&g_pads_n, memory_order_relaxed) + 1, memory_order_release);
    return AZ_FRAME_OK;
}
/* what the filters brought, to the program: the feeder's turn */
#define PADS_OLD_NS 3000000000LL /* a pad that is told to be down, and no frame since: it may have been let go behind a filter that was switched off */
static void filters_told(int64_t t)
{
    static uint32_t pads_n;
    static int64_t pads_at;
    PUT(fx, atomic_load_explicit(&g_fx, memory_order_relaxed)), PUT(fx_n, atomic_load_explicit(&g_fx_n, memory_order_acquire));
    const uint32_t n = atomic_load_explicit(&g_pads_n, memory_order_acquire), down = atomic_load_explicit(&g_pads, memory_order_relaxed);
    if (n != pads_n) pads_n = n, pads_at = t;
    for (int s = 0; s < 2; s++) {
        for (int k = 0; k < 8; k++) PUT(pad_n[s][k], atomic_load_explicit(&g_pad_n[s][k], memory_order_relaxed));
        PUT(pads[s], (uint8_t)(t - pads_at < PADS_OLD_NS ? down >> 8 * s : 0));
    }
}
/* a tap for the program to answer: one word, so that it never reads the x of one and the y of the next */
static uint64_t g_id; /* the picture under the finger that lands now, 0 none; the touch thread's own */
static int64_t g_landed_at;
static int g_left_handle; /* handled locally, no tap to queue */
static int g_route; /* of the finger that lands now; the touch thread's own */
static void tap_told(int x, int y)
{
    const uint64_t t = ns_tap(ns_tap_n(GET(tap)) + 1, g_route == 2 && x >= 0 && x < NS_W ? x | NS_TAP_PIC : x, y);
    if (g_id) ns_send(&S->touch.taps, (ns_contact){ t, g_id, g_landed_at });
    PUT(tap, t); /* also for the counters */
}
/* a finger that lands on 4 DECK: 1 ours, 0 the deck's */
static int land4(int x, int y)
{
    const ns_geo *g = &NS_GEO[2];
    if (x < 0 || x >= NS_W || y < (atomic_load(&g_msg) == 1 ? NS_BWY : g->wy) || y >= g->wy + g->wh) return 0; /* a warning lies over the header down to there */
    const int hx = 12 + (atomic_load(&g_panel) ? NS4_COL_W : NS4_SPINE_W);
    if (!GET(ctl_open) && x >= hx - 8 && x < hx + NS_HANDLE_W + 14 && y - g->y >= g->handle0 - 8 && y - g->y < g->handle1 + 8) g_left_handle = 1, atomic_store(&g_panel, !atomic_load(&g_panel));
    else tap_told(x, y); /* the rest is the program's: Remain / Time, eject and the key (prog/ctl.h), or nothing */
    return 1; /* nothing stock is to be seen here, so nothing stock may be pressed by accident: a finger on an unseen button is worse than a dead spot */
}
/* LINK CUE preview, as the stock screen has it: a finger on the small wave of a card is the deck's, for the stock overview lies under it. Only where the program saw that
 * overview a moment ago, with nothing open on our picture; the deck is asked in this very moment, and an empty one gets nothing. Nothing of it is remembered */
static int heard(int x, int y)
{
    const int s = x >= NS_W / 2;
    const uint64_t b = GET(box[s]);
    const int d = ns_box_deck(b);
    if (!ns_in_box(b, x, y) || GET(whole) != 1 || GET(ctl_open) || GET(info_open) || atomic_load(&g_msg)) return 0;
    if (d != s + 2 * atomic_load(&g_alt[s]) || !ns_overview(S, d)) return 0; /* our card shows another deck than the stock row under it: a change of sides under way */
    const int64_t age = now_ns() - GET(box_at);
    if (age < 0 || age >= NS_BOX_NS) return 0;
    if (ns_generation(S, d)) {
        const unsigned play = GET(touch.play[d]);
        return (play & 2) && ((play & 1) || !(ns_box_how(b) & NS_BOX_PLAYS)) && ns_overview(S, d);
    }
    az_deck_info di;
    memset(&di, 0, sizeof di);
    di.size = sizeof di;
    return C->deck_info(d, &di) == 0 && di.loaded == 1 && (di.playing == 1 || !(ns_box_how(b) & NS_BOX_PLAYS));
}
/* our strip over the header: -1 not on it. On WAVEFORM its buttons are not where the stock ones are, so the finger is the program's; on BROWSE each lies on the stock's own, so it is
 * the deck's, but only while the deck program is on such a screen itself (br_view 2 to 4: they all have the same buttons there) */
static int land_top(int x, int y)
{
    const int show = atomic_load(&g_top) ? GET(top_show) : 0;
    if (!show || x < 0 || x >= TOP_W || y < 0 || y >= (show == 1 ? TOP_HW : TOP_H)) return -1;
    if (show == TP_BANNER && !GET(br_up)) return -1; /* same route as the native WAVEFORM warning */
    if (show == 1) tap_told(x, y);
    return show == 1 || GET(br_view) < 2;
}
/* 0 passes, 1 consumed and told to nobody, 2 on a small wave of our WAVEFORM picture: told, and it may be an overview's, 3 on the rest of that picture, or on a small window over BROWSE: told, and never an overview's. */
static int land(int x, int y)
{
    g_route = 0;
    if (y >= NS_BWY && GET(br_up) && (GET(br_beat) || GET(touch.cover)) && GET(br_block)) return 1;
    if (GET(br_up) && y >= NS_BWY && ns_has(ns_face(S, NS_LIST), NS_LIST_TAGS | NS_LIST_INNER)) return 1;
    if (GET(br_up) && ns_win_takes(GET(br_win), y)) return 3; /* a small window over our list: the program presses the stock button (prog/brwin.h) */
    const int top = land_top(x, y);
    if (top >= 0) return top;
    const int browse = GET(br_up);
    if (browse && ns_ib_takes(GET(br_ib), x, y)) return 1; /* our INFO over BROWSE; what it hides may not be pressed */
    const int up = atomic_load(&g_shown), open = GET(info_open), whole = GET(whole) == 1; /* each looked at once: the watcher may change it in between */
    const int info = open && up && whole; /* over the stock INFO panel, which would take every touch that passes */
    if (info && y < NS_GEO[1].wy) return atomic_load(&g_head) && x >= IN_HEAD_X && x < IN_HEAD_X + IN_HEAD_W0 && y >= 0; /* else the X and the stock icons */
    if (!up || (open && !info)) return 0;
    /* while the BROWSE window is up at all, also in the moment in which it hands over to WAVEFORM: a finger there can never become a needle search (Codex's second review, no. 6) */
    const int route = open || browse || GET(ctl_open) || atomic_load(&g_msg) == 2 ? 1 : 2;
    g_route = route;
    if (atomic_load(&g_decks4)) return !land4(x, y) ? 0 : route == 2 && fg_deck(S, x, y) < 0 ? 3 : route;
    const ns_geo *g = &NS_GEO[whole];
    const int ly = y - g->y, wy = y - g->wy;
    if (x < 0 || wy < 0 || x >= NS_W || wy >= g->wh) return 0;
    if (whole && (ly < 0 || (atomic_load(&g_msg) == 1 && y < NS_BWY))) return 0; /* the header, or a warning over it */
    if (!whole && atomic_load(&g_fx_open) != PT_CLOSED && x >= NS_FX_HOLE) return 0; /* the stock panel shows there */
    if (!whole && x >= TAB_TOUCH_X0 && y >= TAB_Y0 && y <= TAB_Y1) return 0;
    if (heard(x, y)) return 0;
    const int hx = 12 + (atomic_load(&g_panel) ? NS_PANEL_W : 0);
    if (!GET(ctl_open) && x >= hx - 8 && x < hx + NS_HANDLE_W + 14 && ly >= g->handle0 - 8 && ly < g->handle1 + 8) g_left_handle = 1, atomic_store(&g_panel, !atomic_load(&g_panel));
    else tap_told(x, y);
    return route == 2 && fg_deck(S, x, y) < 0 ? 3 : route; /* the BEAT FX tab, its panel, GRID ADJUST and all else but a small wave: told, and never an overview's */
}
/* The core offers the first finger only, and of one that passed not even the lift. So the glass is claimed BEFORE a window of ours goes up, and one that has passed keeps it from us until the
 * panel itself says that every finger has lifted: else a second finger went through our picture to the stock button under it. No wait, no X, no look at the panel in the callback */
static _Atomic unsigned g_glass; /* 0 free, 1 ours, 2 and up stock */
static int claim_glass(void)
{
    if (!GET(pr_finger)) return !(g_fw && GET(touch.ready));
    if (!GET(touch.ready) && !g_fw) return 1;
    unsigned free_ = 0;
    return atomic_compare_exchange_strong(&g_glass, &free_, 1) || free_ == 1;
}
static void leave_glass(void)
{
    unsigned ours = 1;
    atomic_compare_exchange_strong(&g_glass, &ours, 0);
}
static int pass_glass(void)
{
    unsigned was = atomic_load(&g_glass);
    if (was == 1 || !atomic_compare_exchange_strong(&g_glass, &was, was < 2 || was == UINT_MAX ? 2 : was + 1)) return 0;
    __atomic_store_n(&S->touch.glass, 1, __ATOMIC_SEQ_CST);
    if (!GET(br_up) || !__atomic_load_n(&S->touch.cover, __ATOMIC_SEQ_CST)) return 1;
    unsigned two = 2; /* Browse has begun to show in this very moment: the finger is nobody's */
    if (!was && atomic_compare_exchange_strong(&g_glass, &two, 0)) __atomic_store_n(&S->touch.glass, 0, __ATOMIC_SEQ_CST);
    return 0;
}
/* The feeder's: has the finger that passed lifted? A panel that says "down" for GLASS_NS is not believed any longer: else our screen would never come again */
#define GLASS_NS 10000000000LL
static void glass_step(void)
{
    static int64_t since, next;
    static unsigned had;
    static int modal;
    static int fd = -1;
    unsigned was = atomic_load(&g_glass);
    if (was < 2) { had = 0, modal = 0; return; }
    if (atomic_load(&g_msg) == 2) modal = 1;
    const int64_t t = now_ns();
    if (was != had) had = was, since = t;
    int lifted = 1;
    (void)next, (void)fd;
#if defined(__linux__) && !defined(NS_SIMULATED_GLASS)
    if (t < next) return;
    next = t + 10000000;
    /* Past the core, never by open() and close(): it takes the panel's last opened descriptor for the deck program's own, and forgets it when that is closed. Then no mod is offered a finger
     * any more, and each one goes to the stock buttons under our picture (b.sr's deck, 2026-12-28; tests/test_touchfd.c) */
    if (fd < 0) fd = (int)syscall(SYS_openat, AT_FDCWD, "/dev/input/by-id/gt928", O_RDONLY | O_NONBLOCK | O_CLOEXEC, 0);
    if (fd >= 0) {
        uint8_t keys[96] = { 0 };
        const int n = ioctl(fd, EVIOCGKEY(sizeof keys), keys);
        lifted = n > BTN_TOUCH / 8 && !(keys[BTN_TOUCH / 8] >> (BTN_TOUCH % 8) & 1);
    } else lifted = errno == ENOENT; /* no such panel at all (the emulator): no finger of it either. Else not known */
#endif
    if (!lifted && (modal || t - since < GLASS_NS)) return;
    if (!lifted) C->log(MOD_ID, "the panel says that a finger is down for 10 s: not waited for any longer");
    if (fd >= 0) syscall(SYS_close, fd), fd = -1;
    if (atomic_compare_exchange_strong(&g_glass, &was, 0)) __atomic_store_n(&S->touch.glass, 0, __ATOMIC_SEQ_CST);
}
/* A window of ours is told to go, and the core takes it away at the end of its turn: until then our picture is to be seen, and the stock screen under it is another one already */
#define GOING_MS 60
static _Atomic long g_going, g_top_going; /* the strip's: on WAVEFORM the stock header has its buttons elsewhere */
/* A finger on our picture, by the picture that was seen (shared.h, NS_WAVE ..). As land(), and 4: ours, and the program's engine gives it on to the stock screen, once it has seen that what
 * lies under it is what our picture shows (press.c, stock_finger()) */
static int told_of(uint64_t id, int x, int y) { g_id = id; if (ns_seen(S, id, g_landed_at)) tap_told(x, y); return 1; }
static int on_picture(int x, int y)
{
    g_route = 0;
    const int browse = GET(br_up) && (GET(br_beat) || GET(touch.cover)), up = atomic_load(&g_shown), top = atomic_load(&g_top) && x < TOP_W ? GET(top_show) : 0;
#if BR_INNER
    const uint64_t inner=browse?ns_face(S,NS_LIST):0;
    if (ns_has(inner,NS_LIST_INNER)) {
        g_id=inner;
        if (GET(pr_down) || GET(pr_hold)) return 1;
        return ns_inner_route(S,g_id,x,y,g_landed_at);
    }
#endif
    if (GET(whole) != 1 && !browse) return land(x, y);
    if (!browse && !up) return now_ms() < atomic_load(&g_going); /* pass_glass() keeps one from a window that is just coming */
    if (browse && ns_win_takes(GET(br_win), y)) return g_id = ns_face(S, NS_LIST), ns_seen(S, g_id, g_landed_at) ? 3 : 1; /* also where it lies over the header */
    if (top == 1 && y < TOP_HW) return told_of(ns_face(S, NS_TOP), x, y); /* our strip (land_top()) */
    if (top > 1 && (top != TP_BANNER || browse) && y < TOP_H) { /* the strip on BROWSE: each place lies on the stock's own, as long as that one has nothing else there */
        g_id = ns_face(S, NS_LIST);
        return !browse || GET(br_view) < 2 || !ns_seen(S, g_id, g_landed_at) ? 1 : GET(touch.relay) ? 4 : 0;
    }
    if (y < (browse || atomic_load(&g_msg) == 1 ? NS_BWY : TOP_HW)) { /* the stock header */
        if (x < TOP_W && now_ms() < atomic_load(&g_top_going)) return 1;
        if (browse ? ns_ib_takes(GET(br_ib), x, y) : atomic_load(&g_head) && x >= IN_HEAD_X && x < IN_HEAD_X + IN_HEAD_W0) return 1;
        g_id = ns_picture(NS_TOOK, GET(header_epoch), NS_HEADER | (browse ? NS_HEADER_LIST : 0));
        return GET(touch.relay) ? 4 : 0;
    }
    if (browse) {
        /* Even a matching key must go through the engine. PASS would also
         * admit a later, unchecked second thumb over LOAD (tests/test_thumbs.c). */
        if (y >= NS_IB_KEYS_Y && (g_id = ns_face(S, NS_KEYS)))
            return GET(touch.relay) && ns_seen(S, g_id, g_landed_at) ? 4 : 1;
        g_id = ns_face(S, NS_LIST);
        /* The complete filter body, even the empty gaps and our strips,
         * hides stock rows. Never PASS, including while the relay is down. */
        if (ns_has(g_id, NS_LIST_TAGS))
            return GET(touch.relay) && GET(pr_finger) && ns_seen(S, g_id, g_landed_at) && ns_face(S, NS_LIST) == g_id ? 6 : 1;
        if (y >= NS_IB_KEYS_Y && ns_has(g_id, NS_LIST_KEYS)) return 1;
        if (!ns_seen(S, g_id, g_landed_at)) return 1;
        if (ns_ib_takes(GET(br_ib), x, y)) return GET(touch.relay) && fg_on_info(x, y) ? 5 : 1; /* 5: on the wave of our INFO, for the engine (LINK CUE) */
        return GET(touch.relay) ? 4 : 0;
    }
    const uint64_t gl = ns_face(S, NS_GL);
    const int seen = ns_seen(S, gl, g_landed_at), four = GET(decks) == 4;
    if (GET(touch.over)) return seen && ns_has(gl, NS_BOX) ? told_of(gl, x, y) : 1; /* a message card */
    const int sh = GET(sheet);
    if (((sh & 1) && y >= 424 && y < 528) || ((sh & 2) && y >= 657)) return told_of(ns_face(S, NS_GRID), x, y); /* with the empty edges of its window, and while it comes and goes */
    if (y < (four ? 404 : 428)) { /* beside the cards: the lanes, and the panels over their right half */
        if (!seen) return 1;
        const int info = ns_has(gl, NS_INFO) || (GET(info_open) && ns_has(gl, NS_SLIDE)), ctl = ns_has(gl, NS_CTL);
        const int slide = ns_has(gl, NS_SLIDE);
        const int fx = ((slide || ns_has(gl, NS_FX)) && sg_hit(four, x, y) != SG_HIT_NONE) ||
                       ((slide || !ns_has(gl, NS_FX)) && sg_tab_hit(four, x, y));
        if ((x >= 637 && info) || (fx && !ctl)) {
            if (ns_has(gl, NS_SLIDE)) return 1; /* it moves: nothing is where it was seen */
            g_route = info ? 1 : 2;
            return told_of(gl, x, y);
        }
        const ns_geo *g = &NS_GEO[1 + four];
        const int panel = ns_has(gl, NS_PANEL), hx = 12 + (panel ? four ? NS4_COL_W : NS_PANEL_W : four ? NS4_SPINE_W : 0);
        if (!ctl && x >= hx - 8 && x < hx + NS_HANDLE_W + 14 && y - g->y >= g->handle0 - 8 && y - g->y < g->handle1 + 8) {
            g_left_handle = 1, atomic_store(&g_panel, !panel);
            return 1;
        }
    }
    int shown[2], master[2];
    ns_lights(S, shown, master);
    const uint64_t wave = ns_face(S, NS_WAVE + fg_whose((uint64_t)ns_layout_for(S, GET(decks), shown[0], shown[1]) << 4, x, y));
    if (!ns_seen(S, wave, g_landed_at)) return seen && ns_has(gl, NS_CTL) ? told_of(gl, x, y) : 1; /* a tap elsewhere closes what is open, also on the card of a track on its way */
    if (heard(x, y)) return -1; /* .opt's way A (heardrun.h): the finger itself, only in the box that the program has just seen. Off unless it is asked for */
    g_id = wave;
    g_route = ns_has(wave, NS_CTL) || GET(info_open) ? 1 : 2;
    tap_told(x, y);
    const int d = fg_at(wave, x, y);
    return g_route == 2 && d >= 0 && ns_overview(S, d) ? 2 : 1;
}
/* the deck gets it: what it does to the BEAT FX panel, from the taps on its tab and handle (Beat FX Tab's rule) */
static void passed(int x, int y)
{
    if (!(atomic_load(&g_mem_fx) && mem_fresh()) && C->view() == AZ_VIEW_DECK && !GET(info_open)) atomic_store(&g_fx_open, pt_on_touch(atomic_load(&g_fx_open), x, y, deck_layout() == 4 ? DECK4_DY : 0)); /* a guess, only where it cannot be read */
    if (pt_in_zones(x, y)) atomic_store(&g_zone_ms, now_ms()); /* it may have met another screen: tick */
    PUT(pr_pass, (uint8_t)(S->pr_pass + 1));
}
/* the program is pressing: its count moved a moment ago (feeder). One that hangs or died does not keep the deck's screen from a finger */
#define HOLD_MS 500
static _Atomic int g_hold;
/* The core asks once, when a finger lands (sdk_input.c, sdk_touch_read). One that we take is told of until it lifts, one that passes never again, not even
 * when it lifts: nothing here may wait for that. (Until 0.11.0 a tap on 4 DECK's header was remembered as "the deck's until it lifts", and the next one,
 * on our picture, went to the hidden stock buttons.) So all there is to remember is which fingers are ours; without a clock, for one that is held still
 * for long is not told of meanwhile, and is no new tap when it moves again */
/* a finger of ours, for the program: three words, and nothing else here. The program sleeps on finger_n, and until 0.12.3 it was woken from here: it came to work on this very core and
 * the touch thread waited for it, on every step of a drag. Seven of those and the screen was gone (b.sr's deck, 2026-12-27, LINK CUE). The feeder wakes it now, 2 ms later at most */
static _Atomic int g_held;
static void finger_told(int lands, int route, int down, int x, int y)
{
    static unsigned n;
    if (!GET(pr_finger)) return;
    if (lands) n++;
    uint64_t word = ns_finger(n, down, x, y) | (uint64_t)(route == 4) << 28;
    if (lands && route == 5) word = fg_land_info(n, x, y);
    if (lands && route == 2) {
        if (!g_id) word = fg_land(S, n, x, y);
        else {
            const int d = fg_at(g_id, x, y);
            if (d >= 0) {
                const uint32_t play = GET(touch.play[d]);
                if (GET(touch.play_at[d]) > g_landed_at) g_id = 0;
                word |= (uint64_t)(1 + d + 8 * ns_small(ns_decks(g_id))) << 24;
                word |= (uint64_t)(play & 3) << 29 | (uint64_t)(play >> 2) << 48;
            }
        }
    }
    PUT(finger, word);
    if (lands) {
        const unsigned seq = GET(touch.writing);
        __atomic_store_n(&S->touch.writing, seq + 1, __ATOMIC_RELAXED);
        __atomic_thread_fence(__ATOMIC_RELEASE);
        PUT(touch.id, g_id), PUT(touch.at, g_landed_at), PUT(landed, word);
        PUT(touch.writing, seq + 2);
        if (route == 4) ns_send(&S->touch.stock, (ns_contact){ word, g_id, g_landed_at });
    }
    atomic_store(&g_held, down);
    __atomic_fetch_add(&S->finger_n, 1, __ATOMIC_RELEASE);
}
/* the feeder's turn */
static void finger_wake(void)
{
    static uint32_t told;
    const uint32_t n = __atomic_load_n(&S->finger_n, __ATOMIC_ACQUIRE);
    if (n == told) return;
    told = n;
#ifdef __linux__ /* tests/hard runs on the Mac */
    syscall(SYS_futex, &S->finger_n, FUTEX_WAKE, INT_MAX, NULL, NULL, 0);
#endif
}
/* ---- the second thumb on SEARCH's keyboard (thumbs.h). The panel once more, past the core as in glass_step(), but listened to: the kernel gives every listener all of it, and takes nothing from
 * EP147. It is the feeder that listens. In the core's own question nothing but a note is left, of a finger that landed: until 0.17.0 the panel was read there, and on its way out of read(), as of
 * any call into the kernel, the touch thread handed its core to the program, which the first letter had just woken: 0.6 ms, a strike (tests/test_touchtime.c) */
#define ASKS 32
typedef struct { int x, y, key; int64_t at; } th_ask;
static struct { uint32_t in, out; th_ask q[ASKS]; } g_notes; /* from the touch thread to the feeder */
static _Atomic int g_ear;        /* the feeder listens */
static _Atomic int g_ear_slow;   /* questions that took too long, and left a note. EAR_MOST: no more notes until EP147 starts anew, the first thumb goes on alone. The core ends all at 8 */
#define EAR_MOST 2
static int g_first;              /* this question was about a finger that landed: we took it, over the keyboard, 1, else 0; about none that landed: -1 */
static struct { int fd, letters; th_state t; } g_th = { .fd = -1 }; /* the feeder's own */
#ifndef NS_PANEL_READ /* a test has its own */
#define NS_PANEL_READ(fd, b, n) syscall(SYS_read, fd, b, n)
#endif
static void ask_told(const az_touch *t, int key)
{
    const uint32_t i = g_notes.in;
    if (i - __atomic_load_n(&g_notes.out, __ATOMIC_ACQUIRE) >= ASKS) return; /* the thumbs beside this one are no letters then */
    g_notes.q[i % ASKS] = (th_ask){ t->x, t->y, key, g_landed_at };
    __atomic_store_n(&g_notes.in, i + 1, __ATOMIC_RELEASE);
}
/* the rules of a first finger on a key, word for word (on_picture()), by the moment in which the panel saw it. Its number is not that of the finger on the glass (S->finger), so the engine
 * lets go at once: one letter, never a hold */
static void thumb(const th_land *k)
{
    if (!GET(pr_finger) || !GET(touch.ready) || !GET(br_up) || !(GET(br_beat) || GET(touch.cover)) || k->y < NS_IB_KEYS_Y || ns_win_takes(GET(br_win), k->y) || !GET(touch.relay)) return;
    const uint64_t id = ns_face(S, NS_KEYS);
    if (!id || !ns_seen(S, id, k->at)) return;
    ns_send(&S->thumbs, (ns_contact){ ns_finger((unsigned)fg_get(S).n ^ 0x8000, 1, k->x, k->y) | 1u << 28, id, k->turn });
    __atomic_fetch_add(&S->finger_n, 1, __ATOMIC_RELEASE);
    g_th.letters++;
}
static void thumbs_read(void)
{
    th_event e[64];
    th_land k[TH_KEYS];
    const uint32_t in = __atomic_load_n(&g_notes.in, __ATOMIC_ACQUIRE); /* first: what the core has asked about, the panel has said by now */
    for (long n = 64; n == 64 && !g_th.t.broken; ) {
        n = (long)NS_PANEL_READ(g_th.fd, e, sizeof e) / (long)sizeof *e;
        for (long j = 0; j < n; j++) for (int m = 0, had = th_feed(&g_th.t, e + j, k); m < had; m++) thumb(k + m);
    }
    for (uint32_t i = g_notes.out; i != in; ) {
        const th_ask a = g_notes.q[i % ASKS];
        __atomic_store_n(&g_notes.out, ++i, __ATOMIC_RELEASE);
        for (int m = 0, n = th_told(&g_th.t, a.x, a.y, a.at, a.key, k); m < n; m++) thumb(k + m);
    }
}
/* The feeder's turn. The descriptor is there while the keyboard is, and two seconds more (123 takes its picture away for a moment) */
static void thumbs_step(int64_t t)
{
#if defined(__linux__) && !defined(NS_SIMULATED_GLASS)
    static int64_t seen = -10000000000LL, next;
    static int told;
    if (atomic_load(&g_run) && GET(pr_finger) && GET(touch.ready) && GET(touch.relay) && GET(br_up) && ns_face(S, NS_KEYS)) seen = t;
    const int off = atomic_load(&g_ear_slow) >= EAR_MOST, want = t - seen < 2000000000LL && !off;
    if (off && !told) told = 1, C->log(MOD_ID, "second thumbs: %d touches took too long beside them: off until the deck restarts", EAR_MOST);
    if ((want != (g_th.fd >= 0) || g_th.t.broken) && t >= next) {
        atomic_store(&g_ear, 0);
        if (g_th.fd >= 0) syscall(SYS_close, g_th.fd), g_th.fd = -1;
        const uint32_t past = g_th.t.past, hands = g_th.t.hands;
        th_start(&g_th.t, 0, 0);
        if (want) {
            next = t + 100000000;
            const int fd = (int)syscall(SYS_openat, AT_FDCWD, "/dev/input/by-id/gt928", O_RDONLY | O_NONBLOCK | O_CLOEXEC, 0);
            int clock = CLOCK_MONOTONIC;
            if (fd < 0 || ioctl(fd, EVIOCSCLOCKID, &clock) < 0) { /* not here: as before, the first thumb alone */
                if (fd >= 0) syscall(SYS_close, fd);
                next = t + 5000000000LL;
                return;
            }
            struct input_absinfo a = { 0 };
            struct { uint32_t code; int32_t v[TH_SLOTS]; } id = { .code = ABS_MT_TRACKING_ID }, x = { .code = ABS_MT_POSITION_X }, y = { .code = ABS_MT_POSITION_Y };
            memset(id.v, 0xff, sizeof id.v), memset(x.v, 0xff, sizeof x.v), memset(y.v, 0xff, sizeof y.v);
            uint16_t in = 0;
            if (ioctl(fd, EVIOCGABS(ABS_MT_SLOT), &a) >= 0 && ioctl(fd, EVIOCGMTSLOTS(sizeof id), &id) >= 0 && ioctl(fd, EVIOCGMTSLOTS(sizeof x), &x) >= 0 && ioctl(fd, EVIOCGMTSLOTS(sizeof y), &y) >= 0) {
                for (int i = 0; i < TH_SLOTS; i++) in |= (uint16_t)((id.v[i] >= 0) << i);
                th_start(&g_th.t, a.value, in), memcpy(g_th.t.x, x.v, sizeof g_th.t.x), memcpy(g_th.t.y, y.v, sizeof g_th.t.y);
            }
            __atomic_store_n(&g_notes.out, __atomic_load_n(&g_notes.in, __ATOMIC_ACQUIRE), __ATOMIC_RELEASE);
            g_th.fd = fd, atomic_store(&g_ear, 1);
        } else if (g_th.letters) C->log(MOD_ID, "second thumbs so far: %d letters, %u not a thumb, %u landed after the first had lifted, beside the core", g_th.letters, hands, past);
        g_th.t.past = past, g_th.t.hands = hands;
    }
#else
    (void)t;
#endif
    if (g_th.fd >= 0) thumbs_read();
}
/* The core switches a filter off until the deck restarts when it took longer than 200 us eight times in all, and that is time on the clock: a thread that has
 * to wait for its core is counted too. Then every finger goes through our window to the stock buttons under it. We count the same, and go one sooner (tick) */
#define SLOW_NS 200000
#define SLOW_MOST 7
static _Atomic int g_slow; /* of this EP147, also before a Reload of the mod: the core's own count outlives that (init) */
static _Atomic int g_slow_us, g_slow_land; /* the last one: how long, and was it a finger that landed */
/* Optional AZ2 fork service. Both edges cancel pending contacts. No X,
 * waits, or calls back to the core from its panel thread. */
static void guard_changed(unsigned event)
{
    const int64_t t = now_ns() & ~3LL;
    if (event == NS_CUTOFF) {
        atomic_store(&g_slow,SLOW_MOST);
        PUT(slow,SLOW_MOST);
    }
    int64_t old = ns_guard(S), next;
    do {
        const int64_t stamp = (old & ~3LL) > t ? old & ~3LL : t;
        next = stamp | event | (old & NS_CUTOFF);
    } while (!__atomic_compare_exchange_n(&S->core_guard,&old,next,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE));
}
static int touched(const az_touch *t)
{
    static uint16_t tags;
    static uint64_t tag_id;
    static uint16_t ours, report, ear; /* a bit a finger; the core has only the first one. ear: the one on INFO's wave */
    int route = 0;
    const uint16_t bit = (uint16_t)(1u << (t->slot & 15));
    int r = (ours & bit) != 0;
    const int had = r;
    if (!r && t->down) {
        const uint32_t taps = ns_tap_n(GET(tap));
        g_id = 0, g_left_handle = 0;
        /* Between a veto and the core lowering our windows, swallow
         * every landing. Once lowered, stock owns it through lift. */
        const unsigned welcome=GET(welcome_up)&127;
        const int covered = welcome || atomic_load(&g_shown) || GET(br_up) || atomic_load(&g_top) || atomic_load(&s_spl_up);
        if ((GET(br_block)&NS_BLOCK_ALL) && GET(br_up) && (GET(br_beat) || GET(touch.cover))) route=1;
        else if ((ns_guard(S) & NS_MODAL) || (covered && (ns_blocked(S) || atomic_load(&g_slow) >= SLOW_MOST ||
            (GET(msg_sample) && ns_message(S,g_landed_at) == 2)))) route=1;
        else
        if (welcome && fi_inside(fi_screen_area(welcome,GET(whole)),t->x,t->y)) {
            route=1; /* consume through lift, including a drag onto OK */
            if (GET(welcome_up)==welcome && GET(welcome)==welcome &&
                fi_ok(welcome,t->x,t->y-fi_offset(welcome,GET(whole))))
                atomic_fetch_or(&first_input,FI_ACK);
        } else
#if BR_SOURCE
        if (atomic_load(&s_spl_up)) route=1;
        else
#endif
        route = GET(touch.ready) ? on_picture(t->x, t->y) : land(t->x, t->y);
#if BR_SHORT
        if (route==INNER_PILOT || route==INNER_BPM) {
            if (!ours && !atomic_load(&g_hold)) {
                if (route==INNER_BPM)
                    ns_send(&bpm_choices,(ns_contact){t->x>=SH_BPM_X+SH_BPM_W/2,g_id,g_landed_at});
                else pilot_switch((ns_contact){inner_switch(t->x,t->y),g_id,g_landed_at});
            }
            route=INNER_BLOCK; /* own all motion and the lift, even after a page change */
        }
#endif
        if (route < 0) {
            /* Direct, complete gesture. The core will not send its lift.
             * Never mix another physical finger into an owned tab stroke. */
            route = ours ? 1 : 0;
#if BR_SHORT
            if (!route && !atomic_load(&g_hold) && ns_has(g_id,NS_LIST_SHORT) && t->y>=70)
                PUT(touch.face[0],ns_tap((uint32_t)(g_landed_at/1000000),t->x,t->y));
#endif
        }
        else if (!route && GET(pr_finger) && (GET(touch.ready) || g_fw) && !pass_glass() && GET(touch.relay)) route = 1; /* our window is just coming */
        /* A previous thumb lifting must not drag the new key off its mark.
         * Its own landing is already in the stock queue. */
#if BR_SOURCE
        if (route==INNER_TAB && ns_kind(g_id)==NS_LIST && ns_has(g_id,NS_LIST_SOURCE) && ours) route=INNER_BLOCK;
#endif
        if (route == 6) {
            if (ours) route = 1; /* no second contact can move the first */
            else tags = bit, tag_id = g_id;
        } else if (tags) route = 1;
        if (route >= 2) report &= (uint16_t)~ear; /* nor the one that listened: it is let go for the new landing, and may not drag that one */
        if (route == 5) report = ear = bit; /* nor may another finger move the place that is listened to */
        else if (route == 4 && ns_kind(g_id) == NS_KEYS) report = bit;
        else if (route >= 2) report |= bit;
        if (route || atomic_load(&g_hold)) r = 1, ours |= bit; /* the last: it would be the deck's, and the program presses: nobody's then */
        else passed(t->x, t->y);
#if BR_INNER
        if (ns_kind(g_id)==NS_LIST && ns_has(g_id,NS_LIST_INNER)) g_first=-1;
        else
#endif
        g_first = r && GET(br_up) && t->y >= NS_IB_KEYS_Y; /* also one that landed while 123 was changing the picture: it is no letter, and the thumb beside it is judged by itself */
        PUT(touch.fingers[0], GET(touch.fingers[0]) + 1);
        if (!r) PUT(touch.fingers[1], GET(touch.fingers[1]) + 1);
        else if (!g_left_handle && !(report & bit) && taps == ns_tap_n(GET(tap))) PUT(touch.fingers[2], GET(touch.fingers[2]) + 1);
    }
    if (report & bit) finger_told(!had, route, t->down, t->x, t->y);
    if (tags & bit) {
        ns_send(&S->mytag, (ns_contact){ GET(finger) | (!had ? NS_MT_LAND : 0), tag_id, g_landed_at });
        if (!t->down) tags = 0;
    }
    if (!t->down) ours &= (uint16_t)~bit, report &= (uint16_t)~bit, ear &= (uint16_t)~bit;
    if (GET(pr_finger)) PUT(pr_finger, (uint8_t)(ours ? 2 : 1)); /* one that passed the program sees in the deck program itself */
    return r ? AZ_TOUCH_TAKE : AZ_TOUCH_PASS;
}
static int on_touch(const az_touch *t, void *u)
{
    (void)u;
    const int64_t t0 = now_ns();
    g_landed_at = t0;
    g_first = -1;
    const int r = touched(t), note = g_first >= 0 && atomic_load(&g_ear);
    if (note) ask_told(t, g_first);
    const int64_t took = now_ns() - t0;
    if (took > SLOW_NS && note && atomic_fetch_add(&g_ear_slow, 1) + 1 >= EAR_MOST) atomic_store(&g_ear, 0);
    if (took > SLOW_NS) {
        atomic_store(&g_slow_us, (int)(took / 1000));
        atomic_store(&g_slow_land, GET(landed) == GET(finger));
        const int n = atomic_fetch_add(&g_slow, 1) + 1;
        PUT(slow, (uint8_t)n);
        if (n == SLOW_MOST) guard_changed(NS_CUTOFF);
    }
    return r;
}
static void shown(int on) { atomic_store(&g_shown, on), PUT(pr_up, (uint8_t)on); }
static void on_deck(int deck, int what, void *u)
{
    (void)u;
    if (what==AZ_DECK_PLAY) first_interrupt(FI_PLAY);
    if (what==AZ_DECK_LOADED || what==AZ_DECK_EJECTED) first_interrupt(FI_LOAD);
    pilot_deck(deck, what);
    if (what == AZ_DECK_LOADED || what == AZ_DECK_EJECTED) wr_deck(deck);
    if (what == AZ_DECK_LOADED) atomic_store(&g_quiet_until, now_ms() + QUIET_MS), tw_retry_loops(&g_tw);
}

/* ---- threads ---- */
static void play_put(int i, int playing)
{
    const uint32_t play = GET(touch.play[i]), bits = playing == 1 ? 3 : playing == 0 ? 2 : 0;
    if ((play & 3) != bits) {
        PUT(touch.play_at[i], now_ns());
        PUT(touch.play[i], ((play + 4) & ~3u) | bits);
    }
}
static void put(int i, const ns_deck *v, uint32_t sdk)
{
    ns_deck *d = &S->deck[i];
    if (!ns_generation(S, i)) play_put(i, v->playing);
    uint32_t q = d->seq;
    __atomic_store_n(&d->seq, q + 1, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    __atomic_store_n(&S->load[i].sdk, sdk, __ATOMIC_RELAXED);
    /* Pilot also samples PadState on its own, independently of transport. */
    const size_t page = __builtin_offsetof(ns_deck, pad_mode), rest = page + sizeof d->pad_mode;
    memcpy((char *)d + sizeof d->seq, (const char *)v + sizeof v->seq, page - sizeof d->seq);
    __atomic_store_n(&d->pad_mode, v->pad_mode, __ATOMIC_RELEASE);
    memcpy((char *)d + rest, (const char *)v + rest, sizeof *d - rest);
    __atomic_store_n(&d->seq, q + 2, __ATOMIC_RELEASE);
}
/* A stock button that the program holds (pr_down) must not outlive it: its beat stands still, or it is gone. On an overview after 60 ms, a drag has to end where it is; any other after
 * half a second, for a press that is only late is better let to its end. The word to the X server may take a while: the watcher does it, away from the feeder and the jump worker */
#define RESCUE_NS 60000000LL
#define RESCUE2_NS 500000000LL
static _Atomic uint64_t g_rescuing;
static uint64_t stroke(void)
{
    return (uint64_t)GET(gen)<<32 | (uint64_t)GET(pr_stroke)<<16 | (unsigned)GET(pr_hold)<<8 | GET(pr_down);
}
static void rescue_one(void)
{
    const uint64_t job=atomic_exchange(&g_rescuing,0);
    uint16_t serial=(uint16_t)(job>>16);
    const uint8_t kind=(uint8_t)job;
    if (!kind || (serial&0x8000) || job!=stroke() ||
        !__atomic_compare_exchange_n(&S->pr_stroke,&serial,serial|0x8000,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) return;
    if (stroke()==(job|0x80000000u)) {
        const int ok=lg_let_go(kind==5 ? 1 : kind, kind==3 || kind==4 ? NS_MT_AWAY_Y : GET(info_open) ? 399 : 300);
        if (ok) PUT(pr_down,0);
        if (ok && kind) PUT(pr_rescued, (uint8_t)(S->pr_rescued + 1)), C->log(MOD_ID, "a stock button was held by a program that stood still or ended: let go");
        if (!ok) usleep(20000);
    }
    PUT(pr_stroke,serial);
}
static void rescue_step(int64_t t)
{
    static uint64_t last;
    static int64_t moved;
    const uint64_t now=stroke();
    const uint8_t k=(uint8_t)now;
    if (now!=last || !k) last=now,moved=t;
    if (k && !(now&0x80000000u) && t-moved>(k==2 ? RESCUE2_NS : RESCUE_NS))
        atomic_store(&g_rescuing,now);
}
/* ---- the decks' places by the deck program's memory (deckplace.h): the watcher finds the objects, the feeder looks ---- */
static uintptr_t g_player[4]; /* watcher only */
static _Atomic uintptr_t g_unit[4];
static _Atomic int g_unit_ok; /* 1: they are there */
static dp_deck g_place[4];    /* the feeder's own, as the next ones */
static struct { uint32_t hist[128], looks, torn; int64_t longest, since; int told, lines; } g_pcost; /* how long a look at a deck takes, by 2 us */
static int own_read(void *c, const struct iovec *to, const struct iovec *from, int n)
{
    (void)c;
#ifdef __linux__
    static int no; /* a kernel without it: the slower way */
    if (!no) {
        size_t all = 0;
        for (int i = 0; i < n; i++) all += to[i].iov_len;
        const ssize_t got = process_vm_readv(S->br_pid, to, (unsigned long)n, from, (unsigned long)n, 0);
        if (got == (ssize_t)all) return 0;
        if (got >= 0 || (errno != ENOSYS && errno != EPERM)) return -1;
        no = 1;
    }
#endif
    for (int i = 0; i < n; i++) if (tab_mem_read(NULL, (uintptr_t)from[i].iov_base, to[i].iov_base, to[i].iov_len) != 0) return -1;
    return 0;
}
static dp_readv_fn g_pread = own_read; /* a test has its own */
#include "loadsample.h"
/* the page's: only what is new of the spots, the program copies all of it */
static void place_put(int i, const ns_place *v)
{
    ns_place *d = &S->place[i];
    const uint32_t q = d->seq, had = d->n, more = v->n > had && v->n - had <= NS_SPOTS ? v->n - had : v->n < NS_SPOTS ? v->n : NS_SPOTS;
    __atomic_store_n(&d->seq, q + 1, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    d->way = v->way, d->n = v->n, d->pos_s = v->pos_s, d->pos_ns = v->pos_ns;
    for (uint32_t k = v->n - more; k != v->n; k++) d->at[k % NS_SPOTS] = v->at[k % NS_SPOTS];
    __atomic_store_n(&d->seq, q + 2, __ATOMIC_RELEASE);
}
static void place_said(int i, int was)
{
    const dp_deck *d = &g_place[i];
    if (d->out.way == was || g_pcost.lines > 60) return; /* each change once; one that comes and goes all night does not fill the log */
    if (++g_pcost.lines > 60) { C->log(MOD_ID, "the decks' places: they come and go, no more is said of it"); return; }
    if (d->out.way) C->log(MOD_ID, "deck %d: its place straight from the deck program", i + 1);
    else C->log(MOD_ID, "deck %d: its place by the core: %s", i + 1, DP_WHY[d->why]);
}
/* one deck, one turn; core_s and len_s as the core had them at its last look */
static void place_step(int i, unsigned turn, double core_s, double len_s)
{
    dp_deck *d = &g_place[i];
    const int was = d->out.way, ok = atomic_load_explicit(&g_unit_ok, memory_order_acquire);
    dp_seen s = { 0 };
    if (!ok && !was) return;
    if (ok && !d->out.n && d->moved && (turn + (unsigned)i) % 8) return; /* an empty deck: now and then */
    const int64_t t0 = now_ns();
    const int r = ok ? dp_look(g_pread, NULL, atomic_load(&g_unit[i]), i, &s) : DP_GONE;
    const int64_t t1 = now_ns(), took = t1 - t0;
    g_pcost.hist[took / 2000 < 127 ? took / 2000 : 127]++, g_pcost.looks++, g_pcost.torn += r == DP_TORN;
    if (took > g_pcost.longest) g_pcost.longest = took;
    const int apart = d->why == DP_APART;
    if (dp_step(d, r, &s, t0, t1, core_s, len_s)) place_put(i, &d->out);
    if (d->why == DP_APART && !apart) C->log(MOD_ID, "deck %d: its place by the core: %s", i + 1, DP_WHY[DP_APART]);
    if (r == DP_GONE || r == DP_OTHER) atomic_store(&g_unit_ok, 0); /* for all four: the watcher looks for them anew */
    place_said(i, was);
}
/* once, after a minute: what it costs, which nobody can know but the deck */
static void place_cost(int64_t t)
{
    if (g_pcost.told || !g_pcost.looks) return;
    if (!g_pcost.since) g_pcost.since = t;
    if (t - g_pcost.since < 60000000000LL) return;
    uint32_t n = 0;
    int mid = -1, most = -1;
    for (int k = 0; k < 128; k++) { n += g_pcost.hist[k]; if (mid < 0 && n * 2 > g_pcost.looks) mid = k; if (most < 0 && n >= g_pcost.looks - g_pcost.looks / 100) most = k; }
    g_pcost.told = 1;
    C->log(MOD_ID, "the decks' places, in the first minute: %u looks, a look %d us (middle), %d (99 %%), %d the longest; %u not whole", g_pcost.looks, mid * 2 + 1, most * 2 + 2, (int)(g_pcost.longest / 1000), g_pcost.torn);
}
static _Atomic int g_feed_failed;
static void *feeder(void *a)
{
    (void)a;
    static ns_deck v[4];
    static stem_job stems[4];
    static double core[4] = { -1, -1, -1, -1 };
    unsigned turn = 0;
    int64_t names = 0, slow = 0, held = 0;
    uint8_t beat = 0;
    for (;;) {
        if (!atomic_load(&g_run)) {
            for (int i=0;i<4;i++) if (stems[i].load) stem_drop(S,i,stems+i,now_ns());
            thumbs_step(now_ns());
            rescue_step(now_ns()); /* also when it was given up: it may have been killed in the middle of a press */
            atomic_store(&g_hold, 0); /* stop_program's own may have come between our look and our word below: it would keep every finger from the deck */
            int jumping = pilot_watching();
            if (jumping) {
                load_look(now_ns(), v);
                for (int i=0; i<4; i++) PUT(deck[i].pad_mode,
                    now_ms()-atomic_load(&g_mem_ms) < MEM_MS ? atomic_load(&g_pad_mode[i]) : 0);
            }
            usleep(GET(pr_down) ? 5000 : jumping ? 8000 : 100000);
            continue;
        }
        int64_t t = now_ns();
        thumbs_step(t);
        finger_wake();
        if (g_fw) load_look(t, v);
        glass_step();
        rescue_step(t);
        if (atomic_load(&g_held)) __atomic_fetch_add(&S->finger_beat, 1, __ATOMIC_RELEASE);
        int ask = t - names > 250000000LL, mem = t - slow > 15000000LL;
        tw_state st;
        if (ask) names = t;
        if (mem) slow = t, tw_get(&g_tw, &st);
        if (g_fw) for (int i = 0; i < 4; i++) place_step(i, turn, core[i], v[i].len_s);
        turn++, place_cost(t);
        int stem_budget = 1;
        const int pads = g_fw && t / 1000000 - atomic_load(&g_mem_ms) < MEM_MS;
        for (int i = 0; i < 4; i++) {
            az_deck_info di;
            memset(&di, 0, sizeof di);
            di.size = sizeof di;
            const int64_t t0 = now_ns();
            int ok = C->deck_info(i, &di) == 0;
            const int64_t t1 = now_ns(), t = t0 + (t1 - t0) / 2; /* this deck's own moment */
            if (t1 - t0 > 1000000) continue; /* kept off the processor in between: the stamp would lie. The next look is 2 ms away */
            v[i].loaded = ok && di.loaded == 1;
            v[i].playing = ok ? di.playing : -1;
            v[i].bpm = g_loading_bpm[i] ? g_loading_bpm[i] : ok ? di.bpm : 0;
            v[i].len_s = ok ? di.len_s : -1, v[i].pad_mode = pads ? atomic_load(&g_pad_mode[i]) : 0;
            if (ok) memcpy(v[i].title, di.title, sizeof v[i].title), memcpy(v[i].artist, di.artist, sizeof v[i].artist);
            v[i].title[sizeof v[i].title - 1] = v[i].artist[sizeof v[i].artist - 1] = 0;
            core[i] = v[i].loaded ? di.pos_s : -1;
            if (ok && di.pos_s != v[i].pos_s) v[i].pos_s = di.pos_s, v[i].pos_ns = t;
            if (ask && C->deck_title(i, v[i].file, sizeof v[i].file) <= 0) v[i].file[0] = 0;
            v[i].file[sizeof v[i].file - 1] = 0;
            if (mem) {
                const ts_loop_state *l = &st.lp[i];
                v[i].on_air = st.on_air[i], v[i].bj_ok = st.bj_ok[i], v[i].bj_num = st.bj_num[i], v[i].bj_den = st.bj_den[i], v[i].range = st.range[i] > 0 ? st.range[i] : 0;
                v[i].lp_ok = st.lp_ok[i];
                if (st.lp_ok[i]) v[i].lp_active = l->active, v[i].lp_slip = l->slip, v[i].lp_num = l->num, v[i].lp_den = l->den, v[i].lp_in_ms = l->in_ms, v[i].lp_out_ms = l->out_ms;
            }
            put(i, &v[i], ok ? di.content_id : 0);
#ifdef __linux__
            /* The preload can arrive after screen_init. Once the SDK
             * has seen stems, the image must already be present. */
            static int probed;
            if (!probed && g_fw && ok && di.has_stems==1) {
                probed=1;
                dl_iterate_phdr(stem_image,&stem_core);
            }
#endif
            if (stem_core.wave) stem_feed(&stem_core,S,i,&stems[i],ok ? &di : NULL,t,&stem_budget,own_read);
        }
        const uint8_t h = GET(pr_hold);
        if (h != beat) beat = h, held = t;
        atomic_store(&g_hold, h && t - held < HOLD_MS * 1000000LL);
        filters_told(t);
        int which[2], master[2];
        ns_lights(S, which, master);
        for (int s = 0; s < 2; s++) PUT(shown[s], which[s]), PUT(master[s], master[s]);
        PUT(panel, atomic_load(&g_panel));
        PUT(fx_open, atomic_load(&g_fx_open));
        usleep(2000);
    }
    return NULL;
}
/* 2/1, 1/1, 1/2, 1/4, 1/8, 1/16 -> 0..5; anything else (a pair caught half written) -> -1 */
static int zoom_level(uint32_t v)
{
    static const uint32_t L[NS_ZOOMS] = { 2 | 1u << 16, 1 | 1u << 16, 1 | 2u << 16, 1 | 4u << 16, 1 | 8u << 16, 1 | 16u << 16 };
    for (int i = 0; i < NS_ZOOMS; i++) if (v == L[i]) return i;
    return -1;
}
/* the fixed way to the decks' objects and to the stock screen, one turn of the watcher. The objects live as long as EP147; what does not read as it should is looked for anew */
#define WAY_AGAIN_MS 500
#define WAY_MOST_MS 20000 /* tell the log after this long */
static void direct_step(us_read_fn rd, long t)
{
    static dm_screen scr;
    static long at = -100000, since = -1, found = -100000;
    const int way = atomic_load(&g_way);
    dm_seen n = { 0, -1 };
    if (scr.view) dm_look(rd, NULL, &scr, &n);
    if ((way != 1 || tw_asks(&g_tw) || !n.decks || n.fx < 0) && t - at >= WAY_AGAIN_MS) {
        ts_found f;
        at = t;
        if (dm_find_screen(rd, NULL, &scr)) dm_look(rd, NULL, &scr, &n);
        if (way != 1 || tw_asks(&g_tw)) {
            if (dm_find(rd, NULL, &scr, &f)) {
                since = -1, tw_put(&g_tw, &f);
                if (way != 1) atomic_store(&g_way, 1), C->log(MOD_ID, "loops, jump sizes, ON AIR and tempo ranges: found directly, without a walk through the memory");
            } else if (since < 0) since = t;
            else if (way >= 0 && t - since > WAY_MOST_MS) atomic_store(&g_way, -1), C->log(MOD_ID, "loops, jump sizes, ON AIR and tempo ranges: not where they should be: retrying fixed pointers");
        }
    }
#ifdef NS_TEST
    if (access("/tmp/next-screen-fx0", F_OK) == 0 || access("/tmp/next-screen-fx1", F_OK) == 0) n.fx = -1;
#endif
    if (t - found >= 60 && (atomic_exchange(&g_find_load, 0) || t - found >= 1000))
        load_find(rd, &scr), found = t;
    if (n.decks) {
        for (unsigned d = 0; d < 4; d++) {
            const int page = dm_pad(rd, NULL, scr.view, d);
            if (atomic_exchange(&g_pad_mode[d],page) != page) pilot_pad_change(d);
        }
        atomic_store(&g_mem_decks, n.decks), atomic_store(&g_mem_ms, t);
        /* at once, not at the next tick: the program draws the other layout, and a finger is taken by its places */
        if (GET(decks) != n.decks) PUT(decks, n.decks);
        atomic_store(&g_decks4, n.decks == 4);
    }
    atomic_store(&g_mem_fx, n.decks && n.fx >= 0);
    if (n.decks && n.fx >= 0) atomic_store(&g_fx_open, n.fx ? PT_OPEN : PT_CLOSED); /* while it slides the stock one is seen, as when it is open */
}
/* the decks' own objects, for the feeder. They live as long as EP147 too; the feeder tells when one no longer reads as it should */
static void units_step(us_read_fn rd, long t)
{
    static long at = -100000, since = -1;
    static int told;
    uintptr_t u[4];
    if (atomic_load(&g_unit_ok) || t - at < WAY_AGAIN_MS) return;
    at = t;
    if (since < 0) since = t;
    if (dp_find_units(rd, NULL, u, g_player)) {
        for (int i = 0; i < 4; i++) atomic_store(&g_unit[i], u[i]);
        atomic_store_explicit(&g_unit_ok, 1, memory_order_release), since = -1, told = 0;
    } else if (!told && t - since > WAY_MOST_MS) told = 1, C->log(MOD_ID, "the decks' places: not where they should be in the deck program: the core's word"); /* and looked for on */
}
static void *watcher(void *a)
{
    (void)a;
    for (;;) {
        rescue_one();
        if (atomic_load(&g_run) || pilot_watching()) {
            units_step(tab_mem_read, now_ms());
            if (atomic_load(&g_unit_ok)) pilot_objects(tab_mem_read, NULL, g_player);
            direct_step(tab_mem_read, now_ms());
            /* Exclusive fallback if the core refused the feed thread.
             * Pilot never uses file names from the SDK cache. */
            if (atomic_load(&g_feed_failed) && pilot_watching()) {
                static const ns_deck empty[4];
                load_look(now_ns(), empty);
            }
            if (pilot_watching()) for (int d = 0; d < 4; d++) pilot_grid(d, atomic_load(&g_ls[d]));
            PUT(info_open, ti_watch_step(&g_ti, now_ms()) == TI_OPEN);
            tw_watch_step(&g_tw, tab_mem_read, NULL, now_ms());
            uint32_t z = 0;
            const int lv = tab_mem_read(NULL, FW_ZOOM, &z, sizeof z) == 0 ? zoom_level(z) : -1;
            if (lv >= 0) atomic_store(&g_zoom, lv);
        }
        wr_watch();
        usleep(20000);
    }
    return NULL;
}
/* Kept as a null callback for the standalone screen tests. */
static int scan1(ts_found *f) { (void)f; return 0; }

/* ---- the UI thread ---- */
static int s_whole, s_newlook; /* the picture and the look asked for */
static int s_on, s_pid, s_dying, s_up, s_layout, s_survivor;
static int64_t s_stop_at, s_alive_at, s_swap_at, s_visible_stall;
static unsigned s_swap;
static int s_stale;
static unsigned long s_xid;
static int64_t s_t0, s_look, s_stood, s_ticked;
static uint32_t s_alive, s_gen;
/* The stock screen paused under ours: only on our fork of the core (az2_screen), only while this row is on, and only
 * while our pictures keep coming. The order is always: first the core paints again, then our window goes. */
#define HOST_LEASE_MS 1000
#ifndef HOST_STALE_NS
#define HOST_STALE_NS 500000000LL /* no new picture for this long: the stock screen comes back */
#define HOST_PROVE_NS 500000000LL
#define HOST_AGAIN_NS 2000000000LL
#endif
#define HOST_FRAMES 30
static az2_screen_fn s_az2;
static int g_row_pause = -1;
static int s_hstate, s_asked, s_aside, s_held, s_pause;
static uint32_t s_fr, s_fr0;
static int64_t s_fr_ns, s_shown_ns, s_held_ns;
static int host(int what)
{
    if (!s_az2 || (what == AZ2_BACK && !s_asked)) return AZ2_OPEN;
    const ns_geo *g = &NS_GEO[GET(whole) == 1];
    az2_screen_v1 q = { .abi = AZ2_SCREEN_ABI, .size = sizeof q, .what = what, .xid = s_xid, .n = 1, .lease_ms = HOST_LEASE_MS };
    /* the stock BEAT FX panel shows through our window's hole, in the upper picture only */
    q.cover[0] = (az_rect){ 0, g->wy, GET(whole) != 1 && atomic_load(&g_fx_open) != PT_CLOSED ? NS_FX_HOLE : NS_W, g->wh };
    const int r = s_az2(MOD_ID, &q);
    s_asked = what == AZ2_KEEP;
    if (r != s_hstate) C->log(MOD_ID, "stock screen: %d -> %d", s_hstate, r), s_hstate = r;
    return r;
}
#ifndef HUNG_NS
#define HUNG_NS 4000000000LL /* longer than a load of a track (frames up to 60 ms late) or a change of the program (about a second) */
#endif
/* A same-pid exec can straddle a walk of the X tree. Only accept the
 * requested generation, even if both sets of windows are still there. */
static int current_windows(void)
{
    return GET(state) == NS_ST_RUNNING && GET(gen) == s_gen;
}
static int window_find(unsigned bit, const char *title, int w, int h, unsigned long *id)
{
    char name[NS_WINDOW_NAME];
    unsigned long x = 0;
    if (!current_windows()) return 0;
    if (C->xwin_find(MOD_ID, s_pid, ns_window_title(name, title, s_gen), w, h, &x) || !x) return 0;
    if (!current_windows()) return 0;
    *id = x;
    PUT(window_found, GET(window_found) | bit);
    return 1;
}
static void window_lost(unsigned bit, unsigned long *id)
{
    *id = 0;
    PUT(window_found, GET(window_found) & ~bit);
}
static unsigned long s_bxid; /* the program's Browse window */
static int s_bup, s_bbeat, s_blast;
static int64_t s_blook, s_bmoved, s_btold;
static void browse_down(void)
{
    if (s_bup && s_bxid) C->xwin_show(MOD_ID, s_bxid, (az_rect){ 0, 0, 0, 0 }, 0);
    if (s_bup) atomic_store(&g_going, now_ms() + GOING_MS);
    s_bup = 0, PUT(br_up, 0);
}
/* The view on the screen. The core knows of a change late: WAVEFORM from its paintings, 65 ms after the last one, SOURCE from its title's pixels, two or three
 * times a second, PLAYLIST and the track filter not at all. The program asks the deck program itself, 60 times a second; while it does (br_look moves) its
 * word goes before the core's. Not before the Mod Menu: that is the core's own and lies over every view */
#define WORD_NS 400000000LL
static int s_said; /* the program's word (shared.h, br_view) */
static int selected_view(int v,int said)
{
    return v == AZ_VIEW_MENU || !said ? v : said == 1 ? AZ_VIEW_DECK : AZ_VIEW_BROWSE;
}
static int view_now(int64_t t)
{
    const int look = GET(br_look), v = C->view();
    if (look != s_blast) s_blast = look, s_btold = t;
    s_said = s_on && GET(br_want) && look && t - s_btold < WORD_NS ? GET(br_view) : 0;
    atomic_store(&g_in_browser, v == AZ_VIEW_BROWSE || s_said >= 2);
    return selected_view(v,s_said);
}
/* BROWSE: the program's window lies over the stock screen, and the program gives it its shape: all of it while it holds what the stock screen shows, else nothing.
 * So it comes and goes with the view and not with our ticks. It is taken away where it may not show, and when it shows and stands still; on WAVEFORM after a
 * while only, for a DJ goes there and back within one tick, and told a tick before (br_up 0): the program then shows nothing in it until it is up again */
#define IDLE_NS 1000000000LL
#define FRESH_NS 350000000LL
#define OVER_NS 550000000LL /* the longest that our WAVEFORM waits for it: the program's own 400 ms, and its drawing */
static void browse_tick(int64_t t, int view)
{
    static ns_playlist_hold hold;
    static int64_t next;
    static int shift;
    const int editing = ns_extras_on(&g_extras, C, t) & NS_PLAYLIST_EDIT;
    if (t >= next) {
        shift = g_shift_grab >= 0 && C->row_value(g_shift_grab) == 1;
        next = t + 1000000000LL;
    }
    const int on = s_on && g_fw && g_row_browse >= 0 && C->row_value(g_row_browse) == 1;
    g_grab_stock = playlist_hold(&hold, t / 1000000, on && view == AZ_VIEW_BROWSE, editing,
                                 atomic_load(&g_shift) == shift, atomic_load(&g_knob_press_at),
                                 atomic_load(&g_knob) & 1, atomic_load(&g_knob_back_at));
    const int allowed = !g_grab_stock && !GET(info_open);
    int watch = allowed && view != AZ_VIEW_MENU;
    int may = watch;
#if BR_SOURCE
    /* The core also calls the right-hand preview MENU. Keep sampling
     * SOURCE behind it, but never raise an unverified or full menu. */
    if (allowed && view==AZ_VIEW_MENU && GET(touch.stock.source)) {
        uint64_t id=ns_face(S,NS_LIST);
        watch=1;
        may=GET(touch.stock.preview) && GET(br_beat) && !(GET(br_block)&NS_BLOCK_LIST) &&
            ns_has(id,NS_LIST_SOURCE) && ns_has(id,NS_LIST_HOLE) &&
            ns_inner_fresh(S,(uint32_t)(id>>32),t);
    }
#endif
    PUT(br_want, (uint8_t)(!on ? 0 : watch ? 1 : 2));
    if (atomic_load(&g_msg) == 2) { browse_down(); return; }
    const int beat = GET(br_beat);
    if (beat != s_bbeat) s_bbeat = beat, s_bmoved = t;
    static int64_t idle; /* since when it is on WAVEFORM with nothing in it */
    if (beat || view != AZ_VIEW_DECK) idle = 0;
    else if (!idle) idle = t;
    int up = on && may && (beat ? t - s_bmoved < FRESH_NS : s_btold && t - s_btold < WORD_NS && !(idle && !s_bup));
    if (up && (beat || GET(touch.cover)) && !claim_glass()) up = 0; /* the window is there early, and empty: until it shows, a finger is the stock screen's */
    if (up && s_bup) {
        const int told = !GET(br_up), go = idle && t - idle > IDLE_NS;
        if (go && told) up = 0; else PUT(br_up, (uint8_t)!go);
    }
    if (up == s_bup) return;
    if (!up) { browse_down(); return; }
    if (!s_xid) return; /* our WAVEFORM's window first: see below */
    if (!s_bxid) {
        if (t - s_blook < 300000000LL) return;
        s_blook = t;
        if (!window_find(NS_WIN_BROWSE, NS_BTITLE, 100, 100, &s_bxid)) return;
    }
    /* the core stacks windows in the order of its table, and gives the first free place: our WAVEFORM takes one before it, so that Browse lies above it whichever comes
     * first, and neither is seen half drawn under the other */
    const int ahead = !s_up && C->xwin_show(MOD_ID, s_xid, (az_rect){ 0, NS_GEO[GET(whole) == 1].wy, NS_W, NS_GEO[GET(whole) == 1].wh }, 1) == 0;
    const int rc = C->xwin_show(MOD_ID, s_bxid, (az_rect){ 0, NS_BWY, NS_W, 800 - NS_BWY }, 1);
    if (ahead) C->xwin_show(MOD_ID, s_xid, (az_rect){ 0, 0, 0, 0 }, 0);
    if (rc != 0) { window_lost(NS_WIN_BROWSE, &s_bxid), s_blook = t; return; } /* gone, or not to be: the stock screen stays */
    s_bup = 1, PUT(br_up, 1);
}
/* the stock program's own messages, by the program's word: while it says 2 our window is away and the stock screen shows them */
static int64_t s_mmoved;
static int s_mbeat, s_msg, s_minfo; /* the last word; INFO was ours when a message took our window away: it is ours again after it */
static int msg_now(int64_t t)
{
    const int beat = GET(msg_beat);
    if (beat != s_mbeat) s_mbeat = beat, s_mmoved = t;
    /* A live, inconclusive page walk is timed by the list gate. A
     * stopped reader, real question or WAVEFORM still has its own veto. */
    const int m = !s_on ? 0 : !beat || t - s_mmoved >= WORD_NS || GET(msg) >= 2 ? 2 :
        GET(msg_gap) && GET(br_view)==4 ? GET(msg) : ns_message(S,t);
    if (m != s_msg && (m == 2 || s_msg == 2)) ns_revoke(S,t);
    if (m != s_msg) atomic_store(&g_msg, m), s_msg = m;
    return m;
}
/* INFO: the small window over the stock header, only while the stock INFO panel is open under our picture */
static unsigned long s_hxid;
static int s_hup;
static int64_t s_hlook;
static void head_tick(int up, int64_t t)
{
    if (up == s_hup) return;
    if (!up) {
        atomic_store(&g_head, 0); /* first the finger is the deck's again, then it is seen */
        if (s_hxid) C->xwin_show(MOD_ID, s_hxid, (az_rect){ 0, 0, 0, 0 }, 0);
        s_hup = 0;
        return;
    }
    if (!s_hxid) {
        if (t - s_hlook < 300000000LL) return;
        s_hlook = t;
        if (!window_find(NS_WIN_INFO, NS_ITITLE, IN_HEAD_W, IN_HEAD_H, &s_hxid)) return;
    }
    if (C->xwin_show(MOD_ID, s_hxid, (az_rect){ IN_HEAD_X, 0, IN_HEAD_W, IN_HEAD_H }, 1) != 0) { window_lost(NS_WIN_INFO, &s_hxid), s_hlook = t; return; } /* the stock buttons are seen, and work */
    s_hup = 1, atomic_store(&g_head, 1);
}
/* INFO over BROWSE: our X over the stock "i", while the program says that INFO lies there and its window is up */
static unsigned long s_ixid;
static int s_iup;
static int64_t s_ilook;
static void x_tick(int up, int64_t t)
{
    if (up && !s_ixid) {
        if (t - s_ilook < 300000000LL) return;
        s_ilook = t;
        if (!window_find(NS_WIN_X, NS_XTITLE, IB_XW, IB_XH, &s_ixid)) return;
    }
    if (up == s_iup) return;
    s_iup = up;
    if (C->xwin_show(MOD_ID, s_ixid, up ? (az_rect){ IB_XX, 0, IB_XW, IB_XH } : (az_rect){ 0, 0, 0, 0 }, up) != 0 && up) s_iup = 0, window_lost(NS_WIN_X, &s_ixid), s_ilook = t; /* the blue "i" is seen, and closes it too */
}
/* the program can show INFO itself: its word, and it still comes */
#define INFO_NS 400000000LL
static int info_ready(int64_t t)
{
    static uint8_t had;
    static int64_t at;
    const uint8_t n = GET(in_ready);
    if (n != had) had = n, at = t;
    return n && t - at < INFO_NS;
}
/* our strip over the stock header: its window lies there while one of our pictures is up; what of it is seen, and when, the program decides (toprun.h). It is taken away when the program shows it and stands still */
static int g_row_top = -1, s_tup, s_tbeat;
static unsigned long s_txid;
static int64_t s_tlook, s_tmoved;
static void top_tick(int up, int64_t t)
{
    const int beat = GET(top_beat);
    if (beat != s_tbeat) s_tbeat = beat, s_tmoved = t;
    if (GET(top_show) && t - s_tmoved > WORD_NS) up = 0;
    if (up && !s_txid) {
        if (t - s_tlook < 300000000LL) return;
        s_tlook = t;
        if (!window_find(NS_WIN_TOP, NS_TTITLE, 100, 50, &s_txid)) return;
    }
    static int width;
    int w=up ? (GET(top_show)==TP_BANNER ? NS_W : TOP_W) : 0;
    if (up == s_tup && w==width) return;
    width=w;
    if (!up) atomic_store(&g_top_going, now_ms() + GOING_MS);
    PUT(top_up, (uint8_t)up), atomic_store(&g_top, up), s_tup = up;
    if (s_txid && C->xwin_show(MOD_ID, s_txid, up ? (az_rect){ 0, 0, w, TOP_H } : (az_rect){ 0, 0, 0, 0 }, up) != 0 && up) PUT(top_up, 0), atomic_store(&g_top, 0), s_tup = 0, window_lost(NS_WIN_TOP, &s_txid), s_tlook = t;
}
static void windows_down(void)
{
    host(AZ2_BACK); /* first the stock screen paints, then our windows go */
    s_aside = s_held = 0;
    if (s_up) atomic_store(&g_going, now_ms() + GOING_MS);
    shown(0);
    head_tick(0, 0), s_hxid = 0, s_hlook = 0, x_tick(0, 0), s_ixid = 0, s_ilook = 0;
    top_tick(0, now_ns()), s_txid = 0, s_tlook = 0;
    browse_down();
    s_bxid = 0, s_bbeat = 0, s_blook = 0, s_blast = 0, s_btold = 0, s_said = 0;
    PUT(br_want, 0);
    if (s_xid && s_up) C->xwin_show(MOD_ID, s_xid, (az_rect){ 0, 0, 0, 0 }, 0);
    s_xid = 0, s_up = 0, s_look = 0;
    s_alive_at = s_swap_at = s_visible_stall = s_stale = 0;
    s_stood = s_ticked = 0, s_minfo = s_mbeat = s_tbeat = 0;
    PUT(visible, 0);
    PUT(window_found, NS_WIN_MANAGED);
    leave_glass();
}
static void stop_program(void)
{
#ifdef NS_FILM
    atomic_store(&hands->active, 0);
#endif
    windows_down();
    if (s_pid > 0) {
        s_dying = s_pid;
        s_stop_at = now_ns();
        C->launch_stop(MOD_ID,s_dying);
    }
    s_pid = 0;
    atomic_store(&g_run, 0), atomic_store(&g_hold, 0);
    pilot_screen(0);
}
static void give_up(const char *why)
{
    char b[111];
    snprintf(b, sizeof b, "AZ Ultimate: %s", why);
    C->log(MOD_ID, "%s", b);
    C->banner(MOD_ID, b, 6000);
    stop_program();
    s_on = 0;
    C->row_set(g_row, 0);
}
/* Count actual automatic launches, not ticks, scheduled times or
 * manual starts. A short-lived success must not refill the budget. */
static const int retry_seconds[] = { 15, 30, 60, 120, 240 };
enum { RETRIES = sizeof retry_seconds / sizeof retry_seconds[0] };
static int64_t s_again, s_retry_at, s_retries[RETRIES];
static int s_nretry, s_trying, s_quick; /* quick: the first new start after a fall */

static void retry_program(int64_t t, const char *why)
{
    while (s_nretry && t - s_retries[0] >= 600000000000LL) {
        --s_nretry;
        memmove(s_retries, s_retries + 1, s_nretry * sizeof *s_retries);
    }
    s_trying = 0;
    if (s_nretry == RETRIES) { give_up(why); return; }
    stop_program();
    s_on = 0;
    const int delay = s_quick ? 1 : retry_seconds[s_nretry];
    s_retry_at = t + delay * 1000000000LL;
    C->log(MOD_ID, "%s, retry %d in %d s", why, s_nretry + 1, delay);
}
static void start_program(const char *path)
{
    const char *av[] = { "1", ns_log_arg(), NULL };
    /* cores 0-3: core 4 is the audio's, core 5 paints the deck's screen */
    const az_launch_opts o = { .size = sizeof o, .cpu_mask = 0x0f, .mem_mb = 256 };
    /* the old program is gone, but our own threads read some of these */
    S->err[0] = 0, PUT(visible, 0), PUT(whole, s_whole), PUT(look, (uint8_t)s_newlook), PUT(decks, C->view() == AZ_VIEW_DECK && deck_layout() ? deck_layout() : 2), PUT(alive, 0), s_alive = 0;
    PUT(welcome,0), PUT(welcome_up,0);
    PUT(br_want, 0), PUT(br_beat, 0), PUT(br_look, 0), PUT(br_view, 0), PUT(pr_hold, 0), PUT(ctl_open, 0), PUT(in_ready, 0), PUT(msg_sample, 0), PUT(msg_gap, 0), PUT(msg, 2), PUT(msg_beat, 0), PUT(top_up, 0), PUT(top_show, 0), PUT(top_beat, 0), PUT(box_at, 0), PUT(br_ib, 0), PUT(br_win, 0), PUT(sheet, 0);
#if BR_INNER
    ns_inner_live(S,0,0);
    PUT(touch.face[0],0);
    PUT(touch.stock.source,0), PUT(touch.stock.preview,0);
#endif
    if (GET(pr_down)) atomic_store(&g_rescuing, stroke());
    PUT(beat_ns, now_ns());
    PUT(state, NS_ST_STARTING);
    s_gen = GET(gen);
    PUT(window_found, NS_WIN_MANAGED), PUT(found_gen, s_gen), PUT(picture_ready, 0);
    pilot_screen(1);
    atomic_store(&g_run, 1);
    s_t0 = now_ns(), s_look = 0;
    if (s_retry_at) {
        s_retries[s_nretry++] = s_t0;
        s_retry_at = 0;
        s_trying = 1;
    }
    s_pid = C->launch(MOD_ID, path, av, &o);
    if (!s_trying) C->log(MOD_ID, "started: pid %d", s_pid);
    if (s_pid <= 0) {
        s_pid = 0;
        /* Preserve the backoff for retries, but a refusal on a pull
         * must never exhaust it and save OFF. */
        if (s_trying && s_nretry < RETRIES) { retry_program(now_ns(),"launch failed"); return; }
        if (s_trying && s_nretry) --s_nretry;
        stop_program();
        s_on = have_program = 0;
        s_again = now_ns() + (s_trying ? 240000000000LL : 2000000000LL);
    }
}
/* the user's switch, looked at on every tick: switching it on again also takes the lock off */
static void host_row(void)
{
    if (!s_az2) return;
    int want = g_row_pause >= 0 && C->row_value(g_row_pause) == 1;
#ifdef NS_TEST
    want = access("/tmp/next-screen-pause", F_OK) == 0;
#endif
    if (want && !s_pause) host(AZ2_UNLOCK);
    s_pause = want;
}
/* our window is up: may the stock screen rest under it? */
static void host_tick(int64_t t, int late, int over)
{
    if (!s_az2) return;
    const uint32_t f = __atomic_load_n(&S->frames, __ATOMIC_RELAXED), a = __atomic_load_n(&S->alive, __ATOMIC_RELAXED);
    if (s_held) { /* it stopped: hidden until it turns again, and then a while longer */
        static uint32_t a0;
        if (a == a0) s_held_ns = t;
        a0 = a;
        if (t - s_held_ns > HOST_AGAIN_NS) s_held = 0;
        return;
    }
    static int asides;
    if (s_msg || over || !s_pause || (!s_up && !s_aside)) { host(AZ2_BACK), s_aside = 0; return; }
    if (GET(welcome_up)&FI_PAGE) {
        host(AZ2_BACK);
        s_aside=0; s_fr_ns=t;
        return;
    }
    if (f != s_fr || late || s_aside) s_fr = f, s_fr_ns = t;
    if (t - s_fr_ns > HOST_STALE_NS) {
        if (host(AZ2_LOST) == AZ2_LOCKED) {
            C->banner(MOD_ID, "AZ Ultimate: the stock screen is no longer paused", 6000);
            if (g_row_pause >= 0) C->row_set(g_row_pause, 0);
        }
        s_held = 1, s_held_ns = t;
        return;
    }
    if (!s_aside && (f - s_fr0 < HOST_FRAMES || t - s_shown_ns < HOST_PROVE_NS)) return;
#ifdef NS_TEST
    if (access("/tmp/next-screen-mute", F_OK) == 0) return; /* the mod no longer asks */
#endif
    const int r = host(AZ2_KEEP);
    /* the deck shows something of its own over the WAVEFORM screen; or it is BROWSE coming, which the program's word tells a moment later */
    asides = r == AZ2_ASIDE ? asides + 1 : 0;
    s_aside = asides > (s_said == 1);
}
/* for the log, once each: how often the frames come on a deck (nobody has measured it), and that they stopped. The core tells of a filter that it switched off in our log too */
static void frames_tick(int64_t t)
{
    static int64_t t0, moved;
    static uint32_t fx0, pads0, was;
    static int told;
    const uint32_t n = atomic_load(&g_fx_n);
    if (!t0) t0 = moved = t, fx0 = was = n, pads0 = atomic_load(&g_pads_n);
    if (n != was) was = n, moved = t;
    if (!(told & 1) && t - t0 > 60000000000LL) told |= 1, C->log(MOD_ID, "in the first minute: %u mixer frames, %u of the buttons", n - fx0, atomic_load(&g_pads_n) - pads0);
    if (!(told & 2) && n && t - moved > 10000000000LL) told |= 2, C->log(MOD_ID, "no mixer frame for 10 s after %u: the BEAT FX tab goes by the deck program's memory", n);
}
/* Only the UI thread may persist a choice. Two taps between ticks cancel. */
static void decimals_tick(void)
{
    if (g_row_decimals < 0) return;
    const unsigned taps = __atomic_exchange_n(&S->bpm_taps, 0, __ATOMIC_ACQ_REL);
    int two = C->row_value(g_row_decimals) == 1;
    int choice=two^(taps&1);
#if BR_SHORT
    /* Absolute choices, independent of Pilot. Coalesce on the UI thread
     * and discard any finger whose SHORTCUT picture has since gone. */
    static uint32_t lost;
    ns_contact c;
    for (int n=0;n<NS_TAPS && ns_next(&bpm_choices,&c,&lost)==1;n++) {
        int64_t t=now_ns();
        if (t>=c.at && t-c.at<150000000 && ns_live_contact(S,c.at) && GET(touch.ready) &&
            ns_inner_ready(S,c.id,t)) choice=(int)c.word;
    }
#endif
    if (choice!=two && !C->row_set(g_row_decimals,choice)) two=choice;
    PUT(bpm_two, (uint8_t)two);
    int up = C->row_value(g_row) == 1;
#ifdef NS_TEST /* the emulator has no graphics chip: the fader alone, by a file */
    if (access("/tmp/next-screen-whole", F_OK) == 0) two = up = 1;
#endif
    wr_tick(two && up ? WB_STRONG : WB_OFF, now_ns()); /* the only strength that b.sr felt on the deck as a hold (2026-12-28) */
    PUT(bpm_land, (uint8_t)wr_land());
}
/* the logo, until our screens are there */
static int64_t s_init_ns, s_first_ns;
static az_surface *g_spl;
static ns_splash s_spl;
static void spl_fill_(void *u, int x, int y, int w, int h, uint32_t rgb) { C->fill_rect((az_draw *)u, x, y, w, h, rgb); }
static void spl_paint(az_draw *d, az_rect a, void *u)
{
    (void)u;
    if (!atomic_load(&s_spl_up)) { pilot_fourth(d, a); return; }
    static unsigned char word[SPW_W * SPW_H * 4], credit[SPC_W * SPC_H * 4];
    static int credit_had;
    const int ms = (int)(now_ms() - s_spl.t0);
    C->fill_rect(d, a.x, a.y, a.w, a.h, 0);
    spl_wave(ms, NS_W / 2, 350, spl_fill_, d);
    if (spl_word(ms, word)) C->draw_image(d, SPW_X, SPW_Y, word, SPW_W, SPW_H);
    if (spl_credit(ms, credit, &credit_had)) C->draw_image(d, SPC_X, SPC_Y, credit, SPC_W, SPC_H);
}
static int spl_input(const az_event *e, void *u) { (void)e, (void)u; return atomic_load(&s_spl_up); } /* what lies under it cannot be seen: no finger for it */
static int inner_drawn(uint64_t face, int64_t t) /* SOURCE and SHORTCUT count once their picture has gone through X */
{
#if BR_INNER
    return !ns_has(face, NS_LIST_INNER) || ns_inner_ready(S, face, t);
#else
    return (void)face, (void)t, 1;
#endif
}
static void splash_tick(int64_t t, int want)
{
    if (!g_spl || s_spl.is == SPL_DONE) return;
    /* The core may say SOURCE long before our reader starts: a picture of ours counts once it is up and drawn, the empty SOURCE too. What the reader
     * leaves to the stock screen ends the logo as well, and with Browse off each screen that is not WAVEFORM */
    const int v = C->view(), run = s_on && s_xid && GET(state) == NS_ST_RUNNING, browse = g_row_browse >= 0 && C->row_value(g_row_browse) == 1;
    /* The logo can cover the black boot interval. Once the deck has a
     * known view it has the same observation requirement as our windows. */
    const int guard = ns_guard(S) & 3;
    const int message = (v != AZ_VIEW_OTHER || GET(msg_beat)) && ns_message(S,t);
    const int64_t sample = GET(msg_sample);
    const char *stop = !want ? " (row off)" : guard & NS_MODAL ? " (core modal)" :
        guard ? " (core cutoff)" : !message ? NULL :
        !GET(msg_beat) || !sample || t-(sample & ~3LL) >= NS_MSG_NS ?
            " (no fresh view sample)" : " (deck message or uncertain view)";
    want = !stop;
    const uint64_t face = ns_face(S, NS_LIST);
    const int drawn = (s_up && __atomic_load_n(&S->frames, __ATOMIC_RELAXED) - s_fr0 >= 3) || (s_bup && GET(br_beat) && face && inner_drawn(face, t));
    const int stock = run && (browse ? v == AZ_VIEW_MENU || (v != AZ_VIEW_OTHER && GET(br_look) && GET(br_view) == 3) : v != AZ_VIEW_OTHER && v != AZ_VIEW_DECK);
#if BR_SOURCE
    /* A native SOURCE pane or stock veto takes precedence over the
     * logo's minimum time. Never log the selection or pane. */
    if (v == AZ_VIEW_SOURCE && (stock || (ns_has(face, NS_LIST_SOURCE) && ns_has(face, NS_LIST_HOLE)))) want = 0;
#endif
    const int up = spl_step(&s_spl, t / 1000000, want, v != AZ_VIEW_OTHER, have_program, drawn || stock);
    if (up && !s_spl_up) {
        if (g_fw) pilot_cover();
        C->surface_place(g_spl, (az_rect){ 0, 0, NS_W, 800 });
    }
    if (up != s_spl_up) C->surface_show(g_spl, up);
    if (up && t / 1000000 - s_spl.t0 <= SPL_OPEN_MS + 100) C->surface_redraw(g_spl);
    if (!up && s_spl.t0) C->log(MOD_ID, "start: first turn %d ms after loading, the logo stood %d ms%s", (int)((s_first_ns - s_init_ns) / 1000000), (int)(t / 1000000 - s_spl.t0), stop ? stop : drawn ? "" : stock ? " (a stock view)" : " (nothing of ours came)");
    atomic_store(&s_spl_up, up);
}
static int again(int64_t t)
{
    static int tries;
    if (t - s_init_ns > 45000000000LL || ++tries > 8) return 0;
    s_again = t + 500000000LL;
    C->log(MOD_ID, "the start did not take: try %d comes in half a second", tries + 1);
    return 1;
}
static int window_ready(int64_t t)
{
    if (!current_windows()) return 0;
    if (!s_xid) {
        if (s_look && t - s_look < 60000000LL) return 0;
        if (!s_look) s_t0 = t; /* even a late first tick gets a full search */
        s_look = t;
        if (!window_find(NS_WIN_WAVE, NS_TITLE, 100, 100, &s_xid)) {
            if (current_windows() && t - s_t0 >= 15000000000LL) retry_program(t, "its window was not found");
            return 0;
        }
        PUT(window_found, GET(window_found) | NS_WIN_PREPARE);
        s_t0 = t;
    }
    /* Leave even the Browse stacking reservation until the first swap
     * and background are complete. No touch ownership or stock lease. */
    if (!s_stale && (GET(window_found) & NS_WIN_PREPARE)) {
        const int ready = GET(picture_ready);
        if (!ready || ready != (s_whole ? GET(decks) : 1)) {
            if (t - s_t0 >= 15000000000LL && current_windows()) retry_program(t, "it stopped answering");
            return 0;
        }
    }
    return current_windows();
}
#include "firststart.h"
static void screen_tick(void)
{
    if (g_fw) pilot_tick(AZ_HAS(C, deck_count) ? deck_layout() : 0, S && GET(info_open), s_up || atomic_load(&s_spl_up));
    if (g_row < 0) return;
    if (!s_first_ns) s_first_ns = now_ns();
    decimals_tick();
    int64_t t = now_ns();
    frames_tick(t);
    PUT(jump2_first, g_jump2 >= 0 && C->row_value(g_jump2) == 1);
    int want = C->row_value(g_row) == 1;
#ifdef NS_TEST /* the emulator test switches it with a file */
    want = access("/tmp/next-screen-on", F_OK) == 0;
#endif
    if (!want) s_retry_at = s_again = 0, s_trying = 0;
    splash_tick(t, want && !s_retry_at && !s_trying);
    int lag = g_row_lag >= 0 ? C->row_value(g_row_lag) : 5;
    PUT(lag_ms, LAG[lag >= 0 && lag < 8 ? lag : 5]);
    PUT(zoom, atomic_load(&g_zoom));
    PUT(beat_ns, t);
    host_row();
    if (s_dying || s_survivor) {
        const int pid = s_dying ? s_dying : s_survivor;
        if (C->launch_alive(MOD_ID,pid) != 0) {
            if (s_dying && t - s_stop_at >= 30000000000LL) {
                s_survivor = s_dying;
                s_dying = 0;
                C->banner(MOD_ID,"AZ Ultimate: still stopping, stock screen active",6000);
            }
            return; /* never replace an unconfirmed survivor */
        }
        s_dying = s_survivor = 0;
    }
    s_whole = g_row_whole >= 0 && C->row_value(g_row_whole) == 1;
    s_newlook = g_row_look < 0 || C->row_value(g_row_look) == 1; /* no row in the shipping build */
#ifdef NS_TEST
    if (access("/tmp/next-screen-box", F_OK) == 0) unlink("/tmp/next-screen-box"), C->banner(MOD_ID, "A box over the screen", 3000);
    s_whole = access("/tmp/next-screen-whole", F_OK) == 0, s_newlook = g_row_look < 0 || access("/tmp/next-screen-look", F_OK) == 0;
    if (access("/tmp/next-screen-fx0", F_OK) == 0) atomic_store(&g_fx_open, PT_CLOSED); else if (access("/tmp/next-screen-fx1", F_OK) == 0) atomic_store(&g_fx_open, PT_OPEN);
#endif
    /* Only comparison builds can change look. Wait for any stock press to finish first. */
    const int new_look = g_row_look >= 0 && s_newlook != GET(look) && !GET(pr_down) && !atomic_load(&g_hold);
    if (s_on && want && (s_whole != GET(whole) || new_look)) {
        stop_program(), s_on = 0;
        return;
    }
    { /* each is told of, so that it is known long before the seventh */
        static int told;
        const int n = atomic_load(&g_slow);
        if (n > told) C->log(MOD_ID, "slow touch %d of %d: %d us, %s", n, SLOW_MOST, atomic_load(&g_slow_us), atomic_load(&g_slow_land) ? "a finger that landed" : "one that moved"), told = n;
    }
    if (want && atomic_load(&g_slow) >= SLOW_MOST) { give_up("touches are not safe under it any more: off until the deck restarts"); return; }
    if (want && !s_on && (t < s_again || t < s_retry_at)) return;
    if (want != s_on) {
        if (!want) { s_on = 0; stop_program(); return; }
        /* The SDK owns a mutable path. Resolve immediately before each
         * admission, including a retry after the owner changed ports. */
        static int64_t told;
        char path[512];
        const char *assets = C->assets_dir(MOD_ID);
        have_program = assets && *assets && snprintf(path,sizeof path,"%s/nextscreen",assets) < (int)sizeof path;
        if (!have_program) {
            s_again = t + (t-s_first_ns < 30000000000LL ? 100000000LL : 1000000000LL);
            if (!told || t-told>20000000000LL) told=t, C->banner(MOD_ID, "AZ Ultimate: waiting for the USB stick", 6000);
            return;
        }
        s_on = 1;
        PUT(welcome_room,!s_whole && s_welcome.pending && !s_welcome.saved);
        start_program(path);
        return;
    }
    const int st = GET(state);
    if (s_on) {
        const uint32_t gen = GET(gen);
        /* STARTING can arrive one instruction before the new gen. Never
         * apply the previous process's 15 s deadline in that gap. */
        if (gen != s_gen || (st == NS_ST_STARTING && (s_xid || s_look))) {
            windows_down(); /* including Browse, even when WAVEFORM was never up */
            s_gen = gen;
            PUT(found_gen, gen);
            s_t0 = t;
        }
    }
    const int view = view_now(t);
    static int previous_view;
    if (view!=previous_view) {
        previous_view=view;
        __atomic_fetch_add(&S->header_epoch,1,__ATOMIC_RELEASE);
    }
    int layout = view == AZ_VIEW_DECK ? deck_layout() : 0;
    if (layout) { /* 4 DECK is drawn in the whole picture only; else it stays the deck's */
        if (!mem_fresh()) PUT(decks, layout), atomic_store(&g_decks4, layout == 4); /* else the watcher's, who sees it first */
    }
    int up = layout && (layout != 4 || s_whole);
    const int ready = info_ready(t), open = GET(info_open);
    const int msg = msg_now(t);
    if (msg == 2 && s_up && open && ready) s_minfo = 1;
    else if (!open || !ready) s_minfo = 0;
    if (open && !(ready && (s_up || s_minfo) && GET(whole) == 1)) up = 0; /* once it is the stock panel, it stays that until it is closed */
    if (msg == 2) up = 0;
    if (up) up = !s_aside && !s_held; else if (s_aside) s_aside = 0;
    if (layout != s_layout) { /* a tap where the tab or its handle is, just before the screen changed, may have met either screen */
        s_layout = layout;
        s_swap_at = t, s_visible_stall = 0;
        if (now_ms() - atomic_load(&g_zone_ms) < 700 && !(atomic_load(&g_mem_fx) && mem_fresh())) atomic_store(&g_fx_open, PT_UNKNOWN);
    }
    if (!s_on) return;
    if (st == NS_ST_FAILED) {
        char e[sizeof S->err];
        memcpy(e, S->err, sizeof e);
        e[sizeof e - 1] = 0;
        if (s_trying) { retry_program(t, e); return; }
        if (again(t)) { C->log(MOD_ID, "%s", e), stop_program(), s_on = 0; return; }
        give_up(e);
        return;
    }
    if (C->launch_alive(MOD_ID, s_pid) != 1) {
        /* in the deck's first seconds not all that it needs is there yet: tried again before it gives up */
        if (s_trying) { retry_program(t, "the program ended by itself"); return; }
        if (st != NS_ST_RUNNING && again(t)) { stop_program(), s_on = 0; return; }
        /* It ran and fell: in a set the DJ must not have to go into the Mod Menu. The first new start comes after a second, the next
         * ones after the usual pauses (the emulator's kill -9, 2026-12-28: until 0.28.1 the stock screen stood for good) */
        if (st == NS_ST_RUNNING) { s_quick = !s_nretry; retry_program(t, "the program ended by itself"); s_quick = 0; return; }
        give_up("the program ended by itself");
        return;
    }
    if (st != NS_ST_RUNNING) {
        if (t - s_t0 > 15000000000LL && GET(gen) == s_gen) {
            if (s_trying) retry_program(t, "no picture after 15 s");
            else give_up("no picture after 15 s");
        }
        return;
    }
    if (!window_ready(t)) return;
    if (layout && GET(pr_finger) && t-s_t0 > 15000000000LL && t-s_mmoved > 15000000000LL) {
        if (current_windows()) retry_program(t, "no view sample");
        return;
    }
    /* The heartbeat of the renderer while shown. A slow turn of ours
     * contributes at most one second. */
    const uint32_t alive = GET(alive);
    const int64_t gone = t - s_ticked;
    s_ticked = t;
    const int late = gone > 200000000LL;
    /* Poll the process even behind Browse. Keep its restart separate
     * from the visible surface deadline. The card worker participates
     * in alive, while only a completed swap advances frames. */
    const int lost_sample = s_stood && layout && msg == 2 && t - s_mmoved >= WORD_NS;
    const int changed = alive != s_alive;
    if (!s_alive_at || changed) s_alive_at = t;
    if (changed || (!s_up && !s_held && !s_stale && !lost_sample)) s_stood = 0;
    else s_stood += gone > 1000000000LL ? 1000000000LL : gone;
    s_alive = alive;
    const unsigned frame = GET(frames);
    if (!s_swap_at || frame != s_swap || (!s_up && !s_stale) || (changed && (GET(welcome_up)&FI_PAGE))) s_swap = frame, s_swap_at = t;
    else if (gone > 1000000000LL) s_swap_at += gone - 1000000000LL;
    /* A delayed UI sample alone cannot prove a renderer stall. */
    if (!s_up || (changed && s_swap_at == t)) s_visible_stall = 0;
    else s_visible_stall += gone > 1000000000LL ? 100000000LL : gone;
    if (s_up && s_visible_stall >= 750000000LL &&
        (s_stood >= 750000000LL || t - s_swap_at >= 750000000LL)) {
        s_stale = 1;
        ns_revoke(S, t);
    }
    if (s_stale) {
        if (t - s_alive_at < 150000000LL && t - s_swap_at < 150000000LL) s_stale = 0;
        else up = 0;
    }
    if (s_stood > HUNG_NS || (s_stale && !s_stood && t - s_swap_at > HUNG_NS) ||
        (!s_up && !s_held && !s_stale && t - s_alive_at > 4000000000LL)) {
        if (current_windows()) retry_program(t, "it stopped answering");
        return;
    }
    const int bup = s_bup;
    browse_tick(t, view);
    x_tick(!msg && s_bup && GET(br_beat) && GET(br_ib) != 0, t);
    /* from WAVEFORM to BROWSE: our WAVEFORM stays until the other window has its picture, and one turn more. The touches are the deck's from the first moment */
    static int64_t s_over;
    int over = !g_grab_stock && s_up && !up && msg != 2 && (s_said == 2 || s_said == 4) && !(s_said == 4 && bup && s_bup && s_bbeat);
    if (!over) s_over = 0;
    else if (!s_over) s_over = t;
    if (over && t - s_over > OVER_NS) over = 0;
    if (over && !s_stale) up = 1;
    if (!current_windows()) return;
    if (up && (GET(whole) == 1 || GET(touch.glass)) && !claim_glass()) up = 0;
    if (up != s_up) {
        if (up) {
            if (g_fw) pilot_cover();
            PUT(visible, 1);
        }
        else { if (!s_aside) host(AZ2_BACK); atomic_store(&g_going, now_ms() + GOING_MS), head_tick(0, t), shown(0); } /* first the stock screen paints, then the window goes */
        if (C->xwin_show(MOD_ID, s_xid, (!GET(whole) && GET(welcome_room)) ? (az_rect){0,NS_BWY,NS_W,800-NS_BWY} :
                         (az_rect){ 0, NS_GEO[GET(whole) == 1].wy, NS_W, NS_GEO[GET(whole) == 1].wh }, up) != 0) {
            if (current_windows()) retry_program(t, "the core did not show its window");
            return;
        }
        if (!up) PUT(visible, 0);
        s_up = up;
        if (up) s_swap_at=t;
        s_fr0 = s_fr = __atomic_load_n(&S->frames, __ATOMIC_RELAXED), s_fr_ns = s_shown_ns = t;
    }
    if (s_stale) PUT(window_found,GET(window_found) | NS_WIN_PREPARE);
    else if (GET(window_found) & NS_WIN_PREPARE) {
        /* Publish visible before ending off-screen drawing. */
        PUT(window_found, GET(window_found) & ~NS_WIN_PREPARE);
        s_trying = 0;
    }
    if (atomic_load(&g_shown) != (up && !over)) shown(up && !over);
    head_tick(s_up && !over && open && !msg, t); /* a warning in the strip lies over the stock header, and ours would hide it */
    top_tick((!msg || (msg==1 && (s_bup || GET(msg_banner)))) && !g_grab_stock && g_fw && g_row_top >= 0 && C->row_value(g_row_top) == 1 && GET(whole) == 1 && (s_up || s_bup), t);
    if (!s_up && !(s_bup && (GET(br_beat) || GET(touch.cover))) && !(s_tup && GET(top_show) == 1)) leave_glass(); /* nothing of ours that hides a button is there */
    host_tick(t, late, over);
}

/* Check after every exit, including a failed launch or renderer restart. */
static void tick(void)
{
    screen_tick();
    if (s_welcome.pending && g_row>=0) first_tick(now_ns());
}

static int row(const char *key, const char *label, int kind, const char *parent, const char *const *ch, int n, int def, const char *help)
{
    const az_row_v1 r = { .size = sizeof(az_row_v1), .key = key, .label = label, .kind = kind, .parent = parent, .choices = ch, .n_choices = n, .default_choice = def, .help = help };
    return C->register_row(MOD_ID, &r);
}
static int screen_init(const az_core_v1 *core)
{
    if (!core || core->abi != AZ_MOD_ABI || !AZ_HAS(core, log)) return 1;
    C = core;
    if (!AZ_HAS(C, launch_alive) || !AZ_HAS(C, launch_stop) || !AZ_HAS(C, xwin_find) ||
        !AZ_HAS(C, row_value) || !AZ_HAS(C, view) || !AZ_HAS(C, deck_count) ||
        !AZ_HAS(C, launch) || !AZ_HAS(C, xwin_show) || !AZ_HAS(C, deck_info) || !AZ_HAS(C, deck_title) || !AZ_HAS(C, thread_start) || !AZ_HAS(C, on_deck_event) ||
        !AZ_HAS(C, register_row) || !AZ_HAS(C, row_set) || !AZ_HAS(C, assets_dir) || !AZ_HAS(C, banner) || !AZ_HAS(C, frame_filter) || !AZ_HAS(C, touch_filter)) {
        C->log(MOD_ID, "this core lacks a service next-screen needs");
        return 2;
    }
    g_extras = (ns_extras){0};
    ns_extras_on(&g_extras, C, now_ns());
    g_shift_grab = AZ_HAS(C, row_lookup) ? C->row_lookup("playlist-grab") : -1;
    g_jump2 = AZ_HAS(C, row_lookup) ? C->row_lookup("beat-jump-2-first") : -1;
    s_init_ns = now_ns();
    have_program = 0;
    uint32_t strikes[2] = {0};
    { /* a page of this same EP147: we were here before (Reload). The core goes on counting where it was, so do we */
        static ns_shared old;
        const int was = open(NS_SHM, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
        const size_t header=offsetof(ns_shared,stems);
        if (was >= 0 && read(was, &old, header) == (ssize_t)header && old.magic == NS_MAGIC && old.size == sizeof old && old.br_pid == getpid()) {
            atomic_store(&g_slow, old.slow);
            memcpy(strikes, old.pilot_slow, sizeof strikes);
        }
        if (old.magic == NS_MAGIC && old.size == sizeof old && old.pilot_call)
            C->log(MOD_ID, "previous session ended inside Pilot call on deck %u", old.pilot_call);
        if (was >= 0) close(was);
    }
    unlink(NS_SHM);
    int fd = open(NS_SHM, O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    /* its room is taken by writing it: with ftruncate alone a full /dev/shm is only met by the first store, as a SIGBUS in the deck program */
#ifdef NS_FILM
    static const hi_shared none;
#else
    static ns_shared none;
#endif
    errno = 0;
    void *page = fd >= 0 && write(fd, &none, sizeof none) == (ssize_t)sizeof none ? mmap(NULL, sizeof none, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0) : MAP_FAILED;
    if (page == MAP_FAILED) {
        C->log(MOD_ID, "no shared page: error %d", errno);
        if (fd >= 0) close(fd), unlink(NS_SHM);
        return 4;
    }
#ifdef __linux__
    if (!fstat(fd,&stem_file)) for (int i=0;i<4;i++) stem_storage(i,0,now_ns());
#endif
    close(fd);
    S = page;
#ifdef NS_FILM
    hands = &((hi_shared *)page)->input;
    memset(hands, 0, sizeof *hands); /* fault in the extension before registration */
#endif
    memcpy(S->pilot_slow, strikes, sizeof strikes);
#ifdef __linux__
    ns_log_links();
    stem_menu = stem_lookup(C);
    dl_iterate_phdr(core_image, S);
#endif
    S->br_pid = getpid(); /* this code runs in the deck program */
    S->slow = (uint8_t)atomic_load(&g_slow);
    S->size = sizeof *S, S->beat_ns = now_ns(), S->shown[1] = 1, S->panel = 1, S->fx_open = PT_UNKNOWN;
    for (int i = 0; i < 4; i++) S->deck[i].on_air = -1;
    PUT(magic, NS_MAGIC);
    static const char *const wholes[] = { "Upper part", "Whole screen" };
    static const char *const lags[] = { "0 ms", "20 ms", "40 ms", "60 ms", "70 ms", "80 ms", "90 ms", "100 ms" };
    g_row = row("on", "AZ Ultimate", AZ_ROW_TOGGLE, NULL, NULL, 0, 0, "The new WAVEFORM screen on 2 DECK (4 DECK too, with Picture: Whole screen). It stays on when the deck starts again.");
    if (g_row < 0) return 5;
    /* It stays as the user left it (b.sr, 2026-12-28: always on, from the first moment). When it gives up it switches its row off itself, and a start that ends in a crash is
     * counted by the core, which leaves the mod out. */
    g_row_lag = row("lag", "Waveform delay", AZ_ROW_CHOICE, "on", lags, 8, 5, "How far the waveform is held back while a deck plays, to meet the sound.");
    g_row_whole = row("whole", "Picture", AZ_ROW_CHOICE, "on", wholes, 2, 0, "Whole screen: the decks' cards below the waveforms in the new design too. The stock header stays.");
    static const char *const decimals[] = { "1", "2" };
    g_row_decimals = row("bpm-decimals", "Precision BPM", AZ_ROW_CHOICE, "on", decimals, 2, 0, "Tap a BPM box to switch. With 2 the tempo fader also lands more easily on a whole BPM (6, 10 and 16 %).");
#ifndef NS_FINER_ONLY
    static const char *const looks[] = { "Current", "Finer" };
    g_row_look = row("look", "Look", AZ_ROW_CHOICE, "on", looks, 2, 0, "Current: as it was. Finer: smaller corners, thinner frames, less shine. Everything stays in its place. The BEAT FX tab is the same in both.");
#endif
    if (g_fw) g_row_browse = row("browse", "Browse", AZ_ROW_TOGGLE, "on", NULL, 0, 0, "The new BROWSE screen: track lists, folders, the track filter, the Tag List. Everything else stays as it is on the deck.");
    if (g_fw) g_row_top = row("top", "Top strip", AZ_ROW_TOGGLE, "on", NULL, 0, 0, "The left part of the stock header in the new design, with Picture: Whole screen: decks, cue settings, and BROWSE's own buttons. The right end stays the deck's. Not measured yet: it may slow the waveforms down.");
    s_az2 = (az2_screen_fn)dlsym(RTLD_DEFAULT, "az2_screen");
    if (s_az2) g_row_pause = row("pause", "Pause the stock screen", AZ_ROW_TOGGLE, "on", NULL, 0, 0, "While AZ Ultimate covers it, the deck does not paint its own WAVEFORM screen. Off: it paints under ours, as before.");
    atomic_store(&first_input,0); /* before either raw filter can deliver a press */
    int inputs=1;
    if (C->frame_filter(MOD_ID, (1u << AZ_BUS_MIXER_IN) | AZ_FILTER_RAW, on_mixer, NULL) != 0) inputs=0, C->log(MOD_ID, "no mixer frames: no effect on the tab");
    if (C->frame_filter(MOD_ID, (1u << AZ_BUS_ERP_IN) | AZ_FILTER_RAW, on_buttons, NULL) != 0) inputs=0, C->log(MOD_ID, "no button frames: the pads do not light on the screen");
#ifdef NS_FILM
    if (C->frame_filter(MOD_ID, (1u << AZ_BUS_DECK_IN) | AZ_FILTER_RAW, on_jog, NULL) != 0) C->log(MOD_ID, "film: no deck MCU frames");
#endif
    if (C->touch_filter(MOD_ID, on_touch, NULL) != 0) { C->log(MOD_ID, "no touches"); return 6; } /* hidden stock controls would take taps */
    typedef int (*guard_fn)(const char *, void (*)(unsigned));
    guard_fn guard = (guard_fn)dlsym(RTLD_DEFAULT,"az2_touch_guard");
    if (!guard || guard(MOD_ID,guard_changed))
        C->log(MOD_ID,"no core notification for TOP confirmations or touch cutoff");
    if (g_fw) atomic_store(&g_glass, 2), PUT(touch.glass, 1), PUT(pr_finger, 1); /* the program may press stock buttons: only where it can read what is there */
    if (AZ_HAS(C, surface_create) && AZ_HAS(C, surface_place) && AZ_HAS(C, surface_show) && AZ_HAS(C, surface_redraw) && AZ_HAS(C, draw_image)) {
        static const az_surface_v1 spl = { .size = sizeof(az_surface_v1), .layer = AZ_LAYER_OVER_EP147, .views = ~0u, .on_paint = spl_paint, .on_input = spl_input };
        g_spl = C->surface_create(MOD_ID, &spl);
    }
    first_init();
    if (!inputs) first_disable("input");

    C->log(MOD_ID, "loaded%s", g_fw ? "" : " (unknown firmware: no loops, ON AIR or jump size)");
    return 0;
}
/* The shared sampler also runs with the screen off. A private page
 * keeps it independent of /dev/shm, the touch filter and the child. */
static int init(const az_core_v1 *core)
{
    static ns_shared local;
    if (!core || core->abi != AZ_MOD_ABI || !AZ_HAS(core, log)) return 1;
    C = core;
    g_fw = AZ_HAS(C, fw_tag) && ti_fw_ok(C->fw_tag());
    tw_watch_init(&g_tw, scan1, now_ms);
    tw_set_want(&g_tw, g_fw), tw_set_want_loops(&g_tw, g_fw);
    if (!g_fw || ti_watch_open(&g_ti) != 0) ti_watch_init(&g_ti, NULL, NULL);
    track_path = (int (*)(const unsigned char *, char *, size_t))dlsym(RTLD_DEFAULT, "azmod_trackid_path");
    S = &local;
    local.br_pid = getpid();
    int screen = screen_init(core);
    int events = AZ_HAS(C, on_deck_event) && !C->on_deck_event(MOD_ID, on_deck, NULL);
    if (!events) first_disable("events"); /* polling alone can miss a load followed by an eject between ticks */
    if (!AZ_HAS(C, thread_start)) return 2;
    int watch = g_fw && C->thread_start(MOD_ID, "next watch", watcher, NULL) == 0;
    if (!watch) {
        PUT(pr_finger, 0);
        if (g_fw && !screen) screen = 8;
    }
    if (!screen && C->thread_start(MOD_ID, "next feed", feeder, NULL)) screen = 7;
    atomic_store(&g_feed_failed, !!screen);
    if (screen) {
        g_row = -1;
        C->log(MOD_ID, "screen off (start %d)", screen);
    }
    int pilot = watch && events ? pilot_init(C, S, &g_tw, g_spl) : 1;
    if (g_fw && pilot) C->log(MOD_ID, "Phrase Pilot off (start %d)", pilot);
    if (screen && pilot) { if (!watch && S == &local) S = NULL; return screen; }
    if (!screen && g_fw) wr_init(C, MOD_ID);
    return 0;
}
static const char *const FW[] = { TI_FW_TAG, NULL };
static const az_mod_v1 MOD = { .abi = AZ_MOD_ABI, .size = sizeof(az_mod_v1), .id = MOD_ID, .fw_tags = FW, .init = init, .tick = tick, .on_frame = on_frame };
AZ_MOD_EXPORT const az_mod_v1 *az_mod_v1_entry(void) { return &MOD; }
