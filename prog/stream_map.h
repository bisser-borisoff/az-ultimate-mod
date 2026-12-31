/* SPDX-License-Identifier: GPL-3.0-only
 * XDJ-AZ EP147 2.00. Offsets from ag-work/streaming-wave/wave_map.h.
 * The player and stream-look use exactly the same read-only transaction.
 * No pointer here is a local pointer, even for an in-process test. */
#ifndef NS_STREAM_MAP_H
#define NS_STREAM_MAP_H
#include "brmodel.h"
#include "view.h"
#include <string.h>

typedef int (*sw_readv)(const br_vec *, int);
enum { SW_GRID, SW_BANDS, SW_BLUE, SW_RGB, SW_OV400, SW_OVRGB, SW_OV3, SW_PROVIDERS };
static const struct { uint64_t adp, content; int stride, limit; } sw_types[] = {
    { 0x318ea90, 0x2ae4df8, 16, TRACK_BEAT_LIMIT },
    { 0x318eab8, 0x29066a0, 6, GT_MAX_COLS },
    { 0x318eae0, 0x2aa22d0, 1, GT_MAX_COLS },
    { 0x318eb08, 0x2906678, 2, GT_MAX_COLS },
    { 0x318eb30, 0x2aac6f8, 1, 400 },
    { 0x318eb58, 0x2906700, 12, 1200 },
    { 0x318eb80, 0x2906830, 3, 1200 }
};
/* Address points from EP147 2.00 RTTI, meow::UpdatableSharedObject<T>. */
static const uint64_t sw_uso_vt[] = {
    0x2a9cfa8, 0x2a9f270, 0x2aa22f8, 0x2aa5260, 0x2aac720, 0x2aafaf8, 0x2aa9000
};
#define SW_APP 0x40443a0
#define SW_MAGIC 0x52434f58u
#define SW_BYTES 32768
#define SW_POINTS 4096
typedef struct { uint64_t ptr, ctrl; } sw_pair;
typedef struct { uint64_t app, ui, gui; sw_pair manager, player, load, cache; } sw_root;
typedef ns_wave_provider sw_provider;
typedef struct {
    sw_provider p[SW_PROVIDERS];
    ns_tid id;
    uint64_t info, stamp, title, artist;
    uint32_t serial, media, key, status, state, mask, bad;
    int analyzing, ms;
    double cache;
} sw_snapshot;
/* FileDataCacheState's full mark. Unknown is fine for painting, never
 * permission to move. Test both TrackID and WhereFrom (LINK). */
static inline int sw_cached(double fraction)
{
    return fraction > 0x1.ffffffffffffep-1 && fraction <= 1.;
}
static inline int sw_seekable(const sw_snapshot *s)
{
    return !s->analyzing && s->ms > 0 &&
        ((!sw_remote(s->media) && !sw_remote((s->id.media >> 32) & 31)) || sw_cached(s->cache));
}
static inline ns_wave_source sw_source_key(const sw_snapshot *s)
{
    return (ns_wave_source){ .id=s->id, .info=s->info, .stamp=s->stamp, .serial=s->serial,
        .media=s->media, .duration=s->ms, .grid=s->p[SW_GRID], .bands=s->p[SW_BANDS] };
}
typedef struct {
    sw_root root;
    uint64_t app_vt, ui_vt, manager_vt, player_vt, load_vt, cache_vt;
    uint8_t player[0x110], load[0x4ac], info[0x70];
    uint8_t uso[SW_PROVIDERS][0x48], content[SW_PROVIDERS][0x48];
    double cache;
} sw_guard;
typedef struct {
    sw_readv read;
    sw_guard a, b;
    sw_snapshot s;
    br_vec check[40];
    int n;
} sw_tx;
static inline uint64_t sw_u64(const void *p) { uint64_t x; memcpy(&x, p, 8); return x; }
static inline uint32_t sw_u32(const void *p) { uint32_t x; memcpy(&x, p, 4); return x; }
static inline int sw_addr(uint64_t a) { return a >= 0x10000 && a < (1ull << 48); }
static inline int sw_ptr(uint64_t a) { return sw_addr(a) && !(a & 7); }
static inline int sw_pair_ok(sw_pair p) { return sw_ptr(p.ptr) && p.ctrl == p.ptr - 16; }
static inline int sw_get(sw_readv read, uint64_t a, void *b, unsigned n)
{
    return sw_addr(a) && read(&(br_vec){ a, b, n }, 1) == 1;
}
/* Cache only addresses. Include the links and owners again in BOTH
 * fences, even when the previous piece was read only milliseconds ago. */
