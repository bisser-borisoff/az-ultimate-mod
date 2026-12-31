/* stock_map.h: the live controls of the stock WAVEFORM screen of EP147 (XDJ-AZ fw 2.00, md5 8daa1de5...):
 * where each one is on the screen now, whether a tap there reaches it, and the state to read before and after.
 *
 * Read only. Every read goes through br_rd() (browse_map.h) or sm_rdv(), so the same code runs in another process
 * (process_vm_readv) or inside EP147 on its message thread. Everything starts at a fixed global: no heap search.
 * How each offset was found and how sure it is: report.md.
 *
 * Use:  static struct sm_tree t, spare;              the component tree, one picture
 *       if (sm_read(&t) && sm_view_is(&t, "WaveformView")) {
 *           struct sm_ctl c = sm_find(&t, SM_EJECT, deck);
 *           if (sm_why_not(&t, &c) == SM_OK && sm_still(&t, &spare)) tap(c.x, c.y);   then look again: report.md, part 3
 *       } */
#ifndef STOCK_MAP_H
#define STOCK_MAP_H
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "browse_map.h"

/* n (at most SM_VEC) small reads in one system call: 1 = all came back whole. The user of this header supplies it. */
#define SM_VEC 512
struct sm_vec {
    ea at;
    void *to;
    uint32_t n;
};
int sm_rdv(const struct sm_vec *v, int n);

/* ---- globals */
#define SM_G_MODS  0x4044ae8 /* juce::ModifierKeys::currentModifiers, u32: 0x70 = a mouse button (a finger) is down */
#define SM_G_MODAL 0x4044a78 /* juce::ModalComponentManager*: +0x28 s32 how many modal components (0) */
#define SM_G_DESKTOP 0x4044c48 /* juce::Desktop*: +0x30 the mouse sources, each +0x18 OwnedArray, +0x28 u32 its buttons */
#define SM_FINGER  0x70

/* ---- juce::Component (its first 0xc8 bytes) */
#define JC_NAME   0x08 /* String */
#define JC_ID     0x10 /* String componentID: EP147 keeps a button's name here ("eject", "zoomBtn") */
#define JC_PARENT 0x18
#define JC_BOUNDS 0x20 /* s32 x, y, w, h in the parent */
#define JC_TRANSF 0x38 /* AffineTransform*: 0 in the stock screen */
#define JC_KIDS   0x40 /* Component*[], back to front; count s32 at +0x50 */
#define JC_NKIDS  0x50
#define JC_FLAGS  0xc0 /* u16 */
#define JC_SIZE   0xc8
#define JF_VISIBLE  0x0002
#define JF_NOCLICKS 0x0008 /* setInterceptsMouseClicks(false, ...) */
#define JF_KIDCLICK 0x0010 /* ... (..., true): its children still get theirs */
#define JF_DISABLED 0x1000

#define JL_TEXT  0x170 /* juce::Label and what is made from it: the text, a String */

/* ---- gui::ToggleImagesButton (a juce::Button) */
#define VT_TIB    0x2cd9780
#define TB_IMAGE  0x1e0 /* s32 which picture set shows: the button's state (2 DECK lit, SMART CUE on, arrow direction) */
#define TB_SETS   0x1f8 /* s32 how many sets */
#define TB_HOLDMS 0x204

/* ---- gui::waveform::WaveformView (br_view() gives it while its name is "WaveformView") */
#define VT_WAVEVIEW  0x2d61ae0
#define WV_SHOWN  0x210 /* object: +0xf0 / +0xf4 u32 the deck (0..3) shown on the left / right in 2/4 DECK */
#define WV_MGR    0x220 /* DeckStateInfoManager: {DeckStateInfo*, count*} of decks 1 to 4 */
#define WV_MODE   0x3a8 /* u32 0 = 2 DECK, 1 = 2/4 DECK, 2 = 4 DECK */
#define WV_EJECTQ 0x3d0 /* OkCancelPopupWidget: "UNLOAD TRACK? (DECK No.n)"; its componentID is n */
#define WV_HEADER 0x3e8 /* status_area::waveform::StatusAreaWidget: +0xf0 the settings buttons, +0xf8 info */
#define WV_PADS   0x400
#define WV_PLAYERS 0x408
#define WV_FX     0x410 /* FxWidget: +0x140 knob, +0x148 FxBodyWidget (+0x148 ZOOM, +0x150 GRID) */
#define WV_TRAY   0x428 /* DeckInfoFieldWidget */
#define WV_LINKINFO 0x438
#define WV_GRID   0x440 /* GridAdjustMenuWidget */

/* the header's settings buttons: members of WaveformSettingButtonWidget */
#define SB_PLAYMODE 0xc8
#define SB_SMARTCUE 0xd0
#define SB_AHOTCUE  0xd8
#define SB_ACUE     0xe0
#define SB_2DECK    0xe8
#define SB_24DECK   0xf0
#define SB_4DECK    0xf8

