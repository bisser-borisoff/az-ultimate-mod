/* SPDX-License-Identifier: GPL-3.0-only */
#include "pdb.h"
#include "utf8.h"
#include "title_text.h"
#include <fcntl.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include "anlz.h"
#include "anlz_index.h"
static uint32_t u32(const unsigned char *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t u16(const unsigned char *p) { return p[0] | (uint32_t)p[1] << 8; }
/* a string of the library at o, as UTF-8; -1: it does not lie in the page */
static int str(const unsigned char *pg, size_t ps, size_t o, char *out, size_t n)
{
    size_t k = 0;
    if (o >= ps || !n) return -1;
    const unsigned c = pg[o];
    if (c & 1) {
        const size_t l = c >> 1;
        if (l < 1 || o + l > ps) return -1;
        for (size_t i = 1; i < l && k + 1 < n; i++) out[k++] = (char)pg[o + i];
    } else {
        if (ps - o < 4) return -1;
        const size_t l = u16(pg + o + 1);
        if (l < 4 || o + l > ps || (c == 0x90 && (l & 1))) return -1;
        if (c != 0x90) for (size_t i = 4; i < l && k + 1 < n; i++) out[k++] = (char)pg[o + i];
        else for (size_t i = 4; i + 1 < l; i += 2) {
            uint32_t u = u16(pg + o + i);
            if (u >= 0xd800 && u <= 0xdfff) {
                if (u >= 0xdc00 || i + 3 >= l) return -1;
                uint32_t lo = u16(pg + o + i + 2);
                if (lo < 0xdc00 || lo > 0xdfff) return -1;
                u = 0x10000 + ((u - 0xd800) << 10) + lo - 0xdc00;
                i += 2;
            }
            const int b = u < 0x80 ? 1 : u < 0x800 ? 2 : u < 0x10000 ? 3 : 4;
            if (k + (size_t)b + 1 > n) break;
            if (b == 1) out[k++] = (char)u;
            else {
                static const unsigned char L[5] = { 0, 0, 0xc0, 0xe0, 0xf0 };
                out[k++] = (char)(L[b] | (u >> 6 * (b - 1)));
                for (int j = b - 2; j >= 0; j--) out[k++] = (char)(0x80 | (u >> 6 * j & 63));
            }
        }
    }
    if (utf8_span(out,k) != k) return -1;
    out[k] = 0;
    return (int)k;
}
/* every row of a table: fn gives 1 to stop */
int plain_open(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) return -1;
    const int fd = open(path, O_RDONLY | O_NONBLOCK | O_NOCTTY | O_CLOEXEC);
    if (fd >= 0 && (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode))) { close(fd); return -1; }
    return fd;
}
/* The header is separate so a page refill cannot change the directory.
 * No mmap of a device that may disappear under either process. */