static inline int sw_find(sw_readv read, int deck, sw_root *r)
{
    sw_root q = { 0 };
    if (!sw_get(read, SW_APP, &q.app, 8) || !sw_ptr(q.app) ||
        !sw_get(read, q.app + 0x110, &q.ui, 8) || !sw_ptr(q.ui) ||
        !sw_get(read, q.ui + 0x10, &q.gui, 8) || !sw_ptr(q.gui) ||
        !sw_get(read, q.gui + 0x168, &q.manager, 16) || !sw_pair_ok(q.manager) ||
        !sw_get(read, q.manager.ptr + 16*deck, &q.player, 16) || !sw_pair_ok(q.player) ||
        !sw_get(read, q.player.ptr + 0x1050, &q.load, 32) || !sw_pair_ok(q.load)) return 0;
    *r = q;
    return 1;
}
static inline int sw_batch(sw_tx *t, const br_vec *v, int n)
{
    if (t->n + n > (int)(sizeof t->check / sizeof *t->check) || t->read(v, n) != n) return 0;
    for (int i = 0; i < n; i++) {
        const size_t off = (uint8_t *)v[i].to - (uint8_t *)&t->a;
        t->check[t->n++] = (br_vec){ v[i].at, (uint8_t *)&t->b + off, v[i].n };
    }
    return 1;
}
static inline int sw_root_ok(const sw_guard *g, const sw_root *r, int deck)
{
    return !memcmp(&g->root, r, sizeof *r) && g->app_vt == 0x2cda800 && g->ui_vt == 0x2cd99a8 &&
        g->manager_vt == 0x31af2a0 && g->player_vt == 0x31a3270 && g->load_vt == 0x31a11d0 &&
        sw_u64(g->load) == 0x318ec68 && sw_u32(g->load + 0x47c) == (unsigned)deck &&
        sw_u32(g->load + 0x4a8) == 0x5e715e28;
}
static inline int sw_same_load(const sw_snapshot *a, const sw_snapshot *b)
{
    return a->id.media == b->id.media && a->id.id == b->id.id && a->stamp == b->stamp &&
        a->serial == b->serial && a->info == b->info;
}
static inline const uint8_t *sw_adp(const sw_guard *g, int i) { return g->load + 0x170 + 0x58*i; }
static inline int sw_object(const uint8_t *p, uint64_t vt)
{
    /* +0xc is the intrusive count (18559d4). It may legitimately
     * fluctuate, but zero cannot own the published object. */
    return sw_u64(p) == vt && (int32_t)sw_u32(p + 12) > 0 && sw_u32(p + 0x10) == SW_MAGIC;
}
enum { SW_OK, SW_ROOT, SW_WAIT, SW_ID, SW_TORN, SW_LIMIT, SW_NOMEM, SW_FORMAT };
static const char *const sw_reason[] = { "ok", "root", "waiting", "identity", "torn", "limit", "memory", "format" };

/* Three calls on a warm root, independent of the number of providers.
 * Never confuse state +e8 (the feeder's 4) and +448 (loaded = 1). */
