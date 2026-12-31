/* SPDX-License-Identifier: GPL-3.0-only
 * Included by brmodel.c for MY TAG. One look, under br_read's two-look check.
 * Both the widget and the state have to be ready: EP147 updates them separately. */
static int mt_ptr(ea a) { return a >= 0x10000 && a < (1ull << 48) && !(a & 7); }

typedef struct { ea at, vt, parent; int x, y, w, h; } mt_part;
/* Read siblings together. When following the holder's children use that same
 * snapshot, so even a changed child count can't overrun the one box below. */
static int mt_parts(const mt_part *p, int n, comp *last)
{
    uint8_t bytes[5][COMP_SIZE];
    br_vec v[5];
    if (n < 1 || n > 5) return 0;
    for (int i = 0; i < n; i++) {
        if (!mt_ptr(p[i].at)) return 0;
        v[i] = (br_vec){ p[i].at, bytes[i], COMP_SIZE };
    }
    if (!all(v, n)) return 0;
    comp c;
    for (int i = 0; i < n; i++, p++)
        if (!comp_of(p->at, bytes[i], &c) || c.vt != p->vt || c.par != p->parent || !c.vis ||
            c.x != p->x || c.y != p->y || c.w != p->w || c.h != p->h) return 0;
    if (last) *last = c;
    return 1;
}

/* Require a real terminator. In particular a failed read beyond a page boundary
 * must not turn a prefix, possibly half a Cyrillic character, into a name.
 * 1 a name, 0 not yet, -1 longer than our room: that does not mend by waiting. */
static int mt_utf8(char *name)
{
    const uint8_t *p = (const uint8_t *)name;
    size_t i = 0;
    while (i < BR_MT_NAME) {
        const unsigned a = p[i++];
        if (!a) { memset(name + i, 0, BR_MT_NAME - i); return 1; }
        if (a < 0x80) continue;
        if (a < 0xc2 || a > 0xf4) return 0;
        const unsigned n = a < 0xe0 ? 1 : a < 0xf0 ? 2 : 3;
        if (i + n > BR_MT_NAME) return -1;
        if ((a == 0xe0 && p[i] < 0xa0) || (a == 0xed && p[i] >= 0xa0) ||
            (a == 0xf0 && p[i] < 0x90) || (a == 0xf4 && p[i] >= 0x90)) return 0;
        for (unsigned j = 0; j < n; j++) if ((p[i++] & 0xc0) != 0x80) return 0;
    }
    return -1;
}
static int mt_names(br_vec *v, int n)
{
    for (int i = 0; i < n; i++) {
        if (v[i].at < 0x10000 || v[i].at >= (1ull << 48)) return 0;
        const uint32_t room = 4096 - (uint32_t)(v[i].at & 4095);
        v[i].n = room < BR_MT_NAME ? room : BR_MT_NAME;
    }
    if (batch_many(v, n, 1) != n) return 0;
    br_vec tails[2 + BR_MT_ITEMS];
    int more = 0;
    for (int i = 0; i < n; i++) {
        const uint32_t k = v[i].n;
        char *name = v[i].to;
        if (k < BR_MT_NAME && !memchr(name, 0, k))
            tails[more++] = (br_vec){ v[i].at + k, name + k, BR_MT_NAME - k };
    }
    if (more && batch_many(tails, more, 1) != more) return 0;
    for (int i = 0; i < n; i++) {
        const int u = mt_utf8(v[i].to);
        if (u != 1) return u;
        title_compose(v[i].to);
    }
    return 1;
}

