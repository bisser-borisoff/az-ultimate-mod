/* SPDX-License-Identifier: GPL-3.0-only
 * What the stock WAVEFORM screen of EP147 (XDJ-AZ fw 2.00, md5 8daa1de5...) knows about its BEAT FX panel, its GRID ADJUST menu and each deck's beat grid. Read only.
 *
 * The panel: gui::waveform::FxWidget (0x1f56328) and in it FxBodyWidget (0x1f53e00), whose x tells whether it is open. What is painted in it comes from gui::FxState, which the message thread
 * fills from the mixer's frames, a value at a time (0x20b78a0 to 0x20b78e8), but the effect with its beat, its TIME and the flag for "off the beat" in one go.
 * Every value here was seen on the stock panel in the emulator, frame by frame (0x54 to 0x5d of the mixer's frame, 2026-12-27); tests/stage_ep.c asks EP147's own code.
 *
 * GRID ADJUST: gui::GridAdjustMenuWidget (0x1ccc8a0). Its buttons are always there, hidden or greyed; which deck it is about: the button that shows its other picture.
 *
 * The grid: LoadState +0x180 is the deck's beat grid (appnd_trk_info::BeatGrid): +0x30 how far it is moved, in samples of 44100, +0x38 the same in ms. The moment one of the buttons moves the
 * grid it stands here; when the menu closes, EP147 writes it into the track's ANLZ0000.DAT (PQTZ, byte 18). Two decks with the same track have the same object. */
#ifndef NS_STAGE_MAP_H
#define NS_STAGE_MAP_H
#include <string.h>
#include <time.h>
#include "stage.h"
#include "stock_map.h"
#define VT_FXWIDGET 0x312d190
#define VT_FXBODY   0x312be20
#define VT_FXSTATE  0x3180800
#define VT_GRIDMENU 0x2ebf8d8
#define VT_BEATGRID 0x2a9cfa8
#define FXB_STATE 0xd0
#define FXB_GRID  0x150 /* the GRID button */
#define FXS_AT 0x48     /* what is read of FxState: from here */
#define FXS_N  0x18
#define BG_AT  0x180    /* in LoadState */
#define GR_MOST 8000    /* ms: EP147 moves a grid 3.5 beats at the most, either way (seen in the emulator, 2026-12-27) */
static const char *const SG_NAME[SG_BTNS] = { "lefetDeckSelectButton", "rightDeckSelectButton", "resetButton", "snapButton", "shiftButton", "leftMoveButton", "rightMoveButton", "closeButton",
    "deck1SelectButton", "deck2SelectButton", "deck3SelectButton", "deck4SelectButton" };
typedef struct { ea object; uint32_t track, wait; ns_tid id; int64_t since; } sg_owner; /* since: when the track wait was first seen with the last track's grid object */
#define SG_SAME_NS 1500000000LL /* by then EP147 has the new grid: an object at the old address is the new track's, made where the old one was freed */
typedef struct {
    ea view, fx, body, state, gridbtn, menu, btn[SG_BTNS], shown, ls[4];
    int ok;
    sg_owner last[4];
} sg_at_;