static inline int sw_begin(sw_tx *t, sw_readv read, sw_root *r, int deck, ns_tid want)
{
    if ((unsigned)deck >= 4 || (!r->app && !sw_find(read, deck, r))) return SW_ROOT;
    *t = (sw_tx){ .read = read };
    sw_guard *g = &t->a;
    sw_snapshot *s = &t->s;
    br_vec v[20] = {
        { SW_APP, &g->root.app, 8 }, { r->app, &g->app_vt, 8 }, { r->app + 0x110, &g->root.ui, 8 },
        { r->ui, &g->ui_vt, 8 }, { r->ui + 0x10, &g->root.gui, 8 }, { r->gui + 0x168, &g->root.manager, 16 },
        { r->manager.ctrl, &g->manager_vt, 8 }, { r->manager.ptr + 16*deck, &g->root.player, 16 },
        { r->player.ctrl, &g->player_vt, 8 }, { r->player.ptr + 0x68, g->player, sizeof g->player },
        { r->player.ptr + 0x1050, &g->root.load, 32 }, { r->load.ctrl, &g->load_vt, 8 },
        { r->load.ptr, g->load, sizeof g->load }
    };
    int n = 13;
    if (sw_pair_ok(r->cache)) {
        v[n++] = (br_vec){ r->cache.ctrl, &g->cache_vt, 8 };
        v[n++] = (br_vec){ r->cache.ptr + 8, &g->cache, 8 };
    }
    if (!sw_batch(t, v, n) || !sw_root_ok(g, r, deck)) { *r = (sw_root){ 0 }; return SW_ROOT; }
    s->state = sw_u32(g->load + 0xe8);
    s->status = sw_u32(g->load + 0x448);
    s->analyzing = g->load[0x44e] != 0;
    s->stamp = sw_u64(g->load + 0x450);
    s->serial = sw_u32(g->load + 0x470);
    s->cache = g->cache_vt == 0x31a1208 && g->cache >= 0 && g->cache <= 1 ? g->cache : -1;
    s->info = sw_u64(g->load + 0x150);
    if (s->status != 1 || s->state != 4 || !sw_ptr(s->info)) return SW_WAIT;
    n = 0;
    v[n++] = (br_vec){ s->info, g->info, sizeof g->info };
    for (int i = 0; i < SW_PROVIDERS; i++) {
        const uint8_t *a = sw_adp(g, i);
        const uint64_t u = sw_u64(a + 16);
        if (!u) continue;
        if (sw_u64(a) != sw_types[i].adp || !sw_ptr(u)) { s->bad |= 1u << i; continue; }
        s->p[i].uso = u;
        s->p[i].version = sw_u32(a + 12);
        v[n++] = (br_vec){ u, g->uso[i], i ? 0x30 : 0x44 };
    }
    if (!sw_batch(t, v, n)) return SW_TORN;
    memcpy(&s->id, g->info + 8, sizeof s->id);
    /* +28 is no flag of a valid track (0 on b.sr's deck for a stick's and for TIDAL's, 2026-12-28): the type and the ID decide */
    if (sw_u64(g->info) != 0x318c260 || !s->id.media || !s->id.id ||
        (want.id && (want.media != s->id.media || want.id != s->id.id))) return SW_ID;
    s->media = (sw_u64(g->info + 0x20) >> 32) & 31;
    if (!s->media) s->media = (s->id.media >> 32) & 31;
    s->key = sw_u32(g->info + 0x68);
    s->title = sw_u64(g->info + 0x38), s->artist = sw_u64(g->info + 0x40);
    int64_t ms = (int64_t)sw_u64(g->info + 0x58);
    const int64_t samples = (int64_t)sw_u64(g->player + 0x108);
    const unsigned sr = sw_u32(g->player + 0x18);
    if (ms == INT64_MAX || ms <= 0) ms = 0;
    if (!ms && sw_u64(g->player) == 0x29249f0 && sr >= 8000 && sr <= 384000 &&
        samples > 0 && samples != INT64_MAX) {
        if (samples > INT64_MAX / 1000) return SW_LIMIT;
        ms = samples * 1000 / sr;
    }
    if (ms > GT_MAX_COLS * 1000LL / 150) return SW_LIMIT;
    s->ms = (int)ms;
    n = 0;
    for (int i = 0; i < SW_PROVIDERS; i++) {
        sw_provider *p = &s->p[i];
        if (!p->uso) continue;
        const uint8_t *u = g->uso[i];
        const uint64_t c = sw_u64(u + 0x28);
        if (!sw_object(u, sw_uso_vt[i]) || (c && !sw_ptr(c))) { s->bad |= 1u << i; continue; }
        if (!c) continue;
        p->content = c;
        v[n++] = (br_vec){ c, g->content[i], i ? 0x34 : 0x44 };
    }
    if (n && !sw_batch(t, v, n)) return SW_TORN;
    for (int i = 0; i < SW_PROVIDERS; i++) {
        sw_provider *p = &s->p[i];
        if (!p->content) continue;
        const uint8_t *c = g->content[i];
        if (!sw_object(c, sw_types[i].content)) { s->bad |= 1u << i; continue; }
        s->mask |= 1u << i;
        p->data = sw_u64(c + 0x28);
        p->count = (int)sw_u32(c + 0x30);
        if (!i) {
            p->offset = (int64_t)sw_u64(g->uso[i] + 0x30), p->rate = sw_u32(g->uso[i] + 0x40);
            p->bars = sw_u64(c + 0x38), p->nbar = (int)sw_u32(c + 0x40);
            if (p->nbar < 0 || p->nbar > p->count || (p->nbar && !sw_addr(p->bars)) ||
                p->rate < 8000 || p->rate > 384000) s->bad |= 1u << i;
        }
        /* Data follows a guard element, e.g. malloc + 6, not an aligned object. */
        if (p->count < 0 || p->count > sw_types[i].limit || (p->count && !sw_addr(p->data))) {
            if (i >= SW_BANDS && i <= SW_RGB && p->count > GT_MAX_COLS) return SW_LIMIT;
            s->bad |= 1u << i;
        }
        if (s->bad >> i & 1) p->count = 0;
    }
    return SW_OK;
}

