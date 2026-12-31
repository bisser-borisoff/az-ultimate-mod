/* SPDX-License-Identifier: GPL-3.0-only */
#include "view.h"
#include "title_text.h"
#include "live_cues.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "loopsm.h"
#include "pdb.h"
#include "usbport.h"
#include "track_source.h"

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static const uint8_t *tag(const uint8_t *d, size_t len, const char *want, uint32_t *h, uint32_t *l)
{
    if (len < 28 || memcmp(d, "PMAI", 4)) return NULL;
    for (size_t o = be32(d + 4); o >= 12 && o + 12 <= len; o += *l) {
        *h = be32(d + o + 4), *l = be32(d + o + 8);
        if (*l < 12 || *l > len - o || *h > *l || *h < 12) return NULL;
        if (!memcmp(d + o, want, 4)) return *h >= 24 ? d + o : NULL;
    }
    return NULL;
}
int nt_pwv7(const uint8_t *d, size_t len, const uint8_t **data, int *n)
{
    uint32_t h, l;
    const uint8_t *t = tag(d, len, "PWV7", &h, &l);
    if (!t) return -1;
    uint32_t c = be32(t + 16);
    if (be32(t + 12) != 3 || c < 1 || c > GT_MAX_COLS || c > (l - h) / 3) return -1;
    *data = t + h, *n = (int)c;
    return 0;
}
unsigned nt_modes;
/* EP147 2.00: loaders 18dc034, 19044cc and provider 1cfdf5c.
 * The file packs the channels in the opposite order to the live provider. */