/* the tray */
#define TR_FIELD2 0x128 /* DeckInfo2DeckFieldWidget: +0xd8 + 8 d the deck panels */
#define TR_FIELD4 0x130 /* DeckInfo4DeckFieldWidget: +0xe8 + 8 d */
#define TR_KNOB4  0x148
#define TR_KNOB2  0x150
#define TR_X4     0xe8  /* s32 the 4 DECK knob's x: +0xe8 (46) while closed, +0xec (217) while open */
#define TR_X2     0x100 /* s32 the 2 DECK knob's x: +0x100 (46) while closed, +0x104 (172) while open */
/* a deck's panel: DeckInfo2DeckWidget / DeckInfo4DeckWidget */
#define VT_DI2 0x30af430
#define VT_DI4 0x30af900
#define DI_DECK   0xd0
#define DI2_PANEL 0x1f0
#define DI2_KEYW  0x210
#define DI2_EJECT 0x218
#define DI4_PANEL 0x1b0
#define DI4_KEYW  0x1b8
#define DI4_EJECT 0x1d8
#define KW_LABEL  0x140
#define KW_ARROW  0x148
/* gui::performance::KeyShiftWidget: its Component is at +0x70 */
#define KS_KEYSTATE 0x40
#define KS_MINUS  0x50 /* KeyShiftButtonWidget, Component at +0x160 */
#define KS_PLUS   0x58
#define KS_RESET  0x60 /* KeyShiftResetButtonWidget, Component at +0x3d0 */
#define KS_COMP   0x70
#define FX_KNOB   0x140
#define FX_BODY   0x148
#define FX_X      0xd8 /* s32 the body's x: +0xd8 while closed, +0xdc while open */

/* ---- DeckStateInfo: one per deck; each member below is a pointer to the state object of that name */
#define DS_UTILITY  0x1010 /* UtilitySetting: +0x18c u32 the Remain/Time setting, +0x19c u32 1 = LOAD/EJECT LOCK */
#define DS_LOAD     0x1050 /* LoadState: see sm_loadstate() */
#define DS_BEATSYNC 0x1070
#define DS_BPM      0x1080
#define DS_KEY      0x1090 /* KeyState: +0xa0 u8 MASTER TEMPO, +0xa1 u8 KEY SYNC, +0xb8 double the key shift as a pitch ratio, \
                              +0xc8 u8 one semitone up is possible, +0xc9 u8 down */
#define DS_ONAIR    0x10a0
#define DS_QUANTIZE 0x10d0 /* QuantizeState: +0xbc u8 enabled, +0xc0 u32 beat value 1..4 */
#define VT_QUANTIZE 0x3195620
#define DS_TEMPO    0x10e0 /* TempoState: +0xa0 u32 range 0..3, +0xa4 float slider -1..1, +0xa8 u8 */
#define DS_TIME     0x10f0
#define DS_REMAIN   0x1100 /* TimeRemainState: +0xb0 u8 1 = REMAIN shown */
#define DS_PLAY     0x1130 /* PlayState: +0xa8 u8 loaded, +0xa9 u8 playing, +0xaa u8 not playing */
#define DS_PCMODE   0x1160 /* PcModeState: +0xc1 u8 the deck belongs to a computer */

/* ---- one picture of the tree */
#define SM_MAX 1400
struct sm_node {
    ea c, vt;           /* the Component and its vtable there */
    ea obj;             /* the whole object it is part of */
    int up, depth;      /* parent index (-1 = the window) */
    int x, y, w, h;     /* on the screen */
    int cx0, cy0, cx1, cy1; /* the part no parent cuts off: only this can be seen or tapped. cx0 < cx1 or nothing */
    uint32_t flags;
    int nkid;
    ea kids;            /* the array of its children */
    uint8_t shown;      /* visible, and so are all its parents */
    uint8_t enabled;    /* enabled, and so are all its parents */
    uint8_t transf;     /* unknown transform: never press */
    uint8_t phase;      /* under the verified Phase Meter key panel */
    int local_y;        /* before scaling, relative to that panel */
    uint8_t moving;     /* its children change by themselves (see SM_MOVING) */
    const char *cls;    /* "gui::waveform::KeyWidget" */
    uint64_t name, id;  /* the two Strings' text pointers */
};
struct sm_tree {
    int n, cut;         /* cut: more components than SM_MAX, or a parent with too many */
    ea view, root;
    char vname[32];
    uint32_t mods;      /* juce's mouse buttons at that moment */
    int32_t modal;
    struct sm_node a[SM_MAX];
};