static int sg_find(ea view, sg_at_ *a)
{
    memset(a, 0, sizeof *a);
    if (!br_is(view, VT_WAVEVIEW) || !br_is(a->fx = sm_ptr(view + WV_FX), VT_FXWIDGET) || !br_is(a->body = sm_ptr(a->fx + FX_BODY), VT_FXBODY)) return 0;
    if (!br_is(a->state = sm_ptr(a->body + FXB_STATE), VT_FXSTATE) || !br_is(a->gridbtn = sm_ptr(a->body + FXB_GRID), VT_TIB)) return 0;
    if (!br_is(a->menu = sm_ptr(view + WV_GRID), VT_GRIDMENU) || !(a->shown = sm_ptr(view + WV_SHOWN))) return 0;
    for (int i = 0; i < SG_BTNS; i++) if (!br_is(a->btn[i] = sm_ptr(a->menu + 0xc8 + 8u * (unsigned)i), VT_TIB)) return 0;
    const ea m = sm_ptr(view + WV_MGR);
    for (int d = 0; d < 4; d++) { const ea s = m ? sm_ptr(m + 16u * (unsigned)d) : 0; if (!s || !(a->ls[d] = sm_ptr(s + DS_LOAD))) return 0; }
    a->view = view;
    return a->ok = 1;
}
typedef struct { uint64_t vfx, vbody, vst, vmenu; int32_t x, ends[2]; uint32_t mode, lr[2]; uint8_t st[FXS_N]; uint16_t menu, gridbtn; uint64_t bg[4]; uint16_t bf[SG_BTNS]; int32_t bi[SG_BTNS]; } sg_raw;
static int sg_raw_take(const sg_at_ *a, sg_raw *r, int buttons)
{
    struct sm_vec v[13 + 4 + 2 * SG_BTNS] = { { a->fx, &r->vfx, 8 }, { a->body, &r->vbody, 8 }, { a->state, &r->vst, 8 }, { a->menu, &r->vmenu, 8 }, { a->body + JC_BOUNDS, &r->x, 4 }, { a->fx + FX_X, r->ends, 8 },
        { a->view + WV_MODE, &r->mode, 4 }, { a->shown + 0xf0, r->lr, 8 }, { a->state + FXS_AT, r->st, FXS_N }, { a->menu + JC_FLAGS, &r->menu, 2 }, { a->gridbtn + JC_FLAGS, &r->gridbtn, 2 } };
    int n = 11;
    memset(r, 0, sizeof *r);
    for (int d = 0; d < 4; d++) v[n++] = (struct sm_vec){ a->ls[d] + BG_AT, &r->bg[d], 8 };
    for (int i = 0; buttons && i < SG_BTNS; i++) v[n++] = (struct sm_vec){ a->btn[i] + JC_FLAGS, &r->bf[i], 2 }, v[n++] = (struct sm_vec){ a->btn[i] + TB_IMAGE, &r->bi[i], 4 };
    return sm_rdv(v, n);
}
/* The settled closed view: one vector, 26 bytes. Revalidate the
 * objects and their bounds; any doubt takes the full path. */
