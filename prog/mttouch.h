/* SPDX-License-Identifier: GPL-3.0-only
 * One set of screen coordinates for painting, gestures and hit testing.
 * The four stock viewports never enter the layout of our page. */
#ifndef NS_MTTOUCH_H
#define NS_MTTOUCH_H
#include "brmodel.h"
#include <string.h>
enum { MT_Y0 = 121, MT_Y1 = 697, MT_COLS = 7, MT_BUTTON_W = 146, MT_BUTTON_H = 48, MT_X = 186, MT_PITCH = 152 };
typedef struct { int top, h, first; } mt_band;
typedef struct { mt_band band[4]; int pitch, limit; } mt_layout;

static inline mt_layout mt_place(const br_mytag *p)
{
    mt_layout l;
    for (int pad = 12; pad >= 4; pad--) {
        int y = MT_Y0;
        l.pitch = MT_BUTTON_H + 2 + (pad - 4) / 4;
        for (int i = 0; i < 4; i++) {
            const int rows = (p->group[i].n + MT_COLS - 1) / MT_COLS;
            const int grid = rows ? (rows - 1) * l.pitch + MT_BUTTON_H : 0;
            const int h = (grid > 82 ? grid : 82) + 2 * pad;
            l.band[i] = (mt_band){ y, h, y + (h - grid) / 2 };
            y += h;
        }
        l.limit = y > MT_Y1 ? y - MT_Y1 : 0;
        if (!l.limit) break;
    }
    return l;
}
enum { MT_NONE, MT_BPM, MT_RESET, MT_MASTER, MT_SWITCH, MT_AND_KEY, MT_OR_KEY, MT_TAG };
typedef struct { int kind, group, row; } mt_hit;
static inline int mt_inset(mt_band b) { return b.h >= 124 ? 12 : (b.h - 82) / 2; }
static inline mt_hit mt_button(const br_mytag *p, const mt_layout *l, int scroll, int x, int y)
{
    const mt_hit none = { 0 };
    if (y >= 70 && y < 115) {
        if (x >= 6 && x < 184) return (mt_hit){ MT_BPM, 0, 0 };
        if (x >= 1136 && x < 1250 && y < 111 && !p->reset_off) return (mt_hit){ MT_RESET, 0, 0 };
        if (x >= 900 && x < 1124 && y >= 71 && y < 111) return (mt_hit){ MT_MASTER, 0, 0 };
    }
    if (y < MT_Y0 || y >= MT_Y1) return none;
    y += scroll;
    for (int i = 0; i < 4; i++) {
        const mt_band b = l->band[i];
        if (y < b.top || y >= b.top + b.h || !p->group[i].id) continue;
        const int dy = y - b.top - mt_inset(b);
        if (x >= 16 && x < 178 && dy >= -3 && dy < 38) return (mt_hit){ MT_SWITCH, i, 0 };
        if (x >= 22 && x < 158 && dy >= 42 && dy < 78) return (mt_hit){ x < 90 ? MT_AND_KEY : MT_OR_KEY, i, 0 };
        if (x < MT_X || x >= MT_X + MT_COLS * MT_PITCH || y < b.first) return none;
        const int col = (x - MT_X) / MT_PITCH, row = (y - b.first) / l->pitch;
        const int j = row * MT_COLS + col;
        if ((x - MT_X) % MT_PITCH < MT_BUTTON_W && (y - b.first) % l->pitch < MT_BUTTON_H && j < p->group[i].n)
            return (mt_hit){ MT_TAG, i, j };
    }
    return none;
}
static inline int mt_catalog(const br_mytag *a, const br_mytag *b)
{
    /* A changed digest vetoes immediately. A match still needs exact equality. */
    if (a->catalog != b->catalog || a->view != b->view || a->page != b->page || a->bar != b->bar || a->reset != b->reset) return 0;
    for (int i = 0; i < 4; i++) {
        const br_mt_group *x = a->group + i, *y = b->group + i;
        if (x->id != y->id || x->state != y->state || x->items != y->items || x->heading != y->heading || x->viewport != y->viewport ||
            memcmp(x->rule, y->rule, sizeof x->rule) || x->n != y->n || strcmp(x->name, y->name)) return 0;
        for (int j = 0; j < x->n; j++)
            if (x->item[j].id != y->item[j].id || strcmp(x->item[j].name, y->item[j].name)) return 0;
    }
    return 1;
}
static inline mt_choices mt_selected(const br_mytag *p)
{
    mt_choices v = { 0 };
    for (int i = 0; i < 4; i++) {
        const br_mt_group *g = p->group + i;
        v.on[i] = g->on, v.any[i] = g->any;
        for (int j = 0; j < g->n; j++) v.chosen[i][j] = g->item[j].chosen;
    }
    return v;
}
static inline void mt_choose(mt_choices *v, mt_hit hit, const mt_master *a)
{
    const int i = hit.group;
    switch (hit.kind) {
    case MT_SWITCH: v->on[i] ^= 1; break;
    case MT_AND_KEY: case MT_OR_KEY: v->any[i] = hit.kind == MT_OR_KEY; break;
    case MT_TAG: v->chosen[i][hit.row] ^= 1; break;
    case MT_MASTER:
        if (a->track) for (int j = 0; j < 4; j++) if (v->on[j]) memcpy(v->chosen[j], a->mark[j], sizeof a->mark[j]);
        break;
    }
}
#endif
