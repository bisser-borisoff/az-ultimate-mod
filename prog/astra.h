/* SPDX-License-Identifier: GPL-3.0-only
 * Astra, the two contest networks. The only inputs are unsigned 150 Hz
 * low/mid/high columns and the beat grid. All indexes here are zero based. */
#ifndef NS_ASTRA_H
#define NS_ASTRA_H
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "wave_types.h"

typedef struct {
    int width;
    const int *dil;
    const float *mu, *sd, *inp, *inp_b, *bn, *bn_b, *layers, *layers_b, *head, *head_b;
} astra_model;
#include "astra_weights.h"

typedef struct {
    float beat[4][21];        /* mean, deviation, flux, on, off, peak, minimum */
    float tail[9];            /* final three eighths of the last beat */
    float fine[5][9];         /* average, first beat, last beat at lags 1..16 */
    float coarse[5][6];       /* first and last beat at the same lags */
    float distance[16][3];    /* mean distance to each of the 16 previous bars */
    float pattern[4][6];      /* absolute and signed changes over 1/2/4/8 bars */
} astra_features;

typedef struct {
    int bar, label;
} astra_link;

typedef struct {
    float sig[30];
    /* Once the last window has passed this bar, reuse it for both networks. */
    union {
        astra_features f;
        struct {
            float h[2][32], a[32], z[9];
            float p, drop, intro, last;
            astra_link prev[3];
        } net;
    } u;
} astra_bar;

typedef struct {
    float fine[384], shape[96], prefix[96];
} astra_sample;

typedef struct {
    int n, first, nb;
    float dt, offset, mean[30], sd[30], start[2], end[2], local[4][9];
    union {
        astra_sample sample[17];
        float delayed[20][2][32];
    } tmp;
    astra_bar bars[];
} astra_work;

#define ASTRA_MAX_BYTES 980000u
static size_t astra_bytes(int n)
{
    return sizeof(astra_work) + n * sizeof(astra_bar);
}

static inline int astra_min(int a, int b) { return a < b ? a : b; }
static inline int astra_max(int a, int b) { return a > b ? a : b; }
static inline float astra_sigmoid(float x) { return 1.f / (1.f + expf(-x)); }

/* Median beat interval, including the mean of the middle two. No sort or
 * scratch allocation. Valid grids are strictly increasing. */
static int astra_interval(const uint32_t *ms, int nb, int rank)
{
    int lo = 1, hi = (int)ms[nb-1];
    while (lo < hi) {
        int mid = lo + (hi-lo)/2, count = 0;
        for (int j = 1; j < nb; j++) count += ms[j]-ms[j-1] <= (unsigned)mid;
        if (count > rank) hi = mid;
        else lo = mid + 1;
    }
    return lo;
}

static double astra_pos(const uint32_t *ms, int nb, int i, float dt)
{
    return .15 * (i < nb ? (double)ms[i] : ms[nb-1] + (i-nb+1)*(double)dt);
}

/* Preserve NumPy's round-to-even boundaries and float32 raw samples.
 * Double interval sums avoid losing quiet bands late in a track. */