/* "N3gui8waveform9KeyWidgetE" -> "gui::waveform::KeyWidget"; template arguments are left out */
static void sm_demangle(const char *s, char *out, size_t cap) {
    size_t n = 0;
    if (*s == '*')
        s++;
    if (*s == 'N')
        s++;
    out[0] = 0;
    while (*s) {
        if (s[0] == 'S' && s[1] == 't') {
            n += (size_t) snprintf(out + n, cap - n, "std");
            s += 2;
        } else if (*s >= '1' && *s <= '9') {
            int k = 0;
            while (*s >= '0' && *s <= '9')
                if ((k = k * 10 + *s++ - '0') > 999) return; /* spoiled: no name of a class is so long */
            n += (size_t) snprintf(out + n, cap - n, "%s%.*s", n ? "::" : "", k, s);
            for (; k && *s; k--)
                s++;
        } else if (*s == 'I' && n + 3 < cap) {
            snprintf(out + n, cap - n, "<>");
            return;
        } else
            return;
        if (n >= cap)
            return;
    }
}
/* the class and the offset to the whole object, from the vtable's own type information; remembered per vtable */
static const char *sm_class(ea vt, int64_t *to_top) {
    static struct {
        ea vt;
        int64_t top;
        char s[72];
    } m[512];
    unsigned h = (unsigned) (vt >> 3) * 2654435761u >> 23;
    for (unsigned k = 0; k < 512; k++, h = (h + 1) & 511) {
        if (m[h].vt == vt) {
            *to_top = m[h].top;
            return m[h].s;
        }
        if (m[h].vt)
            continue;
        uint64_t hd[2], p = 0;
        char raw[200] = "";
        if (vt < 0x2900000 || vt > 0x3850000 || (vt & 7) || !br_rd(vt - 16, hd, sizeof hd) || !br_u64(hd[1] + 8, &p) ||
            !br_rd(p, raw, sizeof raw - 1))
            return 0; /* not one of EP147's */
        m[h].top = (int64_t) hd[0];
        sm_demangle(raw, m[h].s, sizeof m[h].s);
        m[h].vt = vt;
        *to_top = m[h].top;
        return m[h].s;
    }
    return 0;
}
/* the parts whose insides change by themselves while a track plays (waves, cue marks, digits, scrolling titles). None of
 * them holds a control of its own; reading them would only make two pictures in a row differ */
static int sm_moves(const char *c) {
    static const char *const M[] = {"::DetailedWaveformFieldWidget", "::PlayerInfoWaveformWidget", "::Time2DeckWidget", "::Time4DeckWidget",
        "::TrackInfo2DeckWidget", "::TrackInfo4DeckWidget", "::Bpm2DeckWidget", "::Bpm4DeckWidget", "::Pitch2DeckWidget", "::Pitch4DeckWidget",
        "::BeatFxParamWidget", "::FxBpmWidget", "::XPadWidget", "::PadModeStatusFieldWidget", "::RecordingStatusWidget"};
    for (unsigned i = 0; i < sizeof M / sizeof *M; i++)
        if (strstr(c, M[i]))
            return 1;
    return 0;
}
#define SM_FAR (1 << 24)
static int sm_put(struct sm_tree *t, int i, ea c, int up, const uint8_t *b) { /* b = the component's first JC_SIZE bytes */
    struct sm_node *n = &t->a[i];
    int32_t r[4];
    uint64_t tr;
    int64_t top = 0;
    memset(n, 0, sizeof *n);
    n->c = c;
    n->up = up;
    memcpy(&n->vt, b, 8);
    n->cls = sm_class(n->vt, &top);
    if (!n->cls)
        return 0;
    n->obj = (ea) ((int64_t) c + top);
    n->moving = (uint8_t) sm_moves(n->cls);
    memcpy(&n->name, b + JC_NAME, 8);
    memcpy(&n->id, b + JC_ID, 8);
    memcpy(r, b + JC_BOUNDS, 16);
    memcpy(&tr, b + JC_TRANSF, 8);
    memcpy(&n->nkid, b + JC_NKIDS, 4);
    memcpy(&n->kids, b + JC_KIDS, 8);
    for (int k = 0; k < 4; k++) if (r[k] < -SM_FAR || r[k] > SM_FAR) return 0; /* no place on any screen: caught while it was written */
    uint16_t f;
    memcpy(&f, b + JC_FLAGS, 2);
    n->flags = f;
    n->transf = tr != 0;
    if (up >= 0 && !t->a[up].transf) {
        const struct sm_node *p = &t->a[up];
        /* extras.c pl_squeeze: the panel is 114 px high, the key
         * widget 117. Scale both edges in panel space, then clip as
         * usual. An extra transform anywhere below still vetoes a tap. */
        if (tr && tr >= 0x10000 && !(tr & 3) && p->vt == VT_DI4 && p->h == 98 && r[1] == 0 && r[3] == 117) {
            ea key;
            const float expected[6] = {1, 0, 0, 0, 98.f / 114, 0};
            float matrix[6];
            if (br_u64(p->c + DI4_PANEL, &key) && key >= 0x10000 && key == c - KS_COMP &&
                br_rd(tr, matrix, sizeof matrix) && !memcmp(matrix, expected, sizeof matrix))
                n->phase = 1, n->transf = 0;
        } else if (!tr && p->phase) n->phase = 1;
        if (n->phase) {
            const int origin = p->phase ? p->local_y : 0;
            n->local_y = origin + r[1];
            if (abs(n->local_y) > SM_FAR) return 0;
            const int y = (int)lround(n->local_y * (98.0 / 114));
            r[1] = y - (int)lround(origin * (98.0 / 114));
            r[3] = (int)lround((n->local_y + r[3]) * (98.0 / 114)) - y;
        }
    }
    n->x = r[0], n->y = r[1], n->w = r[2], n->h = r[3];
    n->shown = (f & JF_VISIBLE) != 0;
    n->enabled = !(f & JF_DISABLED);
    n->cx0 = r[0], n->cy0 = r[1], n->cx1 = r[0] + r[2], n->cy1 = r[1] + r[3];
    if (up >= 0) {
        const struct sm_node *p = &t->a[up];
        n->depth = p->depth + 1;
        n->x += p->x, n->y += p->y;
        if (n->x < -SM_FAR || n->x > SM_FAR || n->y < -SM_FAR || n->y > SM_FAR) return 0; /* its children count from it */
        n->cx0 += p->x, n->cx1 += p->x, n->cy0 += p->y, n->cy1 += p->y;
        if (n->cx0 < p->cx0) n->cx0 = p->cx0;
        if (n->cy0 < p->cy0) n->cy0 = p->cy0;
        if (n->cx1 > p->cx1) n->cx1 = p->cx1;
        if (n->cy1 > p->cy1) n->cy1 = p->cy1;
        n->shown &= p->shown;
        n->enabled &= p->enabled;
        n->transf |= p->transf;
    }
    return 1;
}
/* One picture: the window down to every widget, in JUCE's order (children behind first). What is under a hidden or a
 * moving component is left out (the component itself stays), unless asked for. EP147 keeps running, so a picture can
 * catch a change half way: act only on what sm_still() confirms afterwards. */
