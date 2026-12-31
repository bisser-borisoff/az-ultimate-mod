/* SPDX-License-Identifier: GPL-3.0-only
 * Shared by the read-only EP147 2.00 probes. See docs/shortcut-source.md.
 * Keep one zero-initialized cache per page and target process. No text or model
 * survives in it. The caller still owns the stock handoff, including overlays. */
#ifndef NS_BRPAGES_H
#define NS_BRPAGES_H
#include "brmodel.h"
#include "browse_map.h"
#include "msg_box.h"

enum { BP_ROOM = 32768, BP_TEXTS = 20 };
enum { BP_WRONG_TYPE=1, BP_REPLACED };
/* uncovered normally means an unconditional veto. Only the continuous
 * SOURCE reader may distinguish these two short-lived inconsistencies. */
enum { BP_SOURCE_GAP=2 };
typedef struct { ea at; uint32_t n, pos; } bp_span;
typedef struct { bp_span span[BR_VECS]; int n, building; uint32_t bytes; int follow, prefix, different, uncovered, body, changed, pane; ea view; const char *reason; } br_page_cache;
typedef struct {
    br_page_cache *plan;
    int have, bad, texts, used, settling;
    uint8_t seen[BR_VECS];
    uint8_t bytes[BP_ROOM];
#if BR_SOURCE
    ea local_at;
    uint8_t local[0xc0]; /* sparse root, populated by src_root */
#endif
    struct { ea at; char *out; const char *expect; } text[BP_TEXTS];
} bp_scan;
/* Static descriptions only. Never log the contents of a page. Discovery
 * can touch several missing spans, so keep the first specific failure. */
