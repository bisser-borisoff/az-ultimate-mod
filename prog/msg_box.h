/* SPDX-License-Identifier: GPL-3.0-only
 * The words of a message box of EP147 (XDJ-AZ fw 2.00, md5 8daa1de5...), read only, for our own card in its place (msgcard.h).
 *
 * How it is there (0x1adc260 puts it up, 0x1adbfd8 takes it off, 0x1abfdd0 orders it): a gui::MultilingualPopupWidget, 1280 x 800, the last child of the view, so every
 * finger on the stock screen lands on it. In it a bare panel and a juce::Label for each line. With another language than English there are the English lines, and under
 * them the same in that language: those are the ones of +0x270. +0x240 leads back to its CautionPresenter, which knows the box that is up (+0x1d0) and the
 * message (+0x1c0) with its record: how long it stays, and whether a touch closes it (0x1ac0630: any touch, by that byte alone). The 80 records lie one
 * after the other from 0x3f87218. Nothing in it says caution or error, and nothing says which deck: the first is our table, the second mb_tempo_deck().
 * A box is ours to draw when all of that agrees, twice the same, and it is not one of those that ask something. Everything else: the stock screen shows it. */
#ifndef NS_MSG_BOX_H
#define NS_MSG_BOX_H
#include "browse_map.h"
#define MV_STRIP 0x2d3ea20 /* CautionPresenter::CommonDecksCautionWidget, including a held playlist move */
#define MV_BOX 0x2f1db50       /* gui::MultilingualPopupWidget */
#define MV_BOX_BACK 0x2d3ee78  /* what its +0x240 points at: gui::CautionPresenter, 0x138 in */
/* CommonDecksCautionWidget (1adb1e0) has an embedded juce::Label
 * at +48, Component at +218. A playlist drag uses the very same strip
 * but changes the rows under it. Never cover that operation. */
enum { MB_NATIVE_HEADER, MB_USB_HEADER, MB_STEMS_HEADER, MB_MOVE_HEADER };
#define MB_USB_WORDS "The data may be corrupted because the USB device was removed while it was processed."
#define MB_STEMS_WORDS "Plug this USB into AZ-MODS once, with Remote Stems on"
static inline int mb_header(ea at)
{
    ea kids, label, parent;
    char a[160], b[160];
    uint8_t visible;
    if (at < 0x10218 || !br_u64(at+0x40,&kids) || !br_u64(kids,&label) ||
        label != at-0x1d0 || !br_is(label,VT_LABEL) || !br_u64(label+0x18,&parent) || parent!=at ||
        !br_u8(label+0xc0,&visible) || !(visible&2) ||
        !br_str(label+0x170,a,sizeof a) || !br_str(label+0x170,b,sizeof b) || strcmp(a,b))
        return MB_NATIVE_HEADER;
    if (!strcmp(a,MB_USB_WORDS)) return MB_USB_HEADER;
    if (!strcmp(a,MB_STEMS_WORDS)) return MB_STEMS_HEADER;
    return !strncmp(a,"Turn to move",12) ? MB_MOVE_HEADER : MB_NATIVE_HEADER;
}
#define MB_REC0 0x3f87218ull   /* the records */
#define MB_REC 0x1c0
#define MB_LINES 8
#define MB_LEN 208
/* by the record's place: i information, c caution, e error, ? stays the stock screen's: it asks for the knob or BACK (16 to 19, 30, 44), or has marks to be touched (43) */
static const char MB_KIND[81] =
    "ceecee" "ec"                  /* 65 to 72 */
    "ccccii" "ieee"                /* 6, 21, 1 to 5 (3: made of words when it shows), 7, 8, 9 */
    "ceccc" "c????" "cie" "cecccc" /* 10 to 15, 16 to 19, 20, 22, 23, 24 to 29 */
    "?cccee" "ececcc" "c??"        /* 30 to 35, 36 to 41, 42 to 44 */
    "cccccee" "ec"                 /* 45 to 53 */
    "eeeecccc"                     /* Beatport's eight, which have no number */
    "cccccceccce";                 /* 54 to 64 */
typedef struct {
    ea at;                         /* the box; 0 none */
    int rec, touch, stays, n;      /* its record's place; a touch closes it; no time of its own */
    char line[MB_LINES][MB_LEN];   /* as the deck has them, without spaces at the ends */
} mb_box;
enum { MB_UNSURE = -1, MB_STOCK, MB_OURS };

