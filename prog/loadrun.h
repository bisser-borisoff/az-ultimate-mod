/* SPDX-License-Identifier: GPL-3.0-only
 * A change of track: both of a deck's waves (the lane, and the map in its card) go in one picture, the still grey wave standing in their place in that very
 * picture, and the new ones come in one picture. Included into main.c.
 *
 * The lane is the drawing thread's, the card the cards' thread's, on an X connection of its own: so the cards' thread draws every state of a map out of
 * sight, into cells of a picture of its own (the shelf). The drawing thread stages the window background before swapping and reveals it immediately
 * afterwards, as relayout() does with a whole layout. Neither waits for the other: while the cards' thread
 * writes maps the drawing thread leaves a change for the next picture, and while a change is on its way the cards' thread leaves that map alone. */
#define CELL_W 640              /* a cell of the shelf: a card's place across, an LD_* down */
#define CELL_H 142
static _Atomic uint64_t g_next[4], g_show[4]; /* gen << 8 | LD_*: the map of deck k's card, as it is to be and as it is */
static _Atomic unsigned g_busy; /* maps being copied, one bit per deck, all four on relayout */
static _Atomic uint64_t g_cell[4][4]; /* each card's place, each LD_*: what that cell holds (cell_key), 0 nothing */
/* The actual live map in each slot, including changes of side.
 * g_show alone also advances while a deck has no slot. */
static _Atomic uint64_t g_map_key[4];
static Pixmap g_shelf, g_pix;        /* g_pix: the window's background */
static _Atomic int g_shelf_ok;
/* four, here: the small cards, 4 DECK's and 2/4 DECK's: their maps are the same */
static uint64_t cell_key(uint32_t gen, int four, int k) { return (uint64_t)gen << 16 | (unsigned)(four << 8 | (k + 1)); }
static uint64_t show_word(uint32_t gen, int stage) { return (uint64_t)gen << 8 | (unsigned)stage; }
static int slot_deck(int four, int slot)
{
    if (four) return slot;
    int which[2], master[2];
    ns_lights(S, which, master);
    const int k = which[slot];
    return k < 0 || k > 3 ? slot : k;
}
/* where the map of the card in that place lies in the window's picture */
static ar_rect map_at(int four, int slot)
{
    const cd_rect p = four ? CD4_PART[C4_MAP] : CD_PART[CP_MAP];
    const int X = four ? NS4_CARD_X[slot] : slot ? CD_X1 : CD_X0, Y = (four ? NS4_CARD_Y[slot] : CD_Y) - NS_GEO[1].wy;
    return (ar_rect){ X + p.x, Y + p.y, p.w, p.h };
}

/* ---- the cards' thread's side ---- */
/* what the card of deck k is to show in its map; have: the change its track is of. anew: the whole layout out of sight, nothing is held */
static int card_wait(int k, uint32_t have, int anew)
{
    const uint64_t sh = atomic_load(&g_show[k]);
    const uint32_t gen = generation(k);
    if (atomic_load(&g_next[k]) != sh || (uint32_t)(sh >> 8) != gen) {
        if (!anew) return LD_HOLD;
        const int active = gen & NS_NATIVE ? id_active(ns_gate(S, k) & 255) : atomic_load(&g_file[k]);
        return active ? LD_WORDS : LD_EMPTY;
    }
    const int st = (int)(sh & 255);
    return st == LD_LIVE && gen && have != gen ? LD_WORDS : st; /* shown without us: our track is not here yet */
}
/* HOLD protects the map. The other fields still belong to the shown
 * track only if both the card and the picture have this generation. */
static const cd_track *card_details(int k, int wait, const cd_track *t, uint32_t have)
{
    if (!t || have != generation(k)) return NULL;
    if (wait == LD_LIVE) return t;
    return wait == LD_HOLD && have && (atomic_load(&g_show[k]) >> 8) == have ? t : NULL;
}
/* Only a side switch can leave a sibling's shelf copy ready for
 * this slot. A hidden load without that copy cannot overwrite us. */
