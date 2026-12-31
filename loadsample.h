/* SPDX-License-Identifier: GPL-3.0-only
 * Included by next-screen.c. Same guarded reads as loadprobe/sample.h.
 * The watcher finds the objects. Only the feeder samples, decides and
 * publishes. No heap, library scans or file access here. */
#include "prog/identity.h"
static _Atomic uintptr_t g_ls[4], g_ds[4], g_play_state[4], g_browser;
static _Atomic int g_in_browser, g_find_load;
static _Atomic unsigned g_load_searches;
static int (*track_path)(const unsigned char *, char *, size_t);
static void load_find(us_read_fn rd, const dm_screen *screen)
{
    const uintptr_t decks = screen->view ? dm_ptr(rd, NULL, screen->view + 0x220) : 0;
    for (unsigned i = 0; i < 4; i++) {
        const uintptr_t ds = decks ? dm_ptr(rd, NULL, decks + 16 * i) : 0;
        uint32_t no;
        const uintptr_t ls = ds && dm_u32(rd, NULL, ds, &no) && no == i ? dm_ptr(rd, NULL, ds + 0x1050) : 0;
        /* A failed discovery says nothing about a saved owner. The
         * feeder still validates the deck, magic and type every look. */
        if (!ls || !dm_is(rd, NULL, ls, 0x318ec68)) continue;
        const uintptr_t play = dm_ptr(rd, NULL, ds + 0x1130);
        if (play || ds != atomic_load(&g_ds[i])) atomic_store(&g_play_state[i], play);
        atomic_store(&g_ds[i], ds);
        atomic_store(&g_ls[i], ls);
    }
    atomic_fetch_add(&g_load_searches, 1);
    atomic_store(&g_browser, dm_only(rd, NULL, 0x3fe6b18)); /* MAP_BROWSER, prog/browse_map.h */
}
static int load_span(uintptr_t a, void *b, size_t n)
{
    const struct iovec to = { b, n }, from = { (void *)a, n };
    return a >= 0x10000 && !(a >> 48) && !g_pread(NULL, &to, &from, 1);
}
static ns_tid load_choice(ns_choice *c, int64_t t)
{
    const uintptr_t a = atomic_load(&g_browser);
    if (atomic_load(&g_in_browser)) c->selected = 1;
    uintptr_t p = 0, again;
    ns_tid id = { 0 };
    if (a && load_span(a + 0x258, &p, 8) && p && !(p & 7) && load_span(p, &id, sizeof id) &&
        load_span(a + 0x258, &again, 8) && again == p)
        return chosen(c, p, id, t);
    return chosen(c, 0, (ns_tid){ 0 }, t);
}
static int load_sample(int i, int *state, ns_tid *id)
{
    const uintptr_t ls = atomic_load(&g_ls[i]);
    uint8_t owner[0x4ac];
    uint32_t deck, magic, raw;
    uint64_t vt, ptr, again;
    *state = -1;
    if (!ls || !load_span(ls, owner, sizeof owner)) return 0;
    memcpy(&vt, owner, 8), memcpy(&raw, owner + 0xe8, 4), memcpy(&ptr, owner + 0x150, 8);
    memcpy(&deck, owner + 0x47c, 4), memcpy(&magic, owner + 0x4a8, 4);
    if (vt != 0x318ec68 || deck != (unsigned)i || magic != 0x5e715e28 || raw > 4) return 0;
    *state = (int)raw;
    if (!raw || ptr < 0x10000 || ptr >> 48 || ptr & 7) return 0;
    struct { uint64_t vt; ns_tid tid; } r, check;
    const struct iovec to[] = { { &r, sizeof r }, { &again, 8 }, { &check, sizeof check } };
    const struct iovec from[] = { { (void *)ptr, sizeof r }, { (void *)(ls + 0x150), 8 }, { (void *)ptr, sizeof check } };
    if (g_pread(NULL, to, from, 3) || again != ptr || memcmp(&r, &check, sizeof r) ||
        r.vt != 0x318c260 || (r.tid.id && !r.tid.media)) return 0;
    *id = r.tid;
    return 1;
}
/* PlayState +a8/+a9, the recorder's G. Recheck both objects belong
 * to this DeckStateInfo. Unknown play never authorises a needle seek. */
static int load_play(int i)
{
    const uintptr_t ds = atomic_load(&g_ds[i]), play = atomic_load(&g_play_state[i]);
    if (!ds || !play) return -1;
    uint8_t a[2], b[2];
    uintptr_t ls, check;
    const struct iovec to[] = { { a, 2 }, { &ls, 8 }, { &check, 8 }, { b, 2 } };
    const struct iovec from[] = { { (void *)(play + 0xa8), 2 }, { (void *)(ds + 0x1050), 8 },
                                  { (void *)(ds + 0x1130), 8 }, { (void *)(play + 0xa8), 2 } };
    if (g_pread(NULL, to, from, 4) || ls != atomic_load(&g_ls[i]) || check != play ||
        a[0] != 1 || a[1] > 1 || memcmp(a, b, 2)) return -1;
    return a[1];
}
/* SDK BPM is a slower cache of BpmState (azmod/stems_display.c).
 * During the gap take its live value, never the prediction's BPM. */
