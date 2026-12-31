/* SPDX-License-Identifier: GPL-3.0-only
 * Included by press.c. One producer (the painter, after hit testing) and
 * the ordinary press worker. No engine lock over X, EP147 or a sleep. */
#include "mttouch.h"
#include <math.h>
typedef struct {
    uint64_t id;
    int64_t at;
    int finger;
    mt_hit hit;
    mt_choices before, after;
    mt_master master;
    uint32_t ticket;
} mt_job;
static struct {
    mt_job jobs[NS_TAPS];
    uint32_t head, count, number;
    int64_t until;
    mt_choices want;
    uint64_t id;
    struct { int n, x, y, scroll, base, drag; int64_t at; mt_hit hit; mt_choices before; } finger;
    uint32_t lost;
} MQ; /* under Q.mu */
static _Atomic uint32_t mt_first;
static _Atomic int64_t mt_reset_since;

static void mt_clear(void)
{
    MQ.count = 0, MQ.until = 0, MQ.finger.n = 0;
    atomic_store(&mt_first, 0);
}
static void mt_add(mt_hit hit, const mt_choices *before, const mt_master *master, int64_t at)
{
    if (!hit.kind || MQ.count == NS_TAPS || (hit.kind == MT_RESET && MQ.count)) return;
    if (MQ.count && (MQ.jobs[MQ.head].hit.kind == MT_RESET || MQ.jobs[MQ.head].hit.kind == MT_BPM)) return;
    mt_choices after = *before;
    mt_choose(&after, hit, master);
    if (hit.kind >= MT_MASTER && !memcmp(&after, before, sizeof after)) return;
    mt_job *q = &MQ.jobs[(MQ.head + MQ.count) % NS_TAPS];
    if (!++MQ.number) MQ.number++;
    *q = (mt_job){ MQ.id, at, MQ.finger.n, hit, *before, after, *master, MQ.number };
    MQ.want = after, MQ.until = 0;
    if (!MQ.count++) atomic_store(&mt_first, q->ticket);
    pthread_cond_signal(&Q.go);
}
void pr_mt_frame(ns_shared *shared, uint64_t id, const br_mytag *p, const mt_master *master, int64_t stamp, mt_screen *out)
{
    const mt_layout layout = mt_place(p);
    const mt_choices live = mt_selected(p);
    pthread_mutex_lock(&Q.mu);
    if (!id || !ns_same(MQ.id, id) || (MQ.finger.n && !ns_live_contact(shared,MQ.finger.at))) {
        mt_clear();
        MQ.id = id;
    }
    out->master = *master, out->reset_ms = 0, out->landed = 0;
    if (out->scroll > layout.limit) out->scroll = layout.limit;
    if (MQ.until && (stamp >= MQ.until || !memcmp(&live, &MQ.want, sizeof live))) MQ.until = 0;
    ns_contact c;
    int read;
    while ((read = ns_next(&shared->mytag, &c, &MQ.lost)) != 0) {
        if (read < 0) { mt_clear(); break; }
        if (!id || !ns_live_contact(shared,c.at) || !ns_same(id, c.id) || !ns_current(shared, id)) continue;
        const fg_now f = fg_of(c.word);
        if (c.word & NS_MT_LAND) {
            if (!out->landed) out->landed = c.at;
            MQ.finger.n = f.n + 1, MQ.finger.x = f.x, MQ.finger.y = f.y, MQ.finger.at = c.at;
            /* Hit-test both ends against the picture that was touched.
             * Relative strokes also accumulate before the next XSync. */
            MQ.finger.drag = 0, MQ.finger.scroll = (int)ns_said(c.id), MQ.finger.base = out->scroll;
            MQ.finger.before = MQ.count || MQ.until ? MQ.want : out->preview ? out->want : live;
            MQ.finger.hit = mt_button(p, &layout, MQ.finger.scroll, f.x, f.y);
            if (MQ.finger.hit.kind == MT_RESET) mt_add(MQ.finger.hit, &MQ.finger.before, master, c.at);
        }
        if (MQ.finger.n != f.n + 1) continue;
        const int dy = MQ.finger.y - f.y;
        if (MQ.finger.hit.kind == MT_RESET) {
            if (f.down && (f.x < 1136 || f.x >= 1250 || f.y < 70 || f.y >= 111)) {
                if (MQ.count && MQ.jobs[MQ.head].hit.kind == MT_RESET) mt_clear();
                MQ.finger.n = 0;
                continue;
            }
        } else if (abs(dy) > 7 || abs(MQ.finger.x - f.x) > 9) MQ.finger.drag = 1;
        if (MQ.finger.drag && MQ.finger.y >= MT_Y0 && MQ.finger.y < MT_Y1) {
            const int pos = MQ.finger.base + dy;
            out->scroll = pos < 0 ? 0 : pos > layout.limit ? layout.limit : pos;
        }
        if (!f.down) {
            const mt_hit a = MQ.finger.hit, b = mt_button(p, &layout, MQ.finger.scroll, f.x, f.y);
            if (!MQ.finger.drag && a.kind != MT_RESET && a.kind == b.kind && a.group == b.group && a.row == b.row)
                mt_add(a, &MQ.finger.before, master, c.at);
            MQ.finger.n = 0;
        }
    }
    out->want = MQ.count || MQ.until ? MQ.want : live;
    if (MQ.finger.n && !MQ.finger.drag) {
        if (MQ.finger.hit.kind == MT_RESET && MQ.count && MQ.jobs[MQ.head].hit.kind == MT_RESET) {
            const int64_t since = atomic_load(&mt_reset_since);
            const int64_t ms = since >= MQ.finger.at ? (stamp - since) / MS : 0;
            out->reset_ms = ms < 20 ? 20 : ms > 1000 ? 1000 : (int)ms;
        } else mt_choose(&out->want, MQ.finger.hit, master);
    }
    out->preview = 1;
    pthread_mutex_unlock(&Q.mu);
}