static int astra_measure(astra_work *w, int i, const uint8_t *wave, int cols,
                         const uint32_t *ms, const float *raw, const float *root, pw_cancel cancel)
{
    astra_bar *b = w->bars+i;
    astra_features *f = &b->u.f;
    astra_sample *s = &w->tmp.sample[i%17];
    double pos = astra_pos(ms,w->nb,w->first+4*i,w->dt);
    int from = astra_min(cols,(int)nearbyint(pos));
    for (int j = 0; j < 4; j++) {
        const double next = astra_pos(ms,w->nb,w->first+4*i+j+1,w->dt);
        const double step = (next-pos)/32;
        float y[8][3], *v = f->beat[j];
        int begin = from;
        double sq[3] = {0}, flux[3] = {0};
        for (int q = 0; q < 8; q++) {
            double at = q == 7 ? next : pos + (4*q+4)*step;
            int to = astra_min(cols,(int)nearbyint(at));
            double sum[3] = {0};
            for (int a = from; a < to; a++) {
                if (!(a & 1023) && pw_stopped(cancel)) return 0;
                for (int k = 0; k < 3; k++) {
                    float x = raw[wave[3*a+k]];
                    sum[k] += x;
                    sq[k] += x*x;
                    flux[k] += fabsf(x-raw[wave[3*(a ? a-1 : 0)+k]]);
                }
            }
            for (int k = 0; k < 3; k++) {
                y[q][k] = (float)(sum[k]/astra_max(1,to-from));
                s->shape[(j*8+q)*3+k] = sqrtf(y[q][k]+.01f);
            }
            from = to;
        }
        for (int q = 0; q < 32; q++) {
            int a = astra_min(cols-1,(int)(pos+q*step));
            for (int k = 0; k < 3; k++) s->fine[(j*32+q)*3+k] = root[wave[3*a+k]];
        }
        for (int k = 0; k < 3; k++) {
            float sum = 0, hi = 0, lo = 3;
            for (int q = 0; q < 8; q++) {
                sum += y[q][k];
                if (y[q][k] > hi) hi = y[q][k];
                if (y[q][k] < lo) lo = y[q][k];
            }
            v[k] = sum*.125f;
            float square = v[k]*v[k];
            float var = (float)(sq[k]/astra_max(1,from-begin)) - square;
            v[k+3] = sqrtf(var > 0 ? var : 0);
            v[k+6] = (float)(flux[k]/astra_max(1,from-begin));
            v[k+9] = (y[0][k]+y[1][k])*.5f;
            v[k+12] = (y[4][k]+y[5][k])*.5f;
            v[k+15] = hi;
            v[k+18] = lo;
        }
        if (j == 3) memcpy(f->tail, y+5, sizeof f->tail);
        pos = next;
    }
    for (int k = 0; k < 21; k++)
        b->sig[k] = .25f*(f->beat[0][k]+f->beat[1][k]+f->beat[2][k]+f->beat[3][k]);
    for (int k = 0; k < 9; k++) {
        int index = k < 3 ? k : k+6;
        float sum = 0;
        for (int j = 0; j < 4; j++) {
            float z = f->beat[j][index]-b->sig[index];
            sum += z*z;
        }
        b->sig[21+k] = sqrtf(sum*.25f);
    }
    return 1;
}

/* Compare identical subdivisions of each beat. Keep only the first,
 * last and mean distances, never a track-sized array of subdivisions. */
static inline void astra_distance(const float *a, const float *b, int size, float *avg, float *ends)
{
    float d[4][3] = {{0}};
    for (int j = 0; j < 4; j++) {
        for (int q = 0; q < size; q++) {
            for (int k = 0; k < 3; k++) d[j][k] += fabsf(a[k]-b[k]);
            a += 3, b += 3;
        }
    }
    for (int k = 0; k < 3; k++) {
        avg[k] = (d[0][k]+d[1][k]+d[2][k]+d[3][k])*(.25f/size);
        if (ends) ends[k] = d[0][k]/size, ends[3+k] = d[3][k]/size;
    }
}

static void astra_distances(astra_work *w, int i)
{
    astra_features *f = &w->bars[i].u.f;
    astra_sample *s = &w->tmp.sample[i%17];
    for (int lag = 1, l = 0; lag <= 16; lag++) {
        const astra_sample *prev = &w->tmp.sample[astra_max(0,i-lag)%17];
        int power = !(lag & (lag-1));
        astra_distance(s->shape,prev->shape,8,f->distance[lag-1],power ? f->coarse[l] : NULL);
        if (power) {
            astra_distance(s->fine,prev->fine,32,f->fine[l],f->fine[l]+3);
            l++;
        }
    }
    const float *p = w->tmp.sample[(i+16)%17].prefix;
    for (int k = 0; k < 96; k++) s->prefix[k] = s->shape[k] + (i ? p[k] : 0);
}

/* Prefixes follow float32 cumsum. With eight future bars in hand the
 * 17-slot ring still contains the prefix preceding the left window. */
static void astra_patterns(astra_work *w, int i)
{
    for (int l = 0; l < 4; l++) {
        int a = astra_min(i,1<<l), b = astra_min(w->n-i,1<<l);
        const float *left = w->tmp.sample[(i-a+16)%17].prefix;
        const float *mid = w->tmp.sample[(i+16)%17].prefix;
        const float *right = w->tmp.sample[(i+b-1)%17].prefix;
        float sum[6] = {0};
        for (int j = 0; j < 96; j+=3) {
            for (int k = 0; k < 3; k++) {
                float m = i ? mid[j+k] : 0;
                float d = (right[j+k]-m)/b - (m-(i>a ? left[j+k] : 0))/astra_max(1,a);
                sum[k] += fabsf(d);
                sum[k+3] += d;
            }
        }
        for (int k = 0; k < 6; k++) w->bars[i].u.f.pattern[l][k] = sum[k]/32;
    }
}

static inline float astra_level(const astra_bar *b, int j)
{
    const float *v = b->u.f.beat[j];
    return v[0]+v[1]+v[2];
}

