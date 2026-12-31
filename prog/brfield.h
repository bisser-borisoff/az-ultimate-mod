/* SPDX-License-Identifier: GPL-3.0-only
 * SEARCH's field in the stock header: what is typed in it, and where the caret stands (browse_map.h: TE_*). For the reader of the list (brmodel.c) and for our strip over the header (top_map.h).
 * Needs br_rd() only. */
#ifndef NS_BRFIELD_H
#define NS_BRFIELD_H
#include "browse_map.h"
#define BF_TEXT 128
typedef struct { char text[BF_TEXT]; int caret; } br_field; /* UTF-8; caret: before which letter */
/* the first child of c with that vtable that shows, 0 none, or it cannot be read */
static ea bf_kid(ea c, ea vt)
{
    uint64_t arr = 0, k[32], v;
    uint32_t n = 0;
    uint8_t f;
    if (c < 0x10000 || (c & 7) || !br_u64(c + 0x40, &arr) || !br_u32(c + 0x50, &n) || !n || n > 32 || !br_rd(arr, k, 8u * n)) return 0;
    for (uint32_t i = 0; i < n; i++) if (k[i] >= 0x10000 && !(k[i] & 7) && br_u64(k[i], &v) && v == vt && br_rd(k[i] + 0xc0, &f, 1) && f & 2) return k[i];
    return 0;
}
/* view: SearchView. 1: read whole; 0: not now, or it is something else (the other bar, a text longer than we take) */
static int bf_read(ea view, br_field *o)
{
    uint64_t head = 0, sec = 0, s[8], at, a[2 * 32];
    uint32_t ns = 0, na;
    int32_t caret = 0;
    int all = 0;
    size_t n = 0;
    memset(o, 0, sizeof *o);
    if (!br_u64(view + VIEW_STATUS, &head)) return 0;
    const ea e = bf_kid(bf_kid(bf_kid(head, TV_SEARCHBAR), TV_NORMALBAR), VT_FIELD);
    if (!e || !br_rd(e + TE_CARET, &caret, 4) || !br_u32(e + TE_SECTIONS + 16, &ns) || ns > 8) return 0;
    if (ns && (!br_u64(e + TE_SECTIONS, &sec) || sec < 0x10000 || (sec & 7) || !br_rd(sec, s, 8u * ns))) return 0;
    for (uint32_t i = 0; i < ns; i++) {
        if (s[i] < 0x10000 || (s[i] & 7) || !br_u32(s[i] + 0x20, &na) || na > 32) return 0;
        if (!na) continue;
        if (!br_u64(s[i] + 0x10, &at) || at < 0x10000 || (at & 7) || !br_rd(at, a, 16u * na)) return 0;
        for (uint32_t j = 0; j < na; j++) {
            char t[BF_TEXT];
            const uint64_t p = at + 16ull * j;
            const uint32_t len = (uint32_t)(a[2 * j + 1] >> 32);
            if (!br_str(p, t, sizeof t)) return 0;
            uint32_t k = 0;
            for (const char *q = t; *q; q++) k += (*q & 0xc0) != 0x80;
            if (k != len || n + strlen(t) >= sizeof o->text) return 0; /* its own count of the letters: a word that is just being written has another */
            memcpy(o->text + n, t, strlen(t)), n += strlen(t), all += (int)len;
        }
    }
    if (caret < 0 || caret > all) return 0;
    o->caret = caret;
    return 1;
}
#endif
