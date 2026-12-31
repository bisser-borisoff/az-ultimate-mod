/* SPDX-License-Identifier: GPL-3.0-only */
#include "brmodel.h"
#include "brvals.h"
#include "title_text.h"
#include "brwin.h"
#include "services.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
__attribute__((weak)) int br_rdv(const br_vec *v, int n)
{
    int k = 0;
    while (k < n && br_rd(v[k].at, v[k].to, v[k].n)) k++;
    return k;
}
#include "brbatch.h"
/* Route the map's inline helpers through the same bounded walk. */
#define br_rd batch_one
#define br_rdv(v,n) batch_many(v,n,0)
#include "browse_map.h"
#include "brfield.h"
#include "brkeys.h"
#include "msg_box.h"

int br_trust;
#define TRUST __atomic_load_n(&br_trust, __ATOMIC_RELAXED)
static uint32_t U(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static int32_t I(const uint8_t *p) { int32_t v; memcpy(&v, p, 4); return v; }
static uint64_t Q(const uint8_t *p) { uint64_t v; memcpy(&v, p, 8); return v; }
#define NO(...) return snprintf(why, 96, __VA_ARGS__), BR_NOTYET   /* half made, half gone: look again */
#define STOP(...) return snprintf(why, 96, __VA_ARGS__), BR_STOCK  /* something that only the stock screen shows */
#define TRY(x) do { const int t_ = (x); if (t_ != BR_GOOD) return t_; } while (0)
#define MEDIA(x) ((x) & 0xffffffffffffull)

/* ---- many places in one call ---- */
static int all(const br_vec *v, int n) /* each of them, or 0 */
{
    for (int k = 0; k < n; k += BR_VECS) { const int m = n - k < BR_VECS ? n - k : BR_VECS; if (br_rdv(v + k, m) != m) return 0; }
    return 1;
}
static void each(const br_vec *v, int n, uint8_t *ok) /* which of them */
{
    for (int k = 0; k < n;) { const int got = br_rdv(v + k, n - k); memset(ok + k, 1, (size_t)got), k += got; if (k < n) ok[k++] = 0; }
}
/* a juce::String's text each: a string that cannot be read is an empty one, and not ok. What is behind its end is cleared: two readings of the same are the same */
typedef struct { uint64_t p; char *out; uint32_t cap; int ok; } str;
static void strings(str *s, int n)
{
    br_vec v[BR_VECS];
    int of[BR_VECS], m = 0;
    for (int i = 0; i < n && m < BR_VECS; i++) {
        s[i].out[0] = 0, s[i].ok = 0;
        if (s[i].p < 0x10000) continue;
        const uint32_t room = 0x1000 - (uint32_t)(s[i].p & 0xfff); /* never past the page the text ends in */
        /* Keep the usual row gather the same size. Fetch a suffix only
         * when the old 167-byte window did not contain a terminator. */
        const uint32_t first = s[i].cap == PDB_TITLE ? 167 : s[i].cap - 1;
        v[m] = (br_vec){ s[i].p, s[i].out, first < room ? first : room }, of[m++] = i;
    }
    for (int k = 0; k < m;) {
        const int got = br_rdv(v + k, m - k);
        for (int j = k; j < k + got; j++) {
            str *q = &s[of[j]];
            uint32_t len = 0, have = v[j].n;
            while (len < have && q->out[len]) len++;
            while (len == have && have < q->cap - 1) {
                const uint32_t room = 4096 - ((q->p + have) & 4095);
                const uint32_t more = q->cap - 1 - have;
                const uint32_t take = more < room ? more : room;
                if (!br_rd(q->p + have, q->out + have, take)) break;
                have += take;
                while (len < have && q->out[len]) len++;
            }
            /* Identity fields must have reached their terminator. */
            size_t used = utf8_span(q->out, len);
            q->ok = q->cap != PDB_TITLE ? 1 : len == have && have < q->cap-1 ? 0 :
                    used == len && len < have ? 1 : -1;
            memset(q->out + used, 0, q->cap - used);
        }
        k += got;
        if (k < m) memset(s[of[k]].out, 0, s[of[k]].cap), k++;
    }
}

const char *br_kind_name(int k)
{
    /* EP147's own table of the headings (0x1d2e2a0) */
    static const char *const N[0x2a] = { "", "Folder", "Album", "Track", "Genre", "Artist", "Playlist", "Rating", "Time", "BPM", "Range", "Label", "Key", "Related Key", "Bitrate", "Year", "Decade", "Color", "History", "Result",
        "Original Artist", "Remixer", "Hot Cue Bank List", "", "Date Added", "Year", "Month", "Day", "Deck", "Comments", "DJ Play Count", "Track", "Track Name", "My Collection", "Scene", "Home", "Charts", "Library", "Contents", "Made to DJ", "Your Library", "Default" };
    return k >= 0 && k < 0x2a ? N[k] : "";
}

/* ---- the component tree: is there anything over the list that we do not know? ---- */
typedef struct { ea at, vt, par, kids; int x, y, w, h, n, vis, off; } comp;
static int comp_of(ea c, const uint8_t *b, comp *o)
{
    o->at = c, o->vt = Q(b), o->par = Q(b + 0x18), o->x = I(b + 0x20), o->y = I(b + 0x24), o->w = I(b + 0x28), o->h = I(b + 0x2c);
    o->kids = Q(b + 0x40), o->n = I(b + 0x50), o->vis = b[0xc0] >> 1 & 1, o->off = b[0xc1] >> 4 & 1;
    return o->n >= 0 && o->n <= 256 && o->w >= -4096 && o->w <= 8192 && o->h >= -4096 && o->h <= 8192 && o->x > -65536 && o->x < 65536 && o->y > -65536 && o->y < 65536;
}
static int comp_get(ea c, comp *o)
{
    uint8_t b[COMP_SIZE];
    return c >= 0x10000 && !(c & 7) && br_rd(c, b, sizeof b) && comp_of(c, b, o);
}
/* the children of c, their places first; -1 they cannot be read */
static int kids_get(const comp *c, comp *o)
{
    uint64_t k[256];
    static __thread uint8_t b[256][COMP_SIZE];
    static __thread br_vec v[256];
    if (!c->n) return 0;
    if (!c->kids || (c->kids & 7) || !br_rd(c->kids, k, 8u * (unsigned)c->n)) return -1;
    for (int i = 0; i < c->n; i++) { if (k[i] < 0x10000 || (k[i] & 7)) return -1; v[i] = (br_vec){ k[i], b[i], COMP_SIZE }; }
    if (!all(v, c->n)) return -1;
    for (int i = 0; i < c->n; i++) if (!comp_of(k[i], b[i], &o[i])) return -1;
    return c->n;
}
/* it shows below the header (o's own place counts from its parent's x0, y0); down to where the decks' strips begin */
static int shows(const comp *c, int x0, int y0, int bottom) { return c->vis && c->w > 0 && c->h > 0 && x0 + c->x < 1280 && x0 + c->x + c->w > 0 && y0 + c->y < bottom && y0 + c->y + c->h > 70; }
#include "brmytag.h"
typedef struct { int on, x, y; uint64_t img; ea box; uint32_t sum; ea load, sort, menu, ask, menu_model;
    ea mytag;
    int master_off, master_image;
} popup;
/* a message box: 1 one that our card can show, 0 the stock screen's, -1 not sure. A second one is the stock screen's */
static int box_get(ea at, popup *p)
{
    mb_box b;
    const int r = p->box ? MB_STOCK : mb_read(at, &b);
    if (r == MB_OURS) p->box = at, p->sum = mb_sum(&b);
    return r;
}
/* the big picture while the knob jumps, the arrows or a letter: the one that shows, and where */
static int jump_get(const comp *c, int x0, int y0, popup *p)
{
    comp k[8];
    if (c->n > 8 || kids_get(c, k) != c->n) return 0;
    for (int i = c->n - 1; i >= 0; i--) {
        if (!k[i].vis || k[i].vt != VT_IMAGECOMP) continue;
        p->on = 1, p->x = x0 + c->x + k[i].x, p->y = y0 + c->y + k[i].y;
        return br_u64(k[i].at + IC_IMAGE, &p->img) && p->img && k[i].w == BR_POP && k[i].h == BR_POP && p->x >= 0 && p->x + BR_POP <= 1280 && p->y >= 70 && p->y + BR_POP <= 800;
    }
    return 0;
}
/* PLAYLIST's left side. 0: it cannot be read */
static int banks(ea view, br_bank *o)
{
    uint64_t p[PB_SIZE / 8], vt[6];
    uint32_t st[6];
    uint16_t fl[4], bf[6];
    static const uint16_t B[6] = { PB_LIST, 0xc8, 0xe8, 0xf0, 0xf8, PB_BIN }, X[4] = { 0xd0, 0x108, 0x110, 0x118 };
    br_vec v[22];
    int n = 0;
    if (!br_rd(view + PV_BANKS + PB_FIRST, p, sizeof p)) return 0;
    for (int i = 0; i < 6; i++) {
        const ea b = p[(B[i] - PB_FIRST) / 8];
        if (b < 0x10000 || (b & 7)) return 0;
        v[n++] = (br_vec){ b, &vt[i], 8 }, v[n++] = (br_vec){ b + TG_STATE, &st[i], 4 }, v[n++] = (br_vec){ b + 0xc0, &bf[i], 2 };
    }
    for (int i = 0; i < 4; i++) { const ea x = p[(X[i] - PB_FIRST) / 8]; if (x < 0x10000 || (x & 7)) return 0; v[n++] = (br_vec){ x + 0xc0, &fl[i], 2 }; }
    if (!all(v, n)) return 0;
    for (int i = 0; i < 6; i++) if (vt[i] != VT_TOGGLES || st[i] > 2) return 0;
    o->on = bf[0] >> 1 & 1, o->list = st[0] == 1, o->bin = st[5] != 0 || bf[5] & COMP_OFF;
    for (int i = 0; i < 4; i++) o->b[i] = !st[1 + i] ? 0 : bf[1 + i] & COMP_OFF ? 2 : 1, o->x |= (uint8_t)((fl[i] >> 1 & 1) << i);
    return 1;
}
/* the letters' size. 0: it cannot be read */
static int letters(ea view, int *font)
{
    uint64_t sa = 0, bt = 0, b = 0;
    uint32_t st = 0;
    if (!br_u64(view + VIEW_STATUS, &sa) || !br_u64(sa + SA_BUTTONS, &bt) || !br_u64(bt + SB_FONT, &b) || !br_is(b, VT_TIMAGES) || !br_u32(b + TI_STATE, &st) || st > 2) return 0;
    *font = st == 1 ? 0 : st == 0 ? 1 : 2;
    return 1;
}
/* what stands on the decks' strips in place of a track; for the eye only: what cannot be read is not there */
static void cautions(ea view, char out[2][64])
{
    comp v, f[8], d[8], w[24], t;
    if (!comp_get(view, &v)) return;
    static __thread comp k[256];
    const int n = kids_get(&v, k);
    for (int i = 0; i < n; i++) {
        if (k[i].vt != VT_STRIPS || k[i].n > 8 || kids_get(&k[i], f) != k[i].n) continue;
        for (int j = 0; j < k[i].n; j++) {
            if (!f[j].vis || f[j].vt != VT_STRIP2 || f[j].n > 8 || kids_get(&f[j], d) != f[j].n) continue;
            for (int q = 0; q < f[j].n; q++) {
                if (!d[q].vis || d[q].vt != VT_STRIP || d[q].n > 24 || kids_get(&d[q], w) != d[q].n) continue;
                for (int r = 0; r < d[q].n; r++) {
                    char s[32];
                    if (!w[r].vis || w[r].vt != VT_CAUTION || w[r].n != 1 || kids_get(&w[r], &t) != 1 || t.vt != VT_LABEL || !t.vis || !br_str(t.at + LB_TEXT, s, sizeof s) || !strcmp(s,"Not Loaded") || !strcmp(s,"Not Loaded.") || !strcmp(s,"NOW LOADING...")) continue;
                    snprintf(out[d[q].x >= 600], 64, "%s", s);
                }
            }
        }
    }
}
/* the children of c, all of them fine: good; else why. depth, 2 at most: how many of the view's own bare holders may still be opened */
static int kids_ok(ea view, const comp *c, int x0, int y0, int bottom, const ea *own, int nown, int depth, popup *pop, char *why)
{
    static __thread comp room[3][256];
    comp *k = room[depth];
    int rc = BR_GOOD;
    const int n = kids_get(c, k);
    if (n < 0) snprintf(why, 96, "a component's children cannot be read"), rc = BR_NOTYET;
    for (int i = 0; i < n && rc == BR_GOOD; i++) {
        const comp *q = &k[i];
        /* Check before clipping to the list. The header alone can say
         * that rows are remapped in paint. clear_view runs on every quick look. */
        if (q->vis && q->vt == MV_STRIP) {
            if (q->par!=view || q->n!=1 || x0+q->x || y0+q->y || q->w!=1280 || q->h!=70)
                STOP("unexpected header caution layout");
            if (mb_header(q->at)==MB_MOVE_HEADER) STOP("held playlist row");
            continue; /* header only, independently watched even on quick looks */
        }
        if (!shows(q, x0, y0, bottom)) continue;
        if (q->at == view + VIEW_KIDS0 || q->at == view + VIEW_KIDS1) {
            if (!depth) snprintf(why, 96, "the view holds itself"), rc = BR_NOTYET;
            else rc = kids_ok(view, q, x0 + q->x, y0 + q->y, bottom, own, nown, depth - 1, pop, why);
            continue;
        }
        if (q->at >= view && q->at < view + VIEW_SIZE) continue; /* a part of the view itself */
        int known = q->vt == VT_WAITCOMP || q->vt == VT_TRACKINFO /* INFO: ours has all of it (chosen()) */ || (q->vt == VT_STRIPS && y0 + q->y >= 690);
        for (int j = 0; j < nown; j++) known |= q->at == own[j];
        if (known) continue;
        ea *const win = q->vt == VT_COVERLOAD ? &pop->load : q->vt == VT_SORTCOMP ? &pop->sort : q->vt == VT_BMENU ? &pop->menu : q->vt == VT_OKCANCEL ? &pop->ask : NULL;
        if (win && !*win) { *win = q->at; continue; } /* the small windows: windows() reads them */
        if (q->vt == VT_JUMPCOMP) { if (jump_get(q, x0, y0, pop)) continue; }
        else if (q->vt == MV_BOX) { const int r = box_get(q->at, pop); if (r > 0) continue; if (r < 0) { snprintf(why, 96, "a message that cannot be read yet"), rc = BR_STOCK; break; } }
        else if (TRUST) continue;
        snprintf(why, 96, "something lies over the list: vt %llx at %d,%d %dx%d", (unsigned long long)q->vt, x0 + q->x, y0 + q->y, q->w, q->h), rc = BR_STOCK;
    }
    return rc;
}
static int clear_view(ea view, int filter, popup *pop, char *why)
{
    comp v;
    static __thread comp k[256];
    ea own[10];
    int n = 0;
    memset(pop, 0, sizeof *pop);
    if (!comp_get(view, &v)) NO("the view's component cannot be read");
    if (!v.vis) NO("the view is not shown");
    const int bottom = filter || v.vt == VT_SEARCHVIEW ? 800 : 700; /* all the way through the space bar */
    if (filter) {
        static const uint16_t P[8] = { FV_PROPERTY, 0x170, 0x250, 0x258, 0x260, 0x268, 0x270, 0x278 };
        uint64_t part[(0x280 - FV_PROPERTY) / 8];
        comp a, b;
        if (!br_rd(view + FV_PROPERTY, part, sizeof part)) NO("the filter's parts cannot be read");
        for (int i = 0; i < 8; i++) own[n++] = part[(P[i] - FV_PROPERTY) / 8];
        if (!comp_get(own[0], &a) || !comp_get(part[(FV_MYTAG - FV_PROPERTY) / 8], &b)) NO("the filter's pages cannot be read");
        if (b.vis == a.vis) NO("the filter's pages change");
        if (b.vis) {
            /* The visible page itself must be MY TAG (1b314a0..a8,
             * 1c96800). A known hidden property page cannot vouch for it. */
            if (b.vt && b.vt != VT_MYTAG) STOP("unknown filter page");
            if (a.vt != VT_PROPERTY || b.vt != VT_MYTAG) NO("the filter's MY TAG components change");
            own[n++] = pop->mytag = b.at;
        } else {
            /* The observer (1cb6320/340) can run before the adapter
             * commits +140 (1f97db8). This is optional decoration. */
            ea follow, button;
            comp w, t;
            uint32_t image;
            if (a.vt != VT_PROPERTY) STOP("unknown property page");
            pop->master_image = 2; /* neither of the two known images */
            if (br_u64(a.at + FP_FOLLOW, &follow) && comp_get(follow, &w) &&
                w.vt == VT_FOLLOW && w.vis && w.par == a.at && w.x == 23 && w.y == 163 && w.w == 145 && w.h == 60 &&
                br_u64(follow + FF_BUTTON, &button) && comp_get(button, &t) &&
                t.vt == VT_TOGGLES && t.vis && t.par == follow && !t.x && !t.y && t.w == 145 && t.h == 60 &&
                br_u32(button + TG_STATE, &image) && image <= 1) {
                pop->master_off = v.off || a.off || w.off || t.off;
                pop->master_image = (int)image;
            }
        }
        /* its children are not the lists' holders: what is not its own part lies over it */
        const int m = kids_get(&v, k);
        if (m < 0) NO("the filter's children cannot be read");
        for (int i = 0; i < m; i++) {
            int known = 0;
            if (k[i].at == a.par) pop->master_off |= k[i].off;
            for (int j = 0; j < n; j++) known |= k[i].at == own[j];
            if (!known && k[i].vt == MV_BOX && shows(&k[i], v.x, v.y, 800)) { const int r = box_get(k[i].at, pop); if (r < 0) STOP("a message that cannot be read yet"); known = r > 0; }
            if (!known && !TRUST && shows(&k[i], v.x, v.y, 800)) STOP("something lies over the filter: vt %llx at %d,%d %dx%d", (unsigned long long)k[i].vt, k[i].x, k[i].y, k[i].w, k[i].h);
        }
    } else {
        uint64_t sa = 0, bt = 0;
        comp b;
        if (!br_u64(view + VIEW_STATUS, &sa) || !br_u64(sa + SA_BUTTONS, &bt) || !comp_get(bt, &b)) NO("the header's buttons cannot be read");
        if (b.w <= 0) NO("the header's buttons are not there yet");
        if (b.w != 228 && b.w != 346) STOP("COLUMN EDIT (the header's buttons are %d wide)", b.w);
        own[n++] = sa;
        TRY(kids_ok(view, &v, v.x, v.y, bottom, own, n, 2, pop, why));
    }
    /* and what the view lies in: whatever is above it there */
    ea at = view, par = v.par;
    for (int up = 0; up < 6; up++) {
        if (!par) return BR_GOOD;
        comp p;
        if (!comp_get(par, &p) || !p.n) NO("the view's parent cannot be read");
        if (filter && !pop->mytag) pop->master_off |= p.off;
        const int m = kids_get(&p, k);
        if (m < 0) NO("a component cannot be read");
        int over = 0;
        for (int i = 0; i < m; i++) {
            if (k[i].at == at) { over = 1; continue; }
            if (!over || TRUST || !shows(&k[i], 0, 0, bottom)) continue;
            /* another view of the same stage, on its way out: EP147 says which is the one on the screen (br_view) */
            if (k[i].vt == VT_BROWSEVIEW || k[i].vt == VT_PLAYLISTVIEW || k[i].vt == VT_TAGLISTVIEW || k[i].vt == VT_FILTERVIEW || k[i].vt == VT_SEARCHVIEW || k[i].vt == VT_WAVEVIEW) NO("two views at once");
            STOP("something lies over the view: vt %llx at %d,%d %dx%d", (unsigned long long)k[i].vt, k[i].x, k[i].y, k[i].w, k[i].h);
        }
        if (!over) NO("the view is not in its parent");
        at = par, par = p.par;
    }
    return BR_GOOD;
}

/* ---- the small windows over the list (browse_map.h) ---- */
static const uint8_t DECK_AT[4] = { 2, 0, 1, 3 }; /* the stock window's order: 3 1 2 4 */
/* n of the stock program's image buttons: their component's flags, which picture shows, their names. 0: they cannot be read, or are something else */
static int buttons(const uint64_t *b, int n, uint16_t *fl, uint32_t *img, const char *const *want)
{
    uint64_t vt[5], np[5];
    char name[5][24];
    br_vec v[20];
    str t[5];
    for (int i = 0; i < n; i++) {
        if (b[i] < 0x10000 || (b[i] & 7)) return 0;
        v[4 * i] = (br_vec){ b[i], &vt[i], 8 }, v[4 * i + 1] = (br_vec){ b[i] + 0xc0, &fl[i], 2 }, v[4 * i + 2] = (br_vec){ b[i] + TI_STATE, &img[i], 4 }, v[4 * i + 3] = (br_vec){ b[i] + 8, &np[i], 8 };
    }
    if (!all(v, 4 * n)) return 0;
    for (int i = 0; i < n; i++) { if (vt[i] != VT_TIMAGES || img[i] > 8) return 0; t[i] = (str){ np[i], name[i], sizeof name[i], 0 }; }
    strings(t, n);
    for (int i = 0; i < n; i++) if (!t[i].ok || strcmp(name[i], want[i])) return 0;
    return 1;
}
/* is there a track on each deck, does it play, and LOAD LOCK: by the decks' own objects */
/* Only for the last look immediately after this thread's checked br_read. */
static __thread ea play_at[4];
int br_playing(int d)
{
    uint8_t p;
    return d >= 0 && d < 4 && play_at[d] && br_rd(play_at[d], &p, 1) && p <= 1 ? p : -1;
}
/* EP147 2.00: WaveformView is registered even when hidden. The same
 * shared_ptrs as decks_now. PlayerInfoState +1000 = DeviceSetting
 * (21377b8..21377e8), +c8 overview (1d8023c), +cc detail (1cfbe9c).
 * Verify both owning blocks, deck index and stable values. Never follow
 * a pointer supplied by an analysis file or run this in the draw loop. */
static unsigned wave_kind(uint32_t setting, int overview)
{
    if (setting == 2) return overview ? NT_RGB : NT_BLUE; /* 1d802a0 vs 1cfba90 */
    return setting == 3 ? NT_RGB : setting == 1 ? NT_BLUE : NT_BANDS;
}
unsigned br_wave_modes(void)
{
    ea view = wave_view(), mgr, decks[8], pairs[4][2], again[4][2];
    uint32_t deck[4], mode[4][2], check[4][2];
    uint64_t vt[4], type[4];
    br_vec v[16];
    if (!view || !br_u64(view + WV_DECKS, &mgr) || mgr < 0x10000 || mgr >= (1ull << 48) || (mgr & 7) ||
        !br_rd(mgr, decks, sizeof decks)) return 0;
    for (int i = 0; i < 4; i++) {
        ea a = decks[2*i];
        if (a < 0x10000 || a >= (1ull << 48) || (a & 7) || decks[2*i+1] != a-16) return 0;
        v[3*i] = (br_vec){ a-16, &vt[i], 8 };
        v[3*i+1] = (br_vec){ a, &deck[i], 4 };
        v[3*i+2] = (br_vec){ a+0x1000, pairs[i], 16 };
    }
    if (!all(v, 12)) return 0;
    for (int i = 0; i < 4; i++) {
        ea a = pairs[i][0];
        if (vt[i] != 0x31a3270 || deck[i] != (unsigned)i || a < 0x10000 || a >= (1ull << 48) || (a & 7) || pairs[i][1] != a-16) return 0;
        v[2*i] = (br_vec){ a-16, &type[i], 8 };
        v[2*i+1] = (br_vec){ a+0xc8, mode[i], 8 };
        v[8+2*i] = (br_vec){ a+0xc8, check[i], 8 };
        v[9+2*i] = (br_vec){ decks[2*i]+0x1000, again[i], 16 };
    }
    if (!all(v, 16)) return 0;
    unsigned modes = 0;
    for (int i = 0; i < 4; i++) {
        if (type[i] != 0x31a10b8 || memcmp(mode[i], check[i], 8) || memcmp(pairs[i], again[i], 16)) continue;
        modes |= (wave_kind(mode[i][1], 0) | wave_kind(mode[i][0], 1) << 2) << (4*i);
    }
    return modes;
}
static int decks_now(br_win *o)
{
    static const int OF[5] = { 0, 4, 2, 3, 1 }; /* 0x2108788 */
    ea wave = wave_view();
    if (!wave) return 0;
    uint64_t mgr = 0, d[8], s[4][3];
    br_vec v[20];
    if (!br_u64(wave + WV_DECKS, &mgr) || !mgr || !br_rd(mgr, d, sizeof d)) return 0;
    for (int i = 0; i < 4; i++) {
        if (d[2 * i] < 0x10000 || (d[2 * i] & 7)) return 0;
        v[3 * i] = (br_vec){ d[2 * i] + DK_UTILITY, &s[i][0], 8 }, v[3 * i + 1] = (br_vec){ d[2 * i] + DK_LOAD, &s[i][1], 8 }, v[3 * i + 2] = (br_vec){ d[2 * i] + DK_PLAY, &s[i][2], 8 };
    }
    if (!all(v, 12)) return 0;
    uint32_t lock[4], a[4], b[4];
    uint8_t play[4];
    for (int i = 0; i < 4; i++) {
        for (int k = 0; k < 3; k++) if (s[i][k] < 0x10000 || (s[i][k] & 7)) return 0;
        v[4 * i] = (br_vec){ s[i][0] + 0x19c, &lock[i], 4 }, v[4 * i + 1] = (br_vec){ s[i][1] + 0xe8, &a[i], 4 }, v[4 * i + 2] = (br_vec){ s[i][1] + 0x448, &b[i], 4 }, v[4 * i + 3] = (br_vec){ s[i][2] + 0xa9, &play[i], 1 };
    }
    if (!all(v, 16)) return 0;
    for (int i = 0; i < 4; i++) {
        const int load = a[i] <= 4 ? OF[a[i]] : (int)b[i];
        if (lock[i] > 1 || play[i] > 1 || load < 0 || load > 8) return 0;
        play_at[i] = s[i][2] + 0xa9;
        o->lock |= (uint8_t)(lock[i] << i), o->play |= (uint8_t)(play[i] << i), o->have |= (uint8_t)((load == 1) << i), o->comes |= (uint8_t)((load > 1) << i);
    }
    return 1;
}
static uint8_t stem_label(const ea faces[3], unsigned width);
/* Stock B1, B2, X. menu_popup.c mp_bs appends a fourth child, including
 * on type 8 where both stock items are hidden. Playlist Editing borrows
 * these buttons too, so require the names, images and entire hit map.
 * 1 recognized, 0 foreign, otherwise the reason we cannot use it. */
static int menu_buttons(const popup *p, br_win *o)
{
    static const char *const names[] = { "menuItem1Button", "menuItem2Button", "closeButton", BW_STEM_NAME };
    static const int kind[] = { BM_NAMES, BM_NAMES, BM_TRACK, BM_TAGS };
    uint8_t menu[BM_BUTTONS+24], model[25], b[4][0x200];
    ea kids[4], at[4];
    comp c;
    if (p->menu_model < 0x10000 || (p->menu_model & 7)) return 0;
    if (!all((br_vec[]){{p->menu,menu,sizeof menu},{p->menu_model,model,sizeof model}},2)) return BR_MENU_MISS;
    const int only=model[24]==8;
    if (Q(model)!=VT_MENU || model[8]>1 ||
        !comp_of(p->menu,menu,&c) || c.vt!=VT_BMENU || !c.vis || (menu[193]&16) ||
        c.x || c.y!=576 || c.w!=1280 || c.h!=125 || (c.n!=3 && c.n!=4) ||
        c.kids<0x10000 || (c.kids&7)) return 0;
    /* The inverse of dm[8] && !pop.menu below. The model has
     * closed but JUCE hasn't hidden its component yet. */
    if (model[24]>=4 && !only && (model[8] || model[24]!=255)) return 0;
    if (!model[8]) return BR_MENU_CLOSE;
    if (only && c.n!=4) return BR_MENU_BUILD; /* before mp_bs appends */
    int moving=0;
    const int n=c.n, label=only ? BM_TRACK : kind[model[24]];
    br_vec v[4] = { {c.kids,kids,8u*n} };
    memcpy(at,menu+BM_BUTTONS,24);
    for (int i=0;i<3;i++) {
        if (at[i]<0x10000 || (at[i]&7)) return 0;
        v[i+1]=(br_vec){at[i],b[i],TI_STATE+4};
    }
    if (!all(v,4)) return BR_MENU_MISS;
    int extra=0;
    for (int i=0;i<n;i++) {
        for (int j=0;j<i;j++) if (kids[i]==kids[j]) return 0;
        if (kids[i]!=at[0] && kids[i]!=at[1] && kids[i]!=at[2]) {
            if (n!=4 || extra++ || kids[i]<0x10000 || (kids[i]&7)) return 0;
            at[3]=kids[i];
        }
    }
    if (n==4) {
        if (!extra || Q(menu+0x38)) return 0;
        if (!br_rd(at[3],b[3],sizeof b[3])) return BR_MENU_MISS;
        if (!comp_of(at[3],b[3],&c) || c.vt!=VT_TIMAGES || c.par!=p->menu ||
            Q(b[3]+0x38) || Q(b[3]+8)!=Q(b[3]+0x1d8) || Q(b[3]+8)<0x10000) return 0;
        /* mp_make_btn adds the new child before mp_bounds_w gives it
         * a rectangle. Check its name with the other three below. */
        if ((c.vis || !c.off) && !c.x && !c.y && !c.w && !c.h &&
            U(b[3]+0x1f8)==2 && !U(b[3]+TI_STATE)) moving=1;
        else if (!c.vis) {
            const unsigned count=U(b[3]+0x1f8);
            if (!c.off || count<2 || count>3 || U(b[3]+TI_STATE)) return 0;
            if (only) return BR_MENU_BUILD;
        } else {
            /* A moved button may keep its own rectangle, but never let
             * that opening overlap a neighbouring action or leave MENU. */
            o->stems=only ? BW_STEMS_ONLY : BW_STEMS_ROW;
            const int next=only ? BW_XX : bw_menu_x(o,1);
            if (c.w<=0 || c.h<=0 || c.x<190 || c.x+c.w>next-3 ||
                c.y<BW_SY-576 || c.y+c.h>125) return 0;
            o->stem_at=at[3];
            o->x=c.x, o->y=576+c.y, o->w=c.w, o->h=c.h;
            if (c.off) o->off|=4;
        }
    }
    char name[4][24];
    str t[4];
    for (int i=0;i<n;i++) {
        for (int j=0;j<i;j++) if (at[i]==at[j]) return 0;
        if (i<3) {
            const int close=i==2, off=!!(b[i][193]&16);
            const int x=close ? 1234 : o->stems ? (i?517:835) : (i?676:358);
            if (!comp_of(at[i],b[i],&c) || c.vt!=VT_TIMAGES || c.par!=p->menu ||
                Q(b[i]+8)<0x10000 || Q(b[i]+0x38)) return 0;
            if (only && !close) {
                if (c.vis || !off || U(b[i]+TI_STATE)) return 0;
            } else if (!c.vis || c.y!=(close?2:36) || c.w!=(close?40:246) ||
                       c.h!=(close?40:80) || U(b[i]+TI_STATE)!=(unsigned)(close?0:label) ||
                       (close && off)) return 0;
            else if (c.x!=x) {
                /* mp_place_stems toggles the fourth child, then moves
                 * B1 and B2 separately. Only accept the other known
                 * position as evidence of a move, never a new hit map. */
                if (close || n!=4 || c.x!=(o->stems ? (i?676:358) : (i?517:835))) return 0;
                moving=1;
            }
            o->off |= (uint8_t)(off<<i);
        }
        t[i]=(str){Q(b[i]+8),name[i],sizeof name[i],0};
    }
    strings(t,n);
    for (int i=0;i<n;i++) if (t[i].ok && strcmp(name[i],names[i])) return 0;
    for (int i=0;i<n;i++) if (!t[i].ok) return BR_MENU_MISS;
    if (moving) return BR_MENU_BUILD;
    if (o->stems) {
        const unsigned index=U(b[3]+TI_STATE), count=U(b[3]+0x1f8);
        const ea array=Q(b[3]+0x1e8);
        ea faces[3];
        if (count>=2 && count<=3 && index<count && mt_ptr(array) &&
            br_rd(array+24*index,faces,sizeof faces)) {
            o->stem_face=faces[0];
            if (index==(unsigned)only && o->w==(only?210:246) && o->h==80)
                o->stem_label=stem_label(faces,o->w);
        }
    }
    o->kind=BW_MENU, o->at=p->menu, o->menu=(uint8_t)label;
    return 1;
}
static int read_windows(const popup *p, br_win *o, char *why, int *fault)
{
    *fault = 0;
    memset(o, 0, sizeof *o), o->cur = o->sel = -1;
    if (!p->load && !p->sort && !p->menu && !p->ask) return BR_GOOD;
    if ((p->load != 0) + (p->sort != 0) + (p->menu || p->ask) > 1) STOP("two small windows at once");
    uint16_t fl[5];
    uint32_t img[5];
    if (p->load) {
        static const char *const N[5] = { "loadDeck3Button", "loadDeck1Button", "loadDeck2Button", "loadDeck4Button", "closeButton" };
        uint64_t w = 0, b[9];
        uint16_t air[4];
        br_vec v[4];
        if (!br_u64(p->load + CL_MENU, &w) || !br_is(w, VT_LOADW) || !br_rd(w + LM_BUTTONS, b, sizeof b)) NO("Select Deck To Load cannot be read");
        if (!buttons(b, 5, fl, img, N)) NO("Select Deck To Load has other buttons");
        for (int i = 0; i < 4; i++) { if (b[5 + i] < 0x10000 || (b[5 + i] & 7)) NO("its ON AIR marks cannot be read"); v[i] = (br_vec){ b[5 + i] + 0xc0, &air[i], 2 }; }
        if (!all(v, 4) || !decks_now(o)) NO("the decks cannot be read");
        for (int i = 0; i < 5; i++) if (img[i] == 1) o->cur = i < 4 ? (int8_t)DECK_AT[i] : 4;
        for (int i = 0; i < 4; i++) o->off |= (uint8_t)((fl[i] & COMP_OFF ? 1 : 0) << DECK_AT[i]), o->air |= (uint8_t)((air[i] >> 1 & 1) << DECK_AT[i]);
        o->kind = BW_LOAD, o->at = p->load;
    } else if (p->sort) {
        const ea q = p->sort - SO_OBJ;
        int32_t r[4], n = 0, rows = 0, h = 0, top = 0, np = 0, pick[2] = { -1, 0 };
        uint64_t lb = 0, names = 0, vp = 0, pk = 0, s[BR_SORTS];
        const br_vec v[4] = { { q + SO_RECT, r, 16 }, { q + SO_LIST, &lb, 8 }, { q + SO_NAMES, &names, 8 }, { q + SO_NAMES + 16, &n, 4 } };
        if (!all(v, 4) || lb < 0x10000 || (lb & 7)) NO("the second column's menu cannot be read");
        const br_vec u[5] = { { lb + LB_ROWS, &rows, 4 }, { lb + 0xfc, &h, 4 }, { lb + 0xe0, &vp, 8 }, { lb + LB_PICKED, &pk, 8 }, { lb + LB_PICKED + 16, &np, 4 } };
        if (!all(u, 5) || vp < 0x10000 || (vp & 7) || !br_rd(vp + 0x124, &top, 4)) NO("the second column's list cannot be read");
        if (n < 1 || n > BR_SORTS || h != 52 || r[2] < 200 || r[2] > 600 || r[3] < 52 || r[3] > 560 || r[0] < 100 || r[0] + r[2] > 1276 || r[1] < 120 || r[1] + r[3] > 690) STOP("the second column's menu: %d of %d px, %dx%d at %d,%d", n, h, r[2], r[3], r[0], r[1]);
        if (rows != n || top < 0 || top > n * 52 || names < 0x10000 || (names & 7) || !br_rd(names, s, 8u * (unsigned)n)) NO("the second column's names cannot be read");
        if (np > 0 && !br_rd(pk, pick, 8)) NO("the second column's choice cannot be read");
        str t[BR_SORTS];
        for (int i = 0; i < n; i++) t[i] = (str){ s[i], o->item[i], sizeof o->item[i], 0 };
        strings(t, n);
        for (int i = 0; i < n; i++) if (!t[i].ok || !o->item[i][0]) NO("a name of the second column cannot be read");
        o->kind = BW_SORT, o->at = p->sort, o->n = n, o->top = top, o->sel = np > 0 && pick[0] >= 0 && pick[0] < n ? pick[0] : -1;
        o->x = (short)r[0], o->y = (short)r[1], o->w = (short)r[2], o->h = (short)r[3];
    } else {
        if (p->menu) {
            const int pair = menu_buttons(p,o);
            if (pair!=1) {
                /* No partial menu can authorize a press. Only an isolated
                 * transition may keep the already displayed picture. */
                if (!p->ask && !p->box && !p->on) *fault=pair;
                if (pair==BR_MENU_MISS) STOP("the menu cannot be read");
                if (pair==BR_MENU_CLOSE) STOP("menu closing");
                if (pair==BR_MENU_BUILD) STOP("menu buttons changing");
                STOP("unrecognised menu buttons");
            }
        }
        if (p->ask) { /* the words are one of these (0x1d2ea98), in every language; anything else is the stock screen's */
            static const struct { const char *head, *text; uint8_t ask, history; } Q_[6] = { { "PLAYLIST", "DELETE", BQ_DELETE, 0 }, { "PLAYLIST", "ALL DELETE", BQ_ALL, 0 }, { "HISTORY", "DELETE", BQ_DELETE, 1 }, { "HISTORY", "ALL DELETE", BQ_ALL, 1 },
                { "TAGLIST", "REMOVE ALL TRACKS", BQ_REMOVE, 0 }, { "TAGLIST", "CREATE PLAYLIST", BQ_CREATE, 0 } };
            comp c;
            static __thread comp k[256];
            char w[2][64] = { "", "" };
            int n = 0, at = -1;
            if (!comp_get(p->ask, &c) || kids_get(&c, k) != c.n) STOP("the question cannot be read");
            for (int i = 0; i < c.n; i++) {
                if (!k[i].vis || k[i].vt != VT_LABEL) continue;
                char s[64];
                if (!br_str(k[i].at + LB_TEXT, s, sizeof s)) STOP("the question's words cannot be read");
                if (!s[0]) continue;
                if (n++ > 1) STOP("a question of many words");
                snprintf(w[k[i].y > 280], sizeof w[0], "%s", s); /* the head stands at 199, the words at 319 */
            }
            for (int i = 0; i < 6; i++) if (!strcmp(w[0], Q_[i].head) && !strcmp(w[1], Q_[i].text)) at = i;
            if (at < 0) STOP("a question that is not known");
            o->kind = BW_ASK, o->at = p->ask, o->ask = Q_[at].ask, o->history = Q_[at].history, o->off = 0;
        }
    }
    return BR_GOOD;
}
static int windows(const popup *p, br_win *o, char *why)
{
    int fault;
    int rc=read_windows(p, o, why, &fault);
    return fault ? BR_NOTYET : rc;
}

/* ---- SEARCH's keyboard: the stock one key by key, each at the place and with the name that ours goes by (brkeys.h) ---- */
static int keyboard(ea view, br_keys *o, char *why)
{
    comp c, k[8], g, q[40], *b[BK_KEYS];
    int page = -1, shown = 0, n = 0;
    memset(o, 0, sizeof *o), memset(b, 0, sizeof b);
    if (!comp_get(view + SV_KEYBOARD, &c) || c.vt != VT_KEYBOARD) NO("the keyboard cannot be read");
    if (!c.vis) return BR_GOOD;
    if (c.x || c.y != BK_Y || c.w != 1280 || c.h != BK_H) STOP("the keyboard is %dx%d at %d,%d", c.w, c.h, c.x, c.y);
    if (c.n != 6) STOP("a keyboard of %d parts", c.n);
    if (kids_get(&c, k) != 6) NO("the keyboard cannot be read");
    for (int i = 0; i < 6; i++) {
        const int is = k[i].vt == VT_KEYSABC ? BK_ABC : k[i].vt == VT_KEYS123 ? BK_123 : k[i].vt == VT_KEYSCAPS || k[i].vt == VT_KEYSMORE ? BK_PAGES : -1;
        if (is < 0 ? k[i].vt != VT_TIMAGES : 0) STOP("a part of the keyboard is not known: vt %llx", (unsigned long long)k[i].vt);
        if (is >= 0 && k[i].vis) page = is, g = k[i], shown++;
    }
    if (shown != 1) NO("the keyboard's page changes");
    if (page == BK_PAGES) STOP("a page of keys that is not known");
    if (g.n < 1 || g.n > 32 || g.x || g.y) STOP("a page of %d keys at %d,%d", g.n, g.x, g.y);
    if ((n = kids_get(&g, q)) != g.n) NO("the keys cannot be read");
    for (int i = 0; i < 6; i++) if (k[i].vt == VT_TIMAGES) q[n++] = k[i];
    for (int i = 0; i < n; i++) {
        if (!q[i].vis) continue;
        int j = 0;
        for (; j < BK_KEYS; j++) { const bk_key t = bk_get(page, j); if (q[i].x == t.x && q[i].y + BK_Y == t.y && q[i].w == t.w && q[i].h == t.h) break; }
        if (j == BK_KEYS || b[j] || q[i].vt != VT_TIMAGES) STOP("a key that is not known: %dx%d at %d,%d", q[i].w, q[i].h, q[i].x, q[i].y + BK_Y);
        b[j] = &q[i];
    }
    uint32_t st[BK_KEYS];
    uint16_t fl[BK_KEYS];
    uint64_t np[BK_KEYS];
    char name[BK_KEYS][16];
    br_vec v[3 * BK_KEYS];
    str t[BK_KEYS];
    int off = 0;
    for (int i = 0; i < BK_KEYS; i++) {
        if (!b[i]) NO("missing key %d", i);
        v[3 * i] = (br_vec){ b[i]->at + TI_STATE, &st[i], 4 }, v[3 * i + 1] = (br_vec){ b[i]->at + 0xc0, &fl[i], 2 }, v[3 * i + 2] = (br_vec){ b[i]->at + 8, &np[i], 8 };
    }
    if (!all(v, 3 * BK_KEYS)) NO("the keys cannot be read");
    for (int i = 0; i < BK_KEYS; i++) t[i] = (str){ np[i], name[i], sizeof name[i], 0 };
    strings(t, BK_KEYS);
    for (int i = 0; i < BK_KEYS; i++) {
        if (!t[i].ok) NO("a key's name cannot be read");
        if (strcmp(name[i], bk_get(page, i).name)) STOP("unexpected key %d", i);
        if (st[i] > 2) NO("a key's state makes no sense");
        off += (fl[i] & COMP_OFF) != 0;
        if (st[i] == 1) o->down |= 1u << i;
    }
    if (off && off != BK_KEYS) NO("the keyboard is being switched");
    o->up = 1, o->page = (uint8_t)page, o->off = off != 0;
    return BR_GOOD;
}
int br_keys_now(const br_sig *s, br_keys *o, char *why) { return keyboard(s->w[0], o, why); }

/* ---- a list box's place ---- */
static int box_top(ea widget, int row_h, int *top, char *why) /* row_h 0: that of the lists, 52 or 44 */
{
    uint64_t lb = 0, vp = 0;
    uint32_t h = 0;
    int32_t y = 0;
    if (!br_u64(widget + 0x48, &lb) || !lb || (lb & 7)) NO("a list's place cannot be read");
    const br_vec v[2] = { { lb + 0xe0, &vp, 8 }, { lb + 0xfc, &h, 4 } };
    if (!all(v, 2) || !vp || (vp & 7) || !br_rd(vp + 0x124, &y, 4)) NO("a list's place cannot be read");
    if (row_h ? h != (uint32_t)row_h : h != BR_ROWH && h != 44) NO("rows %u px high", h);
    if (y < 0 || y > 1 << 26) NO("a list scrolled to %d", y);
    *top = y;
    return BR_GOOD;
}
static int box_h(ea widget) /* its rows' height, once box_top() has found it good */
{
    uint64_t lb = 0;
    uint32_t h = 0;
    return br_u64(widget + 0x48, &lb) && lb && br_u32(lb + 0xfc, &h) && h == 44 ? 44 : BR_ROWH;
}
/* do the lists of the view say themselves that they are empty: a bit for each of the four */
static unsigned empties(ea view)
{
    static const uint16_t AT[4] = { VIEW_TLW0, VIEW_TLW1, VIEW_HLW0, VIEW_HLW1 };
    uint8_t e[4] = { 0 };
    br_vec v[4];
    for (int i = 0; i < 4; i++) v[i] = (br_vec){ view + AT[i] + LW_EMPTY, &e[i], 1 };
    return all(v, 4) ? (e[0] == 1) | (e[1] == 1) << 1 | (e[2] == 1) << 2 | (e[3] == 1) << 3 : 0u;
}
/* the same for the five of a view at once: how far each is scrolled, -1 not known */
static void tops(ea view, int n, int32_t *top)
{
    static const uint16_t AT[5] = { VIEW_TLW0, VIEW_TLW1, VIEW_HLW0, VIEW_HLW1, VIEW_CLW };
    uint64_t lb[5], vp[5];
    uint32_t h[5];
    int32_t y[5];
    uint8_t ok[10];
    int of[5], m = 0;
    br_vec v[10];
    for (int i = 0; i < n; i++) v[i] = (br_vec){ view + AT[i] + 0x48, &lb[i], 8 }, top[i] = -1;
    each(v, n, ok);
    for (int i = 0; i < n; i++) if (ok[i] && lb[i] >= 0x10000 && !(lb[i] & 7)) of[m++] = i;
    n = m, m = 0;
    for (int i = 0; i < n; i++) v[2 * i] = (br_vec){ lb[of[i]] + 0xe0, &vp[i], 8 }, v[2 * i + 1] = (br_vec){ lb[of[i]] + 0xfc, &h[i], 4 };
    each(v, 2 * n, ok);
    for (int i = 0; i < n; i++) if (ok[2 * i] && ok[2 * i + 1] && vp[i] >= 0x10000 && !(vp[i] & 7) && (of[i] < 4 ? h[i] == BR_ROWH || h[i] == 44 : h[i] == 70)) v[m] = (br_vec){ vp[i] + 0x124, &y[m], 4 }, of[m++] = of[i];
    each(v, m, ok);
    for (int i = 0; i < m; i++) if (ok[i]) top[of[i]] = y[i];
}
/* A column's own name, and the field it shows by another (the core's labels, browse_fields.h). -1: a name that is not known, or a column that is not ours to read */
static int field_of(const br_col *c)
{
    static const char *const OWN[] = { "", "Preview", "", "#", "", "Track", "", "BPM", "Key" };
    static const char *const LABEL[LF_N] = { "", "Artist", "Album", "Genre", "Comments", "Time", "Remixer", "Label", "Original Artist", "Bitrate", "Color", "Date Added" };
    if (c->id < BC_PREVIEW || c->id > BC_KEY || !strcmp(c->name, "OFF")) return -1;
    if (br_fslot(c->id) < 0 || !strcmp(c->name, OWN[c->id]) || (c->id == BC_ART && !strcmp(c->name, "Color"))) return LF_NONE;
    if (!strcmp(c->name, "Rating")) return BF_RATING;
    if (!strcmp(c->name, "DJ Play Count")) return BF_COUNT;
    for (int f = 1; f < LF_N; f++) if (!strcmp(c->name, LABEL[f])) return f;
    return -1;
}
/* a table header's visible columns */
static int columns(ea hdr, ea vt, br_col *c, int cap, int *n)
{
    uint64_t hvt = 0, arr = 0, p[16], sp[16];
    uint32_t m = 0, f[16][3];
    *n = 0;
    if (hdr < 0x10000 || (hdr & 7)) return 0;
    const br_vec hv[3] = { { hdr, &hvt, 8 }, { hdr + 0xd8, &arr, 8 }, { hdr + 0xe8, &m, 4 } };
    if (!all(hv, 3) || hvt != vt || !m || m > 16 || !br_rd(arr, p, 8u * m)) return 0;
    br_vec v[16];
    for (uint32_t i = 0; i < m; i++) {
        if (!p[i]) return 0;
        v[i] = (br_vec){ p[i] + 8, f[i], 12 };
    }
    if (!all(v, (int)m)) return 0;
    int vis[16], nv = 0;
    for (uint32_t i = 0; i < m; i++) {
        if (!(f[i][1] & 1)) continue;
        if (*n == cap || f[i][2] > 1280) return 0;
        c[*n].id = (int)f[i][0], c[*n].w = (int)f[i][2];
        v[nv] = (br_vec){ p[i], &sp[nv], 8 }, vis[nv++] = (*n)++;
    }
    if (nv) {
        if (!all(v, nv)) return 0;
        str st[16];
        for (int i = 0; i < nv; i++) st[i] = (str){ sp[i], c[vis[i]].name, sizeof c[0].name, 0 };
        strings(st, nv);
        for (int i = 0; i < nv; i++) if (!st[i].ok) return 0;
    }
    return *n > 0;
}
#define RING 64 /* the most places of EP147's ring of rows; it has 25 */
static int list_get(ea l0, br_list *o, char *why, int service, br_lines *lines)
{
    uint8_t l[LIST_SIZE], raw[RING][LINE_SIZE];
    if (!br_rd(l0, l, sizeof l) || Q(l) != VT_LIST) NO("a list cannot be read");
    o->tracks = U(l + L_ISTRACKS) == 1, o->kind = I(l + L_KIND), o->total = I(l + L_TOTAL), o->sel = I(l + L_SEL), o->first = I(l + L_FIRST);
    o->sort = l[L_SORTCOL], o->desc = l[L_SORTDESC] == 1, o->filter = l[L_FILTER] == 1;
    if (U(l + L_ISTRACKS) > 1 || o->total < 0 || o->total > 1000000 || o->sel < -1 || o->sel >= (o->total ? o->total : 1) || o->sort > 5 || l[L_SORTDESC] > 1 || l[L_FILTER] > 1) NO("a list's numbers make no sense");
    const uint64_t n = Q(l + L_LINES + 32), b = Q(l + L_LINES), e = Q(l + L_LINES + 8), f = Q(l + L_LINES + 16);
    if (!o->total || !n || o->first < 0) { o->first = 0; return BR_GOOD; }
    if (n > BR_ROWS || b < 0x10000 || (b & 7) || e <= b || (e - b) % LINE_SIZE || (e - b) / LINE_SIZE > RING || (e - b) / LINE_SIZE < n || f < b || f >= e || (f - b) % LINE_SIZE || (int64_t)o->first + (int64_t)n > o->total) NO("a list's rows make no sense");
    const uint64_t slots = (e - b) / LINE_SIZE, s0 = (f - b) / LINE_SIZE;
    o->n = (int)n;
    /* Stop before the optional progress bytes. A fault there must not
     * cost us the list. Keep the original single USB read as it was. */
    if (service) {
        br_vec v[BR_ROWS];
        for (int i = 0; i < o->n; i++) {
            const uint64_t slot = (s0 + (uint64_t)i) % slots;
            v[i] = (br_vec){ b + slot * LINE_SIZE, raw[slot], R_DLON };
        }
        if (!all(v, o->n)) NO("the rows cannot be read");
    } else if (!br_rd(b, raw, (size_t)(e - b))) NO("the rows cannot be read");
    str t[BR_ROWS * 5];
    int nt = 0;
    for (int i = 0; i < o->n; i++) {
        const uint64_t slot = (s0 + (uint64_t)i) % slots;
        const uint8_t *r = raw[slot];
        br_row *q = &o->row[i];
        if (Q(r) != VT_LINE) NO("a row is no row");
        q->held = 1, q->deck = -1;
        q->loaded = r[R_LOADED] == 1, q->played = r[R_PLAYED] == 1, q->match = r[R_KEYMATCH] == 1;
        const uint32_t ic = U(r + R_ICON), dot = U(r + R_COLOR);
        q->icon = ic < 256 ? (uint8_t)ic : 0, q->dot = dot >= 0x18 && dot <= 0x1f ? (uint8_t)(dot - 0x17) : 0;
        if (!o->tracks && (ic == 1 || ic == 2)) { /* folder / open folder */
            if (r[R_BLOCKED] > 1) NO("unknown folder state");
            q->blocked = r[R_BLOCKED];
        }
        q->wave = Q(r + R_WAVE), q->art = Q(r + R_ART);
        if (lines && service && o->tracks) {
            lines->row[i].line = b + slot * LINE_SIZE;
            lines->row[i].title = Q(r + R_TITLE);
        }
        t[nt++] = (str){ Q(r + R_TITLE), q->title, sizeof q->title, 0 }, t[nt++] = (str){ Q(r + R_SUB), q->sub, sizeof q->sub, 0 };
        if (o->tracks) t[nt++] = (str){ Q(r + R_NUM), q->num, sizeof q->num, 0 }, t[nt++] = (str){ Q(r + R_BPM), q->bpm, sizeof q->bpm, 0 }, t[nt++] = (str){ Q(r + R_KEY), q->key, sizeof q->key, 0 };
    }
    strings(t, nt);
    /* a string that is not there is an empty one; the title has to be */
    for (int i = 0; i < nt; i += o->tracks ? 5 : 2) {
        if (t[i].ok < 0) NO("unrepresentable title");
        if (!t[i].ok) NO("a row's title cannot be read");
    }
    return BR_GOOD;
}
/* the ids behind a list's rows, from the page the list was made of */
static void ids(ea m, int pane, br_list *o)
{
    uint64_t pg = 0, v[2];
    uint32_t h[2];
    static __thread uint8_t r[64 * PAGE_REC];
    if (!br_u64(m + M_PAGE0 + 8u * (unsigned)pane, &pg) || !pg || (pg & 7) || !br_rd(pg, h, sizeof h) || !br_rd(pg + 8, v, sizeof v) || v[1] <= v[0] || (v[0] & 7) || (v[1] - v[0]) % PAGE_REC) return;
    uint64_t n = (v[1] - v[0]) / PAGE_REC;
    if (n > 64) n = 64;
    if ((int)h[0] != o->total || !br_rd(v[0], r, (size_t)n * PAGE_REC)) return;
    for (int i = 0; i < o->n; i++) {
        const int64_t k = (int64_t)o->first + i - (int64_t)h[1];
        if (k >= 0 && (uint64_t)k < n) {
            o->row[i].id = U(r + k * PAGE_REC + 0xc);
#if BR_STEM_MARKS
            o->row[i].rec_kind = r[k * PAGE_REC + 8];
#endif
        }
    }
}
static int decks(ea m, uint64_t media, uint32_t id[4])
{
    int k = 0;
    for (ea nd = br_map_first(m + M_DECKS); nd && k < 16; nd = br_map_next(m + M_DECKS, nd), k++) {
        uint32_t key[2];
        uint64_t d = 0;
        uint8_t o[0x34];
        if (!br_rd(nd + 0x20, key, sizeof key) || !br_u64(nd + 0x30, &d)) return 0;
        if (key[0] != 1 || key[1] > 3 || !d) continue;
        if (!br_rd(d, o, sizeof o)) return 0;
        if (U(o + 4) && MEDIA(Q(o + 0x28)) == MEDIA(media)) id[key[1]] = U(o + 0x30);
    }
    return 1;
}

/* INFO: the chosen track, by its record. One of another track, or one that is just thrown away: none (the row's own words are there meanwhile) */
static void chosen(ea m, br_model *o)
{
    br_info *f = &o->info;
    const br_list *l = &o->l[0];
    const int k = l->sel - l->first;
    f->on = 1, f->stars = -1;
    f->id = l->sel >= 0 && k >= 0 && k < l->n ? l->row[k].id : 0;
    uint64_t rec = 0, a, e;
    uint8_t r[REC_SIZE], v[64 * 16];
    if (l->sel < 0 || !br_u64(m + M_REC, &rec) || rec < 0x10000 || (rec & 7) || !br_rd(rec, r, sizeof r) || !U(r + REC_ID) || MEDIA(Q(r + REC_TID)) != o->media) return;
    /* The DJ has scrolled away from the chosen row: the record alone says which track it is, as for the stock panel. It is never the one before: with a step, another order, another list
     * EP147 takes it away first, and the new one comes 60 to 190 ms later (emulator, 2026-12-27) */
    if (l->n && (k < 0 || k >= l->n)) f->id = U(r + REC_ID);
    if (!f->id || U(r + REC_ID) != f->id) return;
    a = Q(r + REC_FIELDS), e = Q(r + REC_FIELDS + 8);
    if (a < 0x10000 || (a & 7) || e <= a || (e - a) % 16 || e - a > sizeof v || !br_rd(a, v, (size_t)(e - a))) return;
    str t[8];
    int nt = 0;
    f->have = 1, f->art = U(r + REC_ARTID), f->cover = Q(r + REC_COVER);
    for (uint64_t i = 0; i < (e - a) / 16; i++) {
        const uint8_t *q = v + 16 * i, w = q[0];
        const uint32_t n = U(q + 4);
        char *to = NULL;
        uint32_t cap = 0;
#define TEXT(x) to = f->x, cap = sizeof f->x
        switch (w) {
        case RF_TITLE: TEXT(title); break;
        case RF_ARTIST: TEXT(artist); break;
        case RF_ALBUM: TEXT(album); break;
        case RF_KEY: TEXT(key); break;
        case RF_GENRE: TEXT(genre); break;
        case RF_COMMENT: TEXT(comment); break;
        case RF_ADDED: TEXT(added); break;
        case RF_STARS: f->stars = n <= 5 && r[REC_TID + 6] != 2 ? (int8_t)n : -1; break; /* the stock panel shows none for type 2 either (0x20b3d34) */
        case RF_LEN: f->len_s = n < 360000 ? (int)n : 0; break;
        case RF_BPM: f->bpm = n; break;
        case RF_RATE: f->rate = n; break;
        case RF_YEAR: f->year = n < 10000 ? (int)n : 0; break;
        default: if (w > RF_COLOR && w <= RF_COLOR + 8) { f->color = (uint8_t)(w - RF_COLOR); TEXT(color_name); }
        }
#undef TEXT
        if (!to) continue;
        int j = 0;
        while (j < nt && t[j].out != to) j++; /* the same twice: the last one */
        if (j < 8) t[j] = (str){ Q(q + 8), to, cap, 0 }, nt += j == nt;
    }
    strings(t, nt);
    for (int j=0; j<nt; j++) if (t[j].out == f->title && t[j].ok <= 0) f->title[0] = 0, f->have = 0;
}
int br_screen_of(const br_sig *s)
{
    static const char *const N[] = { "WaveformView", "BrowseView", "PlaylistView", "TagListView", "TrackFilterEditView", "SearchView" };
    char name[17] = "";
    memcpy(name, &s->w[1], 16); /* as much of it as the signature holds */
    if (!name[0]) return BS_NONE;
#if BR_SHORT
    if (!strcmp(name,"ShortcutView")) return BS_SHORT;
#endif
#if BR_SOURCE
    if (!strcmp(name,"SourceSelectView")) return BS_SOURCE;
#endif
    for (int i = 0; i < 6; i++) if (!strncmp(name, N[i], 16)) return BS_WAVE + i;
    return BS_OTHER;
}
enum { SIG_MEDIA = 14 };
uint64_t br_media_of(const br_sig *s) { return MEDIA(s->w[SIG_MEDIA]); }
enum { SIG_CUE = 5, SIG_TOP = 8, SIG_END = 13 }; /* br_sig: the track under the finger, its id, the place in it; five lists' scroll */
/* The filter has no list generation in w[3]. Keep its four native
 * viewport positions there, separate from the page and choices. Our
 * grid scrolls independently while a worker brings a row into reach. */
_Static_assert(BR_MT_GROUPS==4 && BR_MT_ITEMS*MT_ROWH < 32768, "MY TAG scroll signature");
static uint64_t tag_signature(const br_mytag *tags)
{
    uint64_t h=mt_hash(tags->catalog,tags,offsetof(br_mytag,group));
    for (int j=0;j<BR_MT_GROUPS;j++) {
        const br_mt_group *g=tags->group+j;
        h=mt_hash(h,g,offsetof(br_mt_group,top));
        h=mt_hash(h,&g->on,offsetof(br_mt_group,dragging)-offsetof(br_mt_group,on));
        for (int k=0;k<g->n;k++) h=(h^g->item[k].chosen)*1099511628211ull;
    }
    return h;
}
static int quick(br_sig *s)
{
    char name[32];
    ea view = 0;
    memset(s, 0, sizeof *s);
    if (!br_view(name, sizeof name, &view)) return 0;
    s->w[0] = view;
    memcpy(&s->w[1], name, 16);
    const int filter = !strcmp(name, "TrackFilterEditView");
    if (!filter) batch_end(0);
    if (!filter && strcmp(name, "BrowseView") && strcmp(name, "PlaylistView") && strcmp(name, "TagListView") && strcmp(name, "SearchView")) return 1; /* the name is enough */
    const ea b = br_dispdata(), m = br_registered(MAP_BROWSER);
    uint64_t p[12], cue[3]; /* BDD_STATUS .. BDD_GEN */
    if (!b || !m || !br_rd(b + BDD_STATUS, p, sizeof p)) return 0;
    if (!filter) s->w[3] = p[(BDD_GEN - BDD_STATUS) / 8]; /* the filter shows nothing of the lists, which are made anew with each of its changes */
    uint8_t load = 0, menu = 0, info = 0, wait = 0, tab = 0;
    uint16_t letter = 0;
    uint32_t jump = 0;
    const br_vec v[9] = { { m + M_PREV_TID, cue, sizeof cue }, { m + M_TAB, &tab, 1 }, { p[(BDD_LOADMENU - BDD_STATUS) / 8] + 8, &load, 1 }, { p[(BDD_MENU - BDD_STATUS) / 8] + 8, &menu, 1 },
        { p[0] + 8, &info, 1 }, { p[0] + ST_LOADING, &wait, 1 }, { p[0] + ST_JUMP, &jump, 4 }, { p[0] + ST_LETTER, &letter, 2 }, { m + M_MEDIA, &s->w[SIG_MEDIA], 8 } };
    if (!all(v, 9)) return 0;
    s->w[4] = (uint64_t)load << 16 | (uint64_t)menu << 8 | info;
    char why[96];
    popup pop;
    if (!filter) {
        s->w[4] |= (uint64_t)wait << 24 | (uint64_t)tab << 32 | (uint64_t)letter << 40 | (uint64_t)jump << 56;
        s->w[SIG_CUE] = cue[0], s->w[6] = cue[1] & 0xffffffff, s->w[7] = cue[2] & 0xffffffff;
        int32_t top[5] = { -1, -1, -1, -1, -1 };
        tops(view, name[0] == 'B' ? 5 : 4, top);
        for (int i = 0; i < 5; i++) s->w[SIG_TOP + i] = (uint64_t)(int64_t)top[i];
        br_bank k = { 0 };
        int font = 0;
        if (name[0] == 'P' && banks(view, &k)) for (int i = 0; i < 4; i++) s->w[15] |= (uint64_t)(k.b[i] + 1u) << (2 * i);
        s->w[15] |= (uint64_t)(k.on | k.list << 1 | k.bin << 2) << 8 | (uint64_t)k.x << 12 | (uint64_t)empties(view) << 16;
        if (letters(view, &font)) s->w[15] |= (uint64_t)(font + 1) << 20;
        if (name[0] == 'S') { br_keys kb; char w[96]; const int rc = keyboard(view, &kb, w); s->w[17] = (uint64_t)(rc + 2) | (uint64_t)kb.up << 4; } /* which keys are pressed, and the page: br_keys_now() */
        /* the columns' widths move without a new generation while COLUMN EDIT is on, and a list's font too: both are caught above */
    } else {
        uint8_t q[FS_SIZE];
        ea f = br_registered(MAP_FILTER);
        if (f && br_rd(f - 0x10 + FS_AT, q, sizeof q)) memcpy(&s->w[8], q, 24), s->w[11] = q[FS_COLOR_ON];
    }
    s->w[13] = (uint64_t)(clear_view(view, filter, &pop, why) + 1) | (uint64_t)pop.on << 8 | (uint64_t)pop.y << 16 | (uint64_t)pop.sum << 32;
    if (filter && !pop.mytag) s->w[13] |= (uint64_t)(pop.master_off | pop.master_image << 1) << 9;
    if (pop.mytag && (s->w[13] & 0xff) == BR_GOOD + 1) {
        /* These changes don't need a new BDD_GEN. A signature only triggers
         * a fresh br_read, it never authorises a picture by itself. */
        static __thread br_mytag tags;
        memset(&tags, 0, sizeof tags);
        s->w[18] = (uint64_t)(mt_read(view, pop.mytag, &tags, why) + 2);
        if (s->w[18] == BR_GOOD + 2) {
            for (int j = 0; j < BR_MT_GROUPS; j++) {
                const br_mt_group *g = tags.group + j;
                s->w[3] |= (uint64_t)(g->top*2+g->dragging) << (16*j);
            }
            uint32_t loaded[4] = { 0 };
            if (decks(m, s->w[SIG_MEDIA], loaded)) memcpy(s->w + 5, loaded, sizeof loaded);
            s->w[19] = tag_signature(&tags);
        }
    }
    if (pop.load || pop.sort || pop.menu || pop.ask) { /* a small window: all that is in it */
        pop.menu_model=p[(BDD_MENU - BDD_STATUS) / 8];
        static __thread br_win w;
        int fault;
        const uint64_t rc = (uint64_t)(read_windows(&pop, &w, why, &fault) + 2);
        if (pop.menu && rc!=BR_GOOD+2 && (!fault || (s->w[13]&255)!=BR_GOOD+1))
            fault=BR_FOREIGN_MENU;
        uint64_t h = 14695981039346656037ull ^ rc;
        for (size_t i = 0; i < sizeof w / 8; i++) { uint64_t v; memcpy(&v, (const char *)&w + 8 * i, 8), h = (h ^ v) * 0x9e3779b97f4a7c15ull, h ^= h >> 32; }
        s->w[16] = (h & ~31ull) | 1 | fault;
    }
    return 1;
}

int br_quick(br_sig *s)
{
    if (!batch_start(&batch.quick)) { memset(s, 0, sizeof *s); return 0; }
    const int ok = quick(s);
    batch_end(ok && s->w[18] == BR_GOOD + 2);
    return ok;
}

/* is it all there? On the deck a list comes in steps, 20 to 250 ms apart: none, or the one before; its count; its rows; its place (brgate.h waits, not for long) */
static int lacks(const br_list *l, int rowh)
{
    const int at = l->top / rowh, page = BR_ROWSH / rowh;
    int text = 0;
    if (!l->total) return BH_EMPTY;
    for (int i = 0; i < l->n; i++) text |= l->first + i >= at && l->first + i < at + page && l->row[i].title[0];
    return !text ? BH_BARE : l->sel >= 0 && (l->sel < at || l->sel > at + page) ? BH_MOVES : BH_NONE;
}
static int look(br_model *o, char *why, unsigned key_page, br_lines *lines)
{
    char name[32];
    ea view = 0;
    popup pop;
    memset(o, 0, sizeof *o);
    if (lines) memset(lines, 0, sizeof *lines);
    if (!br_view(name, sizeof name, &view)) NO("the view on the screen is not known");
    uint64_t vt = 0;
    if (!br_u64(view, &vt)) NO("the view type cannot be read");
    int is_filter = 0, bv = 0;
    if (!strcmp(name, "BrowseView") && vt == VT_BROWSEVIEW) bv = 1;
    else if (!strcmp(name, "PlaylistView") && vt == VT_PLAYLISTVIEW) bv = 2;
    else if (!strcmp(name, "TagListView") && vt == VT_TAGLISTVIEW) bv = 3;
    else if (!strcmp(name, "SearchView") && vt == VT_SEARCHVIEW) bv = 4;
    else if (!strcmp(name, "TrackFilterEditView") && vt == VT_FILTERVIEW) is_filter = 1;
    else if (!strcmp(name, "SourceSelectView")) STOP("SourceSelectView is not ours");
    else STOP("unrecognised view");
    if (!is_filter) batch_end(0);
    if (key_page && bv != 4) return BR_STOCK;
    const ea b = br_dispdata(), m = br_registered(MAP_BROWSER);
    uint64_t chk = 0, chk_vt = 0, chk_b = 0, bp[(BDD_GEN - BDD_STATUS) / 8 + 1] = { 0 }; /* the data's words from BDD_STATUS on */
    uint8_t dl[0x10] = { 0 }, dm[0x10] = { 0 }, ds[ST_LETTER + 2] = { 0 }, d[0x60], ok[5];
    if (!b || !m) NO("the list's data is not there");
#define AT(o) bp[((o) - BDD_STATUS) / 8]
#define THERE(p) ((p) >= 0x10000 && !((p) & 7))
    const br_vec v0[2] = { { G_CHECKER, &chk, 8 }, { b + BDD_STATUS, bp, sizeof bp } };
    each(v0, 2, ok);
    const int words = ok[1];
    if (!ok[0] || !THERE(chk)) NO("the two ways to the list do not agree");
    const br_vec v1[5] = { { chk, &chk_vt, 8 }, { chk + 0x48, &chk_b, 8 }, { AT(BDD_LOADMENU), dl, sizeof dl }, { AT(BDD_MENU), dm, sizeof dm }, { AT(BDD_STATUS), ds, sizeof ds } };
    each(v1, 5, ok);
    if (!ok[0] || chk_vt != VT_CHECKER || !ok[1] || chk_b != b) NO("the two ways to the list do not agree");
    if (!words || !ok[2] || !THERE(AT(BDD_LOADMENU)) || Q(dl) != VT_LOADMENU) NO("no load menu");
    if (!ok[3] || !THERE(AT(BDD_MENU)) || Q(dm) != VT_MENU) NO("no menu");
    if (!ok[4] || !THERE(AT(BDD_STATUS)) || Q(ds) != VT_STATUS) NO("no status");
    const uint32_t mark = U(ds + ST_JUMP) << 16 | (uint32_t)(ds[ST_LETTER] | ds[ST_LETTER + 1] << 8);
    TRY(clear_view(view, is_filter, &pop, why));
    if (key_page && (dl[8] || dm[8] || pop.load || pop.menu || pop.sort || pop.ask || pop.box || pop.on)) return BR_STOCK;
    /* its word and its window come one after the other */
    if (!is_filter && (dl[8] != 0) != (pop.load != 0)) NO("Select Deck To Load comes or goes");
    if (!is_filter && dm[8] && !pop.menu) NO("the menu of a track comes");
    pop.menu_model=AT(BDD_MENU);
    TRY(windows(&pop, &o->win, why));
    o->box = pop.box, o->box_sum = pop.sum;
    if (bv == 4) { /* that our keyboard can stand for the stock one; it goes before a small window comes */
        TRY(keyboard(view, &o->keys, why));
        o->keys.down = 0; /* lighting is sampled independently */
        if (o->keys.up && o->win.kind) NO("a small window comes, the keyboard goes");
        if (key_page) {
            ea current;
            if (!o->keys.up || o->keys.off || key_page != 1u + o->keys.page) return BR_STOCK;
            return br_view(name, sizeof name, &current) && current == view && !strcmp(name, "SearchView") ? BR_GOOD : BR_STOCK;
        }
        o->search = 1;
    }
    cautions(view, o->caution);
    if (is_filter) {
        uint8_t q[FS_SIZE];
        ea f = br_registered(MAP_FILTER);
        if (!f || !br_is(f - 0x10, VT_FILTER) || !br_rd(f - 0x10 + FS_AT, q, sizeof q)) NO("the filter's settings cannot be read");
        o->f.master = q[FS_MASTER], o->f.bpm = (uint16_t)(q[FS_BPM] | q[FS_BPM + 1] << 8), o->f.range = q[FS_RANGE], o->f.bpm_on = q[FS_BPM_ON], o->f.key = q[FS_KEY], o->f.key_on = q[FS_KEY_ON], o->f.rating = q[FS_RATING], o->f.rating_on = q[FS_RATING_ON], o->f.color_on = q[FS_COLOR_ON];
        const uint64_t col = Q(q + FS_COLORS);
        if (q[FS_MASTER] > 1 || q[FS_BPM_ON] > 1 || q[FS_KEY_ON] > 1 || q[FS_RATING_ON] > 1 || q[FS_COLOR_ON] > 1 || o->f.bpm > 999 || o->f.range > 100 || o->f.key > 24 || o->f.rating > 5 || col > 0xff) NO("the filter's settings make no sense");
        o->f.master_fallback = !pop.mytag && pop.master_image != o->f.master;
        o->f.master_off = !pop.mytag && !o->f.master_fallback && pop.master_off;
        o->f.color = (uint16_t)col;
        if (pop.mytag) {
            TRY(mt_read(view, pop.mytag, &o->f.mytag, why));
            uint64_t media;
            if (!br_u64(m + M_MEDIA, &media)) NO("MY TAG medium changes");
            o->media = MEDIA(media);
            if (!decks(m, media, o->deck_id)) NO("MY TAG decks change");
            o->f.page = 1;
        }
        /* which names the keys have */
        comp c, k[16], w[8];
        uint64_t page = 0;
        if (br_u64(view + FV_PROPERTY, &page) && comp_get(page, &c) && c.n <= 16 && kids_get(&c, k) == c.n)
            for (int i = 0; i < c.n; i++) if (k[i].vt == VT_KEYWIDGET && k[i].n <= 8 && kids_get(&k[i], w) == k[i].n) for (int j = 0; j < k[i].n; j++) if (w[j].vt == VT_KEYCLASSIC && w[j].vis) o->f.classic = 1;
        /* Include the display-data recheck in both MY TAG walks so it
         * travels with each page instead of five extra calls. */
        if (pop.mytag && br_dispdata() != b) NO("the filter's display data changed");
        o->view = BV_FILTER;
        return BR_GOOD;
    }
    if (pop.on) o->pop.on = 1, o->pop.x = pop.x, o->pop.y = pop.y, o->pop.img = pop.img, o->pop.mark = mark;
    letters(view, &o->font);
    if (bv == 2 && !banks(view, &o->bank)) NO("the banks cannot be read");
    const unsigned none = empties(view);
    /* the lists */
    const uint64_t arr = AT(BDD_LISTS);
    const uint32_t n = (uint32_t)AT(BDD_NLISTS);
    o->gen = AT(BDD_GEN); /* taken before the lists: br_read() looks at it again after both looks */
    if (!n || n > 8 || !arr) NO("no lists");
    o->l[1].sel = -1;
    uint64_t media = 0, tid = 0;
    uint32_t cid = 0;
    uint8_t tab = 0, got[5];
    float pos = 0;
    const br_vec vm[5] = { { m + M_MEDIA, &media, 8 }, { m + M_TAB, &tab, 1 }, { m + M_PREV_TID, &tid, 8 }, { m + M_PREV_TID + 8, &cid, 4 }, { m + M_PREV_TID + 16, &pos, 4 } };
    each(vm, 5, got);
    const int service = got[0] && cd_service((media >> 32) & 31);
    if (lines && service) lines->gen_at = b + BDD_GEN;
    TRY(list_get(arr, &o->l[0], why, service, lines));
    if (n > 1) TRY(list_get(arr + LIST_SIZE, &o->l[1], why, service, o->l[0].tracks ? NULL : lines));
#if BR_SOURCE
    if (bv==1 && !MEDIA(media) && !o->l[0].total && !pop.on && !o->win.kind && !o->box) {
        char title[BP_NAME];
        uint8_t busy;
        if (!got[0] || !got[1] || !br_u8(m+M_BUSY,&busy) || !br_str(arr+L_TITLE,title,sizeof title))
            NO("no source identification");
        if (!ds[8] && !ds[ST_LOADING] && br_source_prompt(media,tab,busy,0,title)) {
            o->view=BV_BEFORE;
            return BR_GOOD;
        }
    }
#endif
    o->media = MEDIA(media), o->tag = bv == 3;
    o->medium_rgb = br_medium_rgb(m, media);
    ids(m, 0, &o->l[0]), ids(m, 1, &o->l[1]);
    if (!decks(m, media, o->deck_id)) NO("the decks cannot be read");
    for (int k = 0; k < 2; k++)
        for (int i = 0; i < o->l[k].n; i++)
            for (int j = 3; j >= 0; j--) if (o->l[k].tracks && o->l[k].row[i].loaded && o->l[k].row[i].id && o->l[k].row[i].id == o->deck_id[j]) o->l[k].row[i].deck = (int8_t)j;
    if (tid && got[3] && got[4] && pos >= 0 && pos <= 1 && MEDIA(tid) == MEDIA(media)) o->cue_on = 1, o->cue_id = cid, o->cue_pos = pos;
    else o->cue_id = 0;
    /* the left menu */
    ea p = AT(BDD_POS);
    if (!THERE(p) || !br_rd(p, d, 0x20) || Q(d) != VT_POSITION) NO("no position");
    o->entered = U(d + 0x18) != 0;
    o->menu_n = bv >= 3 ? -1 : 0, o->menu_sel = -1;
    if (bv == 1) {
        p = AT(BDD_ROOT);
        if (!THERE(p) || !br_rd(p, d, 0x40) || Q(d) != VT_ROOT) NO("no left menu");
        const uint32_t mn = U(d + 0x38);
        if (!mn || mn > 32 || !br_rd(Q(d + 0x28), o->menu, mn * 2)) NO("the left menu cannot be read");
        o->menu_n = (int)mn, o->menu_sel = I(d + 8);
        if (o->menu_sel < -1 || o->menu_sel >= (int)mn) NO("the left menu's choice makes no sense");
        if (!br_is(view + VIEW_CLW, VT_CLW)) NO("no left menu's list");
        TRY(box_top(view + VIEW_CLW, 70, &o->menu_top, why));
    }
    if (o->l[0].tracks) { /* the full-width list */
        uint64_t h = 0;
        const ea w = view + VIEW_TLW0;
        if (!br_is(w, VT_TLW) || !br_u64(w + 0xd0, &h) || !columns(h, VT_TLH, o->col, 10, &o->ncol)) NO("the columns cannot be read");
        TRY(box_top(w, 0, &o->l[0].top, why));
        o->rowh = box_h(w), o->l[0].empty = none & 1;
        int sum = 0, title = 0;
        for (int i = 0; i < o->ncol; i++) {
            const br_col *c = &o->col[i];
            sum += c->w, title |= c->id == BC_TITLE;
            /* a column that shows another field (AZ-MODS) has that field's name: its source is chosen in brvals.h. An unknown name withholds the model */
            const int f = field_of(c);
            if (f < 0) NO("unrecognised column %d", c->id);
            o->field[i] = (uint8_t)f;
        }
        if (!title || sum > 1290 || sum < 600) NO("columns %d wide", sum);
        o->at[0] = SIG_TOP;
        o->x0 = bv >= 3 ? 0 : 1280 - sum;
        if (o->x0 < 0) o->x0 = 0;
        o->view = BV_LIST;
        memset(&o->l[1], 0, sizeof o->l[1]);
        if (ds[ST_INFO]) chosen(m, o);
    } else if (bv >= 3) NO(bv == 3 ? "the Tag List is not there yet" : "the results are not there yet");
    else if (!o->l[0].total) { /* nothing on the left: nothing on the right either. The headings go with it, as on the stock screen */
        memset(&o->l[1], 0, sizeof o->l[1]);
        o->rowh = box_h(view + VIEW_HLW0), o->l[0].empty = (none >> 2 | none >> 3) & 1;
        o->l[1].sel = -1, o->view = BV_PANES, o->at[0] = SIG_TOP + 2, o->at[1] = SIG_TOP + 3;
    } else { /* two panes */
        ea left = 0, right = 0;
        for (int i = 0; i < 2; i++) {
            const ea w = view + (i ? VIEW_HLW1 : VIEW_HLW0);
            comp c;
            if (!br_is(w, VT_HLW) || !comp_get(w + HLW_COMP, &c)) NO("the panes cannot be read");
            if (c.x < 600) left = w; else right = w;
        }
        if (!left || !right) NO("the panes are not side by side");
        o->at[0] = left == view + VIEW_HLW0 ? SIG_TOP + 2 : SIG_TOP + 3, o->at[1] = o->l[1].tracks ? SIG_TOP + 1 : left == view + VIEW_HLW0 ? SIG_TOP + 3 : SIG_TOP + 2;
        TRY(box_top(left, 0, &o->l[0].top, why));
        if (o->l[1].total) TRY(box_top(o->l[1].tracks ? view + VIEW_TLW1 : right, 0, &o->l[1].top, why));
        o->rowh = box_h(left), o->l[0].empty = none >> (left == view + VIEW_HLW0 ? 2 : 3) & 1, o->l[1].empty = none >> (o->l[1].tracks ? 1 : left == view + VIEW_HLW0 ? 3 : 2) & 1;
        for (int i = 0; i < 2; i++) { /* the headings: EP147's own words, else by the list's kind */
            br_col c[4];
            int nc = 0;
            memset(c, 0, sizeof c);
            const char *s = !i || !o->l[1].tracks ? (columns((i ? right : left) + HLW_HEADER, VT_HLH, c, 4, &nc) && c[0].name[0] ? c[0].name : br_kind_name(o->l[i].kind)) : "Track";
            snprintf(o->l[i].head, sizeof o->l[i].head, "%s", o->l[i].total || o->l[i].empty || (i && o->l[1].tracks) ? s : "");
        }
        o->view = BV_PANES;
        if (br_folder_file(o)) chosen(m, o);
    }
    o->hollow = tab != (bv == 1 ? 0 : bv == 2 ? 2 : bv == 3 ? 1 : 3) ? BH_BEFORE : lacks(&o->l[0], br_rowh(o));
    if (o->search && o->hollow == BH_EMPTY) { br_field fd; if (bf_read(view, &fd) && !fd.text[0]) o->hollow = BH_NONE; } /* nothing is typed: nothing is found, and nothing is on its way */
    /* a list that became shorter: the stock list moves up a moment later, to the same place */
    for (int k = 0; k < 2; k++) { const int all_ = o->l[k].total * br_rowh(o), most = all_ - BR_ROWSH; if (o->l[k].top > all_) o->l[k].top = most > 0 ? most : 0; }
    return BR_GOOD;
#undef AT
#undef THERE
}
static __thread br_model twin;
/* The same view, menu flags, overlays and key geometry as the painter.
 * Stop before reading any rows: typing itself keeps replacing them. */
int br_key_live(unsigned page)
{
    char why[96];
    return page ? look(&twin, why, page, NULL) : BR_STOCK;
}
static int page_look(br_model *o, char *why, br_lines *lines)
{
    if (!batch_start(&batch.full)) NO("MY TAG short read");
    const int rc = look(o, why, 0, lines);
    batch_end(rc == BR_GOOD && o->view == BV_FILTER && o->f.page);
    return rc;
}
int br_read(br_model *o, char *why)
{
    return br_read_live(o, why, NULL);
}
/* The two remote reads must still agree byte for byte. Only then make
 * the names used for display and library joins. br_follow reuses them. */
static void compose_names(br_model *m)
{
    for (int i = 0; i < 2; i++) title_compose(m->caution[i]);
    if (m->view != BV_LIST && m->view != BV_PANES) return;
    const int cache = BR_STEM_MARKS || bv_wanted(m);
    for (int p = 0; p <= (m->view == BV_PANES); p++) {
        br_list *l = m->l + p;
        title_compose(l->head);
        for (int i = 0; i < l->n; i++) {
            br_row *r = l->row + i;
            if (cache) r->ep_hash = bv_hash(r->title);
            title_compose(r->title);
            title_compose(r->sub);
        }
    }
    br_info *f = &m->info;
    if (f->have) {
        title_compose(f->title);
        title_compose(f->artist);
        title_compose(f->album);
        title_compose(f->genre);
        title_compose(f->comment);
        title_compose(f->color_name);
    }
    for (int i = 0; i < m->win.n; i++) title_compose(m->win.item[i]);
}
int br_read_live(br_model *o, char *why, br_lines *lines)
{
    br_lines check;
    why[0] = 0;
    for (int t = 0; t < 4; t++) {
        TRY(page_look(o, why, lines));
        const int tags = o->view == BV_FILTER && o->f.page;
        const ea b = tags ? 0 : br_dispdata();
        uint64_t gen = 0;
        TRY(page_look(&twin, why, lines ? &check : NULL));
        /* Even a changing enable bit must not veto an otherwise stable page. */
        if (o->view == BV_FILTER && !tags && twin.view == BV_FILTER && !twin.f.page &&
            (o->f.master_off != twin.f.master_off || o->f.master_fallback != twin.f.master_fallback)) {
            o->f.master_fallback = twin.f.master_fallback = 1;
            o->f.master_off = twin.f.master_off = 0;
        }
        if ((tags || (b && (o->view == BV_FILTER || (br_u64(b + BDD_GEN, &gen) && gen == o->gen)))) &&
            !memcmp(o, &twin, sizeof twin)) {
            if (lines && memcmp(lines, &check, sizeof check)) lines->gen_at = 0;
            compose_names(o);
            return BR_GOOD;
        }
    }
    NO("it changes faster than it can be read");
}
int br_follow(br_model *o, const br_sig *was, const br_sig *s)
{
    if (o->view==BV_FILTER && o->f.page) {
        br_sig copy=*was;
        copy.w[3]=s->w[3];
        if (s->w[18]!=BR_GOOD+2 || memcmp(&copy,s,sizeof copy) ||
            s->w[19]!=tag_signature(&o->f.mytag)) return 0;
        for (int j=0;j<BR_MT_GROUPS;j++) {
            const uint16_t pos=(uint16_t)(s->w[3]>>(16*j));
            o->f.mytag.group[j].top=pos>>1;
            o->f.mytag.group[j].dragging=pos&1;
        }
        return 1;
    }
    if (o->view != BV_LIST && o->view != BV_PANES) return 0;
    for (int i = 0; i < 20; i++) if ((i < SIG_CUE || i >= SIG_END) && was->w[i] != s->w[i]) return 0;
    for (int k = 0; k <= (o->view == BV_PANES); k++) {
        if (!o->l[k].total) continue;
        const int64_t top = (int64_t)s->w[o->at[k]];
        if (top < 0 || top > (int64_t)o->l[k].total * br_rowh(o)) return 0;
        o->l[k].top = (int)top;
    }
    if (o->hollow != BH_BEFORE) o->hollow = lacks(&o->l[0], br_rowh(o));
    if (o->menu_n > 0) { const int64_t top = (int64_t)s->w[SIG_TOP + 4]; if (top < 0 || top > 70 * 32) return 0; o->menu_top = (int)top; }
    float pos;
    const uint32_t b = (uint32_t)s->w[SIG_CUE + 2];
    memcpy(&pos, &b, 4);
    o->cue_on = s->w[SIG_CUE] && MEDIA(s->w[SIG_CUE]) == o->media && pos >= 0 && pos <= 1;
    o->cue_id = o->cue_on ? (uint32_t)s->w[SIG_CUE + 1] : 0, o->cue_pos = o->cue_on ? pos : 0;
    return 1;
}

/* EP147 2.00: 20af550/560 publish the preview download on BrowseLineData.
 * 1d4490c/94c copy it to TrackListWidget, 1d44508 passes it to the small
 * wave (1f6ef9c). No deck, library or inferred progress. Only sample a
 * visible row, twice in one gather, between checks of the generation.
 * A recycled slot, short read or inconsistent pair loses only its line. */
int br_downloads(br_model *m, const br_lines *lines, const br_model *last, int64_t now_ms, int64_t *next_ms)
{
    const int p = m->view == BV_PANES;
    br_list *l = &m->l[p];
    if ((!p && m->view != BV_LIST) || !l->tracks || !l->n || !cd_service((m->media >> 32) & 31)) return 0;
    const int top = br_list_top(m, p), rh = br_rowh(m), end = br_list_height(m);
    const int poll = lines && lines->gen_at && now_ms >= *next_ms;
    const br_list *old = !poll && lines && lines->gen_at && last && last->media == m->media &&
        last->view == m->view && last->tag == m->tag && last->search == m->search &&
        last->l[p].tracks && last->l[p].kind == l->kind ? &last->l[p] : NULL;
    typedef struct { uint8_t on, pad[3]; float fraction; } progress;
    _Static_assert(offsetof(progress, fraction) == R_DLPOS - R_DLON && sizeof(progress) == 8, "EP147 progress");
    _Static_assert(2 + 6 * BR_ROWS <= BR_VECS, "one gather for a page");
    struct { uint64_t vt, title; progress dl; } sample[2][BR_ROWS];
    br_vec v[2 + 6 * BR_ROWS];
    uint8_t ok[2 + 6 * BR_ROWS];
    uint64_t before, after;
    int at[BR_ROWS], n = 1, changed = 0;
    for (int i = 0; i < l->n; i++) {
        const int y = (l->first + i) * rh - top;
        at[i] = -1;
        if (!l->row[i].held || y <= -rh || y >= end || !lines || !lines->row[i].line) continue;
        at[i] = n;
        if (!poll) continue;
        const ea a = lines->row[i].line;
        for (int k = 0; k < 2; k++) {
            v[n++] = (br_vec){ a, &sample[k][i].vt, 8 };
            v[n++] = (br_vec){ a + R_TITLE, &sample[k][i].title, 8 };
            v[n++] = (br_vec){ a + R_DLON, &sample[k][i].dl, sizeof(progress) };
        }
    }
    if (n > 1) {
        *next_ms = now_ms + 250;
        v[0] = (br_vec){ lines->gen_at, &before, 8 };
        v[n++] = (br_vec){ lines->gen_at, &after, 8 };
        each(v, n, ok);
        if (!ok[0] || !ok[n-1] || before != m->gen || after != before) n = 0;
    }
    for (int i = 0; i < l->n; i++) {
        br_row *r = &l->row[i];
        const int j = at[i];
        float fraction = 0;
        int on = 0;
        if (j >= 0 && poll && n && !memchr(ok + j, 0, 6) &&
            sample[0][i].vt == VT_LINE && sample[1][i].vt == VT_LINE &&
            sample[0][i].title == lines->row[i].title && sample[1][i].title == lines->row[i].title &&
            sample[0][i].dl.on == 1 && sample[1][i].dl.on == 1) {
            fraction = sample[0][i].dl.fraction;
            on = fraction >= 0 && fraction < 1 && fraction == sample[1][i].dl.fraction;
        } else if (j >= 0 && old) {
            /* New full looks can arrive faster than the line moves. */
            const int k = l->first + i - old->first;
            if (k >= 0 && k < old->n && old->row[k].downloading && old->row[k].id == r->id &&
                !strcmp(old->row[k].title, r->title)) on = 1, fraction = old->row[k].fraction;
        }
        if (!on) fraction = 0;
        changed |= r->downloading != on || r->fraction != fraction;
        r->downloading = (uint8_t)on, r->fraction = fraction;
    }
    return changed;
}

/* ---- the pictures ---- */
static int image(uint64_t p, uint32_t q[3], uint32_t st[2], uint64_t *d) /* q: format, w, h; st: bytes a pixel, a line */
{
    uint64_t vt = 0;
    if (p < 0x10000 || (p & 7)) return 0;
    const br_vec v[4] = { { p, &vt, 8 }, { p + 0xc, q, 12 }, { p + 0x48, d, 8 }, { p + 0x50, st, 8 } };
    return all(v, 4) && vt == VT_SWPIX && *d >= 0x10000 && q[1] >= 1 && q[1] <= 2000 && q[2] >= 1 && q[2] <= 1000 &&
           (st[0] == 3 || st[0] == 4) && st[1] >= q[1] * st[0] && st[1] <= 16384;
}
/* n lines of a picture, one after the other in room of the thread's own; NULL: not there */
static const uint8_t *lines(uint64_t d, const uint32_t *y, int n, uint32_t stride, uint32_t len)
{
    static __thread uint8_t *room;
    static __thread size_t has;
    static __thread br_vec v[BR_VECS];
    const size_t need = (size_t)n * len;
    if (n > BR_VECS) return NULL;
    if (need > has) { uint8_t *r = realloc(room, need); if (!r) return NULL; room = r, has = need; }
    for (int i = 0; i < n; i++) v[i] = (br_vec){ d + (uint64_t)y[i] * stride, room + (size_t)i * len, len };
    return all(v, n) ? room : NULL;
}
/* mp_swap_set replaces MAKE with CANCEL at the SAME index. Match four
 * opaque scanlines across both lines of text and the stripes in all
 * three ML_STEMS / ML_STEMSX faces (tests/menu79.py). A partial swap,
 * a track count or unrecognised art leaves the native opening. */
static uint8_t stem_label(const ea faces[3], unsigned width)
{
    static const uint32_t rows[] = {28,35,42,49};
    static const uint64_t known[2][2] = {
        {0xa4d567fb620fe75dull,0x7056b162df50bc79ull}, /* 246 */
        {0xff42badac46095f7ull,0x508949cea7484611ull}  /* 210 */
    };
    uint64_t h=14695981039346656037ull;
    for (int i=0;i<3;i++) {
        uint32_t q[3], st[2];
        ea d;
        if (!mt_ptr(faces[i]) || !image(faces[i],q,st,&d) || q[0]!=2 ||
            q[1]!=width || q[2]!=80 || st[0]!=4 || d>=(1ull<<48)) return BW_STEM_NATIVE;
        const uint8_t *p=lines(d+4*(width/2-90),rows,4,st[1],180*4);
        if (!p) return BW_STEM_NATIVE;
        h=mt_hash(h,p,4*180*4);
    }
    const uint64_t *pair=known[width==210];
    return h==pair[0] ? BW_STEM_MAKE : h==pair[1] ? BW_STEM_CANCEL : BW_STEM_NATIVE;
}
int br_wave_read(uint64_t at, uint8_t h[BR_WAVE][3], nt_raster *color)
{
    uint32_t q[3], st[2], ys[BR_VECS];
    uint64_t d;
    int n = 0;
    memset(h, 0, BR_WAVE * 3);
    if (!image(at, q, st, &d)) return 0;
    const int step = q[2] <= 64 ? 1 : q[2] <= 2 * BR_VECS ? 2 : (int)q[2] / BR_VECS + 1; /* every other line: half a pixel of ours */
    static __thread uint8_t top[2000][3];
    unsigned bands = 0, other = 0;
    memset(top, 0, sizeof top);
    for (int y = (int)q[2] - 1; y >= 0 && n < BR_VECS; y -= step) ys[n++] = (uint32_t)y; /* from the bottom: blue, orange, white, as the stock screen draws them */
    const uint8_t *line = lines(d, ys, n, st[1], q[1] * st[0]);
    if (!line) return 0;
    for (int i = 0; i < n; i++) {
        const uint8_t up = (uint8_t)((q[2] - ys[i]) * 255 / q[2]), *c = line + (size_t)i * q[1] * st[0]; /* B, G, R */
        for (uint32_t x = 0; x < q[1]; x++, c += st[0]) {
            if (st[0] == 4 && c[3] < 128) continue;
            /* The selected medium can differ from *both* playing decks.
             * Detect 3-Band by its three solid inks in browse-mem-12. */
            if (color && (c[0] | c[1] | c[2]) >= 40) {
                unsigned rgb = (unsigned)c[2] << 16 | (unsigned)c[1] << 8 | c[0];
                if (rgb == 0x0055e1 || rgb == 0xffa600 || rgb == 0xffffff) bands++;
                else other++;
            }
            const int k = c[2] > 150 && c[0] > 150 ? 2 : c[2] > 120 && c[0] < 120 ? 1 : c[0] > 90 ? 0 : -1;
            if (k >= 0) top[x][k] = up;
        }
    }
    if (color && other > bands) {
        /* Reuse the lines just read. The bitmap is already shaded, so
         * retain each sampled RGB triplet, including gaps and dim tips. */
        const float dx = 1.f / ((float)BR_WAVE / (float)q[1]);
        for (int y = 0; y < NT_ROW_H; y++) {
            const uint8_t *row = line + (size_t)(y*n/NT_ROW_H) * q[1] * st[0];
            for (int x = 0; x < BR_WAVE; x++) {
                const uint8_t *p = row + (uint32_t)((float)x*dx) * st[0];
                uint8_t *dst = color->px[y][x];
                if (st[0] == 4 && p[3] < 128) dst[0] = dst[1] = dst[2] = 0;
                else dst[0] = p[2], dst[1] = p[1], dst[2] = p[0];
            }
        }
        return 2;
    }
    for (int i = 0; i < BR_WAVE; i++) { /* the middle of the columns that fall on one of ours, each band over the one before: as the stock screen shrinks it */
        const uint32_t a = (uint32_t)i * q[1] / BR_WAVE, e = (uint32_t)(i + 1) * q[1] / BR_WAVE, b = e > a ? e : a + 1;
        uint32_t s[3] = { 0, 0, 0 };
        for (uint32_t x = a; x < b; x++) {
            const uint8_t lo = top[x][0], mi = top[x][1] > lo ? top[x][1] : lo, hi = top[x][2] > mi ? top[x][2] : mi;
            s[0] += lo, s[1] += mi, s[2] += hi;
        }
        for (int k = 0; k < 3; k++) h[i][k] = (uint8_t)(s[k] / (b - a));
    }
    return 1;
}
int br_wave(uint64_t at, uint8_t h[BR_WAVE][3]) { return br_wave_read(at, h, NULL); }
int br_art(uint64_t at, uint32_t px[BR_ART * BR_ART])
{
    uint32_t q[3], st[2], ys[2 * BR_ART];
    uint64_t d;
    if (!image(at, q, st, &d) || q[1] < BR_ART || q[2] < BR_ART) return 0;
    for (uint32_t i = 0; i < 2 * BR_ART; i++) ys[i] = (2 * i + 1) * q[2] / (4 * BR_ART);
    const uint8_t *line = lines(d, ys, 2 * BR_ART, st[1], q[1] * st[0]);
    if (!line) return 0;
    for (int y = 0; y < BR_ART; y++) {
        uint16_t s[BR_ART][3];
        memset(s, 0, sizeof s);
        for (int k = 0; k < 2; k++) {
            const uint8_t *l = line + (size_t)(2 * y + k) * q[1] * st[0];
            for (int x = 0; x < BR_ART; x++) for (int j = 0; j < 2; j++) {
                const uint8_t *c = l + (size_t)((uint32_t)(4 * x + 2 * j + 1) * q[1] / (4 * BR_ART)) * st[0];
                for (int i = 0; i < 3; i++) s[x][i] = (uint16_t)(s[x][i] + c[i]);
            }
        }
        for (int x = 0; x < BR_ART; x++) px[y * BR_ART + x] = (uint32_t)(s[x][2] / 4) << 16 | (uint32_t)(s[x][1] / 4) << 8 | (uint32_t)(s[x][0] / 4);
    }
    return 1;
}
int br_cover(uint64_t at, uint32_t px[BR_COVER * BR_COVER])
{
    uint32_t q[3], st[2], ys[BR_VECS];
    uint64_t d;
    static __thread uint32_t sum[BR_COVER][3], n[BR_COVER];
    if (!image(at, q, st, &d) || q[1] < 8 || q[2] < 8) return 0;
    const uint32_t side = q[1] < q[2] ? q[1] : q[2], x0 = (q[1] - side) / 2, y0 = (q[2] - side) / 2;
    for (int y = 0; y < BR_COVER; y++) { /* each pixel of ours: the middle of all that fall on it; of a larger picture every so many lines, of a smaller one the nearest */
        const uint32_t a = (uint32_t)y * side / BR_COVER, e = (uint32_t)(y + 1) * side / BR_COVER, rows = e > a ? e - a : 1, step = rows > 4 ? rows / 4 : 1;
        int k = 0;
        for (uint32_t j = 0; j < rows && k < BR_VECS; j += step) ys[k++] = y0 + a + j;
        const uint8_t *b = lines(d, ys, k, st[1], q[1] * st[0]);
        if (!b) return 0;
        memset(sum, 0, sizeof sum), memset(n, 0, sizeof n);
        for (int j = 0; j < k; j++) for (int x = 0; x < BR_COVER; x++) {
            const uint32_t l = (uint32_t)x * side / BR_COVER, r = (uint32_t)(x + 1) * side / BR_COVER;
            const uint8_t *c = b + (size_t)j * q[1] * st[0] + (size_t)(x0 + l) * st[0];
            for (uint32_t i = l; i < r || i == l; i++, c += st[0]) sum[x][0] += c[0], sum[x][1] += c[1], sum[x][2] += c[2], n[x]++;
        }
        for (int x = 0; x < BR_COVER; x++) px[y * BR_COVER + x] = (sum[x][2] + n[x] / 2) / n[x] << 16 | (sum[x][1] + n[x] / 2) / n[x] << 8 | (sum[x][0] + n[x] / 2) / n[x];
    }
    return 1;
}
int br_letter(uint64_t at, uint32_t px[BR_POP * BR_POP])
{
    uint32_t q[3], st[2], ys[BR_POP];
    uint64_t d;
    if (!image(at, q, st, &d) || q[1] != BR_POP || q[2] != BR_POP) return 0;
    for (uint32_t i = 0; i < BR_POP; i++) ys[i] = i;
    const uint8_t *c = lines(d, ys, BR_POP, st[1], BR_POP * st[0]);
    if (!c) return 0;
    for (int i = 0; i < BR_POP * BR_POP; i++, c += st[0]) px[i] = (st[0] == 4 ? (uint32_t)c[3] << 24 : 0xff000000u) | (uint32_t)c[2] << 16 | (uint32_t)c[1] << 8 | c[0];
    return 1;
}