static void astra_profile(astra_work *w)
{
    const astra_bar *b = w->bars;
    int n = w->n;
    float level = 0;
    memset(w->mean,0,sizeof w->mean);
    memset(w->sd,0,sizeof w->sd);
    for (int i = 0; i < n; i++) {
        for (int j = 0; j < 4; j++) level += astra_level(b+i,j);
        for (int k = 0; k < 30; k++) w->mean[k] += b[i].sig[k];
    }
    for (int k = 0; k < 30; k++) w->mean[k] /= n;
    for (int i = 0; i < n; i++) {
        for (int k = 0; k < 30; k++) {
            float d = b[i].sig[k]-w->mean[k];
            w->sd[k] += d*d;
        }
    }
    for (int k = 0; k < 30; k++) w->sd[k] = sqrtf(w->sd[k]/n);
    for (int t = 0; t < 2; t++) {
        float threshold = (t ? .48f : .18f)*level/(4*n);
        int start = -1, end = 0;
        for (int j = 0; j < 4*n; j++) if (astra_level(b+j/4,j%4) > threshold) {
            if (start < 0) start = j;
            end = j+1;
        }
        w->start[t] = start < 0 ? 0 : start*.25f;
        w->end[t] = end ? end*.25f : n;
    }
}

static void astra_add(float **x, const float *v, int n)
{
    memcpy(*x,v,n*sizeof(float));
    *x += n;
}

static void astra_position(const astra_work *w, int i, float **rhythm, float **contrast)
{
    float *r = *rhythm, *c = *contrast;
    *r++ = *c++ = 60000.f/w->dt;
    *r++ = *c++ = w->n;
    *r++ = *c++ = (float)i/w->n;
    *r++ = *c++ = w->first;
    *r++ = w->offset;
    for (int side = 0; side < 2; side++) {
        int beat = w->first+4*i;
        float d = (side ? w->nb-beat : beat)*.25f;
        *r++ = fminf(d,side ? 24 : 20);
        *c++ = fminf(d,24);
        *c++ = expf(-d*.25f);
        const int steps[] = {1,2,4,8,12,16,24,32};
        for (int j = 0; j < 8; j++)
            *c++ = fmaxf(0,1-fabsf(d-steps[j])/(side ? 3 : 1));
    }
    for (int k = 2; k <= 16; k *= 2) {
        *r++ = *c++ = i%k == 0;
        *r++ = *c++ = (i+1)%k == 0;
    }
    for (int t = 0; t < 2; t++) {
        *r++ = w->start[t];
        *r++ = w->n-w->end[t];
        for (int side = 0; side < 2; side++) {
            float d = side ? w->end[t]-i : i-w->start[t];
            *r++ = fminf(d,20);
            *r++ = (int)(4*d)%16 == 0;
            *r++ = (int)(4*d)%32 == 0;
            const int steps[] = {1,2,4,6,7,8,9,12,16,24};
            for (int j = 0; j < 10; j++) *r++ = fmaxf(0,1-fabsf(d-steps[j])/1.25f);
        }
    }
    *rhythm = r, *contrast = c;
}

static inline float astra_plain(const astra_features *f, int k)
{
    return (f->beat[0][k]+f->beat[1][k]+f->beat[2][k])/3;
}

static void astra_basic(const astra_work *w, int i, float **rhythm, float **contrast)
{
    float *r = *rhythm, *c = *contrast;
    const astra_bar *b = w->bars+i;
    const astra_features *f = &b->u.f, *prev = &(b-!!i)->u.f;
    astra_add(&r,b->sig,9);
    astra_add(&r,b->sig+21,9);
    for (int j = 0; j < 18; j++) {
        int k = j < 9 ? j : j+12;
        *r++ = (b->sig[k]-w->mean[k])/(w->sd[k]+.02f);
    }
    astra_add(&c,b->sig,30);
    for (int k = 0; k < 21; k++) *c++ = astra_plain(f,k);
    astra_add(&c,prev->beat[3],21);
    astra_add(&c,f->beat[0],21);
    for (int j = 0; j < 4; j++) astra_add(&c,f->beat[j],3);
    for (int k = 0; k < 15; k++) *c++ = (b->sig[k]-w->mean[k])/(w->sd[k]+.015f);
    astra_add(&r,w->mean,9);
    astra_add(&r,w->sd,9);
    astra_add(&c,w->mean,9);
    astra_add(&c,w->sd,9);
    astra_add(&r,f->beat[0],15);
    astra_add(&r,prev->beat[3],15);
    for (int j = 0; j < 4; j++) astra_add(&r,f->beat[j],3);
    for (int j = 0; j < 4; j++) *r++ = f->beat[j][9];
    for (int j = 0; j < 4; j++) *r++ = prev->beat[j][9];
    astra_add(&r,prev->tail,9);
    *rhythm = r, *contrast = c;
}

