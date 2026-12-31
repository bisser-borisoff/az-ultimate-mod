/* SPDX-License-Identifier: GPL-3.0-only
 * The stock header of WAVEFORM and of the BROWSE screens in EP147 (XDJ-AZ fw 2.00, md5 8daa1de5...), read only: its buttons and what they say, the title, the
 * recording. For our own strip over its left part (top.h). Every place and state is in docs/az-mods-2/header/stock-strip.md.
 *
 * WaveformView +0x3e8 is the header (constructor 0x1de5360): +0xf0 the seven buttons (0x1de7d58), each a ToggleImagesButton whose +0x1e0 says which of its pictures
 * shows, that is its state. The BROWSE screens have another (0x1ddb278), a child of the view: its children are told by their class, the buttons by the name EP147 (or the
 * core: AZ_COLUMNS, AZ_COLRESET) gave them, and stand where they stand. Whatever is seen there and is not known: TM_OTHER, and the stock header shows, whole. */
#ifndef NS_TOP_MAP_H
#define NS_TOP_MAP_H
#include "brfield.h"
enum { TM_OTHER = -1, TM_NOT, TM_GOOD }; /* something we do not know is in it; not to be read just now; good */
enum { TB_2, TB_24, TB_4, TB_SINGLE, TB_SMART, TB_AHOT, TB_ACUE, TB_N }; /* WAVEFORM's */
enum { TB_BACK, TB_COLUMNS, TB_RESET, TB_PREVIEW, TB_FONT, TB_BN };   /* BROWSE's */
#define TV_WHEAD   0x3006a58 /* status_area::waveform::StatusAreaWidget */
#define TV_WSET    0x3007890 /* WaveformSettingButtonWidget: its buttons from +0xc8 */
#define TV_BHEAD   0x2ffe778 /* status_area::browse::StatusAreaWidget */
#define TV_PAGE    0x2fff2d8 /* browse::PageInfoWidget: back, the category's picture, the title */
#define TV_FUNC    0x2ffc330 /* browse::BrowseFunctionWidget: Preview, the letters' size, the core's two */
#define TV_DEVICE  0x2e32658 /* device_icon::StatusAreaDeviceIconWidget: +0xd0 its picture (95 x 70, at 5,0), +0xc5 the bar's color, ARGB */
#define TV_MISC    0x300ec88 /* internet, Wi-Fi, Bluetooth, the recording: the right end, which stays the stock's */
#define TV_REC     0x3012548 /* RecordingStatusWidget: +0xf8 the dot */
#define TV_ONOFF   0x300d078 /* OnOffImageComponent: +0xc8 which picture; the dot's 1 is red */
#define TV_IMAGES  0x2d61890 /* ImagesComponent: +0xc8 which, +0xd0 the pictures, +0xe0 how many */
#define TV_BUTTON  0x2cd9780 /* ToggleImagesButton */
#define TV_LABEL   0x350c7c0 /* juce::Label: +0x170 its text */
#define TV_IMAGEC  0x350c620 /* juce::ImageComponent */
#define TV_PIXELS  0x34f6228 /* what a juce::Image points to: +0x10 w, h, +0x48 the pixels, +0x50 bytes a pixel, a line */
#define TV_HEADAT  0x3e8     /* WaveformView: the header */
#define TV_TITLE   128
typedef struct { ea at, kids; uint64_t vt; int x, y, w, h, n, vis, dis; } tm_comp;
typedef struct { int on /* it is seen */, dis, state, n /* of its states */, x, w; } tm_btn;
typedef struct { tm_btn b[TB_N]; int rec; } tm_wave;
typedef struct {
    tm_btn b[TB_BN];
    int find, typing;        /* SEARCH: its field stands in the title's place; the keyboard is up */
    br_field field;
    int title_x; char title[TV_TITLE];
    ea icon, stream, device; /* the pictures: the category's, a streaming service's (0 none), the medium's */
    ea associated;           /* separate port label above a service tile */
    uint32_t bar;            /* the medium's color; 0 none */
    int other;               /* over its picture: LINK, another player's number: it is not simply a stick of this deck */
    int rec;
} tm_browse;

