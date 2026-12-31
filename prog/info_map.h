/* SPDX-License-Identifier: GPL-3.0-only
 * The stock INFO panel (gui::LinkInfoWidget) of EP147 (XDJ-AZ fw 2.00, md5 8daa1de5...), read only: which deck's tab is chosen, whether its
 * track can be rated, the stars of the Edit Rating question. Every read goes through br_rd() (browse_map.h) or br_str(). Read in EP147's code (the
 * constructors 0x1eb9150, 0x1eb2038, 0x1e9c008, 0x1ddf140, 0x1de0bc8 and the controllers' handlers); tried with its own widgets and handlers in
 * tests/info_eng.c.
 *
 * How it works there. The tabs: PlayerSelectWidgetController keeps the player at +0x58 and gives the chosen tab picture 0, the others 1 (2: no such
 * player). When the panel opens it takes the deck the DJ last used, and while it is
 * open it goes there by itself when the DJ works on another one (onActiveDeckChanged, 0x1eb6d68). Edit Rating (EditRatingWidgetController): the popup P keeps the stars that are
 * marked at P+0xe0 and the track's own at P+0xe1; a finger from x 78 to 132 of the popup marks none, then every 96 px one more; OK (0x1e9f818) does
 * nothing when the two are the same, else it gives the track's id and the stars to TrackInfoEditor::editRating, which writes the stick's library.
 * When that is done the track's info is made anew and P+0xe1 follows. EDIT RATING is disabled when the track cannot be rated (0x1e9f4a0): only a
 * rekordbox track of a medium (kinds 1 to 4 and 7), not a computer's, not a streaming one */
#ifndef INFO_MAP_H
#define INFO_MAP_H
#include "browse_map.h"

#define IM_LINKINFO   0x438      /* WaveformView: the panel */
#define VT_LINKINFO   0x3084a68
#define VT_INFOHEAD   0x3000a40  /* status_area::play_info::StatusAreaWidget: +0xf0 the X, +0xf8 PlayInfoFunctionWidget */
#define VT_PLAYINFOFN 0x30025c8  /* +0xc8 the EDIT RATING button */
#define VT_PLAYERSEL  0x307d558  /* PlayerSelectWidget: +0xc8 DECK 1, 2, 3, 3 of another player, 4, 4 of another player */
#define VT_EDITRATING 0x3065bb8  /* EditRatingWidget: over the whole screen; +0xe0 the popup */
#define VT_RATINGPOP  0x3063778  /* EditRatingPopupWidget, 744 x 288 at 268,160 */
#define VT_IMGBUTTON  0x2cd9780  /* ToggleImagesButton: +0x1e0 s32 which picture */
#define VT_LOCALTRACK 0x31544f0  /* player_info::LocalPlayerTrack, at +0xc0 of its LocalPlayer: +0x28 the medium, +0x30 the track, +0x70 its info */
#define VT_LOCALPLAYER 0x31545b8 /* +0x38 u32 the deck */
#define IP_MARK   0xe0           /* the popup: the stars marked, the track's own, the track, the answers */
#define IP_STARS  0xe1
#define IP_TRACK  0x120
#define IP_OK     0x160
#define IP_CANCEL 0x168
#define TI_TITLE  0x18           /* the track's info: a String */
#define TI_STARS  0x39           /* u8, and at +0x3a u8: 1 = it has such a field */
#define IM_STAR_X(n) ((n) ? 84 + 96 * (n) : 105) /* in the popup: where a tap marks n stars, 0..5 */
#define IM_STAR_Y 134

