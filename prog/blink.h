/* SPDX-License-Identifier: GPL-3.0-only
 * Included by main.c. Count decisions that made it to a swap or a
 * card upload, plus the X server's own events. Times are monotonic ms.
 * Only edges take the lock. The reader drains changes on its existing
 * clock, including while hidden. No file I/O in either picture path. */
enum {
    BL_GEN, BL_WAIT, BL_EMPTY, BL_OUT, BL_BPM, BL_PERCENT, BL_TIME, BL_KEY,
    BL_SIGN, BL_HIDE, BL_LOW, BL_COVER, BL_UNMAP, BL_LAYOUT, BL_SIDE, BL_N
};
typedef struct { unsigned count; int64_t at; int ms; } bl_event;
static bl_event bl[BL_N][4];
static pthread_mutex_t bl_mu = PTHREAD_MUTEX_INITIALIZER;
static _Atomic int bl_dirty;

static void bl_note(int kind, int deck, int64_t at, int ms)
{
    pthread_mutex_lock(&bl_mu);
    bl_event *e = &bl[kind][deck];
    e->count++, e->at = at, e->ms = ms;
    atomic_store(&bl_dirty, 1);
    pthread_mutex_unlock(&bl_mu);
}
static void bl_log(int64_t now)
{
    static const char *const name[] = {
        "lane-generation", "lane-wait", "lane-empty", "lane-outside", "bpm", "percent", "time", "key",
        "nudge", "hidden", "lowered", "covered", "unmapped", "layout", "side"
    };
    static int64_t next;
    if (!atomic_load(&bl_dirty) || now < next) return;
    bl_event list[BL_N][4];
    pthread_mutex_lock(&bl_mu);
    memcpy(list, bl, sizeof list);
    for (int i = 0; i < BL_N; i++) for (int d = 0; d < 4; d++) bl[i][d].at = 0;
    atomic_store(&bl_dirty, 0);
    pthread_mutex_unlock(&bl_mu);
    next = now + 10000000000LL;
    char line[BL_N * 4 * 64] = { 0 }; /* at most 64 bytes per entry */
    int n = 0;
    for (int i = 0; i < BL_N; i++) for (int d = 0; d < 4; d++) {
        const bl_event e = list[i][d];
        if (!e.at) continue;
        n += snprintf(line+n, sizeof line-n, " %s%s=%u@%lld", name[i],
                      i < BL_SIGN ? (const char *[]) { ".D1", ".D2", ".D3", ".D4" }[d] : "",
                      e.count, (long long)(e.at / 1000000));
        if (i >= BL_BPM && i <= BL_SIGN) n += snprintf(line+n, sizeof line-n, "/%dms", e.ms);
        if (i == BL_LAYOUT || i == BL_SIDE)
            n += snprintf(line+n, sizeof line-n, "/%s-D%d-D%d", (e.ms & 7) == 4 ? "4" : (e.ms & 7) == NS_24 ? "2/4" : "2",
                          1 + (e.ms >> 3 & 3), 1 + (e.ms >> 5 & 3));
    }
    say("blink count@ms%s", line);
}

/* Zero until first seen, -1 while lit, otherwise the start of the gap. */
static void bl_gap(int64_t *state, int on, int kind, int deck, int64_t now)
{
    if (on && *state != -1) {
        if (*state > 0 && now - *state < 1000000000LL)
            bl_note(kind, deck, *state, (int)((now - *state) / 1000000));
        *state = -1;
    } else if (!on && *state == -1) *state = now;
}
static void bl_card(const cd_in *in, const cd_track *t, unsigned parts, int small, int64_t now)
{
    static int64_t bpm[4], pct[4], key[4], time[4];
    const int d = in->deck;
    if (parts >> (small ? C4_BPM : CP_BPM) & 1) {
        const int show = in->loaded && in->bpm > 1 && in->bpm < 1000;
        bl_gap(&bpm[d], show, BL_BPM, d, now);
        bl_gap(&pct[d], show && t && t->bpm > 1, BL_PERCENT, d, now);
    }
    if (parts >> (small ? C4_TIME : CP_TIME) & 1)
        bl_gap(&time[d], in->loaded && in->pos_s >= 0, BL_TIME, d, now);
    if (parts >> (small ? C4_HEAD : CP_KEY) & 1) {
        if (small && !in->mid) key[d] = 0; /* in the GL column */
        else bl_gap(&key[d], in->loaded && t && t->key[0] && (small ? !in->error[0] : in->eject != CTL_EJ_ASK), BL_KEY, d, now);
    }
}
static void bl_frame(const scene *s, const uint32_t gen[4], int decks, int64_t now)
{
    static struct { int on, deck; uint32_t gen; } prev[4];
    static int64_t sign, key[4];
    static unsigned layout;
    const unsigned face = ns_layout(decks, s->shown[0], s->shown[1]);
    if (layout && layout != face)
        bl_note((layout & 7) != (face & 7) ? BL_LAYOUT : BL_SIDE, 0, now, (int)face);
    if ((layout & 7) != (face & 7)) memset(prev, 0, sizeof prev), memset(key, 0, sizeof key);
    layout = face;
    bl_gap(&sign, s->nudge != NG_NONE, BL_SIGN, 0, now);
    for (int j = 0; j < GE->lanes; j++) {
        const sc_lane *l = &s->l[j];
        const int d = l->deck;
        if (GE->lanes == 4 && s->panel) bl_gap(&key[d], l->key[0], BL_KEY, d, now);
        else key[d] = 0;
        /* Same visible columns as gl_draw, including a seek beyond
         * either end that left the lane enabled but drew no samples. */
        const int on = l->on && l->x0 >= HEAD - LX - LW + 1 &&
                       ((double)l->x0 + sc_left(s->panel) - HEAD) * l->k < l->n;
        if (prev[j].on && !on) {
            const int why = !l->loaded ? BL_EMPTY :
                prev[j].deck == d && prev[j].gen != gen[d] ? BL_GEN : l->wait ? BL_WAIT : BL_OUT;
            bl_note(why, d, now, 0);
        }
        prev[j].deck = d, prev[j].gen = gen[d], prev[j].on = on;
    }
}
static void bl_window(const XEvent *e, int64_t now)
{
    static int bottom;
    if (e->type == ConfigureNotify) {
        /* X reports the sibling immediately below us, None after XLowerWindow. */
        const int low = e->xconfigure.above == None;
        if (low && !bottom) bl_note(BL_LOW, 0, now, 0);
        bottom = low;
    } else if (e->type == VisibilityNotify && e->xvisibility.state == VisibilityFullyObscured)
        bl_note(BL_COVER, 0, now, 0);
    else if (e->type == UnmapNotify) bl_note(BL_UNMAP, 0, now, 0);
}