/* Data FIRST, then Content, USO, LoadState and all owners back to the
 * application's global. A short read (including the last byte) fails.
 * Ignore moving transport, cache progress and unrelated reference counts. */
static inline int sw_end(sw_tx *t, const br_vec *data, int n, int deck)
{
    br_vec v[48];
    unsigned bytes = 0;
    if ((unsigned)n > 8) return 0;
    for (int i = 0; i < n; i++) {
        if (!sw_addr(data[i].at) || data[i].n > SW_BYTES - bytes) return 0;
        bytes += data[i].n;
        v[i] = data[i];
    }
    for (int i = t->n - 1; i >= 0; i--) v[n++] = t->check[i];
    if (t->read(v, n) != n) return 0;
    const sw_guard *a = &t->a, *b = &t->b;
    if (sw_cached(t->s.cache) && (b->cache_vt != a->cache_vt || !sw_cached(b->cache))) return 0;
    if (!sw_root_ok(b, &a->root, deck) || memcmp(a->info, b->info, sizeof a->info) ||
        memcmp(a->load + 0xe8, b->load + 0xe8, 4) || memcmp(a->load + 0x150, b->load + 0x150, 8) ||
        memcmp(a->load + 0x448, b->load + 0x448, 16) || memcmp(a->load + 0x470, b->load + 0x470, 4) ||
        memcmp(a->player + 0x108, b->player + 0x108, 8) || memcmp(a->player + 0x18, b->player + 0x18, 4)) return 0;
    for (int i = 0; i < SW_PROVIDERS; i++) {
        const uint8_t *u = a->uso[i], *c = a->content[i], *x = b->uso[i], *y = b->content[i];
        if ((t->s.p[i].count && (!sw_object(x, sw_uso_vt[i]) || !sw_object(y, sw_types[i].content))) ||
            memcmp(sw_adp(a,i), sw_adp(b,i), 24) ||
            memcmp(u, x, 8) || memcmp(u+16, x+16, 4) || memcmp(u+40, x+40, i ? 8 : 28) ||
            memcmp(c, y, 8) || memcmp(c+16, y+16, 4) || memcmp(c+40, y+40, i ? 12 : 28)) return 0;
    }
    return 1;
}
#endif