/* Within-side versus cross-boundary repetition. Clamp the *later*
 * bar of each pair, just as edge padding the lag matrix does. */
static void astra_similarity(const astra_work *w, int i, float **contrast)
{
    float *c = *contrast;
    for (int size = 2; size <= 8; size *= 2) {
        float mid[3] = {0}, before[3] = {0}, after[3] = {0}, skip[3] = {0};
        for (int j = -size+1; j < size; j++) {
            const astra_features *f = &w->bars[astra_min(w->n-1,astra_max(0,i+j))].u.f;
            for (int a = -size; a < j; a++) {
                const float *d = f->distance[j-a-1];
                float *sum = j < 0 ? before : a < 0 ? mid : after;
                for (int k = 0; k < 3; k++) sum[k] += d[k];
                if (a == -1) for (int k = 0; k < 3; k++) skip[k] += d[k];
            }
        }
        for (int k = 0; k < 3; k++) {
            float m = mid[k]/(size*size), l = 2*before[k]/(size*(size-1)), h = 2*after[k]/(size*(size-1));
            float delta = m-(l+h)*.5f;
            c[k] = m, c[3+k] = l, c[6+k] = h, c[9+k] = delta, c[12+k] = delta/(m+.01f);
            if (size > 2) c[15+k] = (mid[k]-skip[k])/(size*(size-1))-(h+l)*.5f;
        }
        c += size == 2 ? 15 : 18;
    }
    *contrast = c;
}

static void astra_lags(const astra_work *w, int i, float **rhythm, float **contrast)
{
    float *r = *rhythm, *c = *contrast;
    const astra_bar *b = w->bars;
    const astra_features *f = &b[i].u.f, *prev = &b[i ? i-1 : 0].u.f;
    for (int l = 0; l < 5; l++) {
        int lag = 1<<l, a = astra_max(i-lag,0), h = astra_min(i+lag,w->n);
        const float *avg = f->distance[lag-1];
        astra_add(&c,avg,3);
        astra_add(&c,f->coarse[l],3);
        for (int k = 0; k < 3; k++) *c++ = (4*avg[k]-f->coarse[l][3+k])/3;
        astra_add(&c,f->coarse[l]+3,3);
        astra_add(&c,prev->coarse[l]+3,3);
        astra_add(&r,f->fine[l],6);
        astra_add(&r,prev->fine[l]+6,3);
        astra_add(&r,avg,3);
        for (int k = 0; k < 3; k++) {
            float past = 0, future = 0;
            for (int j = a; j < i; j++) past += b[j].u.f.fine[l][k];
            for (int j = i; j < h; j++) future += b[j].u.f.fine[l][k];
            past /= astra_max(1,i-a), future /= h-i;
            r[k] = future, r[3+k] = past;
            r[6+k] = b[astra_min(i+lag,w->n-1)].u.f.fine[l][k];
            r[9+k] = future/(past+future+.03f);
        }
        r += 12;
    }
    *rhythm = r, *contrast = c;
}

static void astra_sides(const astra_work *w, int i, int size, float *left, float *right, int count)
{
    int a = astra_min(i,size), h = astra_min(w->n-i,size);
    for (int k = 0; k < count; k++) left[k] = right[k] = 0;
    for (int j = i-a; j < i; j++)
        for (int k = 0; k < count; k++) left[k] += w->bars[j].sig[k];
    for (int j = i; j < i+h; j++)
        for (int k = 0; k < count; k++) right[k] += w->bars[j].sig[k];
    for (int k = 0; k < count; k++) left[k] /= astra_max(1,a), right[k] /= h;
}

typedef struct { float v[4][9]; } astra_stats;
static void astra_changes(const astra_work *w, int i, astra_stats *s)
{
    for (int l = 0; l < 4; l++) {
        float left[6], right[6];
        astra_sides(w,i,1<<l,left,right,6);
        for (int k = 0; k < 3; k++) s->v[l][k] = w->bars[i].u.f.pattern[l][k];
        for (int k = 0; k < 6; k++) s->v[l][k+3] = fabsf(right[k]-left[k]);
    }
}