typedef struct {
    int fd;
    size_t base, end;
    void (*pace)(int);
    int (*cancel)(void);
    unsigned char head[28+64*16], data[PDB_WINDOW];
} pages;
static const unsigned char *page_at(pages *f, size_t len, size_t off, size_t ps)
{
    if (f->cancel && f->cancel()) return NULL;
    if (off < f->base || off+ps > f->end) {
        if (f->end && f->pace) f->pace(0);
        f->base = f->end = off;
        const size_t n = len-off < PDB_WINDOW ? len-off : PDB_WINDOW;
        while (f->end-off < n) {
            size_t k = f->end-off;
            ssize_t r = pread(f->fd,f->data+k,n-k,(off_t)f->end);
            if (r < 0 && errno == EINTR) continue;
            if (r <= 0) return NULL;
            f->end += (size_t)r;
        }
    }
    return f->data + (off-f->base);
}
static pages *open_pages(int fd, size_t len, void (*pace)(int), int (*cancel)(void))
{
    if (len < 512 || len >= PDB_LIMIT) return NULL;
    pages *f = malloc(sizeof *f);
    if (!f) return NULL;
    f->fd=fd; f->base=f->end=0; f->pace=pace; f->cancel=cancel;
    if (!page_at(f,len,0,512)) { free(f); return NULL; }
    memcpy(f->head,f->data,len < sizeof f->head ? len : sizeof f->head);
    return f;
}
static int scan(pages *file, const unsigned char *d, size_t len, uint32_t type, int strict, int (*fn)(void *, const unsigned char *, size_t, size_t), void *u)
{
    if (len < 28) return 0;
    const size_t ps = u32(d + 4);
    const uint32_t nt = u32(d + 8);
    if (ps < 512 || ps > 65536 || nt > 64 || 28 + 16 * (size_t)nt > len) return 0;
    for (uint32_t i = 0; i < nt; i++) {
        const unsigned char *t = d + 28 + 16 * i;
        if (u32(t) != type) continue;
        if (strict) {
            if (len % ps || 28 + 16 * (size_t)nt > ps) return 0;
            for (uint32_t j = i + 1; j < nt; j++) if (u32(d + 28 + 16 * j) == type) return 0;
        }
        size_t p = u32(t + 8);
        const size_t last = u32(t + 12), pages = len / ps;
        uint8_t *seen = calloc(pages / 8 + 1, 1); /* a damaged file may lead in a circle: each page once */
        int hit = 0, complete = 0;
        while (seen && !hit && p < pages && !(seen[p / 8] >> p % 8 & 1)) {
            seen[p / 8] |= (uint8_t)(1u << p % 8);
            const unsigned char *b = file ? page_at(file,len,p*ps,ps) : d+p*ps;
            if (!b) break;
            const uint32_t n = u32(b + 0x18) & 0x1fff;
            if (strict && (!p || u32(b + 4) != p || u32(b + 8) != type)) break;
            const size_t index = ((n + 15) / 16) * 0x24;
            if (strict && !(b[0x1b] & 0x40) && index + 0x28 > ps) break;
            if (!(b[0x1b] & 0x40))
                for (uint32_t r = 0; r < n && !hit; r++) {
                    const size_t g = r / 16, e = ps - g * 0x24;
                    if (g * 0x24 + 0x24 + 0x28 > ps) { free(seen); return 0; }
                    if (!(u16(b + e - 4) >> (r % 16) & 1)) continue;
                    const size_t o = 0x28 + u16(b + e - 6 - 2 * (r % 16));
                    if (strict && o >= ps - index) { free(seen); return 0; }
                    if (o < ps && fn(u, b, strict ? ps - index : ps, o)) hit = 1;
                }
            if (p == last) { complete = 1; break; }
            p = u32(b + 12);
        }
        free(seen);
        return strict ? complete && !hit : hit || complete;
    }
    return 0;
}
static int walk(const unsigned char *d, size_t len, uint32_t type, int strict,
                int (*fn)(void *, const unsigned char *, size_t, size_t), void *u)
{
    return scan(NULL,d,len,type,strict,fn,u);
}
/* Use the date on this export, immediately after the analysis path.
 * String 10 can be earlier than the deck's Date Added (C4). */