static int sibling_copy(int sibling)
{
    const uint64_t v = atomic_load(&g_next[sibling]);
    if (v == atomic_load(&g_show[sibling])) return 0;
    const int st = (int)(v & 255);
    return atomic_load(&g_cell[sibling & 1][st]) == cell_key(st == LD_LIVE ? (uint32_t)(v >> 8) : 0, 0, sibling);
}
/* the cells of one card's place: the states with no wave (for this deck and layout), and the new track's map as soon as it is here. c: a card to draw in */
static void card_stage(Display *d, GC g, XImage *im, cd_card *c, int four, int slot, int k, const cd_in *in, const cd_track *t, uint32_t have)
{
    static uint64_t was[4];
    const uint64_t v = (uint64_t)(four << 16 | k << 8) | 1; /* nothing in a map's place tells whether its side shows the deck */
    const cd_rect p = four ? CD4_PART[C4_MAP] : CD_PART[CP_MAP];
    const uint32_t gen = generation(k);
    if (!four && atomic_load(&g_next[k ^ 2]) != atomic_load(&g_show[k ^ 2])) return;
    if (was[slot] != v) {
        for (int st = LD_WORDS; st <= LD_EMPTY; st++) {
            cd_in x = *in;
            x.wait = st, x.wait_ms = 0, x.loaded = 1, x.eject = 0;
            atomic_store(&g_cell[slot][st], 0);
            FILM(film_step(FC_CELL, slot, &x, NULL, four, 0));
            cd_map_cell(c, &x, NULL, four);
            XPutImage(d, g_shelf, g, im, p.x, p.y, slot * CELL_W, st * CELL_H, p.w, p.h);
        }
        XSync(d, False);
        FILM(film_cards_done());
        for (int st = LD_WORDS; st <= LD_EMPTY; st++) atomic_store(&g_cell[slot][st], cell_key(0, four, k));
        was[slot] = v;
    }
    if (atomic_load(&g_next[k]) != atomic_load(&g_show[k])) return;
    if (gen && have == gen && t->have && in->loaded && atomic_load(&g_cell[slot][LD_LIVE]) != cell_key(gen, four, k) && atomic_load(&g_show[k]) != show_word(gen, LD_LIVE)) {
        cd_in x = *in;
        x.wait = LD_LIVE;
        atomic_store(&g_cell[slot][LD_LIVE], 0);
        FILM(film_step(FC_CELL, slot, &x, t, four, 0); film_cards_done());
        cd_map_cell(c, &x, t, four);
        XPutImage(d, g_shelf, g, im, p.x, p.y, slot * CELL_W, LD_LIVE * CELL_H, p.w, p.h);
        XSync(d, False);
        atomic_store(&g_cell[slot][LD_LIVE], cell_key(gen, four, k));
    }
}

/* ---- the drawing thread's side ---- */
static unsigned g_due; /* decks whose card's map changes with the picture on its way */
/* 0: not in this picture (the cards' thread is writing), ask again at the next */
static int load_ask(int i, uint32_t gen, int stage)
{
    const unsigned n = atomic_load(&g_cards);
    if (n && (int)(n & 7) != g_decks) return 0; /* the window's picture holds the other layout by now */
    const uint64_t had = atomic_load(&g_next[i]);
    atomic_store(&g_next[i], show_word(gen, stage));
    if (!(g_due >> i & 1) && (atomic_load(&g_busy) >> i & 1)) { atomic_store(&g_next[i], had); return 0; }
    g_due |= 1u << i;
    return 1;
}
static int slot_of(int deck)
{
    const int four = ns_small(g_decks);
    for (int s = 0; s < (four ? 4 : 2); s++) if (slot_deck(four, s) == deck) return s;
    return -1;
}
static int card_ready(int i, uint32_t gen, int stage)
{
    const int s = S->whole ? slot_of(i) : -1;
    return s < 0 || atomic_load(&g_cell[s][stage]) == cell_key(stage == LD_LIVE ? gen : 0, ns_small(g_decks), i);
}
/* Prepare the copies and coordinates BEFORE either surface is visible.
 * EGL and the parent window share W.d. Only the clears and a single
 * server acknowledgement remain after swapping. Never grab the server.
 * A hidden frame has no swap but still updates the backing pixmap. */
static int load_present(int swap)
{
    static GC gc;
    ar_rect reveal[4];
    int slots[4];
    uint64_t keys[4];
    int n = 0;
    if (!g_due) return !swap || swap_buffers();
    const int four = ns_small(g_decks);
    for (int i = 0; i < 4; i++) {
        if (!(g_due >> i & 1)) continue;
        /* A shelf copy can cover Cancel. Only this deck needs a fresh card and frame. */
        revoke_wave(i);
        const uint64_t v = atomic_load(&g_next[i]);
        const int st = (int)(v & 255), s = S->whole && atomic_load(&g_shelf_ok) ? slot_of(i) : -1;
        if (s < 0 || atomic_load(&g_cell[s][st]) != cell_key(st == LD_LIVE ? (uint32_t)(v >> 8) : 0, four, i)) continue;
        XGCValues x = { .graphics_exposures = False };
        if (!gc) gc = XCreateGC(W.d, W.w, GCGraphicsExposures, &x);
        if (!gc) return 0;
        const ar_rect r = map_at(four, s);
        XCopyArea(W.d, g_shelf, g_pix, gc, s * CELL_W, st * CELL_H, (unsigned)r.w, (unsigned)r.h, r.x, r.y);
        FILM(film_pending.reveal[s] = st + 1);
        slots[n] = s;
        keys[n] = st == LD_LIVE ? cell_key((uint32_t)(v >> 8), four, i) : 0;
        reveal[n++] = r;
    }
    if (n && swap) XFlush(W.d); /* let X do the copies while EGL swaps */
    if (swap && !swap_buffers()) return 0;
    for (int i = 0; i < n; i++) {
        const ar_rect r = reveal[i];
        XClearArea(W.d, W.w, r.x, r.y, (unsigned)r.w, (unsigned)r.h, False);
    }
    if (n) XSync(W.d, False);
    for (int i = 0; i < n; i++) atomic_store(&g_map_key[slots[i]], keys[i]);
    for (int i = 0; i < 4; i++) if (g_due >> i & 1) atomic_store(&g_show[i], atomic_load(&g_next[i]));
    g_due = 0;
    return 1;
}
static void load_commit(void) { if (!load_present(0)) g_quit = 1; }