static inline int sg_closed(const sg_at_ *a)
{
    uint64_t body, menu;
    int32_t x, shut;
    uint16_t flags;
    const struct sm_vec v[] = { { a->body, &body, 8 }, { a->menu, &menu, 8 },
        { a->body + JC_BOUNDS, &x, 4 }, { a->fx + FX_X, &shut, 4 }, { a->menu + JC_FLAGS, &flags, 2 } };
    return a->ok && sm_rdv(v, 5) && body == VT_FXBODY && menu == VT_GRIDMENU && x == shut && !(flags & JF_VISIBLE);
}
/* one look: 1 it is known, 0 it is changing just now (look again), -1 these are not the objects any more */
static int sg_look_for(sg_at_ *a, sg_now *o, const ns_shared *page)
{
    sg_raw r, again;
    /* WAIT/ROW -> TRACK need not change the generation. Sample the
     * gate before touching even the first grid pointer. ID_NAME has
     * no binding between the file and this shareable BeatGrid. */
    uint32_t tracks[4];
    unsigned allowed = 0;
    if (page) for (int d = 0; d < 4; d++) {
        tracks[d] = ns_u32(&page->touch.tracks[d]);
        const uint64_t gate = ns_gate(page, d);
        if ((!gate || ns_confirmed(gate)) && ns_track_is(page, d, tracks[d])) allowed |= 1u << d;
    }
    if (!a->ok || !sg_raw_take(a, &r, 0)) return -1;
    const int menu = r.menu >> 1 & 1; /* its buttons only while it is there: a look is made 60 times a second */
    if (menu && !sg_raw_take(a, &r, 1)) return -1;
    if (r.vfx != VT_FXWIDGET || r.vbody != VT_FXBODY || r.vst != VT_FXSTATE || r.vmenu != VT_GRIDMENU || r.mode > 2 || r.lr[0] > 3 || r.lr[1] > 3 || r.ends[0] <= r.ends[1]) return -1;
    struct { uint64_t vt, tag; int32_t at[4]; } g[4]; /* the grids: a track's, so one may be gone since */
    struct sm_vec v[8];
    int n = 0;
    memset(g, 0, sizeof g);
    for (int d = 0; d < 4; d++) if (r.bg[d] >= 0x10000 && !(r.bg[d] & 7)) v[n++] = (struct sm_vec){ r.bg[d], &g[d].vt, 8 }, v[n++] = (struct sm_vec){ r.bg[d] + 0x30, g[d].at, 16 };
    const int grids = !n || sm_rdv(v, n);
    if (!sg_raw_take(a, &again, menu) || memcmp(&r, &again, sizeof r)) return 0;
    memset(o, 0, sizeof *o);
    o->open = r.x == r.ends[1] ? 1 : r.x == r.ends[0] ? 0 : r.x > r.ends[1] && r.x < r.ends[0] ? 2 : -1;
#define FX_BYTE(offset) r.st[(offset) - FXS_AT]
    uint16_t ms, len;
    uint32_t bpm;
    memcpy(&ms, &FX_BYTE(0x52), 2), memcpy(&len, &FX_BYTE(0x5a), 2), memcpy(&bpm, &FX_BYTE(0x4c), 4);
    o->fx = (sg_fx){ FX_BYTE(0x51), FX_BYTE(0x54), FX_BYTE(0x55) != 0, ms, len, (int)(bpm & 0xffff), FX_BYTE(0x50) != 0,
        FX_BYTE(0x48) == 1 ? 1 : FX_BYTE(0x48) == 3 ? 2 : 0, FX_BYTE(0x5d) != 0,
        FX_BYTE(0x5e) >= 1 && FX_BYTE(0x5e) <= 127 ? FX_BYTE(0x5e) : 0, FX_BYTE(0x5f) >= 1 && FX_BYTE(0x5f) <= 6 ? FX_BYTE(0x5f) : 0 };
    o->fx_ok = FX_BYTE(0x51) < 14 && FX_BYTE(0x55) < 2 && FX_BYTE(0x5d) < 2 && FX_BYTE(0x50) < 2 && bpm < 10000;
#undef FX_BYTE
    o->grid = r.menu >> 1 & 1, o->grid_can = !(r.gridbtn & JF_DISABLED);
    for (int i = 0; menu && i < SG_BTNS; i++) if ((r.bf[i] & JF_VISIBLE) && !(r.bf[i] & JF_DISABLED)) o->live |= (uint16_t)(1u << i);
    o->deck = -1;
    if (!menu) {}
    else if (r.mode == 2) { int k = 0; for (int d = 0; d < 4; d++) if (r.bi[SG_D1 + d] == 1) o->deck = d, k++; if (k != 1) o->deck = -1; }
    else if ((r.bi[SG_LEFT] == 1) != (r.bi[SG_RIGHT] == 1)) o->deck = (int)r.lr[r.bi[SG_RIGHT] == 1];
    if (menu && page && o->deck >= 0) {
        o->track = tracks[o->deck];
        if (!(allowed >> o->deck & 1) || !ns_track_is(page, o->deck, o->track)) /* allow leaving or choosing another deck */
            for (int b = SG_RESET; b <= SG_FORTH; b++) o->live &= ~(1u << b);
    }
    for (int d = 0; d < 4; d++) {
        if (!r.bg[d]) continue; /* no grid at all */
        if (!grids || g[d].vt != VT_BEATGRID) continue;
        /* samples and ms say the same, or it was caught half way */
        const int32_t smp = g[d].at[0], gm = g[d].at[2];
        const double diff = smp / 44.1 - gm;
        if (smp == -1 && gm == -1) continue; /* a deck with no track (seen in the emulator): a grid moved by 1 ms is 44 samples */
        if (gm < -GR_MOST || gm > GR_MOST || diff < -1.5 || diff > 1.5) continue;
        if (page) {
            if (!(allowed >> d & 1) || !ns_track_is(page, d, tracks[d])) continue;
            /* The previous object can outlive TrackID, even be edited
             * on another deck. A reload of the same record may keep it. */
            sg_owner *last = &a->last[d];
            if (last->object != r.bg[d] || last->track != tracks[d]) {
                const ns_load *l = &page->load[d];
                const uint32_t seq = ns_u32(&l->seq);
                const ns_tid id = l->order.tid;
                __atomic_thread_fence(__ATOMIC_ACQUIRE);
                if (seq != ns_u32(&l->seq) || !ns_track_is(page, d, tracks[d])) continue;
                if (last->object == r.bg[d] && ns_gate(page, d) &&
                    (!id.id || id.media != last->id.media || id.id != last->id.id)) {
                    struct timespec ts;
                    clock_gettime(CLOCK_MONOTONIC, &ts);
                    const int64_t t = ts.tv_sec * 1000000000LL + ts.tv_nsec;
                    if (last->wait != tracks[d]) last->wait = tracks[d], last->since = t;
                    if (t - last->since < SG_SAME_NS) continue;
                }
                *last = (sg_owner){ .object = r.bg[d], .track = tracks[d], .id = id };
            }
            o->moved_track[d] = tracks[d];
        }
        o->moved_ok[d] = 1, o->moved[d] = gm;
    }
    return 1;
}
static int sg_look(sg_at_ *a, sg_now *o) { return sg_look_for(a, o, NULL); }
#endif
