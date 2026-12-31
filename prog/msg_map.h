/* SPDX-License-Identifier: GPL-3.0-only
 * Does the stock WAVEFORM screen show something that the DJ is meant to see? EP147 (XDJ-AZ fw 2.00, md5 8daa1de5...), read only, about 12 small reads a look.
 *
 * How it works there (constructors 0x1b45350 WaveformView, 0x1adb358 CautionPresenter; the box 0x1adc260, the strip 0x1adb1e0; seen in the emulator 2026-12-26):
 * a warning, an error or a question is a component of its own, put on the view itself (its child, over the others), and taken off or hidden when it is done.
 * WaveformView has nine parts of its own that are always its children: header, two or four waves, pads, players, tray, a bare one for touches, BEAT FX, INFO.
 * Whatever else is a child of it and visible is a message, by whatever name: so a kind that nobody has met is caught too.
 *
 * A load moves the memory of what is deep in the screen (tracks, waves, lists). The view, its list of children and those nine do not move, they live as long as
 * the view: that is why a look here holds through a load, and why a list that cannot be read is itself a sign that something is being put on it.
 *
 * The errors of one deck (E-8302 CANNOT PLAY TRACK ...) stand in that deck's own field, a normal_player_info::CautionWidget with a label. "Not Loaded." and
 * "NOW LOADING..." stand there too, so those routine states are excluded. */
#ifndef NS_MSG_MAP_H
#define NS_MSG_MAP_H
#include "browse_map.h"
#include "msg_box.h"
#include "title_text.h"
#include "msgsm.h"
enum { MO_EJECT = 1, MO_GRID = 2 };               /* ours, or in plain sight: the EJECT question (our press engine asks), the GRID menu (only waves are covered) */
#define MV_GRID   0x2ebf8d8 /* gui::GridAdjustMenuWidget */
#define MV_LABEL  0x350c7c0 /* juce::Label: its text at +0x170 */
#define MV_PLAYERS 0x30f0738 /* gui::waveform::PlayerInfoFieldWidget > the 2 or 4 DECK field > a deck's widget > CautionWidget > Label */
#define MV_DECKSAYS 0x309da58
/* EP147 2.00: juce::Component vtables, primary objects +58/+60/+88. */
#define MV_EXTERNAL  0x2f097a8
#define MV_FIELD4 0x30ef780 /* the field of 4 DECK and 2/4 DECK; its widgets lie 1, 3, 2, 4: so a deck is told by its place */
#define MW_EJECTQ 0x3d0     /* WaveformView: the EJECT question */
#define MJ_SIZE 0xc8        /* what is read of a juce::Component: +0x18 parent, +0x20 x y w h, +0x40 children, +0x50 how many, +0xc0 bit 1 visible */
#define ML_TEXT 0x170
#define EP_LO 0x28fa000ull  /* EP147's own constants: a class of its own has its table there; one from there on is somebody's else (the core's) */
#define EP_HI 0x384c000ull
static const uint32_t MS_PARTS[] = {
    VT_STRIPS, /* Compact Track Info reparents BROWSE's SimpleWaveformFieldWidget here on 4 DECK */
    0x3006a58, 0x2eee650, 0x313cb90, MV_PLAYERS, 0x30bca40, 0x34ffe50 /* a bare component, for touches */, 0x312d190, 0x3084a68, /* INFO: inrun.h knows it */
    0x2d61890 /* gui::ImagesComponent: a moving picture, 401 x 58 in the middle, for 249 ms at a first load on b.sr's deck (2026-12-27): it says nothing, and brought the stock screen back */ };
typedef struct { ea at, kids; uint64_t vt; int x, y, w, h, n, vis; } ms_comp;
/* what it was. box: one message box and nothing else that is MS_WHOLE (msg_box.h has its words); strip: a warning in the header's strip is there besides. says: the errors in the decks'
 * fields, by the deck's place as the stock screen has them: 0 left (1), 1 right (2), 2 and 3 below; four: they are the four fields of 4 DECK and 2/4 DECK, else those of the decks shown left and right; deck, text: the first of them */
typedef struct { uint64_t vt; int x, y, w, h, deck, strip, header, four, seen, native, gap; ea box; char text[64], says[4][64]; unsigned titled, icons, detached; } ms_what;

static int ms_get(ea a, ms_comp *c)
{
    union { uint8_t b[MJ_SIZE]; uint64_t q[MJ_SIZE / 8]; int32_t i[MJ_SIZE / 4]; } u;
    if (a < 0x10000 || (a & 7) || !br_rd(a, u.b, sizeof u.b)) return 0;
    *c = (ms_comp){ a, u.q[8], u.q[0], u.i[8], u.i[9], u.i[10], u.i[11], u.i[20], u.b[0xc0] >> 1 & 1 };
    return c->n >= 0 && c->n <= 256;
}
/* its children, back to front; -1: not now (one is being added) */
static int ms_kids(const ms_comp *c, ea *k)
{
    struct { ea kids; uint32_t pad[2]; int n; } again;
    if (!c->n) return 0;
    if (c->kids < 0x10000 || (c->kids & 7) || !br_rd(c->kids, k, 8u * (unsigned)c->n) || !br_rd(c->at + 0x40, &again, 20) || again.kids != c->kids || again.n != c->n) return -1;
    return c->n;
}
static int ms_part(uint64_t vt) { for (unsigned i = 0; i < sizeof MS_PARTS / sizeof *MS_PARTS; i++) if (vt == MS_PARTS[i]) return 1; return 0; }
/* TrackInfo{2,4}DeckWidget::setTitle at 1f0ad70 / 1f0c3a0
 * dereferences +1d0, eight bytes before the Component. Validate
 * the PlayerInfo parent and its logical deck, not the side. */