/* The first failure belongs to the worker. Never log or take another lock
 * inside a freshness check, while holding the mouse, or during recovery. */
static const char *mt_failure;
static char mt_detail[96];
static int mt_drags, mt_last_top;
static int mt_stop(const char *reason)
{
    if (!mt_failure) mt_failure = reason;
    return 0;
}
/* Never lend a landing to another view, source, tag order, master or play.
 * br_offers compares the complete catalog, even the rows far off screen. */
static int mt_current(const mt_job *j)
{
    if (atomic_load(&mt_first) != j->ticket) return mt_stop("ticket");
    if (!offered()) return mt_stop("picture");
    if (quits()) return mt_stop("quit");
    if (atomic_load(&g_off)) return mt_stop("off");
    if (!ns_u32(&S->touch.relay)) return mt_stop("relay");
    if (!ns_u32(&S->touch.ready)) return mt_stop("touch");
    if (!__atomic_load_n(&S->pr_finger, __ATOMIC_ACQUIRE)) return mt_stop("finger");
    if (__atomic_load_n(&S->br_want, __ATOMIC_ACQUIRE) != 1) return mt_stop("browse");
    if (now() - __atomic_load_n(&S->beat_ns, __ATOMIC_ACQUIRE) > 1000 * MS) return mt_stop("heartbeat");
    if (j->hit.kind == MT_MASTER) {
        const int d = j->master.deck;
        int shown[2], master[2];
        ns_lights(S, shown, master);
        if (d < 0 || d > 3 || !master[d & 1] || master[1 - (d & 1)] || shown[d & 1] != d) return mt_stop("master");
        if (ns_u32(&S->touch.play[d]) != j->master.play) return mt_stop("play");
        if (ns_generation(S, d) != j->master.gen || ns_uncertain(S, d)) return mt_stop("generation");
        const uint64_t gate = ns_gate(S, d);
        if (gate && (!ns_confirmed(gate) || (gate >> 32) != j->master.gen)) return mt_stop("gate");
    }
    return offered() || mt_stop("picture");
}
static int mt_look(const mt_job *j, const mt_choices *want)
{
    if (!mt_current(j)) return 0;
    if (!br_read || !br_offers) return mt_stop("reader");
    if (br_read(&B, mt_detail) != BR_GOOD) return mt_stop("page-read");
    if (B.view != BV_FILTER || B.f.page != 1) return mt_stop("tab");
    if (B.win.kind || B.box || B.pop.on) return mt_stop("overlay");
    if (!br_offers(j->id, &B)) return mt_stop("offer");
    if (j->hit.kind == MT_MASTER && B.deck_id[j->master.deck] != j->master.track) return mt_stop("track");
    const mt_choices v = mt_selected(&B.f.mytag);
    if (want && memcmp(&v, want, sizeof v)) return mt_stop("choices");
    return mt_current(j);
}
static int mt_reset_down(const mt_job *j)
{
    const fg_now f = fg_get(S);
    return f.n + 1 == j->finger && f.down && f.x >= 1136 && f.x < 1250 && f.y >= 70 && f.y < 111;
}
typedef struct { int x, y, dy, top, shifted; ea target, pressed_row; mt_hit hit; double speed; } mt_point;

/* Check the actual component JUCE names, through the enabled parent chain.
 * For a list require a 60-pixel row under the pointer inside this viewport. */