static inline int mb_once(ea box, mb_box *o, int all)
{
    uint64_t q[0x288 / 8], p[3], c[2], k[32], vt = 0, tr[MB_LINES];
    int32_t r[3];
    memset(o, 0, sizeof *o);
    if (box < 0x10000 || (box & 7) || !br_rd(box, q, sizeof q) || q[0] != MV_BOX) return MB_UNSURE;
    const int n = (int)(uint32_t)q[0x50 / 8];
    const ea back = q[0x240 / 8], here = back - 0x138;
    if (n < 2 || n > 32 || back < 0x10000 || (back & 7)) return MB_UNSURE;
    if (!br_u64(back, &vt)) return MB_UNSURE;
    if (vt != MV_BOX_BACK) return MB_STOCK; /* somebody else's box */
    if (!br_rd(here + 0x1c0, p, sizeof p) || p[2] != box || !p[0] || !br_rd(p[0], c, sizeof c)) return MB_UNSURE; /* p: the message, its count, the box that is up */
    if (c[1] < MB_REC0 || (c[1] - MB_REC0) % MB_REC || (c[1] - MB_REC0) / MB_REC >= 80) return MB_STOCK;
    o->at = box, o->rec = (int)((c[1] - MB_REC0) / MB_REC);
    if (!br_rd(c[1], r, sizeof r)) return MB_KIND[o->rec] == '?' ? MB_STOCK : MB_UNSURE;
    o->stays = r[1] < 0, o->touch = (uint8_t)r[2];
    if (MB_KIND[o->rec] == '?' || o->touch > 1) return MB_STOCK;
    /* the labels; with a second language only its own, unless they are empty: a few were never translated */
    const int two = !all && (uint8_t)q[0x258 / 8];
    const uint64_t nt = (q[0x278 / 8] - q[0x270 / 8]) / 8;
    if (two && !nt) return mb_once(box, o, 1);
    if (two && (nt > MB_LINES || !br_rd(q[0x270 / 8], tr, nt * 8))) return MB_UNSURE;
    if (!br_rd(q[0x40 / 8], k, 8u * (unsigned)n)) return MB_UNSURE;
    for (int i = 0; i < n; i++) {
        uint8_t b[0xc8];
        char s[MB_LEN];
        int own = !two;
        for (uint64_t j = 0; two && j < nt; j++) own |= tr[j] == k[i];
        if (k[i] < 0x10000 || (k[i] & 7) || !br_rd(k[i], b, sizeof b)) return MB_UNSURE;
        memcpy(&vt, b, 8);
        if (!i && vt == 0x34ffe50) continue;       /* the panel under them */
        if (vt != 0x350c7c0) return MB_STOCK;      /* something in it that is no line of words: a button */
        if (!own || !(b[0xc0] & 2)) continue;
        if (!br_str(k[i] + 0x170, s, sizeof s)) return MB_UNSURE;
        size_t e = strlen(s), a = 0;
        if (e >= sizeof s - 1) return MB_STOCK;    /* longer than any of them: cut */
        while (e && s[e - 1] == ' ') s[--e] = 0;
        while (s[a] == ' ') a++;
        if (!s[a]) continue;
        if (o->n == MB_LINES) return MB_STOCK;
        memcpy(o->line[o->n++], s + a, e - a + 1);
    }
    return o->n ? MB_OURS : two ? mb_once(box, o, 1) : MB_UNSURE;
}
/* the box of the message that is up: twice the same, or not sure */
static inline int mb_read(ea box, mb_box *o)
{
    mb_box b;
    const int a = mb_once(box, o, 0), c = mb_once(box, &b, 0);
    return a != c || memcmp(o, &b, sizeof b) ? MB_UNSURE : a;
}
/* 1adc2c8 and 1adc524 use the same text panel, no severity discriminator.
 * ID table 2d3ad00: settings duplicated/saved/loaded (3/4/5) and
 * playlist saved (22). Do not infer success from text, timeout or touch. */
enum { MB_CAUTION, MB_ERROR, MB_INFO };
static inline int mb_kind(const mb_box *b)
{
    return MB_KIND[b->rec]=='i' ? MB_INFO : MB_KIND[b->rec]=='e' ? MB_ERROR : MB_CAUTION;
}
static inline uint32_t mb_sum(const mb_box *b) { const uint8_t *p = (const uint8_t *)b; uint32_t h = 2166136261u; for (size_t i = 0; i < sizeof *b; i++) h = (h ^ p[i]) * 16777619u; return h ? h : 1; }

/* Which deck's TEMPO slider 39, 40 (its range was changed) and 41 are about. The message does not keep it: each deck has its own BeatSyncHandler, and all of them only order "39"
 * (0x1aa1558). So it is told by what has just moved: the slider (or the range) of one deck and of no other within MB_MOVED before the box came. Else no deck is named */
#define MB_TEMPO(rec) ((rec) >= 46 && (rec) <= 48)
#define MB_MOVED 700 /* ms */
typedef struct { ea view, at[4]; uint32_t v[4][2]; int64_t moved[4][2]; } mb_tempo; /* v, moved: the range, the slider */
static inline void mb_tempo_look(mb_tempo *m, ea view, int64_t now)
{
    for (int d = 0; d < 4; d++) {
        uint32_t v[2];
        if (m->view != view || !m->at[d]) { /* the view's decks (stock_map.h: WV_MGR, DS_TEMPO) */
            uint64_t a = 0;
            m->at[d] = 0;
            if (!br_u64(view + 0x220, &a) || !a || !br_u64(a + 16 * (unsigned)d, &a) || !a || !br_u64(a + 0x10e0, &a) || !br_rd(a + 0xa0, m->v[d], 8)) continue;
            m->at[d] = a, m->moved[d][0] = m->moved[d][1] = 0;
            continue;
        }
        if (!br_rd(m->at[d] + 0xa0, v, 8) || v[0] > 3) { m->at[d] = 0; continue; }
        for (int i = 0; i < 2; i++) if (v[i] != m->v[d][i]) m->v[d][i] = v[i], m->moved[d][i] = now;
    }
    m->view = view;
}
static inline int mb_tempo_deck(const mb_tempo *m, int rec, int64_t now) /* 0..3; -1 not known */
{
    int is = -1, n = 0;
    if (!MB_TEMPO(rec)) return -1;
    for (int d = 0; d < 4; d++) {
        const int64_t t = m->moved[d][rec != 47];
        if (m->at[d] && t && now - t < MB_MOVED) is = d, n++;
    }
    return n == 1 ? is : -1;
}
#endif