static unsigned ms_track(const ms_comp *p, const ms_comp *s)
{
    const int four = s->vt == 0x30ea918;
    if ((!four && s->vt != 0x30e8778) || p->vt != (four ? 0x30f0550 : 0x30ef598)) return 0;
    uint32_t d;
    return br_u32(p->at - (four ? 384 : 392) + 0x128, &d) && d < 4 ? 1u << d : 0;
}
/* TrackIcon at +1c8. Both setters (1f0ad50, 1f0c380) select image
 * zero for the orange warning. Read the actual player, independently
 * of the header strip, the selected Browse source and title privacy. */
static void ms_icon(const ms_comp *p, const ms_comp *s, ms_what *w)
{
    const unsigned bit = ms_track(p,s);
    ea icon;
    union { uint8_t b[0xcc]; uint64_t q[26]; uint32_t i[52]; } u;
    if (!bit || !br_u64(s->at-16,&icon) || icon < 0x10000 || (icon & 7) ||
        !br_rd(icon,u.b,sizeof u.b) || u.q[0] != 0x2d61890 || u.q[3] != s->at ||
        !(u.b[0xc0] & 2) || u.i[50] > 4) return;
    w->icons |= bit;
    if (!u.i[50]) w->detached |= bit;
}
static unsigned ms_title(const ms_comp *p, const ms_comp *s)
{
    ea label, str, again;
    unsigned bit = ms_track(p,s);
    uint8_t first;
    if (!bit || !br_u64(s->at-8, &label) || !br_is(label, MV_LABEL) ||
        !br_u64(label+ML_TEXT,&str) || str < 0x10000 || !br_u8(str,&first) || !first ||
        !br_u64(label+ML_TEXT,&again) || again != str) return 0;
    return bit;
}
/* A visible label is authoritative. P46 says EMERGENCY LOOP, without
 * an E-number. Never treat a torn or truncated string as a clear. */
static int ms_label(const ms_comp *s, char out[64])
{
    ea d, p;
    ms_comp l;
    if (s->n != 1 || ms_kids(s, &d) != 1 || !ms_get(d, &l) || !l.vis || l.vt != MV_LABEL ||
        !br_u64(d + ML_TEXT, &p) || p < 0x10000) return 0;
    for (size_t i = 0; i < 64;) {
        size_t n = 4096 - ((p+i) & 4095);
        if (n > 64-i) n = 64-i;
        if (!i && n > 31) n = 31; /* same first chunk as br_str */
        if (!br_rd(p+i, out+i, n)) return 0;
        for (size_t end = i+n; i < end; i++) {
            if (!out[i]) {
                if (utf8_span(out,i) != i) return 0;
                title_compose(out);
                return 1;
            }
            if ((unsigned char)out[i] < 32 || (unsigned char)out[i] == 127) return 0;
        }
    }
    return 0;
}
/* Same CautionWidget in the simple footer and the large players. Only
 * positively inspected slots can clear a warning. In the four-player
 * footer 1ed8f38 constructs decks 0..3 at field+c8,d0,d8,e0. Each
 * Component is the object +280 (1eda23c). Neither x (3,1,2,4 or
 * reordered by the core) nor child order identifies the deck. */