static int mt_under(mt_point *p, ea under)
{
    int met = 0, row = p->hit.kind != MT_TAG;
    int64_t x = 0, y = 0;
    const br_mytag *page = &B.f.mytag;
    for (int i = 0; under && i < 20; i++) {
        struct { ea parent; int x, y, w, h; } b;
        uint16_t flags;
        ea vt;
        const struct sm_vec part[] = { { under, &vt, 8 }, { under + 0x18, &b, sizeof b }, { under + 0xc0, &flags, 2 } };
        if (!sm_rdv(part, 3)) return mt_stop("parent-read");
        if (!(flags & 2) || (flags & COMP_OFF)) return mt_stop("disabled");
        if (!met && vt == VT_MT_ROW && b.h == MT_ROWH && b.w >= 200) {
            if (p->pressed_row && p->pressed_row != under) return mt_stop("row-changed");
            p->pressed_row = under;
            row = 1, x = y = 0;
        }
        if (under == p->target) met = 1;
        if (under == page->view) {
            if (!met) return mt_stop("target");
            if (!row) return mt_stop("no-row");
            if (p->hit.kind != MT_TAG) return 1;
            if (p->x < x || p->x >= x + 295) return mt_stop("column");
            if (y != 268 + ((p->y - 268 + p->top) / MT_ROWH) * MT_ROWH - p->top) {
                int top;
                if (br_rd(p->target + MT_TOP, &top, 4) && top != p->top) p->shifted = 1;
                return mt_stop("geometry");
            }
            return (p->y >= y && p->y < y + MT_ROWH) || mt_stop("outside-row");
        }
        x += b.x, y += b.y;
        under = b.parent;
    }
    return mt_stop("ancestry");
}
/* Learn the source list outside the freshness interval. On every poll,
 * reread its roots, count, array and ALL sources in one call. A changed
 * list invalidates the path, including a new, second finger. */
static int mt_mouse(mouse *m, mouse_path *path, int need_under)
{
    if (!path->n) return mouse_walk(m, path);
    mouse_path got = { 0 };
    uint8_t data[16][0x70];
    struct sm_vec v[5 + 16] = {
        { SM_G_DESKTOP, &got.desk, 8 }, { path->desk + 0x30, &got.list, 8 },
        { path->list + 0x18, &got.array, 8 }, { path->list + 0x28, &got.n, 4 },
        { path->array, got.src, path->n * 8 }
    };
    for (uint32_t i = 0; i < path->n; i++) v[5+i] = (struct sm_vec){ path->src[i], data[i], sizeof data[i] };
    if (!sm_rdv(v, (int)path->n + 5) || got.desk != path->desk || got.list != path->list ||
        got.array != path->array || got.n != path->n || memcmp(got.src, path->src, path->n * 8)) return 0;
    ea h = 0;
    *m = (mouse){ .x = -1, .y = -1 };
    for (uint32_t i = 0; i < path->n; i++) mouse_source(m, data[i], &h);
    return !need_under || (h && br_u64(h + 0x10, &m->under));
}
static int mt_pointer(mt_point *p, mouse_path *path, int down)
{
    int x, y, button;
    mouse m;
    if (IO->where(&x, &y, &button) != 1) return mt_stop("x-owner");
    if (x != p->x || y != p->y || button != down) return mt_stop("x-pointer");
    if (!mt_mouse(&m, path, 1)) return mt_stop("mouse-read");
    if (m.x != x || m.y != y || !!(m.buttons & SM_FINGER) != down) return mt_stop("mouse-position");
    if (m.others & SM_FINGER) return mt_stop("second-finger");
    return mt_under(p, m.under);
}
/* 2350b30 truncates 0.9 * v toward zero. A 1 px brake can read as
 * 200/30 forever with a stopped clock. After two equal tops, even if
 * that timer resumes, one tick moves at most 6 px. mt_held allows 12
 * before the final pin and we aim at least 18 px inside the viewport.
 * Still veto a new fast impulse or an unbraked fling at either pin. */
static int mt_click_speed(const mt_point *p, int n, double v)
{
    if (!isfinite(v)) return 0;
    if (fabs(v) <= 2.6 || (p->top == 0 && v > 0) || (p->top == n * MT_ROWH - MT_PIXELS && v < 0)) return 1;
    return fabs(v) * .9 < 7 && (v > 0 ? v <= p->speed : v >= p->speed);
}
/* Repeat the volatile bindings last. A full look also reads the other
 * lists, which may take a while on a busy deck. */