#define SM_HIDDEN_TOO 1
#define SM_MOVING_TOO 2
static int sm_read_ex(struct sm_tree *t, int more) {
    static uint8_t buf[SM_MAX][JC_SIZE];
    static uint64_t kid[SM_MAX];
    static int up[SM_MAX];
    struct sm_vec v[SM_VEC];
    uint8_t b[JC_SIZE];
    ea r;
    t->n = t->cut = 0;
    t->root = 0;
    t->mods = ~0u;
    t->modal = -1;
    if (!br_view(t->vname, sizeof t->vname, &t->view))
        return 0;
    r = t->view;
    for (int i = 0;; i++) { /* up to the window */
        uint64_t p = 0;
        if (i == 16 || !br_u64(r + JC_PARENT, &p))
            return 0;
        if (!p)
            break;
        r = p;
    }
    t->root = r;
    if (!br_rd(r, b, sizeof b) || !sm_put(t, 0, r, -1, b))
        return 0;
    t->n = 1;
    for (int lo = 0, hi = 1; lo < hi;) { /* a level at a time: the lists of children, then the children */
        int k = 0, nv = 0;
        for (int i = lo; i < hi; i++) {
            const struct sm_node *n = &t->a[i];
            if (n->nkid <= 0 || (!(more & SM_HIDDEN_TOO) && !n->shown) || (!(more & SM_MOVING_TOO) && n->moving))
                continue;
            if (n->nkid > 256 || hi + k + n->nkid > SM_MAX) {
                t->cut = 1;
                continue;
            }
            v[nv++] = (struct sm_vec){n->kids, kid + k, 8u * (unsigned) n->nkid};
            for (int j = 0; j < n->nkid; j++)
                up[k++] = i;
            if (nv == SM_VEC) {
                if (!sm_rdv(v, nv))
                    return 0;
                nv = 0;
            }
        }
        if (nv && !sm_rdv(v, nv))
            return 0;
        for (int j = 0; j < k; j += SM_VEC) {
            for (nv = 0; nv < SM_VEC && j + nv < k; nv++)
                v[nv] = (struct sm_vec){kid[j + nv], buf[j + nv], JC_SIZE};
            if (!sm_rdv(v, nv))
                return 0;
        }
        for (int j = 0; j < k; j++) {
            uint64_t p;
            memcpy(&p, buf[j] + JC_PARENT, 8);
            if (p != t->a[up[j]].c || !sm_put(t, t->n, kid[j], up[j], buf[j]))
                return 0;
            t->n++;
        }
        lo = hi;
        hi = t->n;
    }
    br_u32(SM_G_MODS, &t->mods);
    uint64_t mm = 0;
    int32_t count;
    if (br_u64(SM_G_MODAL, &mm) && mm && br_rd(mm + 0x28, &count, sizeof count))
        t->modal = count;
    return 1;
}
static int sm_read(struct sm_tree *t) { return sm_read_ex(t, 0); }
static int sm_same(const struct sm_tree *a, const struct sm_tree *b) {
    return a->modal == b->modal && a->cut == b->cut && a->n == b->n && a->view == b->view && a->mods == b->mods && !memcmp(a->a, b->a, sizeof a->a[0] * (size_t) a->n);
}
/* the last thing before a tap: the screen is still the one in t (spare = room for the second picture) */
static int sm_still(const struct sm_tree *t, struct sm_tree *spare) { return sm_read(spare) && sm_same(t, spare); }
static int sm_index(const struct sm_tree *t, ea c) {
    for (int i = 0; c && i < t->n; i++)
        if (t->a[i].c == c)
            return i;
    return -1;
}
static int sm_under(const struct sm_tree *t, int i, int top) { /* i is top, or somewhere inside it */
    while (i >= 0 && i != top)
        i = t->a[i].up;
    return i == top && i >= 0;
}
/* JUCE's hitTest() and getComponentAt(), on the picture: the component a tap at (x, y) goes to, -1 = none */
static int sm_wants(const struct sm_tree *t, int i, int x, int y) {
    const struct sm_node *n = &t->a[i];
    if (!(n->flags & JF_NOCLICKS))
        return 1;
    if (!(n->flags & JF_KIDCLICK))
        return 0;
    for (int j = t->n - 1; j > i; j--) {
        const struct sm_node *k = &t->a[j];
        if (k->up == i && (k->flags & JF_VISIBLE) && x >= k->x && x < k->x + k->w && y >= k->y && y < k->y + k->h &&
            sm_wants(t, j, x, y))
            return 1;
    }
    return 0;
}
static int sm_at(const struct sm_tree *t, int i, int x, int y) {
    const struct sm_node *n = &t->a[i];
    if (!(n->flags & JF_VISIBLE) || x < n->x || x >= n->x + n->w || y < n->y || y >= n->y + n->h || !sm_wants(t, i, x, y))
        return -1;
    for (int j = t->n - 1; j > i; j--)
        if (t->a[j].up == i) {
            int r = sm_at(t, j, x, y);
            if (r >= 0)
                return r;
        }
    return i;
}

