/* SPDX-License-Identifier: GPL-3.0-only
 * SEARCH's keyboard (design Q-A; docs/az-mods-2/windows-2026-12-27): every key of ours stands on the stock program's own, for the press engine uses the original coordinates. So the table is of the
 * STOCK keys, by their names and places, and ours are drawn 10 px inside them; the reader (brmodel.c) compares all of them with EP147's components at each look, and one that is not as here
 * gives the stock screen. Two pages, as EP147 shows them: letters, and 123. Its others (capitals, more signs) it has, but no key that leads there shows. Plain data, for the tests too. */
#ifndef NS_BRKEYS_H
#define NS_BRKEYS_H
enum { BK_ABC, BK_123, BK_PAGES };
enum { BK_TURN = 26 /* 123, or ABC */, BK_BACK, BK_SPACE, BK_KEYS };
enum { BK_Y = 518 /* the stock keyboard: y, all across the screen, 282 high */, BK_H = 282, BK_Y0 = 522 /* ours: from here down it is dark */ };
typedef struct { short x, y, w, h; const char *name, *cap; } bk_key; /* on the screen; cap: what we write on it */
static inline bk_key bk_get(int page, int k)
{
    static const char *const N[BK_PAGES][26] = { { "q", "w", "e", "r", "t", "y", "u", "i", "o", "p", "a", "s", "d", "f", "g", "h", "j", "k", "l", "z", "x", "c", "v", "b", "n", "m" },
        { "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "#", "+", "-", "/", ":", "(", ")", "&", "@", ".", ",", "?", "!", "'", "\"", "~" } };
    if (k == BK_TURN) return (bk_key){ 10, 696, 140, 94, page ? "toAlphabet" : "toNumber", page ? "ABC" : "123" };
    if (k == BK_BACK) return (bk_key){ 1161, 528, 109, 94, "backspace", "" };
    if (k == BK_SPACE) return (bk_key){ 1129, 696, 140, 94, "space", "Space" };
    const int r = k < 10 ? 0 : k < 19 ? 1 : 2, i = k - (r == 0 ? 0 : r == 1 ? 10 : 19);
    static const short X[3] = { 135, 185, 285 }, Y_[3] = { 528, 612, 696 };
    const char *n = N[page][k];
    return (bk_key){ (short)(X[r] + 100 * i), Y_[r], 110, 94, n, page && k == 23 ? "\xe2\x80\x99" : page && k == 24 ? "\xe2\x80\x9d" : n };
}
static inline bk_key bk_cap(int page, int k) { bk_key q = bk_get(page, k); q.x = (short)(k == BK_BACK ? 1170 : q.x + 10), q.y = (short)(q.y + 10), q.w = (short)(k == BK_BACK ? 90 : q.w - 20), q.h = 74; return q; } /* where ours is drawn */
#endif