struct im_info {
    int ok;          /* all of it is as known */
    int open;        /* the panel shows */
    int link;        /* DECK 3 and 4 are other players' (PRO DJ LINK) */
    int deck;        /* the chosen tab, 0..3 */
    int can;         /* EDIT RATING can be pressed */
    int popup;       /* the Edit Rating question is up */
    int mark, stars; /* in it: marked, and the track's own */
    int loaded;      /* the chosen deck holds a track, and it is this deck's by the track's own word */
    uint64_t media;
    uint32_t id;
    int info_stars;  /* the track's info itself says so many; -1 it does not */
    char title[128];
    ea track, ti;     /* validated pointers for the final rating check */
    ea li, tab[4], edit, shut, pop, yes, no; /* components: the panel, the tabs that show, EDIT RATING, the X, the popup, OK, CANCEL */
};
static int im_ptr(ea a, ea *o) { uint64_t v = 0; if (!br_u64(a, &v) || v < 0x10000 || (v & 7)) return 0; *o = v; return 1; }
static int im_obj(ea a, uint32_t vt, ea *o) { uint64_t v = 0; return im_ptr(a, o) && br_u64(*o, &v) && v == vt; }
static int im_flags(ea c, uint16_t *f) { return br_rd(c + 0xc0, f, 2); }
/* can a track with this id be rated: EP147's own rule (0x1e9f4a0) */
static int im_rateable(uint64_t media) { const unsigned k = (unsigned)(media & 255); return ((k >= 1 && k <= 4) || k == 7) && (media >> 48 & 255) == 1; }
/* view: the WaveformView. 1 = read, and o->ok; 0: not to be used (half way through a change, or not the panel we know). About 40 small reads */
static int im_read(ea view, struct im_info *o)
{
    ea head, sel, er, fn;
    uint16_t f;
    memset(o, 0, sizeof *o), o->deck = o->stars = o->mark = o->info_stars = -1;
    if (!im_obj(view + IM_LINKINFO, VT_LINKINFO, &o->li) || !im_flags(o->li, &f)) return 0;
    o->open = f >> 1 & 1;
    if (!im_obj(o->li + 0xc8, VT_INFOHEAD, &head) || !im_obj(o->li + 0xd8, VT_PLAYERSEL, &sel) || !im_obj(o->li + 0xe0, VT_EDITRATING, &er)) return 0;
    if (!im_obj(head + 0xf0, VT_IMGBUTTON, &o->shut) || !im_obj(head + 0xf8, VT_PLAYINFOFN, &fn) || !im_obj(fn + 0xc8, VT_IMGBUTTON, &o->edit) || !im_flags(o->edit, &f)) return 0;
    o->can = !(f & 0x1000);
    int32_t pic[6];
    ea b[6];
    int on[6];
    for (int i = 0; i < 6; i++) {
        if (!im_obj(sel + 0xc8 + 8 * (unsigned)i, VT_IMGBUTTON, &b[i]) || !br_rd(b[i] + 0x1e0, &pic[i], 4) || !im_flags(b[i], &f)) return 0;
        on[i] = f >> 1 & 1;
    }
    if (!on[0] || !on[1] || on[2] == on[3] || on[4] == on[5] || on[2] != on[4]) return 0;
    o->link = on[3];
    const int at[4] = { 0, 1, on[2] ? 2 : 3, on[4] ? 4 : 5 };
    for (int d = 0; d < 4; d++) {
        o->tab[d] = b[at[d]];
        if (pic[at[d]]) continue;
        if (o->deck >= 0) return 0; /* two of them: caught half way */
        o->deck = d;
    }
    if (!im_obj(er + 0xe0, VT_RATINGPOP, &o->pop) || !im_flags(er, &f)) return 0;
    o->popup = f >> 1 & 1;
    uint8_t s[2];
    uint64_t tr = 0;
    if (!br_rd(o->pop + IP_MARK, s, 2) || !im_obj(o->pop + IP_OK, VT_IMGBUTTON, &o->yes) || !im_obj(o->pop + IP_CANCEL, VT_IMGBUTTON, &o->no) || !br_u64(o->pop + IP_TRACK, &tr)) return 0;
    o->mark = s[0] <= 5 ? s[0] : -1, o->stars = s[1] <= 5 ? s[1] : -1; /* no numbers yet before the first track */
    if (o->deck < 0) return !o->open && (o->ok = 1); /* before it was ever opened no tab is chosen */
    if (tr >= 0x10000 && !(tr & 7)) { /* the track behind it, when it is one of a deck of ours */
        uint64_t v = 0, w = 0;
        uint32_t d = 9;
        ea ti;
        if (br_u64(tr, &v) && v == VT_LOCALTRACK && br_u64(tr - 0xc0, &w) && w == VT_LOCALPLAYER && br_u32(tr - 0xc0 + 0x38, &d) && d == (uint32_t)o->deck && br_u64(tr + 0x28, &o->media) && br_u32(tr + 0x30, &o->id) && im_ptr(tr + 0x70, &ti)) {
            uint8_t t[2];
            if (br_rd(ti + TI_STARS, t, 2) && t[1] && t[0] <= 5) o->info_stars = t[0];
            if (!br_str(ti + TI_TITLE, o->title, sizeof o->title)) o->title[0] = 0;
            o->track = tr, o->ti = ti, o->loaded = 1;
        }
    }
    return o->ok = 1;
}
#endif