static int mt_pinned(mt_point *p)
{
    const br_mytag *a = &B.f.mytag;
    const br_mt_group *g = a->group + p->hit.group;
    const ea vo = br_registered(MAP_VIEWSTATE);
    ea tm, view, page, buffer, state, items;
    uint32_t index, id, top, bound;
    uint8_t flags, dragging;
    if (!vo || !br_u64(vo + 0x18, &tm) || !tm) return mt_stop("view-manager");
    const struct sm_vec current[] = {
        { tm + 0x150, &view, 8 }, { a->view + FV_MYTAG, &page, 8 }, { a->page + 0xc0, &flags, 1 },
        { a->bar + FT_INDEX, &index, 4 }, { a->view + FV_BUFFER, &buffer, 8 }
    };
    if (!sm_rdv(current, 5)) return mt_stop("view-read");
    if (view != a->view || page != a->page || !(flags & 2) || index != 1) return mt_stop("view-changed");
    if (p->hit.kind < MT_SWITCH) return 1;
    if (!buffer) return mt_stop("buffer");
    const int row = p->dy ? (p->y - 268 + p->top) / MT_ROWH : p->hit.row;
    const int list = p->hit.kind == MT_TAG;
    if (list && (row < 0 || row >= g->n)) return mt_stop("row-range");
    if (list && (g->viewport != p->target || g->dragging || g->top != p->top)) return mt_stop("list-moved");
    double speed;
    struct { uint32_t id; uint8_t chosen, pad[3]; } item;
    const struct sm_vec final[] = {
        { buffer + FB_GROUPS + 8 * p->hit.group, &state, 8 }, { g->state, &id, 4 },
        { g->viewport + MT_DRAG, &dragging, 1 }, { g->viewport + MT_TOP, &top, 4 },
        { g->state + MT_VECTOR, &items, 8 }, { g->items + row * MT_ITEM_SIZE, &item, sizeof item },
        { p->pressed_row + MT_ROW_INDEX, &bound, 4 }, { g->viewport + MT_VELOCITY, &speed, 8 }
    };
    if (!sm_rdv(final, list ? 8 : 2)) return mt_stop("pin-read");
    if (state != g->state || id != g->id) return mt_stop("group");
    if (!list) return 1;
    if (bound != (unsigned)row) return mt_stop("row-binding");
    if (dragging) return mt_stop("pin-drag");
    if (top != (unsigned)p->top) {
        p->shifted = 1;
        return mt_stop("pin-moved");
    }
    if (!p->dy && !mt_click_speed(p, g->n, speed)) return mt_stop("glide");
    if (items != g->items || item.id != g->item[row].id) return mt_stop("item");
    return item.chosen == g->item[row].chosen || mt_stop("item-choice");
}
/* A row can be pressed from an interval of viewport tops. Leave 18 px
 * either side of the centre. The pointer can travel beyond the list while
 * captured, never beyond the screen. Leave room for the braking motion. */
enum { MT_START_UP = 736, MT_START_DOWN = 288, MT_ADVANCE = MT_START_UP - 12, MT_BACK = 792 - MT_START_DOWN };
typedef struct { int low, high, dir; } mt_goal;
static mt_goal mt_window(int row)
{
    const int center = row * MT_ROWH + MT_ROWH / 2;
    return (mt_goal){ center - (MT_PIXELS - 19), center - 18, 0 };
}
/* MouseInputSource publishes its position before calling the row. Its
 * coordinates alone do not acknowledge the two small braking motions. */
static int mt_follow(const mt_job *j, const mt_point *p, mouse_path *path, int64_t limit, int dx, int dy, const char *timeout)
{
    while (now() < limit) {
        if (!mt_current(j)) return 0;
        if (!__atomic_load_n(&S->pr_down, __ATOMIC_ACQUIRE)) return mt_stop("rescued");
        mouse m;
        if (!mt_mouse(&m, path, 0)) return mt_stop("follow-read");
        if (m.others & SM_FINGER) return mt_stop("second-finger");
        if ((m.buttons & SM_FINGER) && m.x == p->x + dx && m.y == p->y + dy) {
            if (p->hit.kind != MT_TAG) return 1;
            ea vt;
            double y;
            uint8_t suppressed, dragging;
            uint32_t contact;
            const struct sm_vec v[] = { { p->pressed_row, &vt, 8 }, { p->pressed_row + MT_ROW_CONTACT, &contact, 4 },
                                        { p->pressed_row + MT_ROW_DRAG, &suppressed, 1 },
                                        { p->pressed_row + MT_ROW_Y, &y, 8 },
                                        { p->target + MT_DRAG, &dragging, 1 } };
            if (!sm_rdv(v, 5)) return mt_stop("capture-read");
            if (vt != VT_MT_ROW) return mt_stop("capture-type");
            if (contact != 1) timeout = "capture";
            else if (dy && !dragging) timeout = "no-drag";
            else if (suppressed != !!dy) timeout = "suppression";
            else if (y == m.y) {
                if (!__atomic_load_n(&S->pr_down, __ATOMIC_ACQUIRE)) return mt_stop("rescued");
                return mt_current(j) && (now() < limit || mt_stop("capture-late"));
            }
        }
        IO->nap(1000);
    }
    return mt_stop(timeout);
}
/* A row press does not cancel momentum on this ListBox. Replace the
 * fast sample by reversing one pixel, then returning (2351584). Both
 * pass 234e600 via a 2 px x motion. This leaves only one pixel, in the
 * intended direction, even at a clamp. Age the last interior stroke
 * before releasing: 166/68 < 2.6.
 * In between, the next drag can start as soon as the callback is done. */