static int mt_group(ea page, ea widget, ea state, int slot, br_mt_group *g, char *why)
{
    ea parts[3], buttons[2], check[2], holder, model, vp;
    uint8_t data[MT_ID_COPY + 4];
    const mt_part column = { widget, VT_MT_GROUP, page, 20 + 315 * slot, 0, 305, 684 };
    if (!mt_parts(&column, 1, NULL) || !mt_ptr(state) ||
        !br_rd(widget + MT_CHECK, parts, sizeof parts) || !br_rd(state, data, sizeof data) ||
        Q(data + MT_VALID) != VT_MT_VALID || U(data) != U(data + MT_ID_COPY)) NO("MY TAG group %d changes", slot);
    const ea heading = parts[0], rule = parts[1], list = parts[2];
    const mt_part layout[] = {
        { heading, VT_MT_CHECK, widget, 0, 16, 305, 42 },
        { rule, VT_MT_RULE, widget, 81, 79, 224, 54 },
        { list, VT_MT_LIST, widget, 0, 152, 295, MT_PIXELS }
    };
    if (!mt_parts(layout, 3, NULL)) NO("MY TAG group %d layout", slot);
    const br_vec widgets[] = { { heading + MT_IMAGE, check, sizeof check }, { rule + MT_AND, buttons, sizeof buttons },
                               { list + MT_HOLDER, &holder, 8 } };
    if (!all(widgets, 3)) NO("MY TAG group %d controls", slot);
    const mt_part details[] = {
        { check[0], VT_MT_IMAGE, heading, 0, 8, 30, 30 },
        { check[1], VT_LABEL, heading, 32, 0, 273, 42 },
        { buttons[0], VT_TOGGLES, rule, 0, 0, 112, 54 },
        { buttons[1], VT_TOGGLES, rule, 112, 0, 112, 54 },
        { holder, VT_MT_HOLDER, list, 0, 0, 295, MT_PIXELS }
    };
    comp parent, box;
    if (!mt_parts(details, 5, &parent) || parent.n != 1 || kids_get(&parent, &box) != 1 ||
        box.vt != VT_MT_BOX || box.par != holder || !box.vis || box.x || box.y || box.w != 295 || box.h != MT_PIXELS)
        NO("MY TAG list %d is missing", slot);
    uint8_t unchecked;
    uint32_t and_on, or_on, rows[2];
    ea caption;
    const br_vec controls[] = {
        { check[0] + MT_UNCHECKED, &unchecked, 1 }, { check[1] + LB_TEXT, &caption, 8 },
        { buttons[0] + TG_STATE, &and_on, 4 }, { buttons[1] + TG_STATE, &or_on, 4 },
        { box.at + MT_MODEL, &model, 8 }, { box.at + MT_VP, &vp, 8 }, { box.at + MT_ROWS, rows, sizeof rows }
    };
    if (!all(controls, 7) || !mt_ptr(model) || !mt_ptr(vp)) NO("MY TAG list %d cannot be read", slot);
    g->state = state, g->heading = heading, g->viewport = vp;
    memcpy(g->rule, buttons, sizeof buttons);
    g->id = U(data), g->on = data[MT_ON];
    const uint32_t any = U(data + MT_ANY);
    if (g->on > 1 || unchecked != 1 - g->on || any > 1 || or_on != any || and_on != 1 - any)
        NO("MY TAG group %d buttons disagree", slot);
    g->any = (uint8_t)any;
    ea source, owner;
    ea vt[2], vp_parent;
    const br_vec links[] = {
        { model, vt, 8 }, { model + MT_SOURCE, &source, 8 }, { vp, vt + 1, 8 }, { vp + MT_OWNER, &owner, 8 },
        { vp + MT_DRAG, &g->dragging, 1 }, { vp + MT_TOP, &g->top, 4 }, { vp + 0x18, &vp_parent, 8 }
    };
    if (!all(links, 7) || vt[0] != VT_MT_MODEL || source != state + MT_ITEMS || vt[1] != VT_MT_VP || vp_parent != box.at ||
        owner != box.at || rows[1] != MT_ROWH || g->dragging > 1) NO("MY TAG list %d has changed", slot);

    const ea b = Q(data + MT_VECTOR), e = Q(data + MT_VECTOR + 8), cap = Q(data + MT_VECTOR + 16);
    if ((b && !mt_ptr(b)) || (!b && cap) || b > e || e > cap || cap >= (1ull << 48) ||
        (e - b) % MT_ITEM_SIZE || (cap - b) % MT_ITEM_SIZE || (e - b) / MT_ITEM_SIZE != rows[0])
        NO("MY TAG list %d bounds", slot);
    if (rows[0] > BR_MT_ITEMS) NO("MY TAG list %d has %u tags", slot, rows[0]);
    g->n = (int)rows[0], g->items = b;
    const int limit = g->n * MT_ROWH - MT_PIXELS;
    if (g->top < 0 || g->top > (limit > 0 ? limit : 0)) NO("MY TAG list %d scroll", slot);
    uint8_t raw[BR_MT_ITEMS * MT_ITEM_SIZE];
    if (g->n && !br_rd(b, raw, (size_t)(e - b))) NO("MY TAG list %d items", slot);
    char label[BR_MT_NAME];
    br_vec names[2 + BR_MT_ITEMS] = { { Q(data + MT_NAME), g->name, 0 }, { caption, label, 0 } };
    for (int i = 0; i < g->n; i++) {
        const uint8_t *r = raw + i * MT_ITEM_SIZE;
        br_mt_item *it = &g->item[i];
        it->id = U(r), it->chosen = r[MT_CHOSEN];
        if (it->chosen > 1) NO("MY TAG list %d choice", slot);
        g->chosen += it->chosen;
        names[2 + i] = (br_vec){ Q(r + MT_TEXT), it->name, 0 };
    }
    const int named = mt_names(names, 2 + g->n);
    if (named < 0) NO("MY TAG list %d has a longer name than ours", slot);
    if (!named || strcmp(label, g->name)) NO("MY TAG list %d names", slot);
    return BR_GOOD;
}