static int ext_wave(const uint8_t *d, size_t len, const char *name, unsigned stride, const uint8_t **data, int *n)
{
    uint32_t h, l;
    const uint8_t *t = tag(d, len, name, &h, &l);
    if (!t || be32(t + 12) != stride) return -1;
    const uint32_t count = be32(t + 16);
    if (!count || count > GT_MAX_COLS || count > (l - h) / stride) return -1;
    if (stride == 6 ? count != NT_PWV4 : (be32(t + 20) >> 16) != 150) return -1;
    *data = t + h, *n = (int)count;
    return 0;
}
int nt_pwv5(const uint8_t *d, size_t len, const uint8_t **data, int *n)
{
    return ext_wave(d, len, "PWV5", 2, data, n);
}
nt_preview nt_overview(const uint8_t p[6])
{
    /* the treble alone reaches the top of its scale in single columns, for one hi-hat: 76 of the 1200 in b.sr's "Countdown" stood as blue needles over the whole
     * map (2026-12-28). Above half its scale it counts a quarter; its colour stays what it was */
    const unsigned most = p[3] > p[4] ? p[3] > p[5] ? p[3] : p[5] : p[4] > p[5] ? p[4] : p[5], treble = p[5] <= 64 ? p[5] : 64 + (p[5] - 64u) / 4, h = p[3] > p[4] ? p[3] > treble ? p[3] : treble : p[4] > treble ? p[4] : treble;
    if (!most) return (nt_preview){ 0 };
    return (nt_preview){ (uint8_t)(255u*p[3]/most), (uint8_t)(255u*p[4]/most), (uint8_t)(255u*p[5]/most), (uint8_t)h, (uint8_t)treble };
}
nt_color nt_point(nt_wave w, int i)
{
    if (i < 0 || i >= w.n || !w.cols) return (nt_color){ 0 };
    if (w.kind == NT_BLUE) {
        /* PWV3 high bits index the eight colours at 3ff5f50 (59b3bc). */
        static const uint32_t blue[] = { 0x083c8c, 0x085dbd, 0x006dff, 0x08aaf7, 0x52b6f7, 0x73aeff, 0x73aeff, 0xcee7ff };
        uint32_t c = blue[w.cols[i] >> 5];
        return (nt_color){ (uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c, w.cols[i] & 31 };
    }
    if (w.kind != NT_RGB) return (nt_color){ 0 };
    const uint8_t *p = w.cols + 2*i;
    const unsigned v = (unsigned)p[0] << 8 | p[1];
    return (nt_color){ (v >> 8) & 224, (v >> 5) & 224, (v >> 2) & 224, (v >> 2) & 31 };
}
static void ext_columns(ns_track *t, const uint8_t *buf, size_t size)
{
    const uint8_t *p;
    int n;
    if (!nt_pwv5(buf, size, &p, &n) && (!t->n || n == t->n)) {
        const int rows = (n + GT_TEX_W - 1) / GT_TEX_W;
        t->pwv5 = calloc((size_t)rows * GT_TEX_W, 2);
        if (t->pwv5) memcpy(t->pwv5, p, (size_t)n * 2), t->n = n;
    }
    if (!ext_wave(buf, size, "PWV3", 1, &p, &n) && (!t->n || n == t->n)) {
        t->pwv3 = malloc((size_t)n);
        if (t->pwv3) memcpy(t->pwv3, p, (size_t)n), t->n = n;
    }
    if (!ext_wave(buf, size, "PWV4", 6, &p, &n)) {
        t->ncolor = n;
        for (int i = 0; i < n; i++) t->color[i] = nt_overview(p + 6*i);
    }
}
int nt_pvdi(const uint8_t *d, size_t len, uint8_t *out, int cap, double *ms)
{
    static const uint8_t KEY[19] = { 0x1E, 0xDD, 0x1E, 0x19, 0x02, 0x19, 0x1B, 0x11, 0x19, 0x23, 0x18, 0x19, 0x24, 0x11, 0xFB, 0x11, 0x1E, 0x2A, 0x15 };
    uint32_t h, l;
    const uint8_t *t = tag(d, len, "PVDI", &h, &l);
    if (!t) return -1;
    uint32_t hop = be32(t + 12), rate = (uint32_t)t[16] << 8 | t[17], n = be32(t + 20);
    const int masked = hop >> 31;
    hop &= 0x7fffffffu;
    if (!hop || !rate || n > l - h || n > (uint32_t)cap) return -1;
    for (uint32_t i = 0; i < n; i++) {
        out[i] = masked ? t[h + i] ^ KEY[i % 19] : t[h + i];
        if (out[i] > 4) return -1;
    }
    *ms = 1000.0 * hop / rate;
    return (int)n;
}
int nt_avg(ns_track *t)
{
    const int m = (t->n + 7) / 8, rows = (m + GT_TEX_W - 1) / GT_TEX_W;
    uint8_t *a = calloc((size_t)rows * GT_TEX_W, 3);
    if (!a) return 0;
    for (int i = 0; i < t->n; i += 8) {
        const int n = t->n - i < 8 ? t->n - i : 8;
        const uint8_t *p = t->rgb + i * 3;
        int r = 0, g = 0, b = 0;
        for (int q = 0; q < n; q++, p += 3) r += p[0], g += p[1], b += p[2];
        uint8_t *out = a + i / 8 * 3;
        out[0] = (uint8_t)(r / n), out[1] = (uint8_t)(g / n), out[2] = (uint8_t)(b / n);
    }
    t->avg = a, t->avg_rows = rows;
    return 1;
}
int nt_piece(int rows, int avg_rows, int k, int *avg, int *y, int *h)
{
    if (k < 0 || rows < 0 || avg_rows < 0) return 0;
    const int first = (rows + UP_ROWS - 1) / UP_ROWS;
    *avg = k >= first;
    const int all = *avg ? avg_rows : rows, at = (*avg ? k - first : k);
    if (at >= (all + UP_ROWS - 1) / UP_ROWS) return 0;
    *y = at * UP_ROWS, *h = all - *y < UP_ROWS ? all - *y : UP_ROWS;
    return 1;
}
/* PCO2: names and colours (PCP2: hot u32 +0x0c, type +0x10, ms +0x14, colour number +0x1c, the name's length +0x28, the name in UTF-16) */
static void cue_names(const uint8_t *d, size_t len, ns_track *t)
{
    if (len < 28 || memcmp(d, "PMAI", 4)) return;
    for (size_t o = be32(d + 4), l; o >= 12 && o + 20 <= len; o += l) {
        l = be32(d + o + 8);
        if (l < 12 || l > len - o) return;
        if (memcmp(d + o, "PCO2", 4)) continue;
        for (size_t p = o + be32(d + o + 4), n; p >= o + 20 && p + 0x2c <= o + l; p += n) {
            n = be32(d + p + 8);
            if (memcmp(d + p, "PCP2", 4) || n < 0x2c || n > o + l - p) break;
            const uint32_t hot = be32(d + p + 12), ms = be32(d + p + 0x14), c = be32(d + p + 0x28);
            if (hot >= 1 && hot <= 8) {
                char *s = t->hot_name[hot - 1];
                size_t k = 0;
                if (d[p + 0x10] == 2) t->hot_loop |= (uint8_t)(1u << (hot - 1));
                if (s[0] || c > n - 0x2c) continue;
                for (uint32_t i = 0; i + 1 < c; i += 2) {
                    const uint8_t *q = d + p + 0x2c + i;
                    unsigned u = (unsigned)q[0] << 8 | q[1];
                    if (!u) break;
                    if (u-0xd800 < 0x800) {
                        if (u >= 0xdc00 || i+3 >= c) break;
                        unsigned low = (unsigned)q[2] << 8 | q[3];
                        if (low-0xdc00 >= 0x400) break;
                        u = 0x10000 + (u-0xd800)*1024 + low-0xdc00;
                        i += 2;
                    }
                    char bytes[4];
                    size_t count = title_encode(bytes, u);
                    if (k + count >= sizeof t->hot_name[0]) break;
                    memcpy(s+k, bytes, count);
                    k += count;
                }
                s[k] = 0;
                title_compose(s);
            } else for (int i = 0; i < t->nmem; i++) if (t->mem_ms[i] == ms) t->mem_col[i] = d[p + 0x1c];
        }
    }
}
static int cmpu(const void *a, const void *b) { uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b; return (x > y) - (x < y); }
static void memory_cues(int fd, uint64_t size, ns_track *t)
{
    static __thread cue_entry c[128]; /* the decks' reader and Browse's each have their own */
    int n = anlz_cues(track_read, &fd, size, c, 128);
    for (int i = 0; i < n; i++) {
        int dup = c[i].list != 0;
        for (int j = 0; j < t->nmem; j++) dup |= t->mem_ms[j] == c[i].start_ms;
        if (!dup && t->nmem < 32) t->mem_ms[t->nmem++] = c[i].start_ms;
    }
    qsort(t->mem_ms, (size_t)t->nmem, sizeof t->mem_ms[0], cmpu);
}
/* PQTZ again: each beat's own tempo (hundredths of a BPM). In one of 37 of b.sr's tracks it changes along the way (202 of 7503, 2026-12-26), and a wave drawn at the
 * middle one's speed had to be put right all the time. A grid rejected by track_dat can still have a tempo */
static void grid_tempos(int fd, uint64_t size, ns_track *t)
{
    uint8_t h[24], b[8 * 512];
    ns_tempo *q = NULL;
    int n = 0, cap = 0;
    if (track_read(&fd, 0, h, 12) || memcmp(h, "PMAI", 4)) return;
    for (uint64_t o = be32(h + 4), l; o >= 12 && o + 24 <= size && !track_read(&fd, o, h, 24); o += l) {
        const uint32_t head = be32(h + 4), count = be32(h + 20);
        l = be32(h + 8);
        if (l < 12 || l > size - o) break;
        if (memcmp(h, "PQTZ", 4)) continue;
        if (head < 24 || head > l || count > TEMPOS || count > (l - head) / 8) break;
        for (uint32_t i = 0; i < count; i++) {
            if (i % 512 == 0 && track_read(&fd, o + head + 8ull * i, b, 8 * (count - i < 512 ? count - i : 512))) { n = 0; break; }
            const uint8_t *e = b + 8 * (i % 512);
            const float bpm = (float)((e[2] << 8 | e[3]) / 100.0);
            if (n && q[n - 1].bpm == bpm) continue;
            if (n == cap) { ns_tempo *m = n < TEMPOS ? realloc(q, sizeof *q * (size_t)(cap = cap ? cap * 2 : 8)) : NULL; if (!m) { n = 0; break; } q = m; }
            q[n++] = (ns_tempo){ be32(e + 4), bpm };
        }
        break;
    }
    for (int i = 0; i < n; i++) if (q[i].bpm < 20 || q[i].bpm > 999) n = 0;
    if (n == 1) t->solo = q[0].bpm;
    if (n < 2) free(q); else t->tempo = q, t->ntempo = n;
}
/* the grid's tempo at a place of the track; 0 not known */
static double tempo_at(const ns_track *t, double ms)
{
    int a = 0, b = t->ntempo;
    ms -= t->td.moved; /* the deck moved the grid (ptrack.h) */
    while (a + 1 < b) { const int m = (a + b) / 2; if (t->tempo[m].ms <= ms) a = m; else b = m; }
    return t->ntempo > 1 ? t->tempo[a].bpm : t->bpm > 20 ? t->bpm : t->solo;
}
/* Distance in the musical grid, including fractional beats at both ends.
 * Evaluate both places in the SAME snapshot: adjusting a grid or publishing
 * another prefix cannot itself add a beat. */
static double played_between(play_count *p, const track_data *g, double a, double b)
{
    a = a * 1000 - g->moved;
    b = b * 1000 - g->moved;
    /* Usually both samples are in the same interval. Search only on
     * crossing a beat or moving to a different part of the track. */
    int i = p->interval;
    if (i + 1 < g->nbeats && a >= track_ms(g)[i] && b >= a && b < track_ms(g)[i+1])
        return (b - a) / (track_ms(g)[i+1] - track_ms(g)[i]);
    double to = beat_pos(track_ms(g), g->nbeats, b);
    p->interval = to >= 1 && to < g->nbeats ? (int)to - 1 : 0;
    return to - beat_pos(track_ms(g), g->nbeats, a);
}

/* A stream can publish the grid after Play, even after a jump across
 * a tempo change. Remember where the music ran, including whole loops. */
static void before_grid(play_count *p, double x, double laps, double a, double b)
{
    play_span *s = p->pending ? &p->span[p->pending-1] : NULL;
    if (!s || s->end != p->last || (laps && s->laps && (a != s->in || b != s->out))) {
        if (p->pending == (int)(sizeof p->span / sizeof *p->span)) {
            /* Bound memory on a source that never delivers a grid.
             * Keep the extra distance at the last known stretch. */
            s->end += x - p->last + laps * (b - a);
            return;
        }
        s = &p->span[p->pending++];
        *s = (play_span){ .start = p->last };
    }
    s->end = x;
    if (laps) s->laps += laps, s->in = a, s->out = b;
}

/* Use the actual transport, never a smoothed picture or the LINK CUE
 * preview. Time is a bound on a step and resolves short loop wraps.
 * Repeated reports and reverse travel earn nothing. */
void view_play(ns_lane *l, int64_t now)
{
    const ns_track *t = l->t;
    const ns_deck *d = &l->d;
    play_count *p = &l->play;
    /* A later stream analysis can fall back to bars from Play. */
    if (t && t->nruns > 0 && !t->stream_ms && !t->phrase_picture) return;
    if (d->loaded == 0) {
        if (p->seen) *p = (play_count){ 0 };
        return;
    }
    const double x = d->pos_s;
    if (d->loaded != 1 || d->playing < 0 || !(x >= 0 && x < 36000)) return;
    const track_data *g = t && t->grid && t->td.nbeats >= 2 ? &t->td : NULL;
    if (g && p->pending) {
        for (int i = 0; i < p->pending; i++) {
            const play_span *s = &p->span[i];
            p->beats += played_between(p, g, s->start, s->end);
            if (s->laps) p->beats += s->laps * played_between(p, g, s->in, s->out);
        }
        p->pending = 0;
    }
    const int on = d->playing == 1;
    if (!p->seen) {
        *p = (play_count){ .last = x, .stop = x, .at = now,
                           .report = d->pos_ns, .seen = 1, .playing = on };
        return;
    }
    /* A slow report may cover several frames. A repeated report must
     * never be mistaken for another turn of a very short loop. */
    if (on && p->playing && x == p->last && d->pos_ns == p->report) {
        p->at = now;
        return;
    }
    double dt = pa_ns(now, p->at) * 1e-9;
    if (on && p->playing && d->pos_ns > p->report && p->report > 0) {
        double span = pa_ns(d->pos_ns, p->report) * 1e-9;
        if (span < dt + .1) dt = span; /* the first report after a long hold is old */
    }
    if (on && !p->playing && fabs(p->last - p->stop) > .002) {
        /* A new starting place, even if the move was several seconds ago. */
        p->beats = p->pending = 0;
    }
    if ((on || p->playing) && dt > 0 && (x != p->last || (on && d->lp_ok && d->lp_active))) {
        const ns_spot *spot = l->pl.way == 1 ? pa_spot(&l->pl, 0) : NULL;
        const double bpm = g ? tempo_at(t, x * 1000) : 0;
        double rate = spot ? spot->tempo : bpm > 1 ? d->bpm / bpm : 1;
        if (!(rate > .02 && rate <= 3)) rate = 1;
        const double due = dt * rate, tol = .008 + .35 * due;
        const double a = d->lp_in_ms * .001, b = d->lp_out_ms * .001, len = b - a;
        double step = x - p->last, turns = 0;
        if (d->lp_ok && d->lp_active && len > .0001 && x >= a - .002 && x <= b + .002 &&
            p->last >= a - .002 && p->last <= b + .002 && (!spot || spot->v > 0)) {
            double wraps = floor((due - step) / len + .5);
            if (wraps > 0 && fabs(step + wraps * len - due) <= tol) {
                turns = wraps;
                step += turns * len;
            }
        }
        if (step > 0 && step <= due + tol && (!spot || spot->v >= 0)) {
            if (!g) before_grid(p, x, turns, a, b);
            else {
                if (turns) p->beats += turns * played_between(p, g, a, b);
                p->beats += played_between(p, g, p->last, x);
            }
        } else if (on && p->playing && dt < .1 && fabs(step) > due + tol &&
                   (spot ? spot->v > 0 : step > 0)) {
            /* A playing seek skips music, but playback continued during
             * this report. For a backwards leap require direct evidence
             * of forward motion; never award beats for a reverse scratch. */
            if (g) p->beats += played_between(p, g, p->last, p->last + due);
            else before_grid(p, p->last + due, 0, 0, 0);
        } else if (on && !p->playing && fabs(step) > due + tol) {
            /* The cue and Play arrived in the same report. */
            p->beats = p->pending = 0;
        }
    }
    if (p->playing && !on) {
        /* CUE can stop and relocate in a single report. Keep the old
         * number while stopped, but remember where playback stopped. */
        p->stop = fabs(x - p->last) <= .008 + 3 * dt ? x : p->last;
    }
    p->last = x, p->playing = on, p->at = now, p->report = d->pos_ns;
}

/* the stretches of one level that is not silence, once, so that a picture does not walk the columns it shows; a track without vocals has none, and that is
 * known too. No memory: view_lane() walks them as before */
static void vocal_runs(ns_track *t)
{
    for (int pass = 0, n = 0; pass < 2; pass++) {
        if (pass && !(t->voc_r = malloc((size_t)(n + 1) * sizeof *t->voc_r))) return;
        n = 0;
        for (int i = 0, j; i < t->nvoc; i = j) {
            for (j = i + 1; j < t->nvoc && t->voc[j] == t->voc[i]; j++) {}
            if (!t->voc[i]) continue;
            if (pass) t->voc_r[n] = (ns_vrun){ i, j, t->voc[i] };
            n++;
        }
        t->nvoc_r = n;
    }
}
static int track_files(const idx_entry *e, ns_track *t, nt_io *io)
{
    char own[IDX_PATH_MAX];
    uint64_t size;
    int fd = analysis_open(e, "2EX", &size, own, io);
    if (fd == -2 || (fd < 0 && !io->spare)) return -1; /* the file may only be busy: the reader comes again (retry_read) */
    uint8_t *buf = NULL;
    const uint8_t *w;
    int ok = 0, c;
    if (fd >= 0 && size < 16 << 20 && (buf = malloc(size)) && !rdbig(fd, buf, size, io) &&
        nt_pwv7(buf, size, &w, &c) == 0) {
        t->rows = (c + GT_TEX_W - 1) / GT_TEX_W;
        if ((t->rgb = calloc((size_t)t->rows * GT_TEX_W, 3))) memcpy(t->rgb, w, (size_t)c * 3), t->n = c, ok = c > GT_TEXTURE_COLS || nt_avg(t);
        if ((t->voc = malloc(VOC_MAX))) {
            c = nt_pvdi(buf, size, t->voc, VOC_MAX, &t->voc_ms);
            t->nvoc = c > 0 ? c : 0;
            if (t->nvoc > 0) vocal_runs(t);
        }
        uint32_t h, l;
        for (size_t o = be32(buf + 4); o >= 12 && o + 20 <= size; o += l) { /* PWV6: a head of 20 bytes only */
            h = be32(buf + o + 4), l = be32(buf + o + 8);
            if (l < 12 || l > size - o || h > l) break;
            if (memcmp(buf + o, "PWV6", 4) || h < 20 || be32(buf + o + 12) != 3) continue;
            const uint32_t q = be32(buf + o + 16);
            if (q >= 1 && q <= 1200 && q <= (l - h) / 3) memcpy(t->ov, buf + o + h, q * 3), t->nov = (int)q;
        }
    }
    free(buf);
    if (fd >= 0) close(fd);
    if ((!ok && (t->rows || !io->spare)) || (io->cancel && io->cancel())) goto fail;
    fd = analysis_open(e, "DAT", &size, t->td.ppth, io);
    if (fd < 0) goto fail;
    track_dat(fd, size, &t->td);
    memory_cues(fd, size, t);
    grid_tempos(fd, size, t);
    close(fd);
    t->grid = t->td.nbeats > 1;
    if (t->grid) t->bpm = 60000.0 * (t->td.nbeats - 1) / (double)(track_ms(&t->td)[t->td.nbeats - 1] - track_ms(&t->td)[0]);

    if (io->cancel && io->cancel()) goto fail;
    fd = analysis_open(e, "EXT", &size, own, io);
    if (fd == -2) goto fail;
    if (fd < 0) { if (!ok) goto fail; return 0; }
    track_ext(fd, size, &t->td);
    if (t->td.nphr) {
        t->nruns = phrase_runs(t->td.mood, t->td.phr, t->td.nphr, t->runs, TRACK_MAX_PHRASES);
        if (t->nruns < 0) t->nruns = 0;
    }
    memory_cues(fd, size, t);
    if (size < 16 << 20 && (buf = malloc(size))) {
        if (!rdbig(fd, buf, size, io)) cue_names(buf, size, t), ext_columns(t, buf, size);
        free(buf);
    }
    close(fd);
    if (!t->n || (io->cancel && io->cancel())) goto fail;
    return 0;
fail:
    nt_free(t);
    return -1;
}
static void size_text(char *o, size_t n, int num, int den)
{
    if (num <= 0) o[0] = 0;
    else if (den > 1) snprintf(o, n, "%d/%d", num, den);
    else snprintf(o, n, "%d", num);
}
void nt_band_strip(const ns_track *t, int x, float k, int m, uint8_t (*out)[8], int resident)
{
    const int n = t->n;
    const uint8_t *const rgb = t->rgb;
    uint8_t p0 = 0, p1 = 0, p2 = 0;
    for (int i = 0; i <= m; i++) {
        const double at = nt_column_at(x+i,k,resident);
        uint8_t c0 = 0, c1 = 0, c2 = 0;
        if (at >= 0 && at < n) {
            const uint8_t *p = rgb + (size_t)at * 3;
            c0 = p[0], c1 = p[1], c2 = p[2];
        }
        if (i) {
            uint8_t *o = out[i - 1];
            o[0] = p0, o[1] = p1, o[2] = p2, o[3] = 0;
            o[4] = c0, o[5] = c1, o[6] = c2, o[7] = 0;
        }
        p0 = c0, p1 = c1, p2 = c2;
    }
}
/* between the look of 0.16.0 (3), calm but washed out on the deck's panel, and full light (1), bright and crisp but not as still far away. The first is b.sr's, chosen on the deck on 2026-12-28; the others are for comparing (.opt) */
#define NT_MID(p) { .18f + .27f * (p), .28f + .72f * (p), 0, (p), .14f - .10f * (p) }
const nt_far_tone nt_tones[4] = { NT_MID(.75f), NT_MID(1.f), NT_MID(.60f), NT_MID(0.f) };
unsigned nt_tone, nt_force;
/* A fixed interval of track columns per integer track pixel. Preserve its
 * peak, but let all the audible columns contribute light, weighted by
 * height. In particular a tiny treble tick cannot turn a whole kick cyan.
 * The cached strip needs only the newly exposed end, even on reverse. */
static nt_color nt_vivid_of(nt_wave w, nt_color c)
{
    float r = c.r, g = c.g, b = c.b;
    if (w.kind == NT_RGB) nt_vivid(&r, &g, &b);
    return (nt_color){ (uint8_t)(r + .5f), (uint8_t)(g + .5f), (uint8_t)(b + .5f), c.h };
}
static nt_color color_pixel(nt_wave w, int x, float k)
{
    const double a = k <= 1 ? floorf((float)x * k) : floor(x * (double)k);
    if (!(a >= 0 && a < w.n)) return (nt_color){ 0 };
    const double end = floor((x + 1.) * k);
    int i = (int)a, b = end < w.n ? (int)end : w.n;
    nt_color peak = nt_point(w, i);
    if (k <= 1 || b <= i + 1) return nt_vivid_of(w, peak);
    uint64_t r = 0, g = 0, blue = 0, weight = 0;
    float full = 0; /* how full of colour the columns themselves are, by height */
    for (; i < b; i++) {
        const nt_color p = nt_point(w, i);
        if (p.h > peak.h) peak = p;
        weight += p.h;
        const int most = p.r > p.g ? p.r > p.b ? p.r : p.b : p.g > p.b ? p.g : p.b, least = p.r < p.g ? p.r < p.b ? p.r : p.b : p.g < p.b ? p.g : p.b;
        if (most) full += (float)(most - least) / (float)most * p.h;
        r += (unsigned)p.r*p.r*p.h, g += (unsigned)p.g*p.g*p.h, blue += (unsigned)p.b*p.b*p.h;
    }
    if (!weight) return nt_vivid_of(w, peak);
    const float s = 1.f / (float)weight;
    float R = sqrtf((float)r*s), G = sqrtf((float)g*s), B = sqrtf((float)blue*s);
    const float t = w.kind == NT_RGB ? nt_strength(k) : 0;
    if (t > 0) {
        /* Toward the first tallest sample; then as full of colour as the columns were before the mix paled them, never fuller, and with the hue
         * of the mix: an orange kick stays orange from the near zoom to the farthest (fuller than its columns it turned red and pink). */
        const float p = nt_tones[nt_tone & 3].pull * t;
        R += p*(peak.r-R), G += p*(peak.g-G), B += p*(peak.b-B);
        const float high = fmaxf(R,fmaxf(G,B)), low = fminf(R,fminf(G,B)), power = R*R + G*G + B*B, had = high > 0 ? (high-low)/high : 0;
        full *= s;
        if (had > .02f && full > had) {
            const float wide = fminf(1, had + t*(full-had)) / had;
            R = high - wide*(high-R), G = high - wide*(high-G), B = high - wide*(high-B);
            const float gain = fminf(224.f/high, sqrtf(power/(R*R + G*G + B*B)));
            R *= gain, G *= gain, B *= gain;
        }
    }
    if (w.kind == NT_RGB) nt_vivid(&R, &G, &B);
    return (nt_color){ (uint8_t)(R+.5f), (uint8_t)(G+.5f), (uint8_t)(B+.5f), peak.h };
}
void nt_color_far(nt_wave w, int x, float k, int m, nt_color *out)
{
    for (int i = 0; i < m; i++) out[i] = color_pixel(w, x + i, k);
}
#define SHORT_LOOP_S 0.2
#define STAND_NS 30000000LL    /* what the reports run ahead of the picture, a little more */
#define HAND_AGE_NS 20000000LL
/* A track whose grid's tempo changes. Its place in the grid and the deck's word on the tempo do not change in the same report, so another speed is believed only
 * when seen in four pictures. And whether the deck tells the tempo here, or one for the whole track, is read from how far it goes. */
static double wander(ns_lane *l, double here)
{
    const ns_deck *d = &l->d;
    const double all = l->t->bpm > 20 && d->bpm > 1 ? d->bpm / l->t->bpm : here, dt = (double)(d->pos_ns - l->w.t) * 1e-9, dp = d->pos_s - l->w.p;
    if (!l->w.t || dt > .2 || dt < 0 || fabs(dp - dt * here) > .05 || d->playing != 1) l->w.ea = l->w.eb = 0;
    else l->w.ea += dp - here * dt, l->w.eb += dp - all * dt;
    l->w.t = d->pos_ns, l->w.p = d->pos_s;
    const double a = fabs(l->w.ea), b = fabs(l->w.eb);
    if (a > b + .008) l->w.whole = 1; else if (b > a + .008) l->w.whole = 0;
    if (a > .05 && b > .05) l->w.ea = l->w.eb = 0;
    const double r = l->w.whole ? all : here;
    if (!(l->w.rate > 0) || fabs(r / l->w.rate - 1) < 3e-4) l->w.n = 0, l->w.rate = l->w.rate > 0 ? l->w.rate : r;
    else if (++l->w.n >= 4) l->w.rate = r, l->w.n = 0;
    return l->w.rate;
}
/* A track without any grid: the deck's speed is known only from its reports. It is taken from two seconds of even movement, then better from eight and from thirty, and
 * looked at again from then on */
static void learn(ns_lane *l)
{
    static const double LONG[3] = { 2, 8, 30 }, OFF[3] = { 1.5e-3, 5e-4, 2e-4 };
    const ns_deck *d = &l->d;
    const double dt = (double)(d->pos_ns - l->w.t) * 1e-9, step = d->pos_s - l->w.ea, b = l->v.base > 0 ? l->v.base : 1, r = dt > 0 ? (d->pos_s - l->w.p) / dt : 0;
    const int n = l->w.n, anew = !l->w.t || dt < 0 || d->playing != 1 || l->hand || step < -.02 || step > .2 || d->bpm != l->w.eb;
    l->w.ea = d->pos_s, l->w.eb = d->bpm;
    if (!anew && dt < LONG[n]) return;
    if (!anew && r > .02 && r < 3 && fabs(r / b - 1) > OFF[n]) l->v.base = r;
    if (!anew) l->w.n = n < 2 ? n + 1 : 1;
    else l->w.n = 0;
    if (anew || !l->w.n || n == 2) l->w.t = d->pos_ns, l->w.p = d->pos_s;
}
int (*view_heard)(int deck, double *at, double *mark);
/* the old way takes over from the direct one: at the place that was drawn last, with nothing of what it knew long ago */
static void core_again(ns_lane *l, double rate1)
{
    const ns_deck *d = &l->d;
    memset(&l->v, 0, sizeof l->v), memset(&l->w, 0, sizeof l->w);
    l->v.base = l->t && !(l->own > 20) && l->tempo / rate1 > .04 && l->tempo / rate1 < 4 ? l->tempo / rate1 : 1; /* a track without a grid: its tempo stays known */
    if (l->t && l->t->ntempo > 1) l->w.rate = l->tempo, l->v.base = 1;
    l->look = l->turn = l->odd = 0, l->tiny = 0, l->rep = d->pos_s, l->rep_ns = d->pos_ns, l->aged = l->coarse = 0, l->was = d->pos_s;
    /* the deck is round the loop already and the picture is not */
    const double len = (d->lp_out_ms - d->lp_in_ms) * 1e-3;
    l->wrap = d->lp_ok && d->lp_active && len > 0 && l->at > d->pos_s + len * .5, l->wrapped = len;
}
/* The place straight from the deck program's memory (deckplace.h, placeat.h). It is known on both sides of the picture's moment, so nothing is worked out from the reports' wavering: here is
 * only decided whether the picture goes by its even steps (the deck goes by its tempo) or with the hand. The speed the deck tells is asked for that alone; where a hand has the track, and
 * how fast it goes, say the places */
#define DIRECT_ON .004  /* the speed told is the tempo's: by so much at the most (SYNC's own wavers by .0015) */
#define DIRECT_OFF .008
static double direct_place(ns_lane *l, const ns_shared *s, double rate1, double period, int frames, int64_t now, int *moves)
{
    const ns_deck *d = &l->d;
    const double lag = (s->lag_ms < 0 ? 0 : s->lag_ms > 200 ? 200 : s->lag_ms) * 1e6, len = d->lp_ok && d->lp_active ? (d->lp_out_ms - d->lp_in_ms) * 1e-3 : 0;
    int64_t t = now - (int64_t)lag;
    if (t < l->moved && l->moved - t < 200000000) t = l->moved; /* moved while it stood, and shown there at once: it does not go back to where it was before, if it starts right after */
    const pa_at a = pa_place(&l->pl, t, d->lp_in_ms * 1e-3, len > 0 ? len : 0);
    /* the tempo: the grid's and the deck's BPM where they tell it, as before. Else (no grid, one whose tempo changes) the fader's own word, a new one when it is further off than SYNC's
     * wavering or stays for a third of a second */
    const double f = a.tempo > .02f && a.tempo < 3 ? a.tempo : 1;
    if (l->t && l->own > 20 && l->t->ntempo <= 1 && fabs(f / rate1 - 1) < .005) l->tempo = rate1;
    else {
        if (!(fabs(f / l->cand - 1) < 3e-5)) l->cand = f, l->cand_ns = now;
        if (!(fabs(f / l->tempo - 1) < .004) || now - l->cand_ns > 330000000) l->tempo = f;
    }
    const double off = fabs(a.told / l->tempo - 1), real = fabs(a.v / l->tempo - 1);
    const int moving = !a.still && (fabsf(a.told) > 1e-4f || fabs(a.v) > 1e-3);
    const int hand = moving && (l->hand ? off > DIRECT_ON || real > .03 : off > DIRECT_OFF || real > .1);
    double pos = a.still ? l->pl.pos_s : a.pos; /* it stood then and stands now: somewhere else at once (a needle search on a standing deck) */
    l->moved = a.still ? l->pl.pos_ns : l->moved > t ? l->moved : 0;
    if (hand) l->why = FW_HAND;
    else if (!moving) l->why = FW_STANDS;
    if (hand || !moving || l->hand || l->held) l->lk.ok = 0; /* a hand's, or in step from its first frame */
    if (l->direct && moving && fabs(pos - l->at - a.v * period * frames) > .01) l->lk.ok = 0, l->why = l->why ? l->why : FW_SNAP; /* it leapt, or went round a loop: there at once */
    l->hand = hand, l->held = !moving, l->still = pos;
    *moves = moving;
    return pos;
}
/* A switch to a long-empty deck must not restart the between-load delay. */
static void empty_since(ns_lane *l, int64_t now)
{
    if (l->d.loaded == 1) l->off = 0;
    else if (!l->off) l->off = now;
}
static void lane_of(ns_lane *l, int deck, int master, const ns_shared *s, double period, int frames, int64_t now, sc_lane *o)
{
    const ns_deck *d = &l->d;
    const ns_track *t = l->t;
    memset(o, 0, offsetof(sc_lane, voc));
    l->beat = -1;
    o->deck = deck, o->loaded = d->loaded == 1, o->on_air = d->on_air, o->count = -1;
    o->bare = l->off && now - l->off > 1500000000LL; /* between two tracks a deck is empty for a second: not worth a word */
    o->ring.state = RS_EMPTY;
    if (d->bj_ok) size_text(o->jump, sizeof o->jump, d->bj_num, d->bj_den);
    l->why = FW_NONE;
    const double own = t ? tempo_at(t, d->pos_s * 1000) : 0;
    double rate0 = own > 20 && d->bpm > 1 ? d->bpm / own : 1.0;
    l->own = own;
    const int direct = l->pl.way == 1 && l->pl.n > 0;
    if (!direct && t && t->ntempo > 1) rate0 = wander(l, rate0);
    const double rate1 = rate0 < 0.02 || rate0 > 3 ? 1.0 : rate0;
    if (!direct && t && !(own > 20)) learn(l);
    double rate = rate1 * (l->v.base > 0 ? l->v.base : 1);
    if (!(d->pos_s >= (direct ? -NS_LEAD_S : 0) && d->pos_s < 36000)) { l->lk.ok = l->c.ok = l->held = 0; return; }
    double pos;
    int moving;
    if (direct) {
        pos = direct_place(l, s, rate1, period, frames, now, &moving), rate = l->tempo;
        l->c.est = pos, l->c.last = now, l->c.ok = 1; /* the old way goes on from here, should it be needed */
    } else {
    if (l->direct) core_again(l, rate1), rate = rate1 * l->v.base;
    /* When the mod last looked at the deck, at the least: it looks every 2 ms and more, and each look moves seq. While it is kept off the processor (a load) the same
     * report stands there, and that is no standing deck: the picture stopped and leapt back by 15 pixels (tests/flysim.c). */
    const int64_t present = now - VIEW_AHEAD_NS;
    const uint32_t looks = (d->seq - l->seq) / 2;
    if (!d->seq || !l->look || looks > 1000) l->look = present;
    else if (looks) { const int64_t at = l->turn + (looks - 1) * 2000000LL; l->look = at < present ? at : present; }
    if (l->look < d->pos_ns) l->look = d->pos_ns;
    l->seq = d->seq, l->turn = present;
    const int64_t seen = present - l->look < 300000000 ? l->look : present;
    /* the report runs ahead of the sound by the deck's buffers; standing, it is exact */
    /* the same report so long is a deck that stands: the sound has come to it. Unless it was seen to go on from there as if nothing had been: then its reports come in
     * bigger pieces than the 3 ms they came in when this was measured, and it is given the time it had before */
    if (d->pos_ns != l->rep_ns) {
        const double on = d->pos_s - l->rep, due = rate * (double)(d->pos_ns - l->rep_ns) * 1e-9;
        if (l->aged && d->playing == 1 && due < .2 && on > due * .6 && on < due * 1.6) l->coarse = 1;
        l->rep = d->pos_s, l->rep_ns = d->pos_ns;
    }
    const int64_t same = !d->seq || l->coarse || rate < .2 ? CF_AHEAD_NS : (int64_t)(STAND_NS / (rate < 1 ? rate : 1));
    l->aged = d->playing == 1 && seen - d->pos_ns > STAND_NS;
    moving = d->playing == 1 && seen - d->pos_ns <= (same < CF_AHEAD_NS ? same : CF_AHEAD_NS);
    const double lag = moving ? (s->lag_ms < 0 ? 0 : s->lag_ms > 200 ? 200 : s->lag_ms) * 1e-3 * rate : 0, lin = d->lp_in_ms * 1e-3, len = d->lp_out_ms * 1e-3 - lin;
    double at = d->pos_s - lag;
    /* the deck went back to the loop's start, but the sound (lag behind) is still at its end: so is the picture */
    if (!moving || !d->lp_ok || !d->lp_active || !(len > 0)) l->wrap = 0;
    else if (d->pos_s < l->was - len * .5) l->wrap = 1, l->wrapped = len;
    l->was = d->pos_s;
    if (l->wrap) {
        if (at + rate * (double)(now - d->pos_ns) * 1e-9 < lin) at += l->wrapped; /* the length it went round with: it may have been doubled since */
        else l->wrap = 0;
    }
    const double soon = at + rate * (double)(now - d->pos_ns) * 1e-9;
    const int tiny = moving && d->lp_ok && d->lp_active && len > 0 && len < SHORT_LOOP_S && d->pos_s > lin - .005 && d->pos_s < lin + len + .005;
    if (tiny) l->v.t = 0, l->v.hand = 0; /* it goes round every few reports: no speed can be read from them */
    const int hand = !tiny && sf_step(&l->v, moving, d->pos_s, d->pos_ns, rate1);
    if (hand != l->hand) l->c.ok = l->lk.ok = 0, l->hand = hand, l->why = FW_HAND;
    /* just stopped: the sound still has the deck's buffers to play. The picture goes on to where it stopped by its even steps, it does not leap there */
    const double next = l->c.est + rate * (double)(now - l->c.last) * 1e-9;
    const int glide = !moving && l->c.ok && l->lk.ok && d->pos_s < l->c.est + .12 * rate && next < d->pos_s && next > l->c.est;
    if (glide) moving = 1, pos = l->c.est = next, l->c.last = now;
    else if (!moving) l->why = FW_STANDS, pos = l->still = d->pos_s, l->held = 1, l->c.ok = l->lk.ok = 0;
    else if (tiny) {
        /* shorter than the filters' own patience: they would run out of it. Where the sound is, inside the loop, and in even steps: the reports' wavering is taken
         * out round the loop, not along the track */
        pos = fmod(soon - lin, len), pos += pos < 0 ? lin + len : lin;
        if (l->tiny == len && l->c.ok) {
            const double go = l->c.est + rate * (double)(now - l->c.last) * 1e-9 - lin;
            double e = fmod(pos - lin - go, len);
            e -= e > len / 2 ? len : e < -len / 2 ? -len : 0;
            pos = fmod(go + (fabs(e) > .02 ? e : e * CF_GAIN), len), pos += pos < 0 ? lin + len : lin;
        }
        l->c.est = pos, l->c.last = now, l->c.ok = 1, l->held = 0, l->lk.ok = 0, l->why = FW_TINY;
    } else if (hand) {
        /* where the hand has it: no guess about where it goes next; only the report's age is made up for, at the speed it has now, or a steady hand's wave trembled by it */
        const int64_t age = present - d->pos_ns;
        pos = l->c.est = d->pos_s + sf_mid(l->v.v) * (double)(age < 0 ? 0 : age > HAND_AGE_NS ? HAND_AGE_NS : age) * 1e-9, l->held = 0, l->c.ok = l->lk.ok = 0, l->why = FW_HAND;
    }
    else if (l->held && soon < l->still && soon > l->still - .12) pos = l->still, l->c.ok = l->lk.ok = 0, l->why = FW_STARTS; /* just started: the sound is not out yet */
    else {
        if (l->held) l->c.ok = l->lk.ok = l->held = 0, l->why = FW_STARTS; /* in step from its first frame */
        if (l->tiny) l->c.ok = 0;
        const double was = l->c.est + rate * (double)(now - l->c.last) * 1e-9;
        /* round the loop by exactly its length: the report that tells of it wavers by two pixels */
        const int round = l->c.ok && d->lp_ok && d->lp_active && len > 0 && fabs(was - len - soon) < .015;
        if (round) l->c.est -= len, l->lk.ok = 0;
        /* one report from somewhere else is a slip, two are a leap. (The picture leaps some 30 ms before the sound does, so a hot cue is not late for it.) */
        const int leaps = l->c.ok && !round && fabs(soon - was) > CF_SNAP_S;
        if (leaps && !l->odd) l->odd = d->pos_ns, pos = l->c.est = was, l->c.last = now;
        else pos = cf_step(&l->c, 1, at, d->pos_ns, rate, now, now - d->pos_ns), l->odd = 0;
        if (l->c.ok && fabs(pos - was) > .05 && !round) l->why = FW_SNAP;
    }
    l->tiny = tiny ? len : 0;
    }
    /* from one way to the other: they agree to a fraction of a pixel while the deck plays by itself, and its even steps take that out unseen. With a hand on it they do not (the old way is late
     * and guesses): the picture goes over in a quarter of a second, not at once */
    if (direct != l->direct && l->at > 0 && l->hand && moving) { const double g = l->at - pos; l->glue = fabs(g) < .3 ? g : 0; }
    if (l->glue != 0) { l->glue = moving && l->hand && fabs(l->glue) > 5e-4 ? l->glue * pow(.85, frames) : 0, pos += l->glue; }
    if (!direct) l->moved = 0;
    l->direct = direct, l->at = pos;
    if (!o->loaded || !t || !t->n) {
        l->lk.ok = 0;
        if (t || !o->loaded) l->none = 0;
        else if (!l->none) l->none = now;
        o->wait = t ? 2 : l->none && now - l->none > 400000000LL; /* a load is mostly over before a word could be read */
        return;
    }
    l->none = 0;
    const int zi = s->zoom >= 0 && s->zoom < NS_ZOOMS ? s->zoom : 2, num = NS_ZOOM_NUM[zi], den = NS_ZOOM_DEN[zi]; /* whole pixels, in each of the panel's frames or every so many */
    double k = COLS_S * rate * period * den / num;
    /* a hair of change would pick other columns for every pixel: the scale moves only with the tempo */
    if (l->k > 0 && fabs(k / l->k - 1) < 3e-4) k = l->k;
    else { if (l->lk.ok || !(l->k > 0)) l->why = l->k > 0 ? FW_SCALE : FW_NEW; l->lk.ok = 0; }
    l->k = k;
    o->on = 1, o->playing = moving, o->n = t->n, o->k = (float)k;
    const double p = (pos * COLS_S - 1.5) / k;
    const int jumps = l->lk.jumps, nudges = l->lk.nudges;
    o->x0 = lf_step(&l->lk, moving, p, num, den, num / (den * period), frames);
    if (l->lk.jumps != jumps) l->why = FW_FAR;
    else if (l->lk.nudges != nudges && !l->why) l->why = l->lk.quick ? FW_QUICK : FW_STEP;
    o->fine = den > 1, o->sub = (float)l->lk.part / (float)den;
    /* the wave at the place that is listened to. Only what is drawn: the lane's own place goes on underneath, so that the next picture without it is what it would have been */
    double heard_at = 0, mark = 0;
    const int hv = view_heard ? view_heard(deck, &heard_at, &mark) : 0;
    if (hv & 1) o->heard = 1, o->x0 = (int)floor((heard_at * COLS_S - 1.5) / k + .5), o->sub = 0;
    const double pxms = COLS_S / 1000 / k, left = sc_left(s->panel), right = LX + LW;
#define XMS(m) (HEAD + floor((m) * pxms) - o->x0 - o->sub)
    const double ms0 = (o->x0 - HEAD + left) / pxms, ms1 = (o->x0 - HEAD + right) / pxms, posms = pos * 1000;
    const track_data *td = &t->td;
    if (t->grid && t->bpm > 20) { /* as the stock screen: they count from the playhead, so they stand still */
        const double bpx = 60000 / t->bpm * pxms;
        o->num = 4;
        while (o->num < 128 && o->num * bpx < 180) o->num *= 2;
        o->numpx = (float)(o->num * bpx);
    }
    const double mv = td->moved, gms = posms - mv; /* the deck moved the grid by mv: a beat of td->ms stands so much later, and the playhead is at gms in it */
    if (t->grid) {
        int a = 0, b = td->nbeats;
        while (a < b) { int m = (a + b) / 2; if (track_ms(td)[m] + mv < ms0) a = m + 1; else b = m; }
        const int bars = td->nbeats > 9 && (track_ms(td)[9] - track_ms(td)[1]) / 8.0 * pxms < 14; /* far away the beats would be a grey wall: the bars alone */
        for (; a < td->nbeats && track_ms(td)[a] + mv <= ms1 && o->nbeat < SC_BEATS; a++) if (!bars || track_bars(td)[a] == 1) o->beat[o->nbeat++] = (sc_beat){ (float)XMS(track_ms(td)[a] + mv), track_bars(td)[a] == 1 };
    }
    /* a vocal's stretch: columns of one level */
    if (t->nvoc) {
        int a0 = (int)floor(ms0 / t->voc_ms), e = (int)ceil(ms1 / t->voc_ms);
        if (a0 < 0) a0 = 0;
        if (e > t->nvoc) e = t->nvoc;
        if (t->voc_r) {
            int lo = 0, hi = t->nvoc_r;
            while (lo < hi) { int mid = (lo + hi) / 2; if (t->voc_r[mid].i1 <= a0) lo = mid + 1; else hi = mid; }
            for (int r = lo; r < t->nvoc_r && t->voc_r[r].i0 < e && o->nvoc < SC_VOCALS; r++) {
                const int i = t->voc_r[r].i0 < a0 ? a0 : t->voc_r[r].i0;
                const int j = t->voc_r[r].i1 > e ? e : t->voc_r[r].i1;
                float x0 = (float)fmax(XMS(i * t->voc_ms), left), x1 = (float)fmin(XMS(j * t->voc_ms), right);
                if (x1 > x0) o->voc[o->nvoc++] = (sc_voc){ x0, x1, t->voc_r[r].lv };
            }
        } else {
            for (int i = a0; i < e && o->nvoc < SC_VOCALS;) {
                int j = i;
                while (j < e && t->voc[j] == t->voc[i]) j++;
                if (t->voc[i] > 0) {
                    float x0 = (float)fmax(XMS(i * t->voc_ms), left), x1 = (float)fmin(XMS(j * t->voc_ms), right);
                    if (x1 > x0) o->voc[o->nvoc++] = (sc_voc){ x0, x1, t->voc[i] };
                }
                i = j;
            }
        }
    }
    const int run = d->lp_ok && d->lp_active && d->lp_out_ms > d->lp_in_ms;
    if (run) {
        o->zone = 1, o->slip = d->lp_slip;
        o->zx0 = (float)fmax(XMS(d->lp_in_ms), left), o->zx1 = (float)fmin(XMS(d->lp_out_ms), right);
        if (o->zx1 <= o->zx0) o->zone = 0;
        size_text(o->loop, sizeof o->loop, d->lp_num, d->lp_den);
        if (!o->loop[0]) memcpy(o->loop, "Loop", 5);
    }
    /* Once the companion owns CurrentCues, even an empty bank
     * supersedes the file. Memory loops are independent of the pads. */
    ns_bank bank;
    static ns_bank_hold banks[4];
    const int live = ns_bank_paint(s, deck, now/1000000, 0, &bank, banks+deck) != 0;
    double starts[8], ends[8];
    for (int i = 0; i < td->ncue + (live ? 8 : 0) && o->nstore < 8; i++) {
        double start, end;
        if (i < td->ncue) {
            const cue_entry *c = &td->cue[i];
            if (c->type != 2 || (live && c->list)) continue;
            start = c->start_ms, end = c->end_ms;
        } else {
            const int j = i - td->ncue;
            if (!bank.pad[j].on || !bank.pad[j].loop || !bank.end_ms[j]) continue;
            start = bank.pad[j].ms, end = bank.end_ms[j];
        }
        if (end <= start || (run && fabs(start - d->lp_in_ms) < 5)) continue;
        const double x0 = fmax(XMS(start), left), x1 = fmin(XMS(end), right);
        if (!(x1 > x0)) continue;
        int dup = 0;
        for (int j = 0; j < o->nstore; j++)
            if (starts[j] == start && ends[j] == end) dup = 1;
        if (!dup) {
            starts[o->nstore] = start, ends[o->nstore] = end;
            o->store[o->nstore][0] = (float)x0, o->store[o->nstore++][1] = (float)x1;
        }
    }
    const double beat = t->grid ? beat_pos(track_ms(td), td->nbeats, gms) : NAN;
    for (int i = 0; i < t->nmem; i++) {
        const double x = XMS(t->mem_ms[i]);
        if (x > left - 12 && x < right + 12 && o->ncue < 40) o->cue[o->ncue++] = (sc_cue){ (float)x, 0, -1 };
        if (o->count < 0 && t->grid && t->mem_ms[i] >= posms - 12) {
            const double f = beat_pos(track_ms(td), td->nbeats, t->mem_ms[i] - mv) - beat;
            o->count = f < 0.05 ? 0 : (int)ceil(f - 0.02);
        }
    }
    if (hv & 2 && t->grid && mark * 1000 >= posms - 12) { /* the stock countdown goes to the place that was listened to */
        const double f = beat_pos(track_ms(td), td->nbeats, mark * 1000 - mv) - beat;
        o->count = f < 0.05 ? 0 : (int)ceil(f - 0.02), o->heard |= 2;
    } else if (hv & 1) o->count = -1;
    for (int i = 0; i < 8; i++)
        if (live ? bank.pad[i].on : (td->hot >> i & 1)) {
            const double x = XMS(live ? (double)bank.pad[i].ms : td->hot_ms[i]);
            const uint32_t rgb = live ? bank.pad[i].rgb : td->hot_rgb[i];
            if (x > left - 12 && x < right + 12 && o->ncue < 40) o->cue[o->ncue++] = (sc_cue){ (float)x, rgb ? rgb : 0xc8c8c8, i };
        }
#undef XMS
    ring_in in;
    memset(&in, 0, sizeof in);
    in.deck = deck + 1, in.master = master, in.on_air = d->on_air, in.playing = moving, in.p = NAN;
    in.r = t->runs, in.nr = t->nruns, in.end_beat = td->end_beat, in.bar = track_bars(td), in.nbeats = t->grid ? td->nbeats : 0;
    if (!in.nr && t->grid) in.played = (int)fmin(999999, (l->play.beats + 1e-7) / 4);
    if (t->grid) {
        if (beat == beat) l->beat = beat - floor(beat);
        in.p = moving ? beat : beat_snap(beat);
        if (run) {
            in.loop_kind = d->lp_slip ? LOOP_SLIP : LOOP_NORMAL;
            in.loop_start_beat = beat_pos(track_ms(td), td->nbeats, d->lp_in_ms - mv);
            in.loop_len_beats = d->lp_num > 0 ? (double)d->lp_num / (d->lp_den > 0 ? d->lp_den : 1) : beat_pos(track_ms(td), td->nbeats, d->lp_out_ms - mv) - in.loop_start_beat;
            in.loop_num = d->lp_num > 0 ? d->lp_num : -1, in.loop_den = d->lp_den;
        }
    }
    ring_build(&in, &o->ring);
}
/* a lane was put right by a step: the others that play at its tempo take theirs with it */
void view_lane(ns_lane *l, int deck, int side, const ns_shared *s, double period, int frames, int64_t now, sc_lane *o)
{
    int shown[2], master[2];
    ns_lights(s, shown, master);
    if (!ns_uncertain(s, deck)) view_play(l, now);
    empty_since(l, now);
    lane_of(l, deck, master[side], s, period, frames, now, o);
}
static void together(ns_lane l[4], const int *deck, int n, int i)
{
    const ns_lane *a = &l[deck[i]];
    if (!a->lk.own || a->why != FW_STEP) return;
    for (int j = 0; j < n; j++) if (j != i && deck[j] != deck[i] && l[deck[j]].lk.ok && fabs(l[deck[j]].d.bpm - a->d.bpm) < .06) lf_nod(&l[deck[j]].lk, a->lk.own);
}
/* for the flight recorder, after the others took what they need of it */
static void heard_why(ns_lane *l, const sc_lane *o) { if ((o->heard & 1) || l->heard) l->why = FW_HEARD; l->heard = o->heard & 1; }
uint64_t (*view_fx)(const ns_shared *s);
void view_build(ns_lane l[4], const ns_shared *s, double period, int frames, int64_t now, uint64_t *kept, scene *o)
{
    int master[2];
    ns_lights(s, o->shown, master);
    o->panel = s->panel;
    const int four = GE->lanes == 4;
    int side[2];
    if (four) o->master_kept = ns_master(o->master_kept, o->shown, master);
    else for (int i = 0; i < 2; i++) side[i] = (unsigned)o->shown[i] < 4 ? o->shown[i] : i;
    const int *order = four ? ns_lanes(ns_straight(s)) : side;
    /* A deck keeps playing when its side shows the other deck. */
    for (int d = 0; d < 4; d++) {
        if (!ns_uncertain(s, d)) view_play(&l[d], now);
        empty_since(&l[d], now);
    }
    for (int i = 0; i < GE->lanes; i++) {
        const int d = order[i];
        sc_lane *q = &o->l[i];
        /* Preserve the last fractional column and preview position only
         * in the same slot. A side switch still needs its own picture. */
        if (l[d].t && l[d].k > 0 && ns_uncertain(s, d) && q->on && q->deck == d) l[d].why = FW_STANDS;
        else lane_of(&l[d], d, master[four ? d & 1 : i], s, period, frames, now, q);
        together(l, order, GE->lanes, i);
        heard_why(&l[d], q);
        if (!four) continue;
        const int m = o->master_kept - 1;
        const ns_track *mt = m >= 0 ? l[m].t : NULL;
        q->sel = o->shown[d & 1] == d, q->master = m == d;
        if (q->loaded && l[d].t) memcpy(q->key, l[d].t->key, sizeof q->key), q->key[sizeof q->key - 1] = 0;
        q->key_fit = q->key[0] && mt && m != d && ns_keys_fit(q->key, mt->key);
    }
    o->fx_hole = s->fx_open != 0 && !s->whole; /* in the whole picture the stock panel is covered */
    o->fx = fxd_decode_held(kept, view_fx ? view_fx(s) : s->fx);
}

/* Nudge Indicator's own rules (phase.c), on the pictures' own clock: both decks at the same moment */
void view_nudge(ns_nudge *g, const ns_lane *a, const ns_lane *b, int64_t now, scene *o)
{
    const ns_lane *L[2] = { a, b };
    pl_in in;
    pl_out out;
    memset(&in, 0, sizeof in);
    in.t_ms = (uint32_t)(now / 1000000), in.row_on = 1, in.deck_count = 2;
    for (int i = 0; i < 2; i++) in.loaded[i] = L[i]->d.loaded == 1, in.playing[i] = L[i]->d.playing == 1, in.grid_ok[i] = L[i]->beat >= 0, in.bpm[i] = L[i]->d.bpm, in.ph[i] = L[i]->beat >= 0 ? L[i]->beat : 0;
    pl_step(&g->sm, &in, &out);
    o->nudge = out.state == PL_LOCKED ? NG_PHASE : out.state == PL_NUDGE ? NG_APART : out.state == PL_TEMPO ? (out.tempo_match ? NG_MATCH : NG_DIFFER) : NG_NONE;
    if (now - g->shown > 125000000LL || now < g->shown || o->nudge != NG_APART) g->shown = now, g->dx = out.dx, g->ms = out.ms; /* numbers one can read */
    o->dx = g->dx, o->ms = g->ms;
}
#include "labelrun.h"
void view_labels(const ns_shared *p, int64_t now, scene *o)
{
    static ns_pilot_hold pilot[4];
    static ns_bank_hold banks[4];
    const pj_labelshare *ls=p && __atomic_load_n(&p->pilot_external,__ATOMIC_ACQUIRE) ? labels(now) : NULL;
    for (int i=0;i<GE->lanes;i++) {
        sc_lane *l=&o->l[i];
        ns_pilot_view v;
        l->lb_state=0;
        l->target_rgb=0;
        if (!p || (unsigned)l->deck>=4 || !ns_pilot_paint(p,l->deck,now,&v,pilot+l->deck)) continue;
        if (ls) {
            const __typeof__(ls->d[0]) *a=&ls->d[l->deck];
            if (!a->has || a->state<1 || a->state>4 || (unsigned)a->icon>5) continue;
            v=(ns_pilot_view){.state=a->state,.icon=a->icon,.count=a->count,.chip=a->chip};
            memcpy(v.words,a->words,sizeof v.words);
            memcpy(v.suffix,a->suffix,sizeof v.suffix);
        }
        if (v.pad) {
            ns_bank bank;
            const int live=ns_bank_paint(p,l->deck,now/1000000,0,&bank,banks+l->deck);
            if (live==1 && !ns_bank_matches(&bank,&v)) continue;
        }
        l->lb_state=v.state;
        l->lb_icon=v.icon;
        l->lb_count=v.count;
        l->lb_chip=v.chip;
        memcpy(l->lb_words,v.words,sizeof v.words);
        memcpy(l->lb_suffix,v.suffix,sizeof v.suffix);
        l->lb_words[sizeof l->lb_words-1]=l->lb_suffix[sizeof l->lb_suffix-1]=0;
        if (v.target_ms && ns_pilot_lit(&v,now) && !(l->heard&1)) {
            l->target_rgb=v.target_rgb;
            l->target_part=v.part;
        }
    }
}