static int mt_drag(const mt_job *j, mt_point *p, mouse_path *path, const mt_choices *before, int64_t limit)
{
    const int back = p->dy < 0 ? 1 : -1;
    if (!IO->move(p->x, p->y + p->dy)) return mt_stop("move");
    if (!mt_follow(j, p, path, limit, 0, p->dy, "move-timeout")) return 0;
    if (!IO->move(p->x + 2, p->y + p->dy + back)) return mt_stop("brake");
    if (!mt_follow(j, p, path, limit, 2, p->dy + back, "brake-timeout")) return 0;
    if (!IO->move(p->x, p->y + p->dy)) return mt_stop("return");
    if (!mt_follow(j, p, path, limit, 0, p->dy, "return-timeout")) return 0;
    const int64_t until = now() + 34 * MS;
    const mt_goal w = mt_window(p->hit.row);
    const int aim = p->top - p->dy;
    const int max = B.f.mytag.group[p->hit.group].n * MT_ROWH - MT_PIXELS;
    if (aim > 0 && aim < max && (p->dy < 0 ? aim >= w.low : aim <= w.high)) {
        while (now() < until && now() + 4 * MS < limit) {
            if (!mt_current(j)) return 0;
            if (!__atomic_load_n(&S->pr_down, __ATOMIC_ACQUIRE)) return mt_stop("brake-rescued");
            IO->nap(2000);
        }
    }
    if (!mt_look(j, before)) return 0;
    const br_mt_group *g = B.f.mytag.group + p->hit.group;
    if (!g->dragging) return mt_stop("no-drag");
    return (p->dy < 0 ? g->top > p->top : g->top < p->top) || mt_stop("direction");
}
/* Repeat observations only, never the click. A tick can land in the
 * middle of the parent walk. After down keep the same captured row and
 * pointer and require a fresh, complete check before lifting. */