static void astra_windows(const astra_work *w, int i, const astra_stats *stats,
                          float **rhythm, float **contrast)
{
    float *r = *rhythm, *c = *contrast;
    const astra_bar *b = w->bars;
    const float *tail = b[i ? i-1 : 0].u.f.beat[3];
    for (int l = 0; l < 4; l++) {
        const int size = 1<<l;
        const float *pattern = b[i].u.f.pattern[l];
        float left[15], right[15], ratio[9];
        astra_sides(w,i,size,left,right,15);
        for (int k = 0; k < (l ? 9 : 3); k++) {
            float u = 0, v = 0;
            int a = astra_min(i,8), h = astra_min(w->n-i,8);
            for (int j = i-a; j < i; j++) u += stats[j%17].v[l][k];
            for (int j = i; j < i+h; j++) v += stats[j%17].v[l][k];
            ratio[k] = stats[i%17].v[l][k]/(u/astra_max(1,a)+v/h+.01f);
        }
        astra_add(&r,pattern,6);
        for (int k = 3; k < 6; k++) *r++ = fabsf(pattern[k]);
        astra_add(&c,pattern,3);
        astra_add(&c,ratio,3);
        astra_add(&c,pattern+3,3);
        for (int k = 0; k < 15; k++) {
            r[k] = c[k] = right[k]-left[k];
            r[k+15] = c[k+15] = fabsf(r[k]);
        }
        r += 30, c += 30;
        for (int k = 0; k < 3; k++) *c++ = (right[k]-left[k])/(right[k]+left[k]+.03f);
        if (!l) continue;
        astra_add(&r,ratio,9);
        for (int k = 0; k < 9; k++) *r++ = stats[i%17].v[l][k]/(w->local[l][k]+.015f);
        int a = astra_min(i,size-1), h = astra_min(w->n-i,size-1);
        for (int k = 0; k < 6; k++) {
            *r++ = c[k] = tail[k]-left[k];
            c[6+k] = b[i].u.f.beat[0][k]-right[k];
            float pre = 0, post = 0;
            for (int j = i-a; j < i; j++) pre += astra_plain(&b[j ? j-1 : 0].u.f,k);
            for (int j = i; j < i+h; j++) post += astra_plain(&b[j].u.f,k);
            c[12+k] = post/h-pre/astra_max(1,a);
            c[18+k] = fabsf(c[12+k]);
        }
        c += 24;
    }
    *rhythm = r, *contrast = c;
}

/* Four consecutive rows reuse each weight. The independent output
 * channels are the vector dimension, including on the SDK's GCC 7. */
static inline void astra_linear(const float *const x[4], const float *restrict weight,
                                int width, float y[4][32])
{
    for (int base = 0; base < 32; base += 16) {
        float a[16], b[16], c[16], d[16];
        for (int k = 0; k < 16; k++) {
            a[k] = y[0][base+k], b[k] = y[1][base+k];
            c[k] = y[2][base+k], d[k] = y[3][base+k];
        }
        for (int j = 0; j < width; j++) {
            const float *w = weight+32*j+base;
            for (int k = 0; k < 16; k++) {
                a[k] += x[0][j]*w[k];
                b[k] += x[1][j]*w[k];
                c[k] += x[2][j]*w[k];
                d[k] += x[3][j]*w[k];
            }
        }
        for (int k = 0; k < 16; k++) {
            y[0][base+k] = a[k], y[1][base+k] = b[k];
            y[2][base+k] = c[k], y[3][base+k] = d[k];
        }
    }
}

static void astra_embed(astra_work *w, int start, int count, float x[4][536], int side)
{
    const astra_model *m = side ? &astra_c : &astra_r;
    float y[4][32];
    const float *rows[4];
    for (int t = 0; t < 4; t++) {
        rows[t] = x[t < count ? t : 0];
        memcpy(y[t],m->inp_b,sizeof y[t]);
        if (t >= count) continue;
        for (int k = 0; k < m->width; k++) {
            float v = (x[t][k]-m->mu[k])/m->sd[k];
            x[t][k] = v < -6 ? -6 : v > 6 ? 6 : v;
        }
    }
    astra_linear(rows,m->inp,m->width,y);
    for (int t = 0; t < count; t++)
        memcpy(w->tmp.delayed[(start+t)%20][side],y[t],sizeof y[t]);
}