static uint64_t mt_hash(uint64_t h, const void *data, size_t n)
{
    const uint8_t *p = data;
    for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 1099511628211ull;
    return h;
}
static uint64_t mt_identity(uint64_t h, uint32_t id, const char *name)
{
    return mt_hash(mt_hash(h, &id, sizeof id), name, strlen(name) + 1);
}
static int mt_read(ea view, ea page, br_mytag *out, char *why)
{
    ea tabs, bar, parent, buffer, reset, group[BR_MT_GROUPS], state[BR_MT_GROUPS];
    uint32_t index;
    uint16_t flags;
    const br_vec header[] = {
        { view + FV_TABS, &tabs, 8 }, { view + FV_BUFFER, &buffer, 8 }, { view + FV_RESET, &reset, 8 },
        { view + FV_COUNT, &out->tracks, 4 }, { view + FV_WAIT, &out->waiting, 1 }
    };
    if (!all(header, 5) || out->waiting > 1 || out->tracks < -1) NO("MY TAG header changes");
    const mt_part parts[] = {
        { tabs, VT_FTABS, view, 0, 70, 1280, 730 },
        { page, VT_MYTAG, tabs, 0, 46, 1280, 684 },
        { reset, VT_TOGGLES, view, 1136, 70, 114, 40 }
    };
    if (!mt_parts(parts, 3, NULL) || !br_u64(tabs + FT_BAR, &bar) || !mt_ptr(bar) || !br_is(bar, VT_FBAR) ||
        !br_u64(bar + 0x18, &parent) || parent != tabs || !br_u32(bar + FT_INDEX, &index) || index != 1 ||
        !br_rd(reset + 0xc0, &flags, 2))
        NO("MY TAG tab or header changes");
    out->catalog = 14695981039346656037ull;
    out->view = view, out->page = page, out->bar = bar, out->reset = reset;
    out->reset_off = (flags & COMP_OFF) != 0;
    if (!mt_ptr(buffer) || !br_is(buffer, VT_FBUFFER) || !br_rd(buffer + FB_GROUPS, state, sizeof state) ||
        !br_rd(page + MT_GROUPS, group, sizeof group)) NO("MY TAG groups are missing");
    for (int i = 0; i < BR_MT_GROUPS; i++) {
        for (int j = 0; j < i; j++) if (state[i] == state[j] || group[i] == group[j]) NO("MY TAG group repeated");
        br_mt_group *g = out->group + i;
        TRY(mt_group(page, group[i], state[i], i, g, why));
        out->catalog = mt_identity(out->catalog, g->id, g->name);
        out->catalog = mt_hash(out->catalog, &g->n, sizeof g->n);
        if (g->n && !g->id) NO("MY TAG missing group ID");
        for (int j = 0; g->id && j < i; j++) if (out->group[j].id == g->id) NO("MY TAG duplicate group ID");
        for (int j = 0; j < g->n; j++) {
            out->catalog = mt_identity(out->catalog, g->item[j].id, g->item[j].name);
            if (!g->item[j].id) NO("MY TAG missing ID");
            for (int k = 0; k < j; k++) if (g->item[j].id == g->item[k].id) NO("MY TAG duplicate ID");
        }
    }
    return BR_GOOD;
}
