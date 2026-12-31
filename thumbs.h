/* SPDX-License-Identifier: GPL-3.0-only
 * The second thumb on our SEARCH keyboard. The core tells a filter of the panel's slot 0 only (sdk_input.c, sdk_touch_read): a thumb that lands before the first one lifts was lost. While the
 * first one is ours, the core blanks every report whole, so EP147 gets nothing of the second either. So then we read the panel's reports ourselves, on a descriptor of our own, and the letter
 * is ours alone. Here: what the reports say, as far as the core has blanked them. Plain arithmetic, for the tests too.
 *
 * A contact on slot 0 is ours only when the core has asked about that very one and we took it, over the keyboard (th_told). Its reports can be here before the question comes, and those of the next
 * contact too, when EP147's thread was kept off the processor: the thumbs of each wait with it. A thumb that lands while slot 0 is empty is not blanked: EP147 has it, and it is no letter. */
#ifndef NS_THUMBS_H
#define NS_THUMBS_H
#include <stdint.h>
#include <string.h>
#include "prog/brkeys.h"
enum { TH_SLOTS = 10, TH_FIRSTS = 4, TH_KEYS = 2 /* with the first one three fingers: more is a hand */, TH_APART = 84 /* 14 mm: nearer is one finger in two pieces */ };
typedef struct { int64_t s, us; uint16_t type, code; int32_t value; } th_event; /* struct input_event on the deck */
typedef struct { int x, y; int64_t at, turn; } th_land; /* turn: its place among the letters, after the first finger beside it, which counts from the core's question */
typedef struct { int x, y, n; int64_t at; th_land k[TH_KEYS]; } th_first; /* a contact on slot 0 that the core has not asked about yet, and the thumbs that landed beside it */
typedef struct {
    int slot, x[TH_SLOTS], y[TH_SLOTS];
    uint16_t in, landed;         /* a bit a slot: there; landed in this report */
    int was;                     /* slot 0 was there at the end of the report before */
    int64_t asked;               /* when that was */
    int told, key;               /* the core has asked about slot 0's contact; and we took it, over the keyboard */
    int n; th_first q[TH_FIRSTS]; /* the last one is slot 0's, unless told */
    int wait, wx, wy, wkey; int64_t wat; /* it asked before the report was here */
    int broken;                  /* the kernel threw reports away: a new descriptor, please */
    uint32_t past, hands;        /* for the log: thumbs that landed beside an empty slot 0 (EP147 has them); not taken for a thumb */
} th_state;