static int astra_inputs(astra_work *w, pw_cancel cancel)
{
    astra_stats stats[17];
    memset(w->local,0,sizeof w->local);
    for (int i = 0; i < w->n; i++) {
        if (!(i%16) && pw_stopped(cancel)) return 0;
        astra_stats s;
        astra_changes(w,i,&s);
        for (int l = 1; l < 4; l++)
            for (int k = 0; k < 9; k++) w->local[l][k] += s.v[l][k];
    }
    for (int l = 1; l < 4; l++)
        for (int k = 0; k < 9; k++) w->local[l][k] /= w->n;
    int next = 0, stored = 0;
    for (int start = 0; start < w->n; start += 4) {
        if (pw_stopped(cancel)) return 0;
        float rhythm[4][536], contrast[4][536];
        int count = astra_min(4,w->n-start);
        for (int t = 0; t < count; t++) {
            int i = start+t;
            while (next < w->n && next < i+8) {
                astra_changes(w,next,&stats[next%17]);
                next++;
            }
            float *r = rhythm[t], *c = contrast[t];
            /* Contrast puts the 32 positional columns after the basic 138. */
            float *pos = c+138;
            astra_position(w,i,&r,&pos);
            astra_basic(w,i,&r,&c);
            if (c != contrast[t]+138) return 0;
            c = pos;
            astra_lags(w,i,&r,&c);
            astra_similarity(w,i,&c);
            astra_windows(w,i,stats,&r,&c);
            if (r != rhythm[t]+astra_r.width || c != contrast[t]+astra_c.width) return 0;
        }
        astra_embed(w,start,count,rhythm,0);
        astra_embed(w,start,count,contrast,1);
        /* Future lag features can still read the last sixteen bars. */
        int limit = start+count == w->n ? w->n : start+count-16;
        while (stored < limit) {
            memcpy(w->bars[stored].u.net.h,w->tmp.delayed[stored%20],sizeof w->tmp.delayed[0]);
            stored++;
        }
    }
    return 1;
}

static void astra_norm(const float *h, float *a, const astra_model *m, int layer)
{
    float mean = 0, variance = 0;
    for (int j = 0; j < 32; j++) mean += h[j];
    mean /= 32;
    for (int j = 0; j < 32; j++) {
        a[j] = h[j]-mean;
        variance += a[j]*a[j];
    }
    float inv = 1.f/sqrtf(variance/32+1e-5f);
    for (int j = 0; j < 32; j++)
        a[j] = a[j]*inv*m->bn[layer*32+j]+m->bn_b[layer*32+j];
    if (layer < 9) for (int j = 0; j < 32; j++) a[j] /= 1+expf(-a[j]);
}

static int astra_forward(astra_work *w, int side, pw_cancel cancel)
{
    const astra_model *m = side ? &astra_c : &astra_r;
    astra_bar *b = w->bars;
    static const float zero[32] = {0};
    for (int l = 0; l < 9; l++) {
        for (int i = 0; i < w->n; i++) {
            if (!(i%16) && pw_stopped(cancel)) return 0;
            astra_norm(b[i].u.net.h[side],b[i].u.net.a,m,l);
        }
        for (int i = 0; i < w->n; i += 4) {
            if (!(i%16) && pw_stopped(cancel)) return 0;
            float y[4][32];
            for (int t = 0; t < 4; t++) memcpy(y[t],m->layers_b+32*l,sizeof y[t]);
            for (int tap = 0; tap < 3; tap++) {
                const float *rows[4];
                for (int t = 0; t < 4; t++) {
                    int j = i+t+(tap-1)*m->dil[l];
                    rows[t] = j < 0 || j >= w->n ? zero : b[j].u.net.a;
                }
                astra_linear(rows,m->layers+(l*3+tap)*1024,32,y);
            }
            for (int t = 0; t < 4 && i+t < w->n; t++)
                for (int k = 0; k < 32; k++) b[i+t].u.net.h[side][k] += y[t][k];
        }
    }
    for (int i = 0; i < w->n; i++) {
        if (!(i%16) && pw_stopped(cancel)) return 0;
        float a[32], y[9];
        astra_norm(b[i].u.net.h[side],a,m,9);
        memcpy(y,m->head_b,sizeof y);
        for (int j = 0; j < 32; j++)
            for (int k = 0; k < 9; k++) y[k] += a[j]*m->head[j*9+k];
        for (int k = 0; k < 9; k++)
            b[i].u.net.z[k] = side ? (b[i].u.net.z[k]+y[k])*.5f : y[k];
    }
    return 1;
}

typedef struct {
    double value;
    astra_link link;
} astra_path;

