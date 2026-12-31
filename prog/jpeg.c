/* SPDX-License-Identifier: GPL-3.0-only */
#include "jpeg.h"
#include <stdlib.h>
#include <string.h>

typedef struct { uint8_t size[256], val[256]; int32_t max[18]; int first[17]; uint16_t code[17]; int n; } huff; /* max[l]: the first code past those of l bits, as 16 bits */
typedef struct {
    const uint8_t *p, *end;
    uint32_t bits;
    int nbits, over; /* over: bits made up past the end of the data */
    huff dc[4], ac[4];
    uint16_t q[4][64];
    uint8_t has_q, has_dc, has_ac;
    int w, h, nc, hm, vm, every;
    struct { int id, h, v, q, dc, ac, pred, stride, rows; uint8_t *px; } c[3];
} jp;
static const uint8_t ZZ[64] = { 0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63 };
static unsigned be16(const uint8_t *p) { return (unsigned)p[0] << 8 | p[1]; }

static int huff_make(huff *t, const uint8_t *cnt, const uint8_t *val, int n)
{
    unsigned code = 0;
    int k = 0;
    memset(t, 0, sizeof *t);
    for (int l = 1; l <= 16; l++) {
        t->first[l] = k, t->code[l] = (uint16_t)code;
        code += cnt[l - 1], k += cnt[l - 1];
        if (code > 1u << l || k > n) return 0; /* more codes than there are */
        t->max[l] = (int32_t)(code << (16 - l));
        code <<= 1;
    }
    memcpy(t->val, val, (size_t)n), t->n = n;
    return 1;
}
static void fill(jp *j)
{
    while (j->nbits <= 24) {
        unsigned b = 0;
        if (j->p < j->end && !(j->p[0] == 0xff && (j->p + 1 >= j->end || j->p[1] != 0))) { b = *j->p++; if (b == 0xff) j->p++; } /* a marker stops it: zeros from there */
        else j->over++;
        j->bits |= b << (24 - j->nbits), j->nbits += 8;
    }
}
static unsigned take(jp *j, int n) /* 1..16 */
{
    if (j->nbits < n) fill(j);
    const unsigned v = j->bits >> (32 - n);
    j->bits <<= n, j->nbits -= n;
    return v;
}
static int sym(jp *j, const huff *t)
{
    if (j->nbits < 16) fill(j);
    const int32_t v = (int32_t)(j->bits >> 16);
    for (int l = 1; l <= 16; l++)
        if (v < t->max[l]) {
            const int at = t->first[l] + (v >> (16 - l)) - t->code[l];
            j->bits <<= l, j->nbits -= l;
            return at >= 0 && at < t->n ? t->val[at] : -1;
        }
    return -1;
}
static int extend(unsigned v, int n) { return v < 1u << (n - 1) ? (int)v - (1 << n) + 1 : (int)v; }
static uint8_t clamp(int v) { return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }
/* the inverse cosine transform in whole numbers, 12 bits after the point */
#define F(x) ((int32_t)((x) * 4096 + .5))
static void idct1(const int32_t *s, int st, int32_t *o, int ot, int sh)
{
    const int64_t r = (int64_t)1 << (sh - 1);
    const int64_t p2 = s[2 * st], p6 = s[6 * st], z = (p2 + p6) * F(.5411961), e2 = z - p6 * F(1.847759065), e3 = z + p2 * F(.765366865);
    const int64_t e0 = ((int64_t)s[0] + s[4 * st]) * 4096, e1 = ((int64_t)s[0] - s[4 * st]) * 4096;
    const int64_t x0 = e0 + e3, x3 = e0 - e3, x1 = e1 + e2, x2 = e1 - e2;
    int64_t t0 = s[7 * st], t1 = s[5 * st], t2 = s[3 * st], t3 = s[st];
    const int64_t a = t0 + t2, b = t1 + t3, c = t0 + t3, d = t1 + t2, m = (a + b) * F(1.175875602);
    const int64_t k1 = m - a * F(1.961570560), k2 = m - b * F(.390180644), k3 = -c * F(.899976223), k4 = -d * F(2.562915447);
    t0 = t0 * F(.298631336) + k3 + k1, t1 = t1 * F(2.053119869) + k4 + k2, t2 = t2 * F(3.072711026) + k4 + k1, t3 = t3 * F(1.501321110) + k3 + k2;
    o[0] = (int32_t)((x0 + t3 + r) >> sh), o[7 * ot] = (int32_t)((x0 - t3 + r) >> sh), o[ot] = (int32_t)((x1 + t2 + r) >> sh), o[6 * ot] = (int32_t)((x1 - t2 + r) >> sh);
    o[2 * ot] = (int32_t)((x2 + t1 + r) >> sh), o[5 * ot] = (int32_t)((x2 - t1 + r) >> sh), o[3 * ot] = (int32_t)((x3 + t0 + r) >> sh), o[4 * ot] = (int32_t)((x3 - t0 + r) >> sh);
}
static void idct(const int32_t q[64], uint8_t *out, int stride)
{
    int32_t t[64], o[8];
    for (int i = 0; i < 8; i++) idct1(q + i, 8, t + i, 8, 9); /* 3 bits stay after the point */
    for (int i = 0; i < 8; i++) {
        idct1(t + 8 * i, 1, o, 1, 18);
        for (int k = 0; k < 8; k++) out[i * stride + k] = clamp(o[k] + 128);
    }
}
static int block(jp *j, int c, uint8_t *out)
{
    int32_t b[64];
    memset(b, 0, sizeof b);
    int s = sym(j, &j->dc[j->c[c].dc]);
    if (s < 0 || s > 11) return 0;
    int v = j->c[c].pred + (s ? extend(take(j, s), s) : 0);
    if (v < -65536 || v > 65535) return 0;
    const int64_t flat = (int64_t)v * j->q[j->c[c].q][0]; /* a table may be of 16 bits */
    if (flat < -(1 << 24) || flat > 1 << 24) return 0; /* a thousand times what 8 bits a colour can hold */
    j->c[c].pred = v, b[0] = (int32_t)flat;
    for (int k = 1; k < 64; k++) {
        const int rs = sym(j, &j->ac[j->c[c].ac]);
        if (rs < 0) return 0;
        const int n = rs & 15;
        if (!n) { if (rs != 0xf0) break; k += 15; continue; }
        k += rs >> 4;
        if (k > 63 || n > 10) return 0;
        b[ZZ[k]] = extend(take(j, n), n) * j->q[j->c[c].q][k];
    }
    idct(b, out, j->c[c].stride);
    return 1;
}
static int scan(jp *j)
{
    const int mw = 8 * j->hm, mh = 8 * j->vm, mx = (j->w + mw - 1) / mw, my = (j->h + mh - 1) / mh;
    int left = j->every, done = 0;
    for (int y = 0; y < my; y++)
        for (int x = 0; x < mx; x++, done++) {
            if (j->every && !left) { /* a mark to begin anew */
                j->bits = 0, j->nbits = 0, j->over = 0, left = j->every;
                while (j->p + 1 < j->end && !(j->p[0] == 0xff && j->p[1] != 0 && j->p[1] != 0xff)) j->p++;
                if (j->p + 1 >= j->end || j->p[1] < 0xd0 || j->p[1] > 0xd7) goto end;
                j->p += 2;
                for (int c = 0; c < j->nc; c++) j->c[c].pred = 0;
            }
            left--;
            for (int c = 0; c < j->nc; c++)
                for (int v = 0; v < j->c[c].v; v++) for (int h = 0; h < j->c[c].h; h++)
                    if (!block(j, c, j->c[c].px + (size_t)(8 * (y * j->c[c].v + v)) * (size_t)j->c[c].stride + 8 * (x * j->c[c].h + h))) goto end;
            if (j->over > 8) goto end; /* the data is over */
        }
end:
    return done * 2 >= mx * my;
}
static int frame(jp *j, const uint8_t *p, size_t n)
{
    if (j->w || n < 6 || p[0] != 8) return 0;
    j->h = (int)be16(p + 1), j->w = (int)be16(p + 3), j->nc = p[5];
    if (j->w < 1 || j->h < 1 || j->w > JP_MAX || j->h > JP_MAX || (j->nc != 1 && j->nc != 3) || n < 6 + 3 * (size_t)j->nc) return 0;
    j->hm = j->vm = 1;
    for (int c = 0; c < j->nc; c++) {
        const uint8_t *q = p + 6 + 3 * c;
        j->c[c].id = q[0], j->c[c].h = q[1] >> 4, j->c[c].v = q[1] & 15, j->c[c].q = q[2];
        if (j->c[c].h < 1 || j->c[c].h > 2 || j->c[c].v < 1 || j->c[c].v > 2 || q[2] > 3) return 0;
        if (j->nc == 1) j->c[c].h = j->c[c].v = 1; /* alone it is not woven with others */
        if (j->c[c].h > j->hm) j->hm = j->c[c].h;
        if (j->c[c].v > j->vm) j->vm = j->c[c].v;
    }
    return 1;
}
static uint32_t *colour(const jp *j)
{
    uint32_t *o = malloc((size_t)j->w * (size_t)j->h * 4);
    for (int y = 0; o && y < j->h; y++)
        for (int x = 0; x < j->w; x++) {
            int s[3] = { 0, 128, 128 };
            for (int c = 0; c < j->nc; c++) {
                const int H = j->c[c].h, V = j->c[c].v, W = j->c[c].stride;
                const uint8_t *px = j->c[c].px;
                if (H == j->hm && V == j->vm) { s[c] = px[(size_t)y * (size_t)W + (size_t)x]; continue; }
                /* between the four nearest, in quarters */
                const int fx = j->hm / H, fy = j->vm / V, mxx = (j->w * H + j->hm - 1) / j->hm - 1, mxy = (j->h * V + j->vm - 1) / j->vm - 1;
                const int u = fx == 2 ? 2 * x - 1 : 4 * x, v = fy == 2 ? 2 * y - 1 : 4 * y; /* quarters of a small pixel */
                int x0 = u >> 2, y0 = v >> 2;
                const int ax = u & 3, ay = v & 3, x1 = x0 + 1 > mxx ? mxx : x0 + 1, y1 = y0 + 1 > mxy ? mxy : y0 + 1;
                if (x0 < 0) x0 = 0;
                if (y0 < 0) y0 = 0;
                s[c] = ((px[y0 * W + x0] * (4 - ax) + px[y0 * W + x1] * ax) * (4 - ay) + (px[y1 * W + x0] * (4 - ax) + px[y1 * W + x1] * ax) * ay + 8) >> 4;
            }
            const int Y = s[0] * 65536 + 32768, cb = s[1] - 128, cr = s[2] - 128;
            o[(size_t)y * (size_t)j->w + (size_t)x] = (uint32_t)clamp((Y + 91881 * cr) >> 16) << 16 | (uint32_t)clamp((Y - 22554 * cb - 46802 * cr) >> 16) << 8 | clamp((Y + 116130 * cb) >> 16);
        }
    return o;
}
uint32_t *jpeg_read(const uint8_t *d, size_t len, int *w, int *h)
{
    if (len < 4 || len > JP_FILE || d[0] != 0xff || d[1] != 0xd8) return NULL;
    jp *j = calloc(1, sizeof *j);
    uint32_t *out = NULL;
    size_t o = 2;
    if (!j) return NULL;
    while (o + 4 <= len) {
        if (d[o] != 0xff) break;
        const int m = d[o + 1];
        if (m == 0xff) { o++; continue; }
        if (m == 0xd9 || m == 0 || (m >= 0xd0 && m <= 0xd8)) break;
        const size_t n = be16(d + o + 2);
        if (n < 2 || n > len - o - 2) break;
        const uint8_t *p = d + o + 4, *e = d + o + 2 + n;
        o += 2 + n;
        if (m == 0xdb) {
            while (p < e) {
                const int wide = *p >> 4, t = *p & 15;
                if (wide > 1 || t > 3 || e - p < 1 + 64 * (wide + 1)) goto out;
                p++;
                for (int i = 0; i < 64; i++, p += wide + 1) j->q[t][i] = (uint16_t)(wide ? be16(p) : *p);
                j->has_q |= (uint8_t)(1 << t);
            }
        } else if (m == 0xc4) {
            while (p < e) {
                int c = 0;
                if (e - p < 17 || (*p >> 4) > 1 || (*p & 15) > 3) goto out;
                for (int i = 1; i <= 16; i++) c += p[i];
                if (c > 256 || e - p < 17 + c || !huff_make(*p >> 4 ? &j->ac[*p & 15] : &j->dc[*p & 15], p + 1, p + 17, c)) goto out;
                if (*p >> 4) j->has_ac |= (uint8_t)(1 << (*p & 15)); else j->has_dc |= (uint8_t)(1 << (*p & 15));
                p += 17 + c;
            }
        } else if (m == 0xdd) {
            if (e - p < 2) goto out;
            j->every = (int)be16(p);
        } else if (m == 0xc0 || m == 0xc1) {
            if (!frame(j, p, (size_t)(e - p))) goto out;
        } else if (m == 0xda) {
            if (!j->w || e - p < 4 + 2 * j->nc || p[0] != j->nc) goto out;
            for (int c = 0; c < j->nc; c++) {
                if (p[1 + 2 * c] != j->c[c].id) goto out;
                j->c[c].dc = p[2 + 2 * c] >> 4, j->c[c].ac = p[2 + 2 * c] & 15;
                if (j->c[c].dc > 3 || j->c[c].ac > 3 || !(j->has_dc >> j->c[c].dc & 1) || !(j->has_ac >> j->c[c].ac & 1) || !(j->has_q >> j->c[c].q & 1)) goto out;
            }
            for (int c = 0; c < j->nc; c++) {
                j->c[c].stride = (j->w + 8 * j->hm - 1) / (8 * j->hm) * 8 * j->c[c].h, j->c[c].rows = (j->h + 8 * j->vm - 1) / (8 * j->vm) * 8 * j->c[c].v;
                const size_t a = (size_t)j->c[c].stride * (size_t)j->c[c].rows;
                if (!(j->c[c].px = malloc(a))) goto out;
                memset(j->c[c].px, 128, a);
            }
            j->p = d + o, j->end = d + len;
            if (scan(j) && (out = colour(j))) *w = j->w, *h = j->h;
            break; /* one scan holds it all, or it is not for us */
        } else if (m >= 0xc2 && m <= 0xcf && m != 0xc8 && m != 0xcc) break; /* progressive and the like */
    }
out:
    for (int c = 0; c < 3; c++) free(j->c[c].px);
    free(j);
    return out;
}