static int tm_get(ea a, tm_comp *c)
{
    union { uint8_t b[0xc8]; uint64_t q[25]; int32_t i[50]; } u;
    if (a < 0x10000 || (a & 7) || !br_rd(a, u.b, sizeof u.b)) return 0;
    *c = (tm_comp){ a, u.q[8], u.q[0], u.i[8], u.i[9], u.i[10], u.i[11], u.i[20], u.b[0xc0] >> 1 & 1, u.b[0xc1] >> 4 & 1 };
    return c->n >= 0 && c->n <= 64;
}
static int tm_kids(const tm_comp *c, tm_comp k[64])
{
    ea a[64];
    if (!c->n) return 0;
    if (c->kids < 0x10000 || (c->kids & 7) || !br_rd(c->kids, a, 8u * (unsigned)c->n)) return -1;
    for (int i = 0; i < c->n; i++) if (!tm_get(a[i], &k[i])) return -1;
    return c->n;
}
static int tm_seen(const tm_comp *c) { return c->vis && c->w > 0 && c->h > 0; }
static int tm_name(ea c, char *o, size_t n) { return br_str(c + 8, o, n); }
/* a button of n states at most `most`; x: its parent's */
static int tm_button(const tm_comp *c, int x, int most, tm_btn *o)
{
    int32_t v[7]; /* +0x1e0 which, .. +0x1f8 how many */
    if (c->vt != TV_BUTTON || !br_rd(c->at + 0x1e0, v, sizeof v) || v[0] < 0 || v[6] < 1 || v[6] > most || v[0] >= v[6]) return 0;
    *o = (tm_btn){ tm_seen(c), c->dis, v[0], v[6], x + c->x, c->w };
    return 1;
}
static int tm_rec(const tm_comp *misc, int *rec)
{
    tm_comp k[64], d;
    uint64_t dot;
    int32_t i;
    const int n = tm_kids(misc, k);
    for (int j = 0; j < n; j++) if (k[j].vt == TV_REC) {
        if (!br_u64(k[j].at + 0xf8, &dot) || !tm_get(dot, &d) || d.vt != TV_ONOFF || !br_rd(dot + 0xc8, &i, 4) || i < 0 || i > 1) return 0;
        return *rec = i, 1;
    }
    return 0;
}
/* WAVEFORM's */
static int tm_read_wave(ea view, tm_wave *o)
{
    static const char *const NAME[TB_N] = { "display2DeckButton", "display2_4DeckButton", "display4DeckButton", "playModeButton", "smartCueButton", "autoHotCueButton", "autoCueButton" };
    static const uint8_t AT[TB_N] = { 4, 5, 6, 0, 1, 2, 3 }; /* its place among the seven */
    uint64_t head, set, b[TB_N];
    tm_comp h, s, k[64], c;
    char name[32];
    memset(o, 0, sizeof *o);
    if (!br_u64(view + TV_HEADAT, &head) || !tm_get(head, &h) || h.vt != TV_WHEAD || !br_u64(head + 0xf0, &set) || !tm_get(set, &s) || s.vt != TV_WSET || !br_rd(set + 0xc8, b, sizeof b)) return TM_NOT;
    if (!tm_seen(&h) || !tm_seen(&s)) return TM_NOT;
    for (int i = 0; i < TB_N; i++) if (!tm_get(b[AT[i]], &c) || !tm_button(&c, s.x, 2, &o->b[i]) || !tm_name(c.at, name, sizeof name) || strcmp(name, NAME[i])) return TM_NOT;
    if (o->b[TB_2].state + o->b[TB_24].state + o->b[TB_4].state != 1) return TM_NOT; /* the deck program sets them one after the other */
    const int n = tm_kids(&h, k);
    int r = 0;
    for (int i = 0; i < n; i++) if (k[i].vt == TV_MISC) r = tm_rec(&k[i], &o->rec);
    return n < 0 || !r ? TM_NOT : TM_GOOD;
}
/* a juce::Image's pixels for a member at address a: its size; 0 none */
static ea tm_picture(ea a, int *w, int *h)
{
    uint64_t p = 0, q[4];
    if (!br_u64(a, &p) || p < 0x10000 || (p & 7) || !br_rd(p, q, 0x18) || q[0] != TV_PIXELS) return 0;
    *w = (int)(q[2] & 0xffffffff), *h = (int)(q[2] >> 32);
    return *w > 0 && *h > 0 && *w <= 512 && *h <= 512 ? p : 0;
}
/* its pixels, 0xAARRGGBB, colors multiplied by alpha; w, h as tm_picture() told */
static int tm_pixels(ea p, int w, int h, uint32_t *px)
{
    uint64_t d;
    int32_t s[2];
    static __thread uint8_t line[512 * 4];
    if (!br_u64(p + 0x48, &d) || !br_rd(p + 0x50, s, 8) || (s[0] != 4 && s[0] != 3) || s[1] < s[0] * w || s[1] > 8192 || d < 0x10000) return 0;
    for (int y = 0; y < h; y++) {
        if (!br_rd(d + (uint64_t)s[1] * (unsigned)y, line, (size_t)(s[0] * w))) return 0;
        for (int x = 0; x < w; x++) { const uint8_t *c = line + x * s[0]; px[y * w + x] = (uint32_t)(s[0] == 4 ? c[3] : 255) << 24 | (uint32_t)c[2] << 16 | (uint32_t)c[1] << 8 | c[0]; }
    }
    return 1;
}
/* StatusAreaDeviceIconWidget, 1c82f04..1c8311c. LINK has the very
 * same bounds. Only +e0 is associatedMemoryDevice, with four images. */