static int ms_deck(const ms_comp *players, ms_what *w, int titles)
{
    ea a[256], b[256], c[256];
    ms_comp f, p, s;
    const int simple = players->vt == VT_STRIPS;
    int n = ms_kids(players,a), fields = 0, count = 0;
    if (n < 0) return 0;
    for (int i = 0; i < n; i++) {
        if (!ms_get(a[i], &f)) return 0;
        if (!f.vis) continue;
        int four = f.vt == (simple ? 0x3097a40 : MV_FIELD4);
        if (!four && f.vt != (simple ? VT_STRIP2 : 0x30ee7c8)) continue;
        if (++fields != 1) return 0;
        w->four = four;
        ea owner[4];
        if (simple && four && !br_rd(f.at+0xc8,owner,sizeof owner)) return 0;
        int m = ms_kids(&f,b);
        if (m < 0) return 0;
        for (int j = 0; j < m; j++) {
            if (!ms_get(b[j], &p)) return 0;
            if (!p.vis) continue;
            if (p.vt != (simple ? (four ? 0x3098980 : VT_STRIP) : (four ? 0x30f0550 : 0x30ef598))) continue;
            count++;
            int at = ((int64_t)players->x + f.x + p.x >= 640) +
                (!simple && four && (int64_t)players->y + f.y + p.y >= 660 ? 2 : 0);
            if (simple && four) {
                for (at=0; at<4 && owner[at]!=p.at-0x280; at++) {}
                if (at==4) return 0;
            }
            int q = ms_kids(&p,c), found = 0;
            if (q < 0) return 0;
            for (int k = 0; k < q; k++) {
                if (!ms_get(c[k], &s)) return 0;
                if (!simple && s.vis) ms_icon(&p,&s,w);
                if (titles && s.vis) w->titled |= ms_title(&p, &s);
                /* ANALYZING and the download are ordinary states of every streamed load: our card says them. The stock screen for them
                 * would come at each load from Beatport (2026-12-28) */
                if (s.vis && s.vt == MV_EXTERNAL) {
                    w->native = 1;
                    return 1; /* the whole player, including its touch targets */
                }
                if (s.vt != MV_DECKSAYS) continue;
                if (++found != 1) return 0;
                if (!s.vis) continue;
                char t[64] = "";
                if (!ms_label(&s,t)) return 0;
                if (!*t || !strcmp(t,"Not Loaded.") || !strcmp(t,"Not Loaded") || !strcmp(t,"NOW LOADING...")) continue;
                if (strlen(t) > 48) { w->native = 1; return 1; }
                if (w->says[at][0]) return 0;
                memcpy(w->says[at], t, sizeof t);
                if (!w->deck) w->deck = at + 1, memcpy(w->text, t, sizeof t);
            }
            if (!found || (w->seen & (1 << at))) return 0;
            w->seen |= 1 << at;
        }
    }
    return fields == 1 && count == (w->four ? 4 : 2) && w->seen == (w->four ? 15 : 3);
}
/* A hidden view or an incomplete player layout is a gap, independent
 * of any positive evidence in the view's own message layer. */
static int ms_read(ea view, int ours, int decks, ms_what *w)
{
    ms_comp v, c, players = { 0 };
    ea k[256], q = 0;
    int is = MS_NONE;
    memset(w, 0, sizeof *w);
    if (!ms_get(view, &v)) return MS_UNSURE;
    if (!v.vis || !v.n) { w->gap = MSG_NOVIEW; return MS_UNSURE; }
    const int wave = v.vt == VT_WAVEVIEW;
    const int n = ms_kids(&v, k);
    if (n < 0) return MS_UNSURE;
    /* On SOURCE the two protected roots are direct children too. Don't
     * fetch their Component headers in the independent warning reader. */
    ea protected[2] = {0};
    if (v.vt == VT_SOURCEVIEW && (!br_rd(view+0x2f0,protected,sizeof protected) ||
        !protected[0] || !protected[1] || protected[0]==protected[1])) return MS_UNSURE;
    if (wave && (ours & MO_EJECT) && !br_u64(view + MW_EJECTQ, &q)) return MS_UNSURE;
    for (int i = 0; i < n; i++) {
        if (v.vt == VT_SOURCEVIEW && (k[i]==protected[0] || k[i]==protected[1])) continue;
        /* A torn child cannot cancel a question we can still identify. */
        if (!ms_get(k[i], &c)) { w->gap = MS_UNSURE; continue; }
        if (c.vis && c.vt == (wave ? MV_PLAYERS : VT_STRIPS)) {
            if (players.at && !w->gap) w->gap = MSG_NOVIEW;
            players = c;
        }
        /* The list reader owns non-header content away from WAVEFORM. */
        if (!wave && c.vt != MV_STRIP) {
            if (c.vis && c.vt == MV_BOX) {
                mb_box box;
                const int r = mb_read(c.at, &box);
                if (r == MB_STOCK) { w->vt = c.vt; return MS_WHOLE; }
                if (r == MB_UNSURE) w->gap = MSG_NOVIEW;
            }
            continue;
        }
        if (!c.vis || c.w <= 0 || c.h <= 0 || ms_part(c.vt) || (c.at == q && q) || (c.vt == MV_GRID && (ours & MO_GRID))) continue;
        if (c.vt == MV_STRIP) {
            if (c.y < 0 || (int64_t)c.y+c.h > 70) { w->box = 0; return MS_WHOLE; }
            if (!w->strip && !c.x && !c.y && c.w==1280 && (c.h==70 || (wave && c.h==50)) && c.n==1 && i==n-1)
                w->header=mb_header(c.at);
            else w->header=MB_NATIVE_HEADER;
            w->strip = 1;
            if (is == MS_WHOLE) continue;
        }
        else if (is == MS_WHOLE) { w->box = 0; continue; } /* and something else: the stock screen shows both */
        is = c.vt == MV_STRIP ? MS_STRIP : MS_WHOLE, w->box = c.vt == MV_BOX ? c.at : 0;
        w->vt = c.vt, w->x = c.x, w->y = c.y, w->w = c.w, w->h = c.h;
    }
    if (decks && (players.at ? !ms_deck(&players, w, decks == 2) : wave) && !w->gap) w->gap = MSG_NOVIEW;
    if (w->native) { w->box = 0; return MS_WHOLE; }
    return w->gap && is == MS_NONE ? MS_UNSURE : is;
}
#endif
