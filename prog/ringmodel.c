/* SPDX-License-Identifier: GPL-3.0-only */
#include "ringmodel.h"

#include <ctype.h>
#include <math.h>
#include <string.h>

#include "loopsm.h"

static const uint32_t RING_LABEL_RGB[][2] = { /* phrase colour, label colour: tools/gen_ring_rgb.py's, lightened for thin letters (b.sr, 2026-12-25) */
    { 0xC80000, 0xFD5E5E },
    { 0xC83200, 0xFD774B },
    { 0x5A32FF, 0xA590FD },
    { 0x6932FF, 0xAE90FE },
    { 0x8C32FF, 0xC190FE },
    { 0x9B732D, 0xCA9E50 },
    { 0x0FAA00, 0x47D64B },
    { 0x00AA7D, 0x02D8A0 },
    { 0x5087C3, 0x7EA6D2 },
    { 0x5F87AF, 0x89A6C2 },
    { 0xE14646, 0xE77474 },
    { 0x506EFF, 0x90A3FE },
    { 0x5055FF, 0x9093FD },
    { 0x6450FF, 0x9D90FD },
    { 0x7850FF, 0xAA90FD },
    { 0x8C50FF, 0xB690FE },
    { 0xA050FF, 0xC290FE },
    { 0xE1D741, 0xE6DE6A },
    { 0x78C37D, 0x8FCC93 },
    { 0x738296, 0x99A4B2 },
    { 0xFFAAB4, 0xFEABB5 },
    { 0xA5A0FF, 0xA6A1FE },
    { 0xBEA0FF, 0xBFA1FE },
    { 0xFFFAA5, 0xFEF9A6 },
    { 0xB9E1B9, 0xB9E1B9 },
    { 0x91A0B4, 0x9FABBC },
};

uint32_t ring_label_rgb(uint32_t phrase_rgb)
{
    for (size_t i = 0; i < sizeof RING_LABEL_RGB / sizeof RING_LABEL_RGB[0]; i++)
        if (RING_LABEL_RGB[i][0] == phrase_rgb) return RING_LABEL_RGB[i][1];
    return 0xB4B4B4;
}

/* a loop length that is a power of two from 1/32 to 512 beats, as num/den; 0 for any other */
static int loop_size(double len, int *num, int *den)
{
    for (int k = -5; k <= 9; k++) {
        double v = ldexp(1.0, k);
        if (fabs(len - v) < 1e-6 * v) {
            *num = k >= 0 ? 1 << k : 1;
            *den = k >= 0 ? 1 : 1 << -k;
            return 1;
        }
    }
    *num = 0;
    *den = 0;
    return 0;
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

void ring_build(const ring_in *in, ring_view *out)
{
    memset(out, 0, sizeof *out);
    out->deck = in->deck;
    out->usb = in->usb;
    out->stems = in->stems != 0;
    out->q = in->quantize == 1;
    out->master = in->master != 0;
    out->on_air = in->on_air;
    out->bj_ok = in->bj_ok;
    if (in->bj_ok) {
        out->bj_num = in->bj_num;
        out->bj_den = in->bj_den;
    }
    const int known = in->p == in->p;
    out->beat = known && in->playing && in->nbeats > 0 ? beat_in_bar(in->bar, in->nbeats, in->p) : 0;
    if (in->nr <= 0) {
        out->state = RS_NO_PHRASES;
        if (in->nbeats >= 2) {
            out->state = RS_PLAY;
            out->played = in->played;
            out->segs = 8;
            out->lit = in->played ? (in->played - 1) % 8 + 1 : 0;
        }
        return;
    }
    phrase_view pv;
    phrase_at(in->r, in->nr, in->end_beat, in->p, &pv);
    if (!known || pv.cur < 0 || !pv.in_range) {
        out->state = RS_EMPTY;
        out->beat = known && pv.in_range ? out->beat : 0;
        return;
    }
    const phrase_run *cur = &in->r[pv.cur];
    const double start = pv.cur_start;
    long total = lround((pv.next_start - start) / 4.0);
    if (total < 1) total = 1;
    const int bars = (int)total, bar_i = clampi((int)floor((in->p - start) / 4.0), 0, bars - 1);
    int g = 1;
    while ((bars + g - 1) / g > RING_MAX_SEGS) g *= 2; /* never more than the ring can show (review 1.2.0 F8) */
    out->seg_bars = g;
    out->segs = (bars + g - 1) / g;
    out->lit = out->segs - bar_i / g;
    out->bars_left = bars - bar_i;
    out->last_bar = out->bars_left == 1;
    const char *nm = phrase_name(cur->fam);
    for (size_t i = 0; nm[i] && i + 1 < sizeof out->name; i++) out->name[i] = (char)toupper((unsigned char)nm[i]);
    out->name_rgb = ring_label_rgb(cur->rgb);
    if (pv.next >= 0) {
        nm = phrase_name(in->r[pv.next].fam);
        for (size_t i = 0; nm[i] && i + 1 < sizeof out->next; i++) out->next[i] = (char)toupper((unsigned char)nm[i]);
        out->next_rgb = ring_label_rgb(in->r[pv.next].rgb);
    } else {
        memcpy(out->next, "END", 4);
        out->next_rgb = 0xB4B4B4;
    }
    out->state = RS_PHRASE;
    if (in->loop_kind == LOOP_NORMAL || in->loop_kind == LOOP_SLIP) {
        out->state = in->loop_kind == LOOP_SLIP ? RS_SLIP_LOOP : RS_LOOP;
        if (in->loop_num > 0 && in->loop_den > 0) {
            out->loop_num = in->loop_num;
            out->loop_den = in->loop_den;
        } else if (in->loop_num == 0) {
            loop_size(in->loop_len_beats, &out->loop_num, &out->loop_den);
        }
        double ls = in->loop_start_beat, le = ls + (in->loop_len_beats > 0 ? in->loop_len_beats : 0);
        int b0 = clampi((int)fmin(bars, fmax(0, floor((ls - start) / 4.0))), 0, bars - 1);
        int b1 = clampi((int)fmin(bars, fmax(0, floor((le - start - 1e-6) / 4.0))), b0, bars - 1);
        out->loop_seg0 = b0 / g;
        out->loop_segs = b1 / g - b0 / g + 1;
    }
}