static double g_loading_bpm[4]; /* feeder only */
static double load_bpm(int i)
{
    const uintptr_t ds = atomic_load(&g_ds[i]);
    uintptr_t bpm, again, ls;
    uint8_t deck;
    double live;
    if (!ds || !load_span(ds + 0x1080, &bpm, 8) || bpm < 0x10000 || bpm >> 48 || bpm & 7) return 0;
    const struct iovec to[] = { { &deck, 1 }, { &live, 8 }, { &again, 8 }, { &ls, 8 } };
    const struct iovec from[] = { { (void *)(bpm + 8), 1 }, { (void *)(bpm + 0xa0), 8 },
                                  { (void *)(ds + 0x1080), 8 }, { (void *)(ds + 0x1050), 8 } };
    return !g_pread(NULL, to, from, 4) && deck == i && bpm == again && ls == atomic_load(&g_ls[i]) &&
           live > 20 && live < 400 ? live : 0;
}
static void load_look(int64_t t, const ns_deck d[4])
{
    static ns_choice c;
    static ns_identity deck[4];
    static int64_t looked, retry[4];
    if (t - looked < 7500000LL) return;
    looked = t;
    const unsigned searches = atomic_load(&g_load_searches);
    static unsigned seen[4];
    unsigned events[4];
    int state[4], valid[4];
    ns_tid id[4] = { 0 };
    for (int i = 0; i < 4; i++) {
        events[i] = pilot_event(i);
        valid[i] = load_sample(i, &state[i], &id[i]);
        /* Empty skips TrackID. Before discovery there was no read. */
        if (!valid[i] && state[i] && atomic_load(&g_ls[i]))
            __atomic_fetch_add(&S->load[i].faults, 1, __ATOMIC_RELAXED);
    }
    const ns_tid row = load_choice(&c, t);
    const int slow = now_ns() - t > 4000000LL; /* keep the sign, discard a late row */
    if (slow) c.ptr = 0;
    for (int i = 0; i < 4; i++) {
        ns_identity *s = &deck[i];
        const char *why = identify(s, state[i], valid[i], id[i], slow ? (ns_tid){ 0 } : row, d[i].file, t,
                                   GET(load[i].failed), GET(load[i].conflict), searches);
        ns_order *p = &s->out;
        g_loading_bpm[i] = p->ready && state[i] == 4 && t - p->ready < NO_ID_NS ? load_bpm(i) : 0;
        const int known = p->phase == ID_TRACK && valid[i] && state[i] == 4;
        const int playing = known ? load_play(i) : -1;
        if (s->blind || (known && playing < 0)) atomic_store(&g_find_load, 1);
        if (p->gen && (!s->blind || why)) play_put(i, playing);
        /* The core's RAM table can be busy on the very look that
         * supplied the ID. Retry only on a fresh matching observation. */
        if (track_path && known && (!p->file[0] || GET(load[i].retry) == p->gen) &&
            same_id(id[i], p->tid) && (why || (t >= retry[i] && t - p->ready <= 5000000000LL))) {
            retry[i] = t + (t - p->ready < NO_ID_NS ? 100000000LL : 1000000000LL);
            char path[sizeof p->file + 1]; /* one byte to detect a cut answer */
            if (track_path((const unsigned char *)&id[i], path, sizeof path) && path[0] == '/') {
                const size_t n = strnlen(path, sizeof path);
                if (n >= sizeof p->file) {
                    if (!p->oversized) why = "source path too long";
                    p->oversized = 1, p->file[0] = 0;
                    retry[i] = t + 1000000000LL;
                } else if (strcmp(path, p->file)) {
                    memcpy(p->file, path, n + 1);
                    p->oversized = 0, p->tid = id[i];
                    if (!why) why = "late source path";
                }
            }
        }
        /* Even a same-ID reload retires every earlier Pilot ticket. Only
         * acknowledge an event observed before this stable sample. */
        const int fresh = seen[i] != events[i] && (state[i] == 0 ||
            (known && p->phase == ID_TRACK && same_id(id[i], p->tid)));
        if (fresh && !why) load_publish(S, i, p);
        load_update(S, i, s, why);
        if (fresh) pilot_sampled(i, seen[i] = events[i]);
        if (!why) continue;
        C->log(MOD_ID, "deck %d load %u: %s, state %d, previous %016llx:%u -> %016llx:%u",
               i + 1, p->gen, why, state[i], (unsigned long long)s->former.media, s->former.id,
               (unsigned long long)p->tid.media, p->tid.id);
    }
}