/* ---- the controls */
enum sm_kind {
    SM_EJECT,      /* deck's EJECT button; press opens the question, nothing is unloaded yet */
    SM_KEYARROW,   /* deck's KEY row arrow; press opens / closes the key shift panel */
    SM_KS_MINUS, SM_KS_RESET, SM_KS_PLUS, /* in the deck's key shift panel */
    SM_TIME,       /* deck's time: press swaps REMAIN / TIME (of all decks: it is one setting) */
    SM_NEEDLE,     /* deck's overview waveform */
    SM_EJECT_OK, SM_EJECT_CANCEL, /* the question's two buttons; deck is not used */
    SM_TRAY,       /* the < > handle of the left tray in the layout on screen */
    SM_FXHANDLE,   /* the handle of the BEAT FX panel */
    SM_ZOOM, SM_GRID,
    SM_2DECK, SM_24DECK, SM_4DECK, SM_PLAYMODE, SM_SMARTCUE, SM_AHOTCUE, SM_ACUE, SM_INFO,
    SM_REC,        /* the recording's dot and time in the header: press opens MIXER SETTINGS */
    SM_G0,         /* the buttons of GRID ADJUST, twelve, as they lie in it: SG_* (stage_map.h) */
    SM_KINDS = SM_G0 + 12
};
static const char *const SM_NAME[SM_KINDS] = {"EJECT", "KEY arrow", "KEY -", "KEY reset", "KEY +", "TIME", "needle search",
    "EJECT? OK", "EJECT? CANCEL", "tray handle", "FX handle", "ZOOM", "GRID", "2 DECK", "2/4 DECK", "4 DECK", "SINGLE/CONTINUE",
    "SMART CUE", "A. HOT CUE", "A. CUE", "info", "recording", "GRID: 1/3", "GRID: 2/4", "GRID: RESET", "GRID: SNAP", "GRID: SHIFT", "GRID: < 1/2", "GRID: 1/2 >", "GRID: X", "GRID: 1", "GRID: 2", "GRID: 3", "GRID: 4"};
enum sm_no { SM_OK, SM_ABSENT, SM_HIDDEN, SM_CUT, SM_COVERED, SM_DISABLED, SM_BUSY, SM_MODALUP };
static const char *const SM_NO[] = {"ok", "not in this layout", "hidden", "cut off (tray or panel closed)", "covered by another", "disabled",
    "a finger is on the screen", "a modal window is up"};