static inline void th_start(th_state *t, int slot, uint16_t in) { memset(t, 0, sizeof *t), memset(t->x, 0xff, sizeof t->x), memset(t->y, 0xff, sizeof t->y), t->slot = slot, t->in = in, t->was = in & 1, t->told = 1; }
/* two places on one key of the stock keyboard: the same on both of its pages */
static inline int th_one_key(int ax, int ay, int bx, int by)
{
    for (int i = 0; i < BK_KEYS; i++) {
        const bk_key k = bk_get(BK_ABC, i);
        if (ax >= k.x && ax < k.x + k.w && ay >= k.y && ay < k.y + k.h && bx >= k.x && bx < k.x + k.w && by >= k.y && by < k.y + k.h) return 1;
    }
    return 0;
}
/* a thumb of its own, on a key, and not a piece of another finger or of a hand */
static inline int th_thumb(const th_state *t, int s)
{
    if (t->x[s] < 0 || t->y[s] < 0 || !th_one_key(t->x[s], t->y[s], t->x[s], t->y[s])) return 0;
    if (__builtin_popcount(t->in) > 1 + TH_KEYS || __builtin_popcount(t->landed) > 2) return 0;
    for (int i = 0; i < TH_SLOTS; i++) {
        if (i == s || !((t->in | t->landed) >> i & 1)) continue;
        const int dx = t->x[i] - t->x[s], dy = t->y[i] - t->y[s];
        if (dx * dx + dy * dy < TH_APART * TH_APART || th_one_key(t->x[i], t->y[i], t->x[s], t->y[s])) return 0;
    }
    return 1;
}
/* the core's question about the i-th contact that waits: its thumbs, now that it is known whose it is */
static inline int th_whose(th_state *t, int i, int key, int64_t at, th_land *out)
{
    const int n = key ? t->q[i].n : 0;
    for (int k = 0; k < n; k++) out[k] = t->q[i].k[k], out[k].turn = out[k].at > at ? out[k].at : at + 1;
    if (i == t->n - 1) t->told = 1, t->key = key, t->asked = at;
    t->n -= i + 1, memmove(t->q, t->q + i + 1, (size_t)t->n * sizeof *t->q); /* those before it: the core never asked about them */
    return n;
}
/* a whole report. out: room for TH_KEYS; how many letters */
static inline int th_report(th_state *t, int64_t at, th_land *out)
{
    const int here = t->was || (t->in & 1);
    int n = 0;
    if (t->landed & 1) {
        if (t->n == TH_FIRSTS) t->n--, memmove(t->q, t->q + 1, (size_t)t->n * sizeof *t->q);
        t->q[t->n++] = (th_first){ .x = t->x[0], .y = t->y[0], .at = at }, t->told = t->key = 0;
    }
    for (int s = 1; s < TH_SLOTS; s++) {
        if (!(t->landed >> s & 1) || !(t->in >> s & 1)) continue;
        if (!here) { t->past++; continue; }
        if (!th_thumb(t, s)) { t->hands++; continue; }
        const th_land k = { t->x[s], t->y[s], at, at > t->asked ? at : t->asked + 1 };
        if (!t->told) { th_first *f = &t->q[t->n - 1]; if (f->n < TH_KEYS) f->k[f->n++] = k; }
        else if (t->key && !t->wait && n < TH_KEYS) out[n++] = k; /* wait: a later first finger's letter has gone already */
    }
    if (t->wait && (t->landed & 1)) {
        const int is = at <= t->wat && t->x[0] == t->wx && t->y[0] == t->wy;
        if (is) n = th_whose(t, t->n - 1, t->wkey, t->wat, out);
        if (is || at > t->wat) t->wait = 0;
    }
    t->landed = 0, t->was = t->in & 1;
    return n;
}
static inline int th_feed(th_state *t, const th_event *e, th_land *out)
{
    if (t->broken) return 0;
    if (e->type == 0 /* EV_SYN */) {
        if (e->code == 3 /* SYN_DROPPED */) t->broken = 1;
        return e->code == 0 ? th_report(t, e->s * 1000000000LL + e->us * 1000, out) : 0;
    }
    if (e->type != 3 /* EV_ABS */) return 0;
    if (e->code == 0x2f /* ABS_MT_SLOT */) { t->slot = e->value; return 0; }
    if (t->slot < 0 || t->slot >= TH_SLOTS) return 0;
    if (e->code == 0x35 /* ABS_MT_POSITION_X */) t->x[t->slot] = e->value;
    if (e->code == 0x36) t->y[t->slot] = e->value;
    if (e->code == 0x39 /* ABS_MT_TRACKING_ID: sent when it changes, so any number is another finger */) {
        const uint16_t bit = (uint16_t)(1u << t->slot);
        if (e->value >= 0) t->in |= bit, t->landed |= bit; else t->in &= (uint16_t)~bit;
    }
    return 0;
}
/* the core asks about a finger that has landed on slot 0; key: we took it, over the keyboard */
static inline int th_told(th_state *t, int x, int y, int64_t at, int key, th_land *out)
{
    t->wait = 0;
    for (int i = 0; i < t->n; i++) if (t->q[i].x == x && t->q[i].y == y && t->q[i].at <= at) return th_whose(t, i, key, at, out);
    t->wait = 1, t->wx = x, t->wy = y, t->wat = at, t->wkey = key;
    return 0;
}
#endif