static int mt_held(const mt_job *j, mt_point *p, mouse_path *path, const mt_choices *expected, int64_t limit)
{
    const int original = p->top;
    for (int attempt = 0;; attempt++) {
        if (!mt_look(j, expected)) return 0;
        if (p->hit.kind == MT_TAG) {
            p->top = B.f.mytag.group[p->hit.group].top;
            if (abs(p->top - original) > 12) return mt_stop("held-moved");
        }
        const int64_t last = now();
        p->shifted = 0;
        if (mt_pointer(p, path, 1) && mt_pinned(p) && mt_current(j)) {
            if (now() - last <= FRESH_NS) return 1;
            mt_stop("up-stale");
        } else if (!p->shifted) return 0;
        if (attempt || now() + 4 * MS >= limit) return 0;
        mt_failure = NULL;
    }
}
enum { MT_REAIM = -1 };
static int mt_stroke(const mt_job *j, mt_point *p, const mt_choices *before, const mt_choices *after)
{
    mouse m;
    mouse_path path = { 0 };
    if (!IO->open()) return mt_stop("x-open");
    if (!mouse_walk(&m, &path)) return mt_stop("sources");
    if ((m.buttons | m.others) & SM_FINGER) return mt_stop("busy");
    const uint32_t was = m.count;
    if (!IO->move(p->x - 1, p->y) || !IO->move(p->x, p->y)) return mt_stop("hover");
    const int64_t end = now() + 120 * MS;
    while (!mt_mouse(&m, &path, 0) || m.count == was || m.x != p->x || m.y != p->y) {
        if (!mt_current(j)) return 0;
        if (now() >= end) return mt_stop("hover-timeout");
        path.n = 0; /* a peer can create the mouse on this first motion */
        IO->nap(1000);
    }
    const int reset = p->hit.kind == MT_RESET;
    if (!mt_look(j, before)) return 0;
    const br_mt_group *g = B.f.mytag.group + p->hit.group;
    if (p->hit.kind == MT_TAG && g->dragging) return mt_stop("hover-drag");
    if (p->hit.kind == MT_TAG && g->top != p->top) {
        /* A timer tick between the two page reads already cost a fresh
         * matching pair. A click within 6 px of centre still has 24 px
         * either way. Check its actual row, speed and binding below. */
        const int center = 268 + p->hit.row * MT_ROWH + MT_ROWH/2 - g->top;
        if (p->dy || abs(center - p->y) > 6) {
            mt_stop("hover-moved");
            return MT_REAIM;
        }
        p->top = g->top;
    }
    const int64_t checked = now();
    if (!mt_pointer(p, &path, 0) || !mt_pinned(p)) return p->shifted ? MT_REAIM : 0;
    if (!mt_current(j)) return 0;
    if (now() - checked > FRESH_NS) {
        mt_stop("down-stale");
        return MT_REAIM;
    }
    if (reset && B.f.mytag.reset_off) return mt_stop("reset-off");
    if (reset && !mt_reset_down(j)) return mt_stop("reset-finger");
    if (atomic_load(&g_dry)) return mt_stop("dry");
    g_pressed = 0;
    const int64_t limit = now() + 52 * MS; /* the mod rescues by itself at 60 */
    g_mt_down = reset ? 4 : 3;
    int ok = press_down(-1, 0, checked);
    g_mt_down = 0;
    if (!g_pressed) return mt_stop("down-veto");
    if (!ok) mt_stop("x-down");
    ok = ok && mt_follow(j, p, &path, limit, 0, 0, "down-timeout");
    if (reset) {
        const int64_t start = now(), until = start + 1030 * MS;
        atomic_store(&mt_reset_since, start);
        while (ok && now() < until && mt_reset_down(j)) {
            ok = mt_look(j, NULL) && mt_pointer(p, &path, 1) &&
                 (__atomic_load_n(&S->pr_down, __ATOMIC_ACQUIRE) == 4 || mt_stop("reset-rescued"));
            if (ok) hold(1), IO->nap(5000);
        }
        atomic_store(&mt_reset_since, 0);
        ok = ok && mt_current(j);
    } else if (p->dy) {
        ok = ok && mt_drag(j, p, &path, before, limit);
    } else {
        const int down_action = p->hit.kind == MT_SWITCH || p->hit.kind == MT_AND_KEY || p->hit.kind == MT_OR_KEY;
        ok = ok && mt_held(j, p, &path, down_action ? after : before, limit);
    }
    ok = ok && (reset || now() < limit || mt_stop("hold-timeout")) &&
         (__atomic_load_n(&S->pr_down, __ATOMIC_ACQUIRE) || mt_stop("up-rescued")) && mt_current(j);
    if (!let_go(!ok) || !ok) return mt_stop("x-up");
    const int64_t sent = now();
    while (!mt_mouse(&m, &path, 0) || (m.buttons & SM_FINGER)) {
        if (!mt_current(j)) return 0;
        if (now() - sent >= 120 * MS) return mt_stop("up-timeout");
        IO->nap(1000);
    }
    if (p->hit.kind == MT_BPM) {
        if (br_read(&B, mt_detail) != BR_GOOD) return mt_stop("bpm-read");
        return (B.view == BV_FILTER && !B.f.page) || mt_stop("bpm-tab");
    }
    if (reset) return mt_look(j, NULL);
    if (p->dy) return mt_look(j, before);
    /* MouseInputSource can be up just before the release callback runs. */
    do {
        if (!mt_look(j, NULL)) return 0;
        const mt_choices got = mt_selected(&B.f.mytag);
        if (!memcmp(&got, after, sizeof got)) return 1;
        if (memcmp(&got, before, sizeof got)) return mt_stop("unexpected-change");
        IO->nap(2000);
    } while (now() - sent < 80 * MS);
    return mt_stop("unchanged");
}
/* Preserve FIFO, including repeated toggles. When moving the list anyway,
 * fit the longest possible prefix of subsequent taps in the same window.
 * A later tap outside it tells us which edge to favour. Q.mu held. */
static mt_goal mt_queued(mt_hit hit)
{
    mt_goal goal = mt_window(hit.row);
    for (unsigned k = 1; k < MQ.count && hit.kind == MT_TAG; k++) {
        const mt_hit h = MQ.jobs[(MQ.head + k) % NS_TAPS].hit;
        if (h.kind == MT_MASTER || h.kind == MT_BPM || h.kind == MT_RESET) break;
        if (h.kind != MT_TAG || h.group != hit.group) continue;
        const mt_goal next = mt_window(h.row);
        if (next.low > goal.high) { goal.dir = 1; break; }
        if (next.high < goal.low) { goal.dir = -1; break; }
        if (next.low > goal.low) goal.low = next.low;
        if (next.high < goal.high) goal.high = next.high;
    }
    return goal;
}
static int mt_step(int top, int row, mt_goal goal)
{
    const mt_goal a = mt_window(row);
    if (top >= a.low && top <= a.high) return 0;
    int to = goal.dir > 0 ? goal.high : goal.dir < 0 ? goal.low : (goal.low + goal.high) / 2;
    int delta = to - top;
    if (delta > MT_ADVANCE) return MT_ADVANCE;
    if (delta < -MT_BACK) return -MT_BACK;
    /* Never ask the row to distinguish a tiny move from a click. */
    if (delta > -12 && delta < 12) return delta > 0 ? 12 : -12;
    return delta;
}
typedef struct { ea viewport; int top; int64_t since; } mt_rest;
typedef struct { mt_rest list[4]; } mt_run;
/* Each stroke has its own full before, held and after checks. Share only
 * the verified read-back for planning, and the still time of that list. */