struct sm_ctl {
    enum sm_kind kind;
    int deck;
    int i;    /* its component in the tree, -1 = not there */
    int x, y; /* where to tap: the middle of the part that can be reached */
    int hit;  /* what a tap there reaches */
};
static ea sm_ptr(ea a) {
    uint64_t v = 0;
    return br_u64(a, &v) && v >= 0x10000 && !(v & 7) ? v : 0;
}
static int sm_view_is(const struct sm_tree *t, const char *name) { return !strcmp(t->vname, name) && (strcmp(name, "WaveformView") || br_is(t->view, VT_WAVEVIEW)); }
static int sm_mode(const struct sm_tree *t) { /* 0, 1, 2; -1 = not known */
    uint32_t m = 9;
    return br_u32(t->view + WV_MODE, &m) && m <= 2 ? (int) m : -1;
}
static ea sm_deck_panel(ea field, int d, int four) {
    if (!field || d < 0 || d > 3) return 0;
    ea p = sm_ptr(field + (four ? 0xe8 : 0xd8) + 8 * (unsigned) d);
    uint32_t n = 9;
    return br_is(p, four ? VT_DI4 : VT_DI2) && br_u32(p + DI_DECK, &n) && n == (uint32_t) d ? p : 0;
}
static ea sm_tray_field(ea view, int four) {
    ea tray = sm_ptr(view + WV_TRAY);
    return tray ? sm_ptr(tray + (four ? TR_FIELD4 : TR_FIELD2)) : 0;
}
/* deck d's (0..3) left panel in the layout on screen: *four = it is a 4 DECK one */
static ea sm_panel(const struct sm_tree *t, int d, int *four) {
    *four = sm_mode(t) == 2;
    return sm_deck_panel(sm_tray_field(t->view,*four),d,*four);
}
static int sm_key_label(ea panel, int four, char out[16]) {
    ea kw = panel ? sm_ptr(panel + (four ? DI4_KEYW : DI2_KEYW)) : 0, lab = kw ? sm_ptr(kw + KW_LABEL) : 0;
    uint16_t flags = 0;
    /* Without a track EP147 hides it and leaves an old text. */
    return lab && br_rd(lab + JC_FLAGS, &flags, 2) && (flags & JF_VISIBLE) && br_str(lab + JL_TEXT, out, 16);
}
static ea sm_dsi(const struct sm_tree *t, int d, unsigned member) { /* a state object of deck d */
    ea m = sm_ptr(t->view + WV_MGR), s = m ? sm_ptr(m + 16 * (unsigned) d) : 0;
    return s ? sm_ptr(s + member) : 0;
}
static ea sm_component(const struct sm_tree *t, enum sm_kind k, int d) {
    int four = 0;
    ea v = t->view, p, o;
    switch (k) {
    case SM_EJECT: return (p = sm_panel(t, d, &four)) ? sm_ptr(p + (four ? DI4_EJECT : DI2_EJECT)) : 0;
    case SM_KEYARROW:
        p = sm_panel(t, d, &four);
        o = p ? sm_ptr(p + (four ? DI4_KEYW : DI2_KEYW)) : 0;
        return o ? sm_ptr(o + KW_ARROW) : 0;
    case SM_KS_MINUS: case SM_KS_PLUS: case SM_KS_RESET:
        p = sm_panel(t, d, &four);
        o = p ? sm_ptr(p + (four ? DI4_PANEL : DI2_PANEL)) : 0;
        o = o ? sm_ptr(o + (k == SM_KS_MINUS ? KS_MINUS : k == SM_KS_PLUS ? KS_PLUS : KS_RESET)) : 0;
        return o ? o + (k == SM_KS_RESET ? 0x3d0 : 0x160) : 0;
    case SM_EJECT_OK: return (p = sm_ptr(v + WV_EJECTQ)) ? sm_ptr(p + 0x258) : 0;
    case SM_EJECT_CANCEL: return (p = sm_ptr(v + WV_EJECTQ)) ? sm_ptr(p + 0x260) : 0;
    case SM_TRAY: return (p = sm_ptr(v + WV_TRAY)) ? sm_ptr(p + (sm_mode(t) == 2 ? TR_KNOB4 : TR_KNOB2)) : 0;
    case SM_FXHANDLE: return (p = sm_ptr(v + WV_FX)) ? sm_ptr(p + FX_KNOB) : 0;
    case SM_ZOOM: case SM_GRID:
        p = sm_ptr(v + WV_FX);
        p = p ? sm_ptr(p + FX_BODY) : 0;
        return p ? sm_ptr(p + (k == SM_ZOOM ? 0x148 : 0x150)) : 0;
    case SM_INFO: return (p = sm_ptr(v + WV_HEADER)) ? sm_ptr(p + 0xf8) : 0;
    case SM_2DECK: case SM_24DECK: case SM_4DECK: case SM_PLAYMODE: case SM_SMARTCUE: case SM_AHOTCUE: case SM_ACUE: {
        static const unsigned off[] = {SB_2DECK, SB_24DECK, SB_4DECK, SB_PLAYMODE, SB_SMARTCUE, SB_AHOTCUE, SB_ACUE};
        p = sm_ptr(v + WV_HEADER);
        p = p ? sm_ptr(p + 0xf0) : 0;
        return p ? sm_ptr(p + off[k - SM_2DECK]) : 0;
    }
    default: return k >= SM_G0 && k < SM_KINDS && (p = sm_ptr(v + WV_GRID)) ? sm_ptr(p + 0xc8 + 8u * (unsigned)(k - SM_G0)) : 0;
    }
}
/* TIME and the needle search sit in the deck's PlayerInfo widget at the bottom. Which widget is whose is told by its
 * place: two (2 DECK): the deck shown left, the deck shown right; four (4 DECK, 2/4 DECK): 1 2 above, 3 4 below */
