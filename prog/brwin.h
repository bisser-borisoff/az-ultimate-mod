/* SPDX-License-Identifier: GPL-3.0-only
 * The small windows over our list (designs S-A, S-1 to S-6; docs/az-mods-2/windows-2026-12-27): where their buttons stand and what a finger on them means. One sheet for all: words at the
 * left, four places for a finger, the X; the core can put Stems in its own place on MENU. OK is where no button was a moment ago, so that a second tap on the menu does not meet it. Plain data, for the tests too. */
#ifndef NS_BRWIN_H
#define NS_BRWIN_H
#include <string.h>
#include "../shared.h"
#include "brmodel.h"
#include "brkeys.h"
/* rows and columns of the screen */
enum { BW_SY = 603, BW_SH = 98, BW_Y0 = BW_SY - 6, BW_Y1 = BW_SY + BW_SH + 6, BW_KY = BW_SY + 12, BW_KH = 74, BW_SLOT = 228, BW_XX = 1196, BW_XW = 60 };
/* The reader and the painter must agree on which rows are in sight.
 * Select Deck To Load lifts the chosen row clear of its sheet. */
enum { BR_ROWS_Y = 129 };
static inline int br_list_top(const br_model *m, int p)
{
    const br_list *l = &m->l[p];
    if (m->win.kind == BW_LOAD && m->view == BV_LIST && l->sel >= 0) {
        const int lift = (l->sel + 1) * br_rowh(m) - l->top - (BW_Y0 - BR_ROWS_Y);
        if (lift > 0 && lift <= BR_ROWSH) return l->top + lift;
    }
    return l->top;
}
static inline int br_list_height(const br_model *m)
{
    if (m->search && m->keys.up && !m->win.kind) return BK_Y0 - BR_ROWS_Y;
    if (m->win.kind == BW_LOAD || m->win.kind == BW_MENU || m->win.kind == BW_ASK) return BW_Y0 - BR_ROWS_Y;
    return BR_ROWSH;
}
static inline int bw_slot(int i) { return 258 + 234 * i; }
static const uint8_t BW_DECK[4] = { 2, 0, 1, 3 }; /* from the left: 3 1 2 4, as the stock window and the mixer have them */
/* a button. BT_DECK + 0..3: a deck */
enum { BT_NONE, BT_DECK, BT_SHUT = BT_DECK + 4, BT_ITEM1, BT_ITEM2, BT_OK, BT_CANCEL, BT_STEMS, BT_N };
static inline int bw_in(int x, int y, int bx, int w) { return x >= bx - 3 && x < bx + w + 3 && y >= BW_KY - 6 && y < BW_KY + BW_KH + 6; } /* the gaps between them, 6 px, are shared */
/* menu_popup.c mp_place_stems: the extra button precedes B2, B1.
 * Cover the core only when we can identify its current label and position.
 * Leave the whole OK slot free after a destructive action. */
