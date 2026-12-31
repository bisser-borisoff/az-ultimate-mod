/* SPDX-License-Identifier: GPL-3.0-only
 * The small windows over the list, drawn (part of browse.c, with its painter, letters and colours). Designs S-A and S-1 to S-6; their places: brwin.h. */
static void stroke(const cv *c, float ox, float oy, float k, const float *p, int n, float w, uint32_t rgb, float a) /* a line of n points, scaled by k, as top.c's */
{
    float x0 = 99, y0 = 99, x1 = 0, y1 = 0;
    for (int i = 0; i < n; i++) x0 = fminf(x0, p[2 * i]), x1 = fmaxf(x1, p[2 * i]), y0 = fminf(y0, p[2 * i + 1]), y1 = fmaxf(y1, p[2 * i + 1]);
    const cv r = clip(c, (int)(ox + (x0 - w) * k), (int)(oy + (y0 - w) * k), (int)(ox + (x1 + w) * k) + 1, (int)(oy + (y1 + w) * k) + 1);
    for (int j = r.y0; j < r.y1; j++) for (int i = r.x0; i < r.x1; i++) {
        const float X = ((float)i + .5f - ox) / k, Y_ = ((float)j + .5f - oy) / k;
        float d = 99;
        for (int s = 0; s + 1 < n; s++) {
            const float ax = p[2 * s], ay = p[2 * s + 1], dx = p[2 * s + 2] + 1e-4f - ax, dy = p[2 * s + 3] - ay;
            float t = ((X - ax) * dx + (Y_ - ay) * dy) / (dx * dx + dy * dy);
            t = t < 0 ? 0 : t > 1 ? 1 : t, d = fminf(d, hypotf(X - ax - t * dx, Y_ - ay - t * dy));
        }
        c->p[j][i] = over(c->p[j][i], rgb, (unsigned)(a * cov((d - w / 2) * k) * 256));
    }
}
static void cross(const cv *c, float cx, float cy, float s, uint32_t k)
{
    static const float a[] = { 5, 5, 19, 19 }, b[] = { 19, 5, 5, 19 };
    const float q = s / 14;
    stroke(c, cx - 12 * q, cy - 12 * q, q, a, 2, 2.2f / q, k, 1), stroke(c, cx - 12 * q, cy - 12 * q, q, b, 2, 2.2f / q, k, 1);
}
static void ctext(const cv *c, int f, int x, int y, int w, int h, const char *s, uint32_t k) { text(c, f, (float)x + (float)w / 2, line((float)y, (float)h, (float)BFONT[f].px), s, k, 0, -.2f, 0); }
static void red(const cv *c, int x, int y, int w, int h) { box(c, x, y, w, h, RND_KEY, 0xdc2f27, 1, 0xc4201a, 1, 0), box(c, x, y, w, h, RND_KEY, 0xffb4a8, .30f, 0xffb4a8, .16f, 1); }
static void switched_off(const cv *c, int x, int y, int w, int h) { box(c, x, y, w, h, RND_KEY, 0x181b20, 1, 0x15181c, 1, 0), box(c, x, y, w, h, RND_KEY, 0xffffff, .07f, 0xffffff, .07f, 1); }
/* a finger is on it, or what it asked for is on its way */
static void held(const cv *c, int x, int y, int w, int h) { box(c, x, y, w, h, RND_KEY, 0xffffff, .20f, 0xffffff, .20f, 0), box(c, x, y, w, h, RND_KEY, 0xffffff, .62f, 0xffffff, .62f, 1.5f); }
/* the card, and the dark edge that parts it from what lies under it, as our message card has it */
static void sheet_card(const cv *c, int x, int y, int w, int h, float r) { rect(c, c->x0, c->y0, c->x1 - c->x0, c->y1 - c->y0, OUT, 1), box(c, x, y, w, h, r, 0x1c1f25, 1, 0x121418, 1, 0), box(c, x, y, w, h, r, 0xffffff, .16f, 0xffffff, .14f, 1); }
static void deck_number(const cv *c, int n, int x, int y, int s, int f) /* 1, 2 blue; 3, 4 white, as on the decks' cards */
{
    const char t[2] = { (char)('0' + n), 0 };
    box(c, x, y, s, s, RND_KEY, n > 2 ? 0xf4f6f9 : 0x3f93fa, 1, n > 2 ? 0xdde2e9 : 0x2a80f1, 1, 0);
    text(c, f, (float)x + (float)s / 2, line((float)y, (float)s, (float)BFONT[f].px), t, 0x04101f, 0, 0, 0);
}
static void on_air(const cv *c, int right, int y) { box(c, right - 62, y, 62, 20, RND_TAG, 0xe01414, 1, 0xe01414, 1, 0), text(c, D13B, (float)right - 31, line((float)y, 20, 13), "ON AIR", 0xffffff, 0, .2f, 0); }