static int sm_in_player(const struct sm_tree *t, enum sm_kind k, int d) {
    uint32_t lr[2] = {0, 1};
    ea sh = sm_ptr(t->view + WV_SHOWN);
    if (sh)
        br_rd(sh + 0xf0, lr, 8);
    for (int i = 0; i < t->n; i++) {
        const struct sm_node *n = &t->a[i];
        int four = !strcmp(n->cls, "gui::waveform::PlayerInfo4DeckWidget");
        if (!n->shown || (!four && strcmp(n->cls, "gui::waveform::PlayerInfo2DeckWidget")))
            continue;
        int side = n->x >= 640, whose = four ? side + (n->y >= 660 ? 2 : 0) : (int) lr[side];
        for (int j = i + 1; whose == d && j < t->n; j++) {
            const char *c = t->a[j].cls;
            if ((k == SM_TIME ? strstr(c, "::Time2DeckWidget") || strstr(c, "::Time4DeckWidget") : strstr(c, "::NeedleSearchWidget") != 0) &&
                sm_under(t, j, i))
                return j;
        }
    }
    return -1;
}
static int sm_first(const struct sm_tree *t, const char *cls) { /* the first of a class that is seen */
    for (int i = 0; i < t->n; i++)
        if (t->a[i].shown && !strcmp(t->a[i].cls, cls))
            return i;
    return -1;
}
/* where the control is in this picture. Always answers; sm_why_not() says whether it can be tapped */
static struct sm_ctl sm_find(const struct sm_tree *t, enum sm_kind k, int d) {
    struct sm_ctl c = {k, d, -1, -1, -1, -1};
    c.i = k == SM_TIME || k == SM_NEEDLE ? sm_in_player(t, k, d) : k == SM_REC ? sm_first(t, "gui::status_area::RecordingStatusWidget") : sm_index(t, sm_component(t, k, d));
    if (c.i < 0)
        return c;
    const struct sm_node *n = &t->a[c.i];
    if (!n->shown || n->cx0 >= n->cx1 || n->cy0 >= n->cy1)
        return c;
    c.x = k == SM_REC ? n->cx0 + 10 : (n->cx0 + n->cx1) / 2; /* the dot: over the time the core may have its clock, a window of its own */
    c.y = (n->cy0 + n->cy1) / 2;
    c.hit = sm_at(t, 0, c.x, c.y);
    if (sm_under(t, c.hit, c.i))
        return c;
    /* its middle lies under something (the FX handle while its panel is open): the middle of what is still free */
    int px[81], py[81], m = 0;
    long mx = 0, my = 0;
    for (int j = 0; j < 81; j++) {
        px[m] = n->cx0 + (n->cx1 - n->cx0) * (2 * (j % 9) + 1) / 18;
        py[m] = n->cy0 + (n->cy1 - n->cy0) * (2 * (j / 9) + 1) / 18;
        if (sm_under(t, sm_at(t, 0, px[m], py[m]), c.i))
            mx += px[m], my += py[m], m++;
    }
    if (m < 6)
        return c; /* a sliver: not worth a tap */
    mx /= m, my /= m;
    int b = 0;
    for (int j = 1; j < m; j++)
        if (labs(px[j] - mx) + labs(py[j] - my) < labs(px[b] - mx) + labs(py[b] - my))
            b = j;
    c.x = px[b], c.y = py[b];
    c.hit = sm_at(t, 0, c.x, c.y);
    return c;
}
/* 0 = a tap at c.x, c.y reaches it now */
static enum sm_no sm_why_not(const struct sm_tree *t, const struct sm_ctl *c) {
    if (t->cut) return SM_CUT;
    if (c->i < 0)
        return SM_ABSENT;
    const struct sm_node *n = &t->a[c->i];
    if (!n->shown)
        return SM_HIDDEN;
    if (c->x < 0 || n->transf || n->cx1 - n->cx0 < 8 || n->cy1 - n->cy0 < 8)
        return SM_CUT;
    if (!sm_under(t, c->hit, c->i))
        return SM_COVERED;
    if (!n->enabled)
        return SM_DISABLED;
    if (t->modal)
        return SM_MODALUP;
    if (t->mods & SM_FINGER)
        return SM_BUSY;
    return SM_OK;
}