static void astra_probabilities(astra_work *w)
{
    astra_bar *b = w->bars;
    float intro = -1e30f, last = -1e30f;
    for (int i = 0; i < w->n; i++) {
        const float *z = b[i].u.net.z;
        intro = fmaxf(intro,z[1]);
        last = fmaxf(last,z[2]);
    }
    double a = 0, h = 0;
    for (int i = 0; i < w->n; i++) {
        const float *z = b[i].u.net.z;
        b[i].u.net.p = astra_sigmoid(z[0]);
        b[i].u.net.drop = astra_sigmoid(z[3]);
        a += (b[i].u.net.intro = expf((z[1]-intro)/1.35f));
        h += (b[i].u.net.last = expf((z[2]-last)/1.35f));
    }
    for (int i = 0; i < w->n; i++) {
        b[i].u.net.intro *= (float)(2/a);
        b[i].u.net.last /= (float)h;
    }
}

/* run.py's best prefix ending in an ordinary section, Drop or Outro.
 * Section scores are used only to name a retained place. */
static int astra_decode(astra_work *w, pw_run *runs, int cap)
{
    astra_bar *b = w->bars;
    astra_path normal = {-1e6,{-1,0}}, drop = normal, finish = normal;
    for (int i = 0; i < w->n; i++) {
        if (!i && !w->first) continue;
        const float *z = b[i].u.net.z;
        float gain = b[i].u.net.p-.866f;
        float bonus = .54f*(b[i].u.net.drop-.36f);
        double near = 0;
        for (int j = astra_max(0,i-4); j <= astra_min(w->n-1,i+4); j++) near += b[j].u.net.last;
        double outro = 2*(.8f*b[i].u.net.last+.2*near);
        if (gain+b[i].u.net.intro+fmax(outro,bonus) <= 0) continue;
        astra_path prev = {b[i].u.net.intro,{-1,0}};
        if (normal.value >= prev.value) prev = normal;
        astra_path either = prev.value >= drop.value ? prev : drop;
        if (either.value+gain+outro > finish.value) {
            b[i].u.net.prev[2] = either.link;
            finish = (astra_path){either.value+gain+outro,{i,PW_OUTRO}};
        }
        if (either.value+gain > normal.value) {
            b[i].u.net.prev[0] = either.link;
            normal = (astra_path){either.value+gain,{i,z[6]>z[5] ? PW_DOWN : PW_UP}};
        }
        if (prev.value+gain+bonus > drop.value) {
            b[i].u.net.prev[1] = prev.link;
            drop = (astra_path){prev.value+gain+bonus,{i,PW_CHORUS}};
        }
    }
    astra_path best = normal.value >= drop.value ? normal : drop;
    if (finish.value > best.value) best = finish;
    if (best.value <= 0) return 0;
    int count = 1, end = w->nb;
    for (astra_link v = best.link; v.bar >= 0; ) {
        if (count >= cap) return -1;
        int beat = w->first+4*v.bar;
        runs[count++] = (pw_run){beat,end,v.label,b[v.bar].u.net.p,
                                 v.label == PW_CHORUS ? b[v.bar].u.net.drop : 0};
        end = beat;
        v = b[v.bar].u.net.prev[v.label < PW_CHORUS ? 0 : v.label-2];
    }
    runs[0] = (pw_run){0,end,PW_INTRO,1,0};
    for (int i = 1; i < count-i; i++) {
        pw_run t = runs[i];
        runs[i] = runs[count-i], runs[count-i] = t;
    }
    for (int i = 2; i < count; i++) {
        if (runs[i].label > PW_DOWN || runs[i-1].label != PW_CHORUS ||
            (i+1 < count && runs[i+1].label == PW_CHORUS)) continue;
        const float *z = b[(runs[i].beat-w->first)/4].u.net.z;
        int label = 0;
        for (int k = 1; k < 5; k++) if (z[4+k] > z[4+label]) label = k;
        if (label == PW_CHORUS) runs[i].label = label;
    }
    return count;
}

/* A strong, short bass hole is itself a place (Sambei). A terminal
 * Drop needs a drum tail, or a more modest name at the very same beat.
 * The three bands can provide evidence of a drum tail, not isolate drums. */
static void astra_band(const astra_work *w, int a, int b, float *mean)
{
    for (int k = 0; k < 3; k++) {
        float sum = 0;
        for (int i = a; i < b; i++) sum += w->bars[i].sig[k];
        mean[k] = sum/(b-a);
    }
}