static ea tm_associated(ea device, const tm_comp *c)
{
    ea child, arr;
    uint32_t at, n;
    int w, h;
    if (c->vt != TV_IMAGES || c->x != 21 || c->y || c->w != 79 || c->h != 16 || c->n ||
        !br_u64(device + 0xe0, &child) || child != c->at ||
        !br_u32(child + 0xc8, &at) || at >= 4 || !br_u32(child + 0xe0, &n) || n != 4 ||
        !br_u64(child + 0xd0, &arr) || arr < 0x10000 || (arr & 7) || arr > UINT64_MAX - 32) return 0;
    ea label = tm_picture(arr + at*8, &w, &h);
    return label && w == 79 && h == 16 ? label : 0;
}
/* Fingerprints of the complete opaque ARGB pictures in EP147 2.00.
 * The port is not encoded by the service's MediaID. */
static uint32_t tm_fingerprint(const uint32_t *px, int n)
{
    uint32_t h = 2166136261u;
    for (int i = 0; i < n; i++) h = (h ^ px[i]) * 16777619u;
    return h;
}
static int tm_service_tile(const uint32_t *px)
{
    switch (tm_fingerprint(px, 95*70)) {
    case 0xea2cfb53: /* Apple Music */
    case 0x7fbe2b57: /* Beatport */
    case 0xdee6f632: /* Spotify */
    case 0x84d5c091: return 1; /* TIDAL */
    default: return 0;
    }
}
static int tm_service_port(const uint32_t *px)
{
    const uint32_t h = tm_fingerprint(px, 79*16);
    return h == 0x68e41528 ? 1 : h == 0x43b28fd5 ? 2 : 0;
}
/* the BROWSE screens'. view: the component of the view on the screen */
static int tm_read_browse(ea view, tm_browse *o)
{
    static const char *const FUNC[4] = { "AZ_COLUMNS", "AZ_COLRESET", "previewButton", "fontSizeButton" };
    tm_comp v, vk[64], h, k[64], p[64];
    char name[32];
    int page = 0, func = 0, dev = 0, misc = 0, w, he;
    memset(o, 0, sizeof *o);
    if (!tm_get(view, &v)) return TM_NOT;
    const int nv = tm_kids(&v, vk);
    h.at = 0;
    for (int i = 0; i < nv; i++) if (vk[i].vt == TV_BHEAD) h = vk[i];
    if (nv < 0 || !h.at || !tm_seen(&h)) return TM_NOT;
    const int n = tm_kids(&h, k);
    if (n < 0) return TM_NOT;
    for (int i = 0; i < n; i++) {
        const tm_comp *c = &k[i];
        if (!tm_seen(c)) continue;
        if (c->vt == TV_MISC) { if (!tm_rec(c, &o->rec)) return TM_NOT; misc = 1; continue; }
        if (c->x >= 915) continue; /* the right end is the stock's own */
        const int m = tm_kids(c, p);
        if (m < 0) return TM_NOT;
        if (c->vt == TV_PAGE) {
            page = 1;
            for (int j = 0; j < m; j++) {
                if (!tm_seen(&p[j])) continue;
                if (p[j].vt == TV_LABEL) { if (!br_str(p[j].at + 0x170, o->title, sizeof o->title)) return TM_NOT; o->title_x = c->x + p[j].x; }
                else if (p[j].vt == TV_BUTTON) { if (!tm_button(&p[j], c->x, 1, &o->b[TB_BACK])) return TM_NOT; }
                else if (p[j].vt == TV_IMAGEC) { for (ea a = 0xc8; a < 0xf8 && !o->icon; a += 8) o->icon = tm_picture(p[j].at + a, &w, &he); if (!o->icon || w != 50 || he != 50) return TM_NOT; }
                else if (p[j].vt == TV_IMAGES) {
                    uint64_t arr; int32_t is, all;
                    if (!br_rd(p[j].at + 0xc8, &is, 4) || !br_u64(p[j].at + 0xd0, &arr) || !br_rd(p[j].at + 0xe0, &all, 4) || is < 0 || is >= all || !(o->stream = tm_picture(arr + 8u * (unsigned)is, &w, &he)) || w > 32 || he > 32) return TM_NOT;
                } else return TM_OTHER;
            }
        } else if (c->vt == TV_SEARCHBAR) {
            uint8_t up = 0;
            if (c->x != 102 || c->y != 10 || (c->w != 544 && c->w != 426 && c->w != 308) || c->h != 50 || !br_is(view, VT_SEARCHVIEW) || !br_rd(view + SV_KEYBOARD + 0xc0, &up, 1) || !bf_read(view, &o->field)) return TM_NOT;
            page = 1, o->find = c->w /* 544, with COLUMN EDIT 426 (b.sr's deck, 2026-12-28), with its reset too 308 */, o->typing = up >> 1 & 1;
        } else if (c->vt == TV_FUNC) {
            func = 1;
            for (int j = 0; j < m; j++) {
                if (!tm_seen(&p[j])) continue;
                int f = 0;
                if (p[j].vt != TV_BUTTON) return TM_OTHER;
                if (!tm_name(p[j].at, name, sizeof name)) return TM_NOT;
                while (f < 4 && strcmp(name, FUNC[f])) f++;
                if (f == 4) return TM_OTHER;
                if (!tm_button(&p[j], c->x, 3, &o->b[TB_COLUMNS + f])) return TM_NOT;
            }
        } else if (c->vt == TV_DEVICE) {
            dev = 1;
            if (!(o->device = tm_picture(c->at + 0xd0, &w, &he)) || w != 95 || he != 70 || !br_rd(c->at + 0xc5, &o->bar, 4)) return TM_NOT;
            if (o->bar >> 24 < 128) o->bar = 0;
            for (int j = 0; j < m; j++) if (tm_seen(&p[j])) {
                if (o->associated || !(o->associated = tm_associated(c->at, &p[j]))) o->other = 1;
            }
        } else return TM_OTHER;
    }
    return page && func && dev && misc ? TM_GOOD : TM_NOT;
}
#endif
