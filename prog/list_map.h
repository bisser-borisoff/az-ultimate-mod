/* SPDX-License-Identifier: GPL-3.0-only
 * LINK CUE preview from the stock list (EP147, XDJ-AZ fw 2.00, md5 8daa1de5...): where the small Preview wave of the CHOSEN row lies, for the finger on INFO's large one (press.c: hear()). Read only.
 *
 * How it works there: each row in sight has a gui::PreviewableWaveform (down 0x1f6f4f0, drag 0x1f6f2f8, up 0x1f6f448). The place is x / width, held to 0..1, not taken to a bar; TrackListWidget
 * (0x1d45740) chooses the row first when it is not the chosen one, and gives row and place to BrowserData's preview (0x20244a8), which plays a player of its own until the finger lifts,
 * wherever that is (0x2022758). What it plays stands at BrowserData +0xf0 (browse_map.h: M_PREV_TID). A step of the knob ends it, and so does a LOAD; a move after that begins it anew for the
 * row that is under the wave by then, so we have let go before. Whether it is heard is the mixer's LINK CUE button's affair: the preview does not ask. The stock INFO lies beside the wave, not
 * over it. Seen in the emulator, 2026-12-27. Needs browse_map.h and msg_map.h before it */
#ifndef NS_LIST_MAP_H
#define NS_LIST_MAP_H
#define VT_PWAVE  0x314be78 /* gui::PreviewableWaveform: +0xf8 s32 its row, + what it draws */
#define PW_ROW    0xf8
#define LM_UP     12        /* the most parents from a wave to the view: list box, viewport, its clip, the rows' sheet, row, cells; then the list, the holder, the view */
#define PG_KIND   0x08      /* a page's record (browse_map.h: PAGE_REC): u8 4 or 0x65 a track; +0xc u32 its id; +0x6d u8 it cannot be loaded; +0x70 u8 it is on its way from a service */
typedef struct { ea view, c, up[LM_UP]; int n, row; } lm_at;
/* the chosen row and the id of its track, by the page the list was made of: 1 it is a track that can be played, 0 not, or not now */
static int lm_chosen(int *row, uint32_t *id)
{
    const ea b = br_dispdata(), m = br_registered(MAP_BROWSER);
    ea l = 0, pg = 0, v[2];
    uint8_t li[0x90], r[PAGE_REC];
    uint32_t h[2], n = 0;
    int32_t sel, total;
    if (!b || !m || !br_u64(b + BDD_LISTS, &l) || !br_u32(b + BDD_NLISTS, &n) || !n || l < 0x10000 || (l & 7) || !br_rd(l, li, sizeof li)) return 0;
    uint64_t vt;
    uint32_t tracks;
    memcpy(&vt, li, 8), memcpy(&tracks, li + L_ISTRACKS, 4), memcpy(&sel, li + L_SEL, 4), memcpy(&total, li + L_TOTAL, 4);
    if (vt != VT_LIST || tracks != 1 || sel < 0 || sel >= total) return 0;
    if (!br_u64(m + M_PAGE0, &pg) || pg < 0x10000 || (pg & 7) || !br_rd(pg, h, sizeof h) || !br_rd(pg + 8, v, sizeof v) || (int32_t)h[0] != total || v[1] <= v[0] || (v[0] & 7)) return 0;
    const int64_t k = (int64_t)sel - (int64_t)h[1];
    if (k < 0 || (uint64_t)k >= (v[1] - v[0]) / PAGE_REC || !br_rd(v[0] + (uint64_t)k * PAGE_REC, r, sizeof r)) return 0;
    if ((r[PG_KIND] != 4 && r[PG_KIND] != 0x65) || r[0x6d] || r[0x70]) return 0;
    memcpy(id, r + 0xc, 4), *row = sel;
    return *id != 0;
}
static int lm_walk(const ms_comp *c, lm_at *a, ea *path, int depth, int row, int *budget)
{
    ea k[256];
    for (int i = 0, n = ms_kids(c, k); i < n && *budget > 0; i++) {
        ms_comp q;
        --*budget;
        if (!ms_get(k[i], &q) || !q.vis) continue;
        if (q.vt == VT_PWAVE) {
            int32_t r;
            if (!br_rd(q.at + PW_ROW, &r, 4) || r != row) continue;
            a->c = q.at, a->n = depth, a->row = row;
            for (int j = 0; j < depth; j++) a->up[j] = path[depth - 1 - j];
            return 1;
        }
        if (depth < LM_UP - 1 && q.n) { path[depth] = q.at; if (lm_walk(&q, a, path, depth + 1, row, budget)) return 1; }
    }
    return 0;
}
/* the wave of that row in the full-width list of view (one of BROWSE's) */
static int lm_find(ea view, int row, lm_at *a)
{
    ms_comp l;
    ea path[LM_UP + 1];
    int budget = 400;
    memset(a, 0, sizeof *a);
    if (!ms_get(view + VIEW_TLW0 + TLW_COMP, &l) || !l.vis) return 0;
    a->view = view, path[0] = view, path[1] = l.at;
    return lm_walk(&l, a, path, 2, row, &budget);
}
/* where it lies now: still that row's, its parents are those, all are seen. y, h: only what the list's window leaves of it. 0: it is not (find it anew) */
static int lm_where(const lm_at *a, hm_box *o)
{
    ms_comp c;
    ea up = 0;
    int32_t r;
    if (!a->c || !ms_get(a->c, &c) || c.vt != VT_PWAVE || !c.vis || !br_rd(a->c + PW_ROW, &r, 4) || r != a->row || !br_u64(a->c + 0x18, &up)) return 0;
    int x = c.x, y0 = c.y, y1 = c.y + c.h;
    const int W = c.w;
    for (int j = 0; j < a->n; j++) {
        /* (a bare holder of the view stands between it and the list, at 0, 70) */
        if (j == a->n - 1) for (int k = 0; k < 3 && up != a->view; k++) { if (!ms_get(up, &c) || !c.vis || !br_u64(up + 0x18, &up)) return 0; x += c.x, y0 += c.y, y1 += c.y; }
        if (up != a->up[j] || !ms_get(up, &c) || !c.vis) return 0;
        if (y0 < 0) y0 = 0;
        if (y1 > c.h) y1 = c.h;
        if (j < a->n - 1) { x += c.x, y0 += c.y, y1 += c.y; if (!br_u64(up + 0x18, &up)) return 0; }
    }
    if (y1 - y0 < 8) return 0; /* scrolled out of sight */
    *o = (hm_box){ x, y0, W, y1 - y0, x, W, HEAR_LIST };
    return 1;
}
#endif