enum { PDB_DATE_ADDED = 15 };
/* ---- one track, all of it ---- */
static void rel_of(const char *p, char out[24]);
struct one_of { char *source; pdb_track *track; pdb_info *o; int matched; uint32_t album, genre, artist, orig, label, remixer, key, art; };
static int whole(void *u, const unsigned char *b, size_t ps, size_t o)
{
    struct one_of *f = u;
    pdb_info *i = f->o;
    char p[1024 + 4]; /* detect truncation even at a four-byte character */
    if (o + 0x5e + 42 > ps) return 0;
    if (u32(b + o + 0x48) != f->track->id) return 0;
    if (f->matched++) { i->have = 0; return 1; } /* duplicate id */
    if (str(b, ps, o + u16(b + o + 0x5e + 40), p, sizeof p) <= 0 || strlen(p) >= IDX_PATH_MAX) return 0;
    strcpy(f->source, p);
    f->track->path = anlz_hash(p, strlen(p));
    const int n = str(b, ps, o + u16(b + o + 0x5e + 28), p, sizeof p);
    if (n > 0) rel_of(p, f->track->rel);
    if (n && !*f->track->rel) return 0; /* malformed is not absent */
    const unsigned char *r = b + o;
#define FIELD(k, to) do { if (str(b, ps, o + u16(r + 0x5e + 2 * (k)), to, sizeof to) < 0) to[0] = 0; } while (0)
    FIELD(17, i->title);
    FIELD(16, i->comment);
    FIELD(PDB_DATE_ADDED, p);
    f->art = u32(r + 0x1c), f->key = u32(r + 0x20), f->orig = u32(r + 0x24), f->label = u32(r + 0x28), f->remixer = u32(r + 0x2c), f->genre = u32(r + 0x3c), f->album = u32(r + 0x40), f->artist = u32(r + 0x44);
    i->rate = u32(r + 0x30), i->bpm = u32(r + 0x38), i->id = u32(r + 0x48), i->year = (int)u16(r + 0x50), i->len_s = (int)u16(r + 0x54), i->color = r[0x58] <= 8 ? r[0x58] : 0, i->stars = r[0x59] <= 5 ? r[0x59] : 0;
    if (strlen(p) >= 10 && p[4] == '-' && p[7] == '-') memcpy(i->added, p, 10);
    i->have = 1;
    return 0;
}
/* a row of a table of names: its number, where its name begins; the names that the track asks for are taken */
static void give(struct one_of *f, int table, uint32_t id, const unsigned char *b, size_t ps, size_t at)
{
    pdb_info *o = f->o;
    if (!id) return;
#define IS(t, want, to) do { if (table == (t) && id == (want) && str(b, ps, at, to, sizeof to) < 0) to[0] = 0; } while (0)
    IS(1, f->genre, o->genre); IS(2, f->artist, o->artist); IS(2, f->orig, o->orig); IS(2, f->remixer, o->remixer); IS(3, f->album, o->album);
    IS(4, f->label, o->label); IS(5, f->key, o->key); IS(6, o->color, o->color_name); IS(13, f->art, o->art);
#undef IS
}
#define NAMES(t, need, idat, nameat) static int names##t(void *u, const unsigned char *b, size_t ps, size_t o) { if (o + (need) <= ps) give(u, t, idat, b, ps, o + (nameat)); return 0; }
NAMES(1, 8, u32(b + o), 4)
NAMES(2, 12, u32(b + o + 4), u16(b + o) & 4 ? u16(b + o + 10) : b[o + 9])
NAMES(3, 24, u32(b + o + 12), u16(b + o) & 4 ? u16(b + o + 22) : b[o + 21])
NAMES(4, 8, u32(b + o), 4)
NAMES(5, 12, u32(b + o), 8)
NAMES(6, 12, u16(b + o + 5), 8)
NAMES(13, 8, u32(b + o), 4)
static int source_of(pages *file, const unsigned char *d, size_t len, pdb_track *track, pdb_info *o, char source[1024])
{
    struct one_of f = { .source = source, .track = track, .o = o };
    memset(o, 0, sizeof *o);
    *track = (pdb_track){ .id = track->id };
    /* A broken page chain cannot establish uniqueness. */
    if (!track->id || !scan(file, d, len, 0, 1, whole, &f) || !o->have) {
        memset(o, 0, sizeof *o);
        return 0;
    }
    static const struct { uint32_t t; int (*fn)(void *, const unsigned char *, size_t, size_t); } T[] = { { 1, names1 }, { 2, names2 }, { 3, names3 }, { 4, names4 }, { 5, names5 }, { 6, names6 }, { 13, names13 } };
    for (unsigned i = 0; i < sizeof T / sizeof T[0]; i++) scan(file, d, len, T[i].t, 0, T[i].fn, &f);
    /* Artwork, analysis and source paths must keep their on-disk bytes. */
    title_compose(o->title);
    title_compose(o->artist);
    title_compose(o->album);
    title_compose(o->genre);
    title_compose(o->label);
    title_compose(o->orig);
    title_compose(o->remixer);
    title_compose(o->comment);
    title_compose(o->color_name);
    if (o->art[0] != '/' || strstr(o->art, "/..") || !strstr(o->art, "/Artwork/")) o->art[0] = 0;
    return 1;
}
int pdb_source(const unsigned char *d, size_t len, pdb_track *track, pdb_info *o, char source[1024])
{
    return source_of(NULL,d,len,track,o,source);
}
int pdb_source_fd(int fd, size_t len, pdb_track *t, pdb_info *o, char source[1024], void (*pace)(int), int (*cancel)(void))
{
    pages *f=open_pages(fd,len,pace,cancel);
    if (!f) return 0;
    int ok=source_of(f,f->head,len,t,o,source);
    free(f);
    return ok;
}
/* ---- all tracks ---- */
struct all { pdb_track *v; int n, cap; };
/* "/PIONEER/USBANLZ/P000/00000920/ANLZ0000.DAT" -> "P000/00000920": letters and digits only, so that it leads nowhere else */
static void rel_of(const char *p, char out[24])
{
    const char *q = strstr(p, "/USBANLZ/");
    size_t k = 0;
    int slash = 0;
    out[0] = 0;
    if (!q) return;
    for (q += 9; *q; q++) {
        if (*q == '/' && ++slash == 2) break;
        if (k == 23 || !((*q >= '0' && *q <= '9') || (*q >= 'A' && *q <= 'Z') || (*q >= 'a' && *q <= 'z') || (*q == '/' && k))) { out[0] = 0; return; }
        out[k++] = *q;
    }
    out[k] = 0;
    if (slash != 2 || strcmp(q, "/ANLZ0000.DAT")) out[0] = 0;
}
static uint64_t title_hash(const char *s) { return anlz_hash(s, strlen(s)); }
static int one(void *u, const unsigned char *b, size_t ps, size_t o)
{
    struct all *a = u;
    char s[1024];
    if (o + 0x5e + 42 > ps) return 0;
    if (a->n == a->cap) {
        if (a->cap >= 1 << 18) return 1;
        const int cap = a->cap ? a->cap * 2 : 1024;
        pdb_track *v = realloc(a->v, (size_t)cap * sizeof *v);
        if (!v) return 1;
        a->v = v, a->cap = cap;
    }
    pdb_track *t = &a->v[a->n];
    memset(t, 0, sizeof *t);
    t->id = u32(b + o + 0x48), t->bpm = u32(b + o + 0x38), t->color = b[o + 0x58] <= 8 ? b[o + 0x58] : 0;
    if (!t->id || str(b, ps, o + u16(b + o + 0x5e + 34), s, sizeof s) < 0) return 0;
    title_compose(s);
    t->title = title_hash(s);
    if (str(b, ps, o + u16(b + o + 0x5e + 40), s, sizeof s) > 0) t->path = anlz_hash(s, strlen(s));
    if (str(b, ps, o + u16(b + o + 0x5e + 28), s, sizeof s) > 0) rel_of(s, t->rel);
    a->n++;
    return 0;
}
static int by_id(const void *x, const void *y) { const uint32_t a = ((const pdb_track *)x)->id, b = ((const pdb_track *)y)->id; return (a > b) - (a < b); }
int pdb_tracks(const unsigned char *d, size_t len, pdb_track **out)
{
    struct all a = { NULL, 0, 0 };
    if (!walk(d,len,0,1,one,&a) || !a.n) { free(a.v); *out=NULL; return 0; }
    if (a.n) qsort(a.v, (size_t)a.n, sizeof *a.v, by_id);
    *out = a.v;
    return a.n;
}
const pdb_track *pdb_lookup(const pdb_track *t, int n, uint32_t id, const char *title, uint32_t bpm)
{
    const uint64_t h = title_hash(title);
    int a = 0, b = n;
    while (a < b) { const int m = (a + b) / 2; if (t[m].id < id) a = m + 1; else b = m; }
    if (id) return a < n && t[a].id == id && t[a].title == h ? &t[a] : NULL;
    const pdb_track *hit = NULL;
    for (int i = 0; i < n; i++)
        if (t[i].title == h && (!bpm || (t[i].bpm + 5) / 10 == (bpm + 5) / 10)) { if (hit) return NULL; hit = &t[i]; }
    return hit;
}
/* ---- the fields of every track, for the columns that show one ---- */
typedef struct { uint32_t id, rate, ref[6], comment, added; uint64_t title; uint16_t len_s; uint8_t color, bad; } sv_track; /* ref: artist, album, genre, label, remixer, original artist */
typedef struct { uint64_t key; uint32_t text; } sv_name; /* key: table << 32 | id */
struct pdb_store { sv_track *t; int n, cap; sv_name *m; int nm, capm; char *a; size_t na, capa; int full, table; };
/* valid UTF-8 kept, a broken byte or a control character as '?', cut at a character's end */
static void clean(const char *in, char out[LF_TEXT])
{
    const unsigned char *s = (const unsigned char *)in;
    size_t o = 0;
    while (*s) {
        const unsigned c = *s;
        size_t k = c < 0x80 ? 1 : (c & 0xe0) == 0xc0 && c > 0xc1 ? 2 : (c & 0xf0) == 0xe0 ? 3 : (c & 0xf8) == 0xf0 && c < 0xf5 ? 4 : 0;
        for (size_t i = 1; i < k; i++) if ((s[i] & 0xc0) != 0x80) k = 0;
        if (o + (k ? k : 1) >= LF_TEXT) break;
        if (!k || (k == 1 && (c < 0x20 || c == 0x7f))) out[o++] = '?', s++;
        else memcpy(out + o, s, k), o += k, s += k;
    }
    out[o] = 0;
}
static uint32_t keep(pdb_store *s, char *text) /* its place in the arena; 0 is "" */
{
    char t[LF_TEXT];
    title_compose(text);
    clean(text, t);
    const size_t n = strlen(t) + 1;
    if (n == 1) return 0;
    if (s->na + n > s->capa) {
        const size_t cap = s->capa * 2 + 65536;
        char *a = cap < 64u << 20 ? realloc(s->a, cap) : NULL;
        if (!a) { s->full = 1; return 0; }
        s->a = a, s->capa = cap;
    }
    memcpy(s->a + s->na, t, n);
    s->na += n;
    return (uint32_t)(s->na - n);
}
static int sv_one(void *u, const unsigned char *b, size_t ps, size_t o)
{
    pdb_store *s = u;
    char p[1024];
    if (o + 0x5e + 42 > ps) return 0;
    const unsigned char *r = b + o;
    if (!u32(r + 0x48) || str(b, ps, o + u16(r + 0x5e + 34), p, sizeof p) < 0) return 0;
    if (s->n == s->cap) {
        const int cap = s->cap ? s->cap * 2 : 1024;
        sv_track *t = s->cap < 1 << 18 ? realloc(s->t, (size_t)cap * sizeof *t) : NULL;
        if (!t) return s->full = 1;
        s->t = t, s->cap = cap;
    }
    sv_track *t = &s->t[s->n++];
    memset(t, 0, sizeof *t);
    title_compose(p);
    t->id = u32(r + 0x48), t->title = title_hash(p), t->rate = u32(r + 0x30), t->len_s = (uint16_t)u16(r + 0x54), t->color = r[0x58];
    static const uint8_t AT[6] = { 0x44, 0x40, 0x3c, 0x28, 0x2c, 0x24 };
    for (int i = 0; i < 6; i++) t->ref[i] = u32(r + AT[i]);
    if (str(b, ps, o + u16(r + 0x5e + 32), p, sizeof p) < 0) t->bad = 1; else t->comment = keep(s, p);
    if (str(b, ps, o + u16(r + 0x5e + 2 * PDB_DATE_ADDED), p, sizeof p) < 0) t->bad = 1; else t->added = keep(s, p);
    return 0;
}
static int sv_names(void *u, const unsigned char *b, size_t ps, size_t o)
{
    pdb_store *s = u;
    const int tb = s->table;
    char p[1024];
    if (o + (tb == 3 ? 24 : tb == 2 || tb == 6 ? 12 : 8) > ps) return 0;
    const uint32_t id = tb == 2 ? u32(b + o + 4) : tb == 3 ? u32(b + o + 12) : tb == 6 ? u16(b + o + 5) : u32(b + o);
    const size_t at = tb == 2 ? (u16(b + o) & 4 ? u16(b + o + 10) : b[o + 9]) : tb == 3 ? (u16(b + o) & 4 ? u16(b + o + 22) : b[o + 21]) : tb == 6 ? 8 : 4;
    if (!id || str(b, ps, o + at, p, sizeof p) < 0) return 0;
    if (s->nm == s->capm) {
        const int cap = s->capm ? s->capm * 2 : 1024;
        sv_name *m = s->capm < 1 << 20 ? realloc(s->m, (size_t)cap * sizeof *m) : NULL;
        if (!m) return s->full = 1;
        s->m = m, s->capm = cap;
    }
    s->m[s->nm].key = (uint64_t)tb << 32 | id, s->m[s->nm].text = keep(s, p), s->nm++;
    return 0;
}
static int sv_by_id(const void *x, const void *y) { const uint32_t a = ((const sv_track *)x)->id, b = ((const sv_track *)y)->id; return (a > b) - (a < b); }
static int sv_by_key(const void *x, const void *y) { const uint64_t a = ((const sv_name *)x)->key, b = ((const sv_name *)y)->key; return (a > b) - (a < b); }
void pdb_store_free(pdb_store *s) { if (s) free(s->t), free(s->m), free(s->a), free(s); }
struct indexes { struct all tracks; pdb_store *store; };
static int index_row(void *u,const unsigned char *b,size_t ps,size_t o)
{
    struct indexes *ix=u;
    return one(&ix->tracks,b,ps,o) || sv_one(ix->store,b,ps,o);
}
static pdb_store *make_store(pages *file, const unsigned char *d, size_t len, struct indexes *ix)
{
    pdb_store *s = calloc(1, sizeof *s);
    if (!s || !(s->a = calloc(1, 65536))) { free(s); return NULL; }
    s->capa = 65536, s->na = 1;
    /* a broken page chain cannot establish that an id is only once there */
    if (ix) ix->store=s;
    if (!scan(file,d,len,0,1,ix ? index_row : sv_one,ix ? (void *)ix : (void *)s) || s->full || !s->n) { pdb_store_free(s); return NULL; }
    static const int T[] = { 1, 2, 3, 4, 6 };
    for (unsigned i = 0; i < sizeof T / sizeof T[0]; i++) s->table = T[i], scan(file, d, len, (uint32_t)T[i], 0, sv_names, s); /* a table that fails leaves its names unknown */
    qsort(s->t, (size_t)s->n, sizeof *s->t, sv_by_id);
    if (s->nm) qsort(s->m, (size_t)s->nm, sizeof *s->m, sv_by_key);
    if (s->full) { pdb_store_free(s); return NULL; }
    return s;
}
pdb_store *pdb_store_new(const unsigned char *d, size_t len)
{
    return make_store(NULL,d,len,NULL);
}
int pdb_library_fd(int fd, size_t len, pdb_track **out, pdb_store **store, void (*pace)(int))
{
    struct indexes ix={0};
    pages *f=open_pages(fd,len,pace,NULL);
    *out=NULL;
    *store=f ? make_store(f,f->head,len,&ix) : NULL;
    free(f);
    if (!*store) { free(ix.tracks.v); return 0; }
    qsort(ix.tracks.v,(size_t)ix.tracks.n,sizeof *ix.tracks.v,by_id);
    *out=ix.tracks.v;
    return ix.tracks.n;
}
static const char *sv_name_of(const pdb_store *s, int table, uint32_t id) /* NULL: not there, or two of them say two things */
{
    const uint64_t k = (uint64_t)table << 32 | id;
    int a = 0, b = s->nm;
    while (a < b) { const int m = (a + b) / 2; if (s->m[m].key < k) a = m + 1; else b = m; }
    if (a == s->nm || s->m[a].key != k) return NULL;
    for (int i = a + 1; i < s->nm && s->m[i].key == k; i++) if (strcmp(s->a + s->m[i].text, s->a + s->m[a].text)) return NULL;
    return s->a + s->m[a].text;
}
int pdb_value(const pdb_store *s, uint32_t id, const char *title, int field, char out[LF_TEXT], uint8_t *dot)
{
    out[0] = 0, *dot = 0;
    if (!s || !id || field <= LF_NONE || field >= LF_N) return 0;
    int a = 0, b = s->n;
    while (a < b) { const int m = (a + b) / 2; if (s->t[m].id < id) a = m + 1; else b = m; }
    if (a == s->n || s->t[a].id != id || (a + 1 < s->n && s->t[a + 1].id == id)) return 0;
    const sv_track *t = &s->t[a];
    if (t->bad || t->title != title_hash(title)) return 0;
    const char *text = NULL;
    int table = 0, ref = 0;
    switch (field) {
    case LF_ARTIST: table = 2, ref = 0; break;
    case LF_ALBUM: table = 3, ref = 1; break;
    case LF_GENRE: table = 1, ref = 2; break;
    case LF_LABEL: table = 4, ref = 3; break;
    case LF_REMIXER: table = 2, ref = 4; break;
    case LF_ORIG: table = 2, ref = 5; break;
    case LF_COMMENT: text = s->a + t->comment; break;
    case LF_ADDED: text = s->a + t->added; break;
    case LF_TIME: snprintf(out, LF_TEXT, "%02u:%02u", t->len_s / 60u, t->len_s % 60u); return 1;
    case LF_BITRATE: if (t->rate > 0 && t->rate < 100000) snprintf(out, LF_TEXT, "%ukbps", t->rate); else snprintf(out, LF_TEXT, "VBR"); return 1;
    case LF_COLOR:
        if (t->color < 1 || t->color > 8) return 1;
        if (!(text = sv_name_of(s, 6, t->color))) return 0;
        *dot = t->color;
        break;
    }
    if (table) text = !t->ref[ref] ? "" : sv_name_of(s, table, t->ref[ref]);
    if (!text) return 0;
    snprintf(out, LF_TEXT, "%s", text);
    return 1;
}
void key_camelot(const char *in, char *out, size_t n)
{
    static const char NOTE[] = "C D EF G A B";
    static const int MAJ[12] = { 8, 3, 10, 5, 12, 7, 2, 9, 4, 11, 6, 1 }, MIN[12] = { 5, 12, 7, 2, 9, 4, 11, 6, 1, 8, 3, 10 };
    while (*in == ' ') in++;
    const char *p = in[0] >= 'A' && in[0] <= 'G' ? strchr(NOTE, in[0]) : NULL;
    if (p) {
        int k = (int)(p - NOTE), i = 1;
        if (in[i] == '#') k++, i++;
        else if (in[i] == 'b') k--, i++;
        const int min = in[i] == 'm' && strncmp(in + i, "maj", 3);
        if (!in[i] || min || !strncmp(in + i, "maj", 3)) { k = (k + 12) % 12; snprintf(out, n, "%d%c", min ? MIN[k] : MAJ[k], min ? 'A' : 'B'); return; }
    }
    if (in[0] == '0' && in[1] >= '1' && in[1] <= '9') in++;
    snprintf(out, n, "%s", in);
}