static int astra_mend(const astra_work *w, pw_run *r, int count, int cap)
{
    if (count < 2) return count;
    float peak[3] = {0};
    for (int i = 4; i <= w->n; i++) {
        float band[3];
        astra_band(w,i-4,i,band);
        for (int k = 0; k < 3; k++) peak[k] = fmaxf(peak[k],band[k]);
    }
    const astra_bar *b = w->bars;
    if (r[count-1].label == PW_CHORUS) {
        pw_run *tail = &r[count-1];
        int last = (tail->beat-w->first)/4;
        int outro = -1;
        /* Prefer the last half-sure place. Even a weaker one must have
         * a marked fall in both upper bands together while bass persists. */
        for (int j = w->n-8; j > last && j >= w->n-32; j--) {
            if (b[j].u.net.p < .15f || !peak[0] || !peak[1] || !peak[2]) continue;
            float l[3], h[3];
            astra_band(w,astra_max(0,j-4),j,l);
            astra_band(w,j,j+4,h);
            if (h[0] < .5f*peak[0] || h[1] >= l[1] || h[2] >= l[2] ||
                (l[1]-h[1])/peak[1]+(l[2]-h[2])/peak[2] < .4f) continue;
            if (outro < 0 || b[j].u.net.p > b[outro].u.net.p) outro = j;
            if (b[j].u.net.p >= .5f) break;
        }
        if (outro >= 0 && count < cap) {
            tail->end = w->first+4*outro;
            r[count++] = (pw_run){tail->end,w->nb,PW_OUTRO,b[outro].u.net.p,0};
        } else {
            const float *z = b[last].u.net.z;
            tail->label = z[6] > z[5] ? PW_DOWN : PW_UP;
            tail->drop = 0;
        }
    }
    if (!peak[0]) return count;
    for (int i = 1; i < count && count < cap; i++) {
        if (r[i].label != PW_CHORUS || r[i-1].label == PW_CHORUS || r[i].confidence < .95f) continue;
        int j = (r[i].beat-w->first)/4, hole = -1;
        float high[3];
        astra_band(w,j,astra_min(w->n,j+4),high);
        for (int k = astra_max(1,j-4); k < j; k++) {
            if (w->first+4*k <= r[i-1].beat || b[k].u.net.p < .78f) continue;
            float low[3], before[3];
            astra_band(w,astra_max(0,k-4),k,before);
            astra_band(w,k,j,low);
            if (fminf(before[0],high[0])-low[0] >= .20f*peak[0] &&
                (hole < 0 || b[k].u.net.p > b[hole].u.net.p)) hole = k;
        }
        if (hole < 0) continue;
        memmove(r+i+1,r+i,(count-i)*sizeof *r);
        r[i-1].end = w->first+4*hole;
        r[i] = (pw_run){r[i-1].end,r[i+1].beat,PW_DOWN,b[hole].u.net.p,0};
        i++, count++;
    }
    return count;
}

static int astra_predict(const uint8_t *wave, int cols, const uint32_t *ms, const uint8_t *bar,
                         int nb, pw_run *runs, int cap, int deck_rules, pw_cancel cancel)
{
    if (!wave || !ms || !bar || !runs || cols <= 0 || cols > 540000 || nb < 2 || nb > 4096) return 0;
    int first = -1, n = 0;
    for (int i = 0; i < nb; i++) {
        if (ms[i] > 3600000 || (i && ms[i] <= ms[i-1])) return 0;
        if (bar[i] != 1) continue;
        if (!n) first = i;
        if (i != first+4*n) return 0;
        n++;
    }
    if (!n || astra_bytes(n) > ASTRA_MAX_BYTES) return 0;
    int at = 0;
    while (at < 3*cols && !wave[at]) {
        if (!(at%4096) && pw_stopped(cancel)) return -1;
        at++;
    }
    if (at == 3*cols) return 0;
    astra_work *w = malloc(astra_bytes(n));
    if (!w) return 0;
    w->n = n, w->nb = nb, w->first = first;
    w->dt = astra_interval(ms,nb,(nb-1)/2);
    if (nb%2) w->dt = .5f*(w->dt+astra_interval(ms,nb,(nb-2)/2));
    w->offset = ms[0]/w->dt;
    float raw[256], root[256];
    for (int j = 0; j < 256; j++) raw[j] = j/100.f, root[j] = sqrtf(raw[j]+.01f);
    int count = -1;
    for (int i = 0; i < n; i++) {
        if (pw_stopped(cancel) || !astra_measure(w,i,wave,cols,ms,raw,root,cancel)) goto done;
        astra_distances(w,i);
        if (i >= 7) astra_patterns(w,i-7);
    }
    for (int i = astra_max(0,n-7); i < n; i++) astra_patterns(w,i);
    astra_profile(w);
    if (!astra_inputs(w,cancel) || !astra_forward(w,0,cancel) || !astra_forward(w,1,cancel)) goto done;
    astra_probabilities(w);
    count = astra_decode(w,runs,cap);
    if (deck_rules) count = astra_mend(w,runs,count,cap);
done:
    free(w);
    return count;
}
#endif