static int mt_one(mt_run *run, const mt_job *j, mt_hit hit, mt_goal goal,
                  const mt_choices *before, const mt_choices *after)
{
    const int x = 20 + 315 * hit.group;
    const int64_t end = now() + 3000 * MS;
    int strokes = 0, retries = 0;
    const char *timeout = "list-timeout";
    mt_rest *rest = run->list + hit.group;
    while (now() < end) {
        if (!mt_current(j)) return 0;
        const br_mytag *p = &B.f.mytag;
        const br_mt_group *g = p->group + hit.group;
        mt_point a = { .hit = hit };
        switch (hit.kind) {
        case MT_BPM: a.x = 90, a.y = 93, a.target = p->bar; break;
        case MT_RESET: a.x = 1193, a.y = 90, a.target = p->reset; break;
        case MT_SWITCH: a.x = x + 130, a.y = 153, a.target = g->heading; break;
        case MT_AND_KEY: case MT_OR_KEY:
            a.x = x + (hit.kind == MT_OR_KEY ? 249 : 137), a.y = 222, a.target = g->rule[hit.kind == MT_OR_KEY];
            break;
        case MT_TAG: {
            if (hit.row < 0 || hit.row >= g->n) return mt_stop("target-row");
            uint8_t dragging;
            int top;
            double speed;
            const struct sm_vec pos[] = { { g->viewport + MT_TOP, &top, 4 }, { g->viewport + MT_DRAG, &dragging, 1 },
                                          { g->viewport + MT_VELOCITY, &speed, 8 } };
            const int limit = g->n * MT_ROWH - MT_PIXELS;
            if (!sm_rdv(pos, 3)) return mt_stop("viewport-read");
            mt_last_top = top;
            if (!isfinite(speed)) return mt_stop("velocity");
            if (top < 0 || top > (limit > 0 ? limit : 0) || dragging > 1) return mt_stop("viewport-range");
            a.dy = -mt_step(top, hit.row, goal);
            /* Re-read the actual top after the last lift. Intermediate
             * drags still run back-to-back. Never wait for v to decay. */
            if (dragging) rest->since = 0;
            else if (!rest->since || rest->viewport != g->viewport || rest->top != top)
                *rest = (mt_rest){ g->viewport, top, now() };
            const int settle = !strokes ? 16 : a.dy ? 0 : 4;
            if (dragging || now() - rest->since < settle * MS) {
                timeout = dragging ? "drag-timeout" : "rest-timeout";
                breathe();
                continue;
            }
            a.x = x + 130, a.target = g->viewport, a.top = top, a.speed = speed;
            if (!a.dy) {
                a.y = 268 + hit.row * MT_ROWH + MT_ROWH / 2 - top;
            } else {
                if (strokes >= 24) return mt_stop("stroke-limit");
                a.y = a.dy < 0 ? MT_START_UP : MT_START_DOWN;
            }
            break;
        }
        default: return mt_stop("action");
        }
        timeout = "list-timeout";
        const int r = mt_stroke(j, &a, before, after);
        if (r == MT_REAIM) {
            if (++retries > 5) return 0;
            rest->since = 0;
            mt_failure = NULL;
            continue;
        }
        if (!r || !a.dy) return r;
        rest->since = 0;
        strokes++, mt_drags++, retries = 0;
    }
    return mt_stop(timeout);
}
/* Collect every visible difference, including on the way to the first
 * extreme. Sweep to the other, advancing as far as the next unserved
 * row permits. Compare routes in strokes: the reaches are asymmetric.
 * The planned tops are only aims. mt_one always measures the real list. */