enum { BW_STEMS_ROW=1, BW_STEMS_ONLY };
enum { BW_STEM_NATIVE, BW_STEM_MAKE, BW_STEM_CANCEL };
#define BW_STEM_NAME "AZ_MAKE_STEMS"
static inline int bw_stem_draw(const br_win *w)
{
    return w->kind == BW_MENU && (w->stem_label == BW_STEM_MAKE || w->stem_label == BW_STEM_CANCEL) &&
        w->y == 612 && w->h == 80 && ((w->stems == BW_STEMS_ROW && w->x == 199 && w->w == 246) ||
                                     (w->stems == BW_STEMS_ONLY && w->x == 535 && w->w == 210));
}
static inline int bw_native(const br_model *m)
{
    return m->win.kind == BW_MENU && m->win.stems && !m->box && !bw_stem_draw(&m->win);
}
static inline int bw_menu_x(const br_win *w, int i)
{
    return w->stems ? (i ? 466 : bw_slot(3)) : bw_slot(i);
}
static inline int bw_hit(const br_win *w, int x, int y)
{
    if (w->kind == BW_LOAD) for (int i = 0; i < 4; i++) if (bw_in(x, y, bw_slot(i), BW_SLOT)) return w->off >> BW_DECK[i] & 1 ? BT_NONE : BT_DECK + BW_DECK[i];
    if (w->kind == BW_MENU) {
        if (w->stems && x >= w->x && x < w->x+w->w && y >= w->y && y < w->y+w->h)
            return w->off & 4 ? BT_NONE : BT_STEMS;
        if (w->stems != BW_STEMS_ONLY) for (int i = 0; i < 2; i++)
            if (bw_in(x, y, bw_menu_x(w,i), BW_SLOT)) return w->off >> i & 1 ? BT_NONE : BT_ITEM1 + i;
    }
    if (w->kind == BW_LOAD || w->kind == BW_MENU) return bw_in(x, y, BW_XX, BW_XW) ? BT_SHUT : BT_NONE;
    if (w->kind == BW_ASK) return bw_in(x, y, bw_slot(2), BW_SLOT) ? BT_OK : bw_in(x, y, bw_slot(3), BW_XX + BW_XW - bw_slot(3)) || y < BW_Y0 || y >= BW_Y1 ? BT_CANCEL : BT_NONE; /* beside the question: CANCEL, as on the stock screen */
    return BT_NONE;
}
/* the fingers that are the program's: none of them may meet what the stock program has there. The stock window lies from 576 to 701 and over the left side too; a question lies over everything */
static inline uint32_t bw_takes(const br_win *w) { return w->kind == BW_ASK ? ns_win(0, 800) : w->kind == BW_LOAD || w->kind == BW_MENU ? ns_win(576, BW_Y1) : 0; }
/* which window it is, for a finger: what landed on one may not press another. What the knob does in it changes nothing */
static inline uint32_t bw_which(const br_win *w) { return w->kind ? (uint32_t)w->kind | (uint32_t)w->menu << 4 | (uint32_t)w->ask << 8 | (uint32_t)w->history << 12 | (uint32_t)w->stems << 13 | (uint32_t)(w->at >> 4 & 0xffff) << 16 : 0; }
/* a deck, as LOAD shows it */
enum { BD_EMPTY, BD_PAUSED, BD_PLAYS, BD_LOCKED /* it plays and LOAD LOCK is on: a press loads nothing, the deck says why */, BD_COMES };
static inline int bw_deck(const br_win *w, int d) { return w->play >> d & 1 ? w->lock >> d & 1 ? BD_LOCKED : BD_PLAYS : w->have >> d & 1 ? BD_PAUSED : w->comes >> d & 1 ? BD_COMES : BD_EMPTY; }
/* The keyboard alone. New rows, INFO above it and the glow of a pressed key leave every letter where it was. */
static inline unsigned bw_keyboard(const br_model *m)
{
    return m->search && m->keys.up && !m->keys.off && !m->win.kind && !m->box && !m->pop.on ? 1u + m->keys.page : 0;
}
/* a finger means the same on both: the rows and where they lie, the window with its words, the header's order. Not: the cursor, a preview that runs, covers, a button's colour */
static inline int bw_same(const br_model *a, const br_model *b)
{
    if (a->media != b->media || a->view != b->view || a->tag != b->tag || a->search != b->search || a->keys.up != b->keys.up || a->entered != b->entered ||
        a->menu_n != b->menu_n || a->menu_sel != b->menu_sel || a->menu_top != b->menu_top || memcmp(a->menu, b->menu, sizeof a->menu) ||
        memcmp(&a->bank, &b->bank, sizeof a->bank) || a->font != b->font || a->rowh != b->rowh || a->ncol != b->ncol || a->x0 != b->x0 ||
        memcmp(a->col, b->col, sizeof a->col) || memcmp(a->field, b->field, sizeof a->field) || memcmp(&a->f, &b->f, sizeof a->f) || a->info.on != b->info.on || a->info.id != b->info.id ||
        a->box != b->box || a->box_sum != b->box_sum || a->pop.on != b->pop.on) return 0;
    /* Select Deck: what a deck's button says is for its own finger alone (brrun.c, press.c: list_play, load_same()). Another deck that starts is nothing to it */
    br_win w = a->win;
    w.cur = b->win.cur;
    if (w.kind == BW_LOAD) w.air = b->win.air, w.have = b->win.have, w.comes = b->win.comes, w.play = b->win.play, w.lock = b->win.lock;
    if (memcmp(&w, &b->win, sizeof w)) return 0;
    for (int p = 0; p < 2; p++) {
        const br_list *x = a->l + p, *y = b->l + p;
        if (memcmp(x, y, offsetof(br_list, row))) return 0;
        for (int i = 0; i < x->n; i++)
            if (x->row[i].id != y->row[i].id || x->row[i].held != y->row[i].held || strcmp(x->row[i].title, y->row[i].title)) return 0;
    }
    return 1;
}
int br_offers(uint64_t id, const br_model *m);
#endif