/* ---- the states to look at before and after a tap */
struct sm_deck {
    int ok;          /* the state objects were read */
    int load;        /* 0 no track, 1 loaded, other = on its way or a computer's */
    int playing, pc;
    int locked;      /* LOAD/EJECT LOCK is on */
    int mt, keysync;
    double ratio;    /* the key shift as a pitch ratio */
    int semi;        /* ... in semitones; 99 = not known */
    int up, down;    /* one more semitone up / down is possible */
    int range;       /* tempo range 0..3 = 6, 10, 16, WIDE */
    float slider;
    int remain;
    char key[16];    /* the KEY row's text, "" = none */
};
static int sm_loadstate(ea ls) { /* what 0x2108788 answers while no computer has the deck */
    static const int of[5] = {0, 4, 2, 3, 1};
    uint32_t a = 0, b = 0;
    if (!ls || !br_u32(ls + 0xe8, &a) || !br_u32(ls + 0x448, &b))
        return -1;
    return a <= 4 ? of[a] : (int) b;
}
static struct sm_deck sm_deck_state(const struct sm_tree *t, int d) {
    struct sm_deck s = {0};
    uint8_t k[0x30], p[3], b = 0;
    uint32_t u = 0;
    ea key = sm_dsi(t, d, DS_KEY), play = sm_dsi(t, d, DS_PLAY), tmp = sm_dsi(t, d, DS_TEMPO), rem = sm_dsi(t, d, DS_REMAIN),
       pc = sm_dsi(t, d, DS_PCMODE), ut = sm_dsi(t, d, DS_UTILITY);
    s.semi = 99;
    s.load = sm_loadstate(sm_dsi(t, d, DS_LOAD));
    if (s.load < 0 || !key || !play || !tmp || !rem || !pc || !ut || !br_rd(key + 0xa0, k, sizeof k) || !br_rd(play + 0xa8, p, 3) ||
        !br_u32(tmp + 0xa0, &u) || !br_rd(tmp + 0xa4, &s.slider, 4))
        return s;
    s.range = (int) u;
    s.playing = p[1] != 0;
    s.mt = k[0], s.keysync = k[1], s.up = k[0x28], s.down = k[0x29];
    memcpy(&s.ratio, k + 0x18, 8);
    if (s.ratio > 0.2 && s.ratio < 5)
        s.semi = (int) lrint(12 * log2(s.ratio));
    br_u8(pc + 0xc1, &b);
    s.pc = b;
    br_u8(rem + 0xb0, &b);
    s.remain = b;
    br_u32(ut + 0x19c, &u);
    s.locked = u == 1;
    int four = 0;
    ea pn = sm_panel(t, d, &four);
    sm_key_label(pn, four, s.key);
    s.ok = 1;
    return s;
}
static int sm_tray_open(const struct sm_tree *t) { /* 1 open, 0 closed, -1 moving or not known */
    ea tr = sm_ptr(t->view + WV_TRAY), kn;
    int four = sm_mode(t) == 2;
    int32_t x = 0, a[2];
    if (!tr || !(kn = sm_ptr(tr + (four ? TR_KNOB4 : TR_KNOB2))) || !br_rd(kn + JC_BOUNDS, &x, 4) || !br_rd(tr + (four ? TR_X4 : TR_X2), a, 8))
        return -1;
    return x == a[1] ? 1 : x == a[0] ? 0 : -1;
}
static int sm_fx_open(const struct sm_tree *t) {
    ea fx = sm_ptr(t->view + WV_FX), bd;
    int32_t x = 0, a[2];
    if (!fx || !(bd = sm_ptr(fx + FX_BODY)) || !br_rd(bd + JC_BOUNDS, &x, 4) || !br_rd(fx + FX_X, a, 8))
        return -1;
    return x == a[1] ? 1 : x == a[0] ? 0 : -1;
}
static int sm_keypanel_open(const struct sm_tree *t, int d) {
    int four = 0;
    ea p = sm_panel(t, d, &four), o = p ? sm_ptr(p + (four ? DI4_PANEL : DI2_PANEL)) : 0;
    uint16_t f = 0;
    return o && br_rd(o + KS_COMP + JC_FLAGS, &f, 2) && (f & JF_VISIBLE);
}
/* the deck the EJECT question is about (0..3), -1 = no question on the screen */
static int sm_eject_asks(const struct sm_tree *t) {
    ea q = sm_ptr(t->view + WV_EJECTQ);
    int i = sm_index(t, q);
    char id[8] = "";
    if (i < 0 || !t->a[i].shown || !br_str(q + JC_ID, id, sizeof id) || id[0] < '1' || id[0] > '4' || id[1])
        return -1;
    return id[0] - '1';
}
static int sm_kid_shown(const struct sm_tree *t, int i) {
    for (int j = i + 1; j < t->n; j++)
        if (t->a[j].up == i && t->a[j].shown)
            return 1;
    return 0;
}
/* the first popup or warning on the screen after `from` (start with -1); -1 = no more */
static int sm_popup(const struct sm_tree *t, int from) {
    for (int i = from + 1; i < t->n; i++)
        if (t->a[i].shown && t->a[i].w > 0 && t->a[i].h > 0 && (strstr(t->a[i].cls, "Popup") || strstr(t->a[i].cls, "Caution") ||
            strstr(t->a[i].cls, "Dialog") || strstr(t->a[i].cls, "Prompt") || strstr(t->a[i].cls, "LinkInfoWidget") || strstr(t->a[i].cls, "GridAdjustMenu") ||
            strstr(t->a[i].cls, "JumpMode")) && !strstr(t->a[i].cls, "CautionPresenter") && !strstr(t->a[i].cls, "::CautionWidget") &&
            (!strstr(t->a[i].cls, "LinkInfoWidget") || sm_kid_shown(t, i))) /* it lies over the whole screen all the time, empty */
            return i;
    return -1;
}
#endif