typedef struct { int row[BR_MT_ITEMS], top[BR_MT_ITEMS], n; } mt_route;
static int mt_plan(mt_route *r, const mt_job *j, int group, int dir)
{
    const br_mt_group *g = B.f.mytag.group + group;
    const int limit = g->n * MT_ROWH - MT_PIXELS;
    int top = g->top;
    uint8_t todo[BR_MT_ITEMS];
    for (int i = 0; i < g->n; i++) todo[i] = j->before.chosen[group][i] != j->after.chosen[group][i];
    r->n = 0;
    int strokes = 0;
    for (;;) {
        int next = -1;
        for (int i = 0; i < g->n; i++) {
            const int row = dir > 0 ? i : g->n - 1 - i;
            if (!todo[row]) continue;
            const mt_goal w = mt_window(row);
            if (top >= w.low && top <= w.high) {
                r->row[r->n] = row, r->top[r->n++] = top;
                todo[row] = 0;
            } else if (next < 0) next = row;
        }
        if (next < 0) return strokes;
        mt_goal w = mt_window(next);
        w.dir = dir;
        top += mt_step(top, next, w);
        if (top < 0) top = 0;
        if (top > limit) top = limit;
        strokes++;
    }
}
static int mt_apply(mt_run *run, const mt_job *j, mt_goal goal, int shared)
{
    if (now() - j->at > 4500 * MS) return mt_stop("queue-age");
    if (!mt_current(j)) return 0;
    if (!shared && !mt_look(j, &j->before)) return 0;
    if (j->hit.kind != MT_MASTER) return mt_one(run, j, j->hit, goal, &j->before, &j->after);
    mt_route plan[4], reverse;
    for (int i = 0; i < 4; i++) {
        const br_mt_group *g = B.f.mytag.group + i;
        const int forward = mt_plan(plan + i, j, i, 1);
        const int back = mt_plan(&reverse, j, i, -1);
        if (back < forward || (back == forward && 2 * g->top > g->n * MT_ROWH - MT_PIXELS)) plan[i] = reverse;
    }
    mt_choices v = j->before;
    const int64_t end = now() + 15000 * MS;
    for (int i = 0; i < 4; i++) {
        const mt_route *r = plan + i;
        for (int l = 0; l < r->n; l++) {
            const int k = r->row[l];
            mt_choices after = v;
            after.chosen[i][k] ^= 1;
            const mt_goal a = { r->top[l], r->top[l], 0 };
            if (now() >= end) return mt_stop("master-timeout");
            if (!mt_one(run, j, (mt_hit){ MT_TAG, i, k }, a, &v, &after)) return 0;
            v = after;
        }
    }
    return !memcmp(&v, &j->after, sizeof v) || mt_stop("master-plan");
}
static void mt_work(void)
{
    mt_run run = { 0 };
    uint32_t next = 0;
    for (int turn = 0; turn < NS_TAPS; turn++) {
        ns_contact c;
        pthread_mutex_lock(&Q.mu);
        if (!MQ.count || (turn && (MQ.jobs[MQ.head].ticket != next || Q.ask || Q.hear ||
                                   ns_head(&S->touch.stock, &c) || ns_head(&S->thumbs, &c)))) {
            pthread_mutex_unlock(&Q.mu);
            return;
        }
        const mt_job j = MQ.jobs[MQ.head];
        const mt_goal goal = mt_queued(j.hit);
        pthread_mutex_unlock(&Q.mu);
        R_id = j.id, R_requested = j.at;
        hold(1);
        mt_failure = NULL;
        mt_detail[0] = 0, mt_drags = 0, mt_last_top = -1;
        const int ok = mt_apply(&run, &j, goal, turn != 0);
        hold(0);
        R_id = 0, R_requested = 0;
        next = 0;
        pthread_mutex_lock(&Q.mu);
        if (atomic_load(&mt_first) == j.ticket) {
            if (!ok) mt_clear();
            else {
                MQ.head = (MQ.head + 1) % NS_TAPS;
                if (!--MQ.count && j.hit.kind != MT_RESET && j.hit.kind != MT_BPM) MQ.until = now() + 90 * MS;
                atomic_store(&mt_first, MQ.count ? MQ.jobs[MQ.head].ticket : 0);
                if (MQ.count && j.hit.kind == MT_TAG) {
                    const mt_job *q = MQ.jobs + MQ.head;
                    if (q->hit.kind == MT_TAG && ns_same(q->id, j.id) && !memcmp(&j.after, &q->before, sizeof j.after))
                        next = q->ticket;
                }
            }
        }
        pthread_mutex_unlock(&Q.mu);
        static int lines;
        const long long ms = (now() - j.at) / MS;
        if (!ok) say("MY TAG: %d group %d row %d: stopped %s after %lld ms (drags=%d top=%d)%s%s",
                     j.hit.kind, j.hit.group, j.hit.row, mt_failure, ms, mt_drags, mt_last_top,
                     mt_detail[0] ? " " : "", mt_detail);
        else if (lines++ < 120) say("MY TAG: %d group %d row %d: read back after %lld ms",
                                    j.hit.kind, j.hit.group, j.hit.row, ms);
        if (!next) return;
    }
}