enum { SKY = Y(BW_KY) };
#define SHEET_X(m) ((m)->menu_n < 0 ? 8 : 104)
/* its place in the picture: x y w h; w 0: no window */
static br_rect win_place(const br_model *m)
{
    if (m->keys.up) return (br_rect){ 0, Y(BK_Y0), BR_W, BR_H - Y(BK_Y0) };
    const br_win *w = &m->win;
    const int x = SHEET_X(m);
    if (w->kind == BW_LOAD || w->kind == BW_MENU || w->kind == BW_ASK) return (br_rect){ (short)(x == 104 ? 100 : 0), Y(BW_Y0), (short)(1274 - (x == 104 ? 100 : 0)), BW_Y1 - BW_Y0 };
    if (w->kind == BW_SORT) return (br_rect){ w->x, (short)Y(w->y - 5), (short)(w->w + 12 < 1280 - w->x ? w->w + 12 : 1280 - w->x), (short)(w->h + 18) };
    return (br_rect){ 0, 0, 0, 0 };
}
static void win_deck(const cv *c, const br_screen *s, const br_win *w, int i)
{
    const int d = BW_DECK[i], x = bw_slot(i), is = bw_deck(w, d), off = w->off >> d & 1, at = w->cur == d, plays = is == BD_PLAYS || is == BD_LOCKED, air = w->air >> d & 1;
    if (off) switched_off(c, x, SKY, BW_SLOT, BW_KH);
    else if (is == BD_PLAYS) { /* the track that plays goes when it is pressed */
        if (at) red(c, x, SKY, BW_SLOT, BW_KH);
        else box(c, x, SKY, BW_SLOT, BW_KH, RND_KEY, 0x2a1214, 1, 0x1f0f11, 1, 0), box(c, x, SKY, BW_SLOT, BW_KH, RND_KEY, 0xe03a32, .75f, 0xe03a32, .75f, 1);
    } else if (at) solid(c, x, SKY, BW_SLOT, BW_KH, RND_KEY);
    else button(c, x, SKY, BW_SLOT, BW_KH);
    deck_number(c, d + 1, x + 11, SKY + 16, 42, E26);
    if (off) box(c, x + 11, SKY + 16, 42, 42, RND_KEY, 0x181b20, .62f, 0x15181c, .62f, 0);
    static const char *const IS[] = { "Not loaded", "Paused", "Playing", "Playing", "Loading" };
    const uint32_t ink = off ? 0x5f6773 : plays && !at ? 0xff8378 : at ? 0xffffff : INK;
    const char *name = is == BD_LOCKED ? "Load Lock is on" : s->who[d];
    if (is == BD_EMPTY || is == BD_COMES || !name[0]) text(c, T24, (float)x + 63, line((float)SKY, BW_KH, 24), IS[is], ink, -1, -.36f, 0);
    else {
        text(c, T24, (float)x + 63, line((float)SKY + 9, 30, 24), IS[is], ink, -1, -.36f, 0);
        text(c, W16, (float)x + 63, line((float)SKY + 41, 22, 16), name, off ? 0x5f6773 : at ? 0xffffff : 0xc3cad5, -1, -.1f, (float)(x + BW_SLOT - 9));
    }
    if (air) on_air(c, x + BW_SLOT - 9, SKY + 14);
}
static void win_sort(const cv *c, const br_model *m)
{
    const br_win *w = &m->win;
    const int X = w->x + 6, W = w->w + 2 < 1268 - X ? w->w + 2 : 1268 - X, top = Y(w->y), H = w->h;
    sheet_card(c, X, top + 1, W, H + 6, RND_CARD);
    const cv r = clip(c, X, top + 2, X + W, top + H + 4);
    for (int i = w->top / 52; i < w->n; i++) {
        const int y = top + 4 + i * 52 - w->top;
        if (y >= top + H) break;
        if (i == w->sel) solid(&r, X + 4, y, W - 14, 52, RND_KEY);
        else if (i && i != w->sel + 1) rect(&r, X + 20, y, W - 40, 1, 0xffffff, .07f);
        text(&r, T24, (float)X + 24, line((float)y, 52, 24), w->item[i], i == w->sel ? 0xffffff : INK, -1, -.36f, (float)(X + W - 20));
    }
    if (w->n * 52 > H) { /* there is more of it */
        const int all = w->n * 52, h = (H - 4) * H / all, most = all - H;
        box(c, X + W - 7, top + 6 + (H - 4 - h) * (w->top < most ? w->top : most) / most, 4, h, 2, 0xffffff, .42f, 0xffffff, .42f, 0);
    }
}
static void win_stems(const cv *c, const br_screen *s, const br_win *w)
{
    static const uint32_t stripe[] = {0x22e022, 0xff3030, 0xff33cc, 0x4060ff};
    const int off = w->off & 4, cancel = w->stem_label == BW_STEM_CANCEL;
    const char *label = cancel ? "Cancel Stems" : "Make Stems";
    const int x = w->x, mid = x + w->w / 2;
    if (off) switched_off(c, x, SKY, w->w, BW_KH);
    else button(c, x, SKY, w->w, BW_KH);
    const int left = mid - 13 - (int)lroundf(width(W20, label, -.2f) / 2);
    for (int i = 0; i < 4; i++)
        rect(c, left, SKY + 24 + 7*i, 14, 5, stripe[i], off ? .36f : 1);
    ctext(c, W20, x + 26, SKY, w->w - 26, cancel ? BW_KH : 53, label, off ? 0x5f6773 : INK);
    if (!cancel) ctext(c, W16, x + 26, SKY + 40, w->w - 26, 20, "remote", off ? 0x505661 : 0xa9b1be);
    if (!off && s->held == BT_STEMS) held(c, x, SKY, w->w, BW_KH);
}
static void win_draw(const cv *c, const br_screen *s, const br_model *m)
{
    const br_win *w = &m->win;
    if (w->kind == BW_SORT) { win_sort(c, m); return; }
    const int x = SHEET_X(m), words = x + 20;
    const br_list *l = &m->l[0];
    const br_row *r = l->sel >= l->first && l->sel < l->first + l->n && l->row[l->sel - l->first].held ? &l->row[l->sel - l->first] : NULL;
    sheet_card(c, x, Y(BW_SY), 1268 - x, BW_SH, RND_BOX);
    if (w->kind == BW_ASK) {
        char t[200];
        const char *q = "Create playlist?", *what = t;
        if (w->ask == BQ_DELETE) q = w->history ? "Delete history?" : "Delete playlist?", what = r ? r->title : ""; /* the stock question does not say which one */
        else if (w->ask == BQ_ALL) q = w->history ? "Delete all histories?" : "Delete all playlists?", what = w->history ? "Every history on this USB" : "Every playlist on this USB"; /* deleteAllPlaylist(): of the medium, not only those in this list */
        else if (w->ask == BQ_REMOVE) q = "Remove all tracks?", snprintf(t, sizeof t, l->total == 1 ? "%d track leaves the Tag List" : "%d tracks leave the Tag List", l->total);
        else snprintf(t, sizeof t, l->total == 1 ? "%d track from the Tag List" : "%d tracks from the Tag List", l->total);
        text(c, T24, (float)words, line((float)Y(BW_SY) + 17, 32, 24), q, 0xffffff, -1, -.36f, 0), text(c, T19, (float)words, line((float)Y(BW_SY) + 52, 28, 19), what, 0xc3cad5, -1, -.1f, (float)bw_slot(2) - 16);
        const int cw = BW_XX + BW_XW - bw_slot(3);
        if (w->ask == BQ_CREATE) solid(c, bw_slot(2), SKY, BW_SLOT, BW_KH, RND_KEY); else red(c, bw_slot(2), SKY, BW_SLOT, BW_KH);
        button(c, bw_slot(3), SKY, cw, BW_KH);
        ctext(c, W21, bw_slot(2), SKY, BW_SLOT, BW_KH, "OK", 0xffffff), ctext(c, W21, bw_slot(3), SKY, cw, BW_KH, "Cancel", INK);
        if (s->held == BT_OK) held(c, bw_slot(2), SKY, BW_SLOT, BW_KH);
        if (s->held == BT_CANCEL) held(c, bw_slot(3), SKY, cw, BW_KH);
        return;
    }
    if (w->kind == BW_LOAD) {
        text(c, W20, (float)words, line((float)Y(BW_SY) + 24, 25, 20), "Select Deck", INK, -1, -.2f, 0), text(c, W20, (float)words, line((float)Y(BW_SY) + 49, 25, 20), "To Load", INK, -1, -.2f, 0);
        for (int i = 0; i < 4; i++) { win_deck(c, s, w, i); if (s->held == BT_DECK + BW_DECK[i]) held(c, bw_slot(i), SKY, BW_SLOT, BW_KH); }
    } else {
        static const char *const N[BM_N][2] = { { "Played", "Unplayed" }, { "Remove All Tracks", "Create Playlist" }, { "All Delete", "Delete" } };
        text(c, W20, (float)words, line((float)Y(BW_SY), BW_SH, 20), "Menu", INK, -1, -.2f, 0);
        if (bw_stem_draw(w)) win_stems(c, s, w);
        for (int i = 0; w->stems != BW_STEMS_ONLY && i < 2; i++) {
            const int off = w->off >> i & 1, bx = bw_menu_x(w,i);
            if (off) switched_off(c, bx, SKY, BW_SLOT, BW_KH); else button(c, bx, SKY, BW_SLOT, BW_KH);
            ctext(c, W20, bx, SKY, BW_SLOT, BW_KH, N[w->menu % BM_N][i], off ? 0x5f6773 : INK);
            if (s->held == BT_ITEM1 + i) held(c, bx, SKY, BW_SLOT, BW_KH);
        }
        if (w->menu == BM_TRACK && r) /* which track it is: its row may lie under the sheet. (Playlists: the question says it) */
            text(c, T19, (float)(w->stems == BW_STEMS_ONLY ? w->x+w->w : bw_slot(2)) + 12, line((float)SKY, BW_KH, 19), r->title, 0xc3cad5, -1, -.1f, (float)(w->stems == BW_STEMS_ROW ? bw_slot(3) : BW_XX) - 16);
    }
    if (w->cur == 4 && w->kind == BW_LOAD) solid(c, BW_XX, SKY, BW_XW, BW_KH, RND_KEY); else button(c, BW_XX, SKY, BW_XW, BW_KH);
    cross(c, BW_XX + BW_XW / 2.f, (float)SKY + BW_KH / 2.f, 15, 0xffffff);
    if (s->held == BT_SHUT) held(c, BW_XX, SKY, BW_XW, BW_KH);
}

