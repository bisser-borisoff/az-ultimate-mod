/* SPDX-License-Identifier: GPL-3.0-only
 * Where EP147 (XDJ-AZ fw 2.00, md5 8daa1de5...) keeps what its mixer and its buttons told it last. Read only, about 20 small places in one call.
 *
 * How it works there: one thread reads the mixer's frame, checks it and hands it to mixer_control_ucom::RxDataDispatcher (0x22c1bd0). That one gives the 10 bytes
 * from 0x54 on, bit by bit, to device_adapter::mixer::BeatFx (0x22c1a88), which keeps each value beside a byte "known", and tells those who listen: gui::FxState
 * (0x20bb4c8), from which the stock BEAT FX panel is painted, gets it from there, on the message thread, a little later. So what stands here is what the stock panel is
 * about to show, and it is as old as the frame. (Not in the panel: CH SELECT. FxState does not listen to it.) The finger on the X-PAD goes to a meow::HuiTouchPad1D,
 * each button to a meow::HuiButton; both are registered under a number of 64 bits. All of them are made once, when EP147 starts, and live as long as it does.
 *
 * Proven with EP147's own code (tests/fx_ep.c): every effect, value, channel, finger and pad through its own dispatcher, and the stock panel's own widgets beside it.
 *
 * The core changes a frame before EP147 sees it, when it keeps something for itself: Drum Roll takes the X-PAD, stems and Phrase Pilot take pads. Then this says what
 * EP147 was told, and the core's raw filter what the hand did (fx_src.h) */
#ifndef NS_FX_MAP_H
#define NS_FX_MAP_H
#include <string.h>
#include "brmodel.h"
#include "browse_map.h"
#include "fx_decode.h"
#define FM_MIXERS  0x3fa5588 /* ObjectMap<device_adapter::mixer::IMixer>: one */
#define FM_TOUCH   0x3fa5400 /* ObjectMap<meow::IHuiTouchPad1D>: one, the X-PAD */
#define FM_BUTTONS 0x3fa54a8 /* ObjectMap<meow::IHuiButton>: all buttons of the deck, by number */
#define FM_XPAD_ID 0x0163e4b0e60f66c7ull
#define FM_PAD_ID(side, k) (0x045926d60ea50000ull | (uint64_t)(side) << 8 | (uint64_t)(k)) /* the pads of side 0 and 1, k 0..7 */
#define VT_MIXER   0x31f5728
#define VT_BEATFX  0x31f5858
#define VT_TOUCH   0x3217350
#define VT_BUTTON  0x3216788
#define MX_BEATFX  0x530
#define HUI_FACE   0xc0      /* what is registered is this part of the object */
#define HUI_ID     0xd0      /* u64; a button: +0xd8 u8 down; the touch pad: +0xd8 u8 touched, +0xdc f32, +0xe0 u32 the place as the frame had it, 0xff none */
/* BeatFx from +0x58 on */
#define BX_AT 0x58
#define BX_N  0x26
enum { BX_BPM = 0x60 - BX_AT /* u32, x 10 */, BX_LINK = 0x6a - BX_AT /* 0x5d's high half */, BX_KNOB = 0x6b - BX_AT, BX_TYPE = 0x6c - BX_AT, BX_OFF = 0x6d - BX_AT /* the TIME knob was turned off the beat */,
       BX_BEAT = 0x6e - BX_AT, BX_TIME = 0x70 - BX_AT /* u16 */, BX_ON = 0x75 - BX_AT, BX_ZONE = 0x7b - BX_AT, BX_CH = 0x7d - BX_AT };
static const uint8_t BX_KNOWN[] = { 0x58 - BX_AT, 0x5c - BX_AT, 0x68 - BX_AT, 0x74 - BX_AT, 0x76 - BX_AT, 0x78 - BX_AT, 0x7a - BX_AT, 0x7c - BX_AT };

typedef struct { ea mixer, touch, pad[2][8]; int ok; } fm_at;     /* where they are; ok: all were found */
typedef struct { uint64_t fx; uint8_t pads[2]; } fm_now;           /* fx as fxd_pack() gives it, 0: not known */