static inline int bp_fail(bp_scan *s, int result, const char *reason)
{
    if (!s->plan->reason) s->plan->reason=reason;
    return result;
}
static inline uint64_t bp_q(const void *p) { uint64_t v; memcpy(&v, p, 8); return v; }
static inline uint32_t bp_u(const void *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static inline int bp_ptr(ea a) { return a >= 0x10000 && a < (1ull << 48) && !(a & 7); }
static inline int bp_visible(const uint8_t *p) { return (p[0xc0] & 2) != 0; }
static inline int bp_disabled(const uint8_t *p) { return (p[0xc1] & 16) != 0; }

/* While discovering a tree, request all known siblings before returning.
 * On the next invocation even the leaves are in the first vector. */
static inline const uint8_t *bp_get(bp_scan *s, ea at, uint32_t n)
{
    br_page_cache *p = s->plan;
    if (!bp_ptr(at) || !n || n > BP_ROOM || at + n > (1ull << 48)) { s->bad = 1; return NULL; }
    for (int i = 0; i < p->n; i++)
        if (p->span[i].at == at && p->span[i].n == n) {
            if (i < s->have && !s->seen[i]) { s->seen[i] = 1; s->used++; }
            return i < s->have ? s->bytes + p->span[i].pos : NULL;
        }
    if (p->n == BR_VECS || p->bytes > BP_ROOM - n) { s->bad = 1; return NULL; }
    p->span[p->n++] = (bp_span){at, n, p->bytes};
    p->bytes += n;
    return NULL;
}
static inline int bp_vector(br_page_cache *p, br_vec *v, uint8_t *out, int start)
{
    for (int i = start; i < p->n; i++) {
        const bp_span *b = p->span + i;
        v[i-start] = (br_vec){b->at, out + b->pos, b->n};
    }
    return p->n - start;
}
static inline int bp_rect(const uint8_t *c, ea vt, ea parent, int x, int y, int w, int h)
{
    return c && bp_q(c) == vt && (!parent || bp_q(c + 0x18) == parent) &&
           bp_u(c + 0x20) == (uint32_t)x && bp_u(c + 0x24) == (uint32_t)y &&
           bp_u(c + 0x28) == (uint32_t)w && bp_u(c + 0x2c) == (uint32_t)h;
}
/* br_view's root. Only one registered ViewObjectManager is understood.
 * Recheck the entire path, including the registry, on every pass. */
static inline ea bp_registered(bp_scan *s, ea addr)
{
    const uint8_t *map = bp_get(s, addr + 8, 20);
    if (!map) return 0;
    uint32_t n = bp_u(map + 16);
    if (!n || n > 512) return 0;
    const uint8_t *b = bp_get(s, bp_q(map), n * 8);
    if (!b) return 0;
    ea node = 0;
    for (uint32_t i = 0; i < n; i++) if (bp_q(b + i * 8)) {
        if (node) return 0;
        node = bp_q(b + i * 8);
    }
    const uint8_t *e = bp_get(s, node, 24);
    if (!e || bp_q(e + 16)) return 0;
    return bp_q(e+8);
}
static inline ea bp_view(bp_scan *s)
{
    ea obj=bp_registered(s,MAP_VIEWSTATE);
    if (!obj) return 0;
    const uint8_t *vo = bp_get(s, obj, 32);
    if (!vo || bp_q(vo) != VT_VIEWOBJ) return 0;
    const uint8_t *tm = bp_get(s, bp_q(vo + 0x18), 0x158);
    return tm && bp_q(tm) == VT_VTM ? bp_q(tm + 0x150) : 0;
}
/* Validate the view type before asking for the rest of its object. */
static inline int bp_type(bp_scan *s, ea view, ea vt)
{
    const uint8_t *p = bp_get(s,view,8);
    if (!p) return BR_NOTYET;
    if (bp_q(p)==vt) return BR_GOOD;
    s->plan->different=BP_WRONG_TYPE;
    return BR_STOCK;
}
/* A popup can remain attached while hidden. Only inspect the visibility
 * flags of an unrecognised child. "required" is the prefix of allowed[]
 * which must be present exactly once. Each page can validate a single
 * foreground child separately. Never let another child follow it. */
static inline int bp_children(bp_scan *s, const uint8_t *v, const ea *allowed, unsigned required, unsigned count, ea *front)
{
    unsigned n=bp_u(v+0x50);
    if (n<required || n>24) return BR_STOCK;
    const uint8_t *children=bp_get(s,bp_q(v+0x40),8*n);
    if (!children) return BR_NOTYET;
    unsigned seen=0;
    int ready=1;
    for (unsigned j=0;j<n;j++) {
        ea child=bp_q(children+8*j);
        if (!bp_ptr(child)) return BR_STOCK;
        unsigned i=0;
        while (i<count && child!=allowed[i]) i++;
        if (i<count) {
            if (seen & (1u<<i)) return BR_STOCK;
            seen |= 1u<<i;
        } else {
            const uint8_t *flags=bp_get(s,child+0xc0,2);
            if (!flags) ready=0;
            else if (*flags & 2) {
                if (!front || j+1!=n) return BR_STOCK;
                *front=child;
            }
        }
    }
    unsigned mask=(1u<<required)-1;
    if ((seen & mask)!=mask) return BR_STOCK;
    return ready ? BR_GOOD : BR_NOTYET;
}
/* Only a single, topmost MultilingualPopupWidget can be a card. Its
 * transparent hit area fills the display. For an opening we need the
 * actual panel and every visible line inside it, in view coordinates. */
static inline int bp_box(bp_scan *s, ea view, ea message, src_panel *native)
{
    const uint8_t *kind=bp_get(s,message,8);
    if (!kind) return BR_NOTYET;
    if (bp_q(kind)!=MV_BOX) return BR_STOCK;
    const uint8_t *box=bp_get(s,message,0x248);
    if (!box) return BR_NOTYET;
    unsigned n=bp_u(box+0x50);
    if (!bp_rect(box,MV_BOX,view,0,0,1280,800) || !bp_visible(box) || bp_disabled(box) ||
        bp_q(box+0x38) || n<2 || n>32) return BR_STOCK;
    const uint8_t *back=bp_get(s,bp_q(box+0x240),0xa0);
    if (!back) return BR_NOTYET;
    if (bp_q(back)!=MV_BOX_BACK || bp_q(back+0x98)!=message) return BR_STOCK;
    const uint8_t *kids=bp_get(s,bp_q(box+0x40),8*n);
    if (!kids) return BR_NOTYET;
    int ready=1, fits=1;
    src_panel panel={0};
    for (unsigned i=0;i<n;i++) {
        const uint8_t *p=bp_get(s,bp_q(kids+8*i),0xc2);
        if (!p) { ready=0; continue; }
        if (bp_q(p+0x18)!=message || bp_q(p)!=(i ? VT_LABEL : 0x34ffe50)) return BR_STOCK;
        if (!bp_visible(p)) continue;
        unsigned x=bp_u(p+32), y=bp_u(p+36), w=bp_u(p+40), h=bp_u(p+44);
        if (bp_q(p+0x38) || x>=1280 || y<70 || y>=800 || !w || !h || w>1280-x || h>800-y)
            fits=0;
        else if (!i) panel=(src_panel){x,y,w,h};
        else if ((int)x<panel.x || (int)y<panel.y || (int)(x+w)>panel.x+panel.w ||
                 (int)(y+h)>panel.y+panel.h) fits=0;
    }
    if (fits) *native=panel;
    return ready ? BR_GOOD : BR_NOTYET;
}
/* After the structural pair, use the same presenter/record/line checks
 * and renderer as BROWSE. Questions and torn readings always veto.
 * A legible card and a native cut are mutually exclusive. */
static inline int bp_present(br_model *m, ea message, src_panel *native, int (*show)(const br_model *))
{
    if (!message) return BR_GOOD;
    mb_box b;
    if (mb_read(message,&b)!=MB_OURS) return BR_STOCK;
    m->box=b.at;
    m->box_sum=mb_sum(&b);
    int rc=show(m);
    if (rc>0) *native=(src_panel){0};
    else {
        if (rc<0 || !native->w || mb_read(m->box,&b)!=MB_OURS ||
            mb_sum(&b)!=m->box_sum) return BR_STOCK;
        m->box=0;
    }
    return BR_GOOD;
}
/* A foreground sibling may be an external modal. Inspect only visibility,
 * never the sibling's text or descendants. Include this path in both vectors. */
static inline int bp_above(bp_scan *s, ea child, const uint8_t *v)
{
    ea parent = bp_q(v+0x18);
    for (int d=0; parent && d<6; d++) {
        const uint8_t *p=bp_get(s,parent,0xc2);
        if (!p) return BR_NOTYET;
        unsigned n=bp_u(p+0x50);
        if (!n || n>64 || bp_disabled(p) || !bp_visible(p)) return BR_STOCK;
        const uint8_t *kids=bp_get(s,bp_q(p+0x40),8*n);
        if (!kids) return BR_NOTYET;
        int found=0, ready=1;
        for (unsigned i=0;i<n;i++) {
            ea at=bp_q(kids+8*i);
            if (at==child) { if (found) return BR_STOCK; found=1; }
            else if (found) {
                const uint8_t *f=bp_get(s,at+0xc0,2);
                if (!f) ready=0;
                else if (*f & 2) return BR_STOCK;
            }
        }
        if (!found) return BR_STOCK;
        if (!ready) return BR_NOTYET;
        child=parent;
        parent=bp_q(p+0x18);
    }
    return parent ? BR_STOCK : BR_GOOD;
}
static inline int bp_text(bp_scan *s, ea at, char *out, const char *expect)
{
    if (s->texts == BP_TEXTS || at < 0x10000 || at >= (1ull << 48)) return 0;
    s->text[s->texts].at = at;
    s->text[s->texts].expect = expect;
    s->text[s->texts++].out = out;
    return 1;
}
static inline int bp_name(bp_scan *s, ea at, char *out)
{
    return bp_text(s,at,out,NULL);
}
static inline int bp_utf8(const uint8_t *p, size_t n)
{
    for (size_t i = 0; i < n;) {
        unsigned a = p[i++];
        if (a < 32 || a == 127 || (a >= 128 && a < 194) || a > 244) return 0;
        if (a < 128) continue;
        unsigned k = a < 224 ? 1 : a < 240 ? 2 : 3;
        if (i + k > n || (a == 224 && p[i] < 160) || (a == 237 && p[i] >= 160) ||
            (a == 240 && p[i] < 144) || (a == 244 && p[i] >= 144)) return 0;
        while (k--) if ((p[i++] & 192) != 128) return 0;
    }
    return 1;
}
/* No text addresses in the cache. Only after an allowed page has passed
 * all structural checks, bracket its strings with the second metadata read.
 * Fail closed on a page boundary. JUCE strings are shared, immutable UTF-8. */
enum { BP_MOVED=2 };
static inline int bp_confirm(bp_scan *s)
{
    uint8_t again[BP_ROOM], a[BP_TEXTS][BP_NAME], b[BP_TEXTS][BP_NAME];
    br_vec v[BR_VECS];
    const int k = s->texts;
    if (s->have + 2*k > BR_VECS) return bp_fail(s,BR_STOCK,"too many text spans");
    int n = bp_vector(s->plan, v+k, again, 0);
    for (int i = 0; i < k; i++) {
        ea at = s->text[i].at;
        uint32_t room = 4096 - (uint32_t)(at & 4095);
        if (room > BP_NAME) room = BP_NAME;
        v[i] = (br_vec){at, a[i], room};
        v[k+n+i] = (br_vec){at, b[i], room};
    }
    if (br_rdv(v, n+2*k) != n+2*k) return bp_fail(s,BR_NOTYET,"confirmation read");
    if (memcmp(s->bytes, again, s->plan->bytes)) {
        s->plan->reason="page changed during read";
        if (s->plan->follow && s->plan->prefix) {
            /* The second copy may already have the next row count.
             * Check the shell again without another memory read. */
            memcpy(s->bytes,again,s->plan->bytes);
            return BP_MOVED;
        }
        return BR_NOTYET;
    }
    for (int i = 0; i < k; i++) {
        const uint8_t *end = memchr(a[i], 0, v[i].n);
        if (!end) return bp_fail(s,BR_STOCK,"long or split text");
        size_t len = (size_t)(end - a[i]);
        if (memcmp(a[i], b[i], len+1) || !bp_utf8(a[i], len)) return bp_fail(s,BR_NOTYET,"changed or invalid text");
        if (s->text[i].expect) {
            if (strcmp((const char *)a[i],s->text[i].expect)) return bp_fail(s,BR_STOCK,"colour name");
        } else memcpy(s->text[i].out, a[i], len+1);
    }
    return BR_GOOD;
}
typedef int (*bp_decoder)(bp_scan *, ea, void *);
static inline int bp_read(br_page_cache *p, bp_decoder decode, void *out, size_t size)
{
    bp_scan s;
    br_vec v[BR_VECS];
    s.plan = p;
    s.have = s.bad = 0;
    int rc = BR_NOTYET;
    /* Two calls at most, including discovery. A cold caller retries while
     * building, without a gesture grant. Never follow a changed graph on
     * an established plan or retain a branch which is no longer in use. */
    if (!p->n) p->building = 1;
    int calls = 0;
    p->different = p->prefix = p->uncovered = p->body = p->changed = p->pane = 0;
    for (;;) {
        int n = bp_vector(p, v, s.bytes, s.have);
        p->reason=NULL;
        s.settling=0;
        if (n && br_rdv(v, n) != n) { p->reason="page read"; break; }
        calls += n != 0;
        s.have = p->n;
        s.texts = s.used = 0;
        memset(s.seen,0,sizeof s.seen);
        memset(out, 0, size);
        ea view = bp_view(&s);
        if (view && p->view && view!=p->view) { p->reason="view replaced"; p->different=BP_REPLACED; break; }
        p->view=view;
        int r = view ? decode(&s, view, out) : BR_NOTYET;
        if (!view) p->reason="view registry";
        if (s.bad && !p->reason) p->reason="invalid or excessive spans";
        if (s.bad || r == BR_STOCK) { rc = BR_STOCK; break; }
        if (s.used != s.have || (!p->building && s.have != p->n)) {
            if (!p->reason) p->reason="page spans changed";
            break;
        }
        if (s.have != p->n && calls < 2) continue;
        if (s.have != p->n || (r == BR_GOOD && calls == 2)) {
            memset(out,0,size);
            return BR_NOTYET;
        }
        if (r == BR_GOOD) rc = bp_confirm(&s);
        if (rc == BR_GOOD) { p->reason=NULL; p->building = 0; return rc; }
        if (rc==BP_MOVED) {
            rc=BR_NOTYET;
            p->prefix=p->body=p->changed=p->pane=s.used=s.texts=0;
            memset(s.seen,0,sizeof s.seen);
            memset(out,0,size);
            if (bp_view(&s)!=view) {
                p->reason="view replaced";
                p->different=BP_REPLACED;
            } else if (decode(&s,view,out)==BR_STOCK || s.bad || !p->prefix) rc=BR_STOCK;
        }
        break;
    }
    /* Only the continuous reader can keep a validated shell while the
     * media rows or the selected pane are being rebuilt. Never keep text,
     * old row spans, or a plan after a failed transfer or a stock veto. */
    if (p->follow && rc==BR_NOTYET && p->prefix && !s.bad && p->prefix<=s.have &&
        (s.settling || (calls<2 && (s.used!=s.have || s.have!=p->n)))) {
        p->n=p->prefix;
        p->bytes=p->span[p->n-1].pos+p->span[p->n-1].n;
        p->building=1;
        memset(out,0,size);
        return BR_NOTYET;
    }
    p->view=0;
    p->building = p->n = 0;
    p->bytes = 0;
    memset(out, 0, size);
    return rc;
}
#endif