/* ---- SEARCH's keyboard (Q-A; brkeys.h). Drawn whole when it comes or turns its page, else only the key or the corner that is another ---- */
static void backspace(const cv *c, float cx, float cy, uint32_t k)
{
    static const float o[] = { 9, 5, 21, 5, 21, 19, 9, 19, 3, 12, 9, 5 }, a[] = { 12, 9.5f, 17, 14.5f }, b[] = { 17, 9.5f, 12, 14.5f };
    const float q = 1.35f;
    stroke(c, cx - 12 * q, cy - 12 * q, q, o, 6, 1.7f, k, 1), stroke(c, cx - 12 * q, cy - 12 * q, q, a, 2, 1.7f, k, 1), stroke(c, cx - 12 * q, cy - 12 * q, q, b, 2, 1.7f, k, 1);
}
static br_rect corner_at(int i) { return (br_rect){ i ? 1104 : 16, Y(620), i ? 166 : 176, 80 }; }
static void beside_keys(const cv *c, const br_deck *d, int i, int match) /* a deck beside the keys, for its strip lies under them: the time as the strip counts it, BPM, key */
{
    const int x = i ? 1110 : 24;
    char s[16], a[16], b[16];
    deck_number(c, d->deck + 1, x, Y(626), 30, N20B);
    if (!d->loaded) { text(c, T19, (float)x + 40, line((float)Y(626), 30, 19), "Not loaded", 0x6d7583, -1, -.28f, 0); return; }
    deck_time(d, s, sizeof s), text(c, M31, (float)x + 39, line((float)Y(624), 34, 31), s, INK, -1, -1.24f, 0);
    /* Keep a long key (e.g. C#m) and the extra digit inside corner_at. */
    const int key = d->t && d->t->key[0];
    const float w = key ? width(match ? K19B : K19, d->t->key, 0) : 0;
    const int bw = w > 30 ? (int)(w + 12.5f) : 38;
    float e = (float)x + (d->hundredths ? 31 : 39) - (bw-38);
    if (d->bpm > 1 && d->bpm < 1000) {
        const uint32_t k = d->master ? 0xffa04e : 0xffffff;
        bpm_text(d, a, b), e = text(c, B23, e, line((float)Y(662), 30, 23), a, k, -1, -.46f, 0), e = text(c, B18, e, line((float)Y(662), 30, 23), b, k, -1, -.3f, 0);
    }
    if (!key) return;
    e += d->hundredths ? 6 : 11;
    if (match) box(c, (int)e, Y(665), bw, 24, RND_TAG, 0x1bcb4c, 1, 0x1bcb4c, 1, 0);
    text(c, match ? K19B : K19, e + (float)bw / 2, line((float)Y(665), 24, 19), d->t->key, match ? 0x03240d : d->mt_off ? KEY_MT_OFF : INK, 0, 0, 0);
}
static void keys_draw(const cv *c, const br_keys *k, const br_deck deck[2], const int match[2])
{
    rect(c, c->x0, c->y0, c->x1 - c->x0, c->y1 - c->y0, OUT, 1), box(c, 6, Y(528), 1262, 266, RND_CARD, 0x17191e, 1, 0x0e1014, 1, 0), rim(c, 6, Y(528), 1262, 266, RND_CARD);
    for (int i = 0; i < BK_KEYS; i++) {
        const bk_key q = bk_cap(k->page, i);
        const int y = Y(q.y);
        const uint32_t ink = k->off ? 0x5f6773 : i < BK_TURN || i == BK_BACK ? 0xffffff : INK;
        if (q.x >= c->x1 || q.x + q.w <= c->x0 || y >= c->y1 || y + q.h <= c->y0) continue;
        if (k->off) switched_off(c, q.x, y, q.w, q.h); else button(c, q.x, y, q.w, q.h);
        if (i == BK_BACK) backspace(c, (float)q.x + (float)q.w / 2, (float)y + 37, ink);
        else if (i >= BK_TURN) ctext(c, W20, q.x, y, q.w, q.h, q.cap, ink);
        else ctext(c, W28, q.x, y - (q.cap[0] >= 'a' && q.cap[0] <= 'z' ? 2 : 0), q.w, q.h, q.cap, ink);
        if (k->down >> i & 1) held(c, q.x, y, q.w, q.h);
    }
    for (int i = 0; i < 2; i++) beside_keys(c, &deck[i], i, match[i]);
}