/* the object with this number in a map */
static ea fm_by_id(ea map, uint64_t id)
{
    uint64_t b = 0, e = 0, nd[3];
    uint32_t n = 0;
    if (!br_u64(map + 8, &b) || !br_u32(map + 0x18, &n) || b < 0x10000 || (b & 7) || !n || n > 1u << 20 || !br_u64(b + 8 * (id % n), &e)) return 0;
    for (int k = 0; e && k < 64; k++, e = nd[2]) {
        if (e < 0x10000 || (e & 7) || !br_rd(e, nd, sizeof nd)) return 0;
        if (nd[0] == id) return nd[1] > HUI_FACE + 0x10000 ? nd[1] - HUI_FACE : 0;
    }
    return 0;
}
static int fm_find(fm_at *a)
{
    uint64_t id;
    memset(a, 0, sizeof *a);
    if (!br_is(a->mixer = br_registered(FM_MIXERS), VT_MIXER) || !br_is(a->mixer + MX_BEATFX, VT_BEATFX)) return 0;
    if (!br_is(a->touch = fm_by_id(FM_TOUCH, FM_XPAD_ID), VT_TOUCH)) return 0;
    for (int s = 0; s < 2; s++) for (int k = 0; k < 8; k++) if (!br_is(a->pad[s][k] = fm_by_id(FM_BUTTONS, FM_PAD_ID(s, k)), VT_BUTTON) || !br_u64(a->pad[s][k] + HUI_ID, &id) || id != FM_PAD_ID(s, k)) return 0;
    return a->ok = 1;
}
typedef struct { uint64_t vm, vx; uint8_t x[BX_N + 2]; uint64_t vt; uint8_t t[24]; uint8_t p[16][16]; } fm_raw;
static int fm_take(const fm_at *a, fm_raw *r)
{
    br_vec v[5 + 16] = { { a->mixer, &r->vm, 8 }, { a->mixer + MX_BEATFX, &r->vx, 8 }, { a->mixer + MX_BEATFX + BX_AT, r->x, BX_N }, { a->touch, &r->vt, 8 }, { a->touch + HUI_ID, r->t, 0x14 } };
    memset(r, 0, sizeof *r);
    for (int i = 0; i < 16; i++) v[5 + i] = (br_vec){ a->pad[i >> 3][i & 7] + HUI_ID, r->p[i], 9 };
    return br_rdv(v, 21) == 21;
}
/* one look: 1 it is known, 0 it is changing just now (look again), -1 those are not the objects any more (find them anew) */
static int fm_look(const fm_at *a, fm_now *o)
{
    fm_raw r, again;
    uint64_t id;
    uint32_t bpm, at;
    uint16_t time;
    if (!a->ok || !fm_take(a, &r)) return -1;
    memcpy(&id, r.t, 8), memcpy(&at, r.t + 0x10, 4), memcpy(&bpm, r.x + BX_BPM, 4), memcpy(&time, r.x + BX_TIME, 2);
    if (r.vm != VT_MIXER || r.vx != VT_BEATFX || r.vt != VT_TOUCH || id != FM_XPAD_ID) return -1;
    memset(o, 0, sizeof *o);
    for (int i = 0; i < 16; i++) {
        memcpy(&id, r.p[i], 8);
        if (id != FM_PAD_ID(i >> 3, i & 7) || r.p[i][8] > 1) return -1;
        o->pads[i >> 3] |= (uint8_t)(r.p[i][8] << (i & 7));
    }
    if (!fm_take(a, &again) || memcmp(&r, &again, sizeof r)) return 0;
    for (unsigned i = 0; i < sizeof BX_KNOWN; i++) if (r.x[BX_KNOWN[i]] != 1) return r.x[BX_KNOWN[i]] ? -1 : 1; /* no frame came yet: fx stays 0 */
    if (r.x[BX_ON] > 1 || r.x[BX_TYPE] > 15 || r.x[BX_ZONE] > 15 || r.x[BX_CH] > 15 || r.x[BX_LINK] > 15 || bpm > 0xffff || r.t[8] > 1) return -1;
    /* the frame as it was, as far as the label goes: so there is one set of rules (fx_decode.c) */
    unsigned char f[0x60] = { 0 };
    f[0x1c] = r.t[8], f[0x1d] = (unsigned char)(at < 0xff ? at : 0xff);
    f[0x54] = (unsigned char)(r.x[BX_ON] << 7), f[0x55] = (unsigned char)(r.x[BX_TYPE] << 4 | r.x[BX_ZONE]), f[0x56] = r.x[BX_BEAT];
    f[0x58] = (unsigned char)bpm, f[0x59] = (unsigned char)(bpm >> 8), f[0x5a] = (unsigned char)time, f[0x5b] = (unsigned char)(time >> 8);
    f[0x5d] = (unsigned char)(r.x[BX_LINK] << 4 | r.x[BX_CH]);
    o->fx = fxd_pack(f, sizeof f);
    return 1;
}
#endif