/* ---- exportExt.pdb, live nodes (3) and track/tag pairs (4). A partial
 * table would make "exactly these" clear choices that should have stayed. */
typedef struct { uint32_t id, parent, order, used; char name[BR_MT_NAME + 4]; } tag_node;
typedef struct { uint32_t track, tag; } tag_pair;
struct pdb_tags {
    tag_node *node;
    tag_pair *pair;
    int nn, np, roots;
    const tag_node *first[4];
};
void pdb_tags_free(pdb_tags *s)
{
    if (s) free(s->node), free(s->pair), free(s);
}
static int tag_read(void *u, const unsigned char *b, size_t ps, size_t o)
{
    pdb_tags *s = u;
    if (o + 30 > ps || s->nn >= 50000) return 1;
    if (!(s->nn % 128)) {
        tag_node *v = realloc(s->node, (size_t)(s->nn + 128) * sizeof *v);
        if (!v) return 1;
        s->node = v;
    }
    const unsigned char *r = b + o;
    tag_node *t = &s->node[s->nn++];
    *t = (tag_node){ .id = u32(r + 20), .parent = u32(r + 12), .order = u32(r + 16) };
    if (!t->id || r[27] != !t->parent || r[29] < 30) return 1;
    const size_t a = o + r[29];
    const int n = str(b, ps, a, t->name, sizeof t->name);
    if (n < 0 || n >= BR_MT_NAME || (size_t)n != strlen(t->name)) return 1;
    if (b[a] == 0x90 && (u16(b + a + 1) & 1)) return 1;
    title_compose(t->name);
    return 0;
}
static int pair_read(void *u, const unsigned char *b, size_t ps, size_t o)
{
    pdb_tags *s = u;
    if (o + 12 > ps || s->np >= 1 << 21) return 1;
    if (!(s->np % 4096)) {
        tag_pair *v = realloc(s->pair, (size_t)(s->np + 4096) * sizeof *v);
        if (!v) return 1;
        s->pair = v;
    }
    s->pair[s->np++] = (tag_pair){ u32(b + o + 4), u32(b + o + 8) };
    return 0;
}
static int tag_cmp(const void *a, const void *b)
{
    const tag_node *x = a, *y = b;
    return (x->id > y->id) - (x->id < y->id);
}
static int pair_cmp(const void *a, const void *b)
{
    const tag_pair *x = a, *y = b;
    if (x->track != y->track) return (x->track > y->track) - (x->track < y->track);
    return (x->tag > y->tag) - (x->tag < y->tag);
}
static tag_node *tag_find(const pdb_tags *s, uint32_t id)
{
    return bsearch(&(tag_node){ .id = id }, s->node, (size_t)s->nn, sizeof *s->node, tag_cmp);
}
pdb_tags *pdb_tags_new(const unsigned char *d, size_t len, const pdb_track *tracks, int n)
{
    pdb_tags *s = calloc(1, sizeof *s);
    if (!s || !tracks || n <= 0 || !walk(d, len, 3, 1, tag_read, s) || !s->nn ||
        !walk(d, len, 4, 1, pair_read, s) || !s->np) goto fail;
    for (int j = 1; j < n; j++) if (tracks[j-1].id >= tracks[j].id) goto fail;
    qsort(s->node, (size_t)s->nn, sizeof *s->node, tag_cmp);
    qsort(s->pair, (size_t)s->np, sizeof *s->pair, pair_cmp);
    for (int i = 0; i < s->nn; i++) {
        const tag_node *t = &s->node[i];
        if (i && t->id == t[-1].id) goto fail;
        if (t->parent) {
            const tag_node *g = tag_find(s, t->parent);
            if (!g || g->parent) goto fail;
            continue;
        }
        const tag_node *r = t;
        for (int k = 0; k < 4 && r; k++) {
            const tag_node *prev = s->first[k];
            if (prev && prev->order == r->order) goto fail;
            if (!prev || prev->order > r->order) s->first[k] = r, r = prev;
        }
        s->roots++;
    }
    for (int i = 0; i < s->np; i++) {
        const tag_pair *p = s->pair + i;
        tag_node *t = tag_find(s, p->tag);
        if (!t || !t->parent || !p->track || !bsearch(&(pdb_track){ .id = p->track }, tracks, (size_t)n, sizeof *tracks, by_id)) goto fail;
        if (!t->used++) tag_find(s, t->parent)->used++;
    }
    return s;
fail:
    pdb_tags_free(s);
    return NULL;
}
int pdb_tags_of(const pdb_tags *s, const br_mytag *page, uint32_t id, mt_master *out)
{
    mt_master result = { .track = id };
    *out = (mt_master){ 0 };
    if (!s || !id) return 0;
    int hits = 0;
    for (int i = 0; i < 4; i++) {
        const br_mt_group *g = page->group + i;
        const tag_node *root = s->first[i];
        if (!root) { if (g->id || g->n || g->name[0]) return 0; continue; }
        if (root->id != g->id || strcmp(root->name, g->name)) return 0;
        uint32_t used = 0, order = 0;
        for (int j = 0; j < g->n; j++) {
            const br_mt_item *it = g->item + j;
            const tag_node *t = tag_find(s, it->id);
            if (!t || t->parent != g->id || strcmp(t->name, it->name) || (j && t->order <= order)) return 0;
            order = t->order;
            used += !!t->used;
            if (bsearch(&(tag_pair){ id, t->id }, s->pair, (size_t)s->np, sizeof *s->pair, pair_cmp))
                result.mark[i][j] = 1, hits++;
        }
        if (used != root->used) return 0; /* unused definitions may be omitted by EP147 */
    }
    if (!hits) return 0;
    *out = result;
    return 1;
}
