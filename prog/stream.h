/* SPDX-License-Identifier: GPL-3.0-only
 * One reader, four independent cursors. The growing texture's *prefix*
 * is immutable. Lane snapshots pin it and own their grid/tempo values.
 * No drawing thread performs a foreign read or follows a provider. */
#ifndef NS_STREAM_H
#define NS_STREAM_H
#include "stream_map.h"
#include "utf8.h"
#include "title_text.h"
#include <stdio.h>
#include <stdlib.h>

static inline const char *sw_source(unsigned m)
{
    static const char *const names[] = { "unknown", "disc", "USB", "SD", "Cloud", "default",
        "Beatport", "TIDAL", "Apple", "internal", "unknown", "Spotify" };
    return m < sizeof names / sizeof *names ? names[m] : "other";
}
static inline void sw_key(uint32_t key, char out[12])
{
    static const int wheel[12] = { 8,3,10,5,12,7,2,9,4,11,6,1 };
    unsigned pitch = key & 255, major = (key >> 8) & 255;
    *out = 0;
    if (pitch < 12 && major <= 1 && (key >> 24) == 1)
        snprintf(out, 12, "%d%c", wheel[pitch], 'A' + major);
}
/* 1855390: 3-Band stores up to three descending heights. The nibbles
 * name the combination sounding at each layer (including ties). +5
 * is padding. RGB and Blue store colour in the low bits, unlike EXT. */
static inline int sw_decode(int kind, const uint8_t *p, uint8_t *out, int n)
{
    int filled = 0;
    for (int i = 0; i < n; i++, p += sw_types[kind].stride) {
        if (kind == SW_BANDS) {
            static const unsigned masks[] = { 0,4,2,1,6,5,3,0,7 };
            unsigned tags = p[0] | p[1] << 8, layers = tags >> 12, have = 0;
            if (layers > 3 || (!layers && (tags || p[2] || p[3] || p[4]))) return -1;
            out[0] = out[1] = out[2] = 0;
            for (unsigned j = 0; j < layers; j++, tags >>= 4) {
                unsigned tag = tags & 15, mask = tag <= 8 ? masks[tag] : 0;
                if (!mask || (mask & have) != have || mask == have || (j && p[2+j] > p[1+j])) return -1;
                for (int k = 0; k < 3; k++) if ((mask ^ have) >> k & 1) out[k] = p[2+j];
                have = mask;
            }
            if (p[2]) filled = i+1;
            out += 3;
        } else if (kind == SW_RGB) {
            unsigned w = p[0] | p[1] << 8;
            unsigned v = (w & 7) << 13 | (w >> 3 & 7) << 10 | (w >> 6 & 7) << 7 | (w >> 9 & 31) << 2;
            *out++ = v >> 8, *out++ = v;
            if (v & 124) filled = i+1;
        } else {
            *out++ = (p[0] >> 3) | (p[0] << 5);
            if (p[0] >> 3) filled = i+1;
        }
    }
    return filled;
}
static inline int sw_detail(const sw_snapshot *s, int mode)
{
    static const int choices[][3] = { { SW_BANDS, SW_RGB, SW_BLUE }, { SW_RGB, SW_BLUE, SW_BANDS },
                                       { SW_BLUE, SW_BANDS, SW_RGB } };
    for (int j = 0; j < 3; j++) {
        int i = choices[mode == NT_RGB || mode == NT_BLUE ? mode : NT_BANDS][j];
        if (s->p[i].count) return i;
    }
    return 0;
}
static inline int sw_overview(const sw_snapshot *s, int mode)
{
    if (mode == NT_RGB && s->p[SW_OVRGB].count) return SW_OVRGB;
    if (mode == NT_BLUE && s->p[SW_OV400].count) return SW_OV400;
    return s->p[SW_OV3].count ? SW_OV3 : s->p[SW_OVRGB].count ? SW_OVRGB : s->p[SW_OV400].count ? SW_OV400 : 0;
}
static inline void sw_preview(ns_track *t, int kind, const uint8_t *p, int n)
{
    memset(t->ov, 0, sizeof t->ov);
    memset(t->color, 0, sizeof t->color);
    t->nov = t->ncolor = 0;
    if (kind == SW_OV3) {
        t->nov = 1200;
        memcpy(t->ov, p, 3*n);
    } else if (kind == SW_OVRGB) {
        t->ncolor = NT_PWV4;
        for (int i = 0; i < n; i++) t->color[i] = nt_overview(p + 12*i + 6);
    } else if (kind == SW_OV400) {
        t->nov = 400;
        for (int i = 0; i < n; i++) t->ov[i*3] = (uint8_t)((p[i] >> 3)*4);
    }
}
typedef struct { int64_t sample; double bpm; } sw_beat;
static inline int sw_grid(ns_track *t, const sw_provider *p, const sw_beat *b, const int32_t *bar, int n)
{
    /* The grid's offset is already live. Do not apply the file correction
     * from GRID ADJUST a second time. No downbeat without a bar index. */
    if (p->offset > 1LL<<40 || p->offset < -(1LL<<40)) return 0;
    if (n < 2 || n > TRACK_BEAT_LIMIT || !p->rate) return 0;
    int first = 0, nb = 0, tempos = 0;
    uint32_t *ms;
    uint8_t *down;
    if (!track_space(&t->td, n, &ms, &down)) return 0;
    for (int i = 0; i < n; i++) {
        if (b[i].sample > 1LL<<40 || b[i].sample < -(1LL<<40) ||
            !(b[i].bpm >= 20 && b[i].bpm <= 999)) goto bad;
        int64_t v = b[i].sample + p->offset;
        if (v < 0 && !nb) { first++; continue; }
        if (v < 0 || v > (int64_t)p->rate*36000) goto bad;
        uint32_t at = (uint32_t)((1000*v + p->rate/2)/p->rate);
        if (nb && at <= ms[nb-1]) goto bad;
        ms[nb++] = at;
        if (i == first || (float)b[i-1].bpm != (float)b[i].bpm) tempos++;
    }
    if (nb < 2) goto bad;
    if (tempos > 1) {
        t->tempo = malloc(tempos*sizeof *t->tempo);
        if (!t->tempo) goto bad;
        for (int i = first; i < n; i++)
            if (i == first || (float)b[i-1].bpm != (float)b[i].bpm)
                t->tempo[t->ntempo++] = (ns_tempo){ms[i-first], (float)b[i].bpm};
    }
    t->bpm = (float)b[first].bpm;
    t->td.nbeats = nb, t->grid = 1;
    memset(down, 0, nb);
    int bars = p->nbar < n ? p->nbar : n;
    for (int j = 0; j < bars; j++)
        if (bar[j] < 0 || bar[j] >= p->count || (j && bar[j] <= bar[j-1])) return 1;
    for (int j = 0; j < bars; j++) {
        int start = bar[j] - first;
        for (int k = 0; k < 4 && start+k < nb && (j+1 == bars || bar[j]+k < bar[j+1]); k++)
            if (start+k >= 0) down[start+k] = (uint8_t)(k+1);
    }
    return 1;
bad:
    nt_grid_release(t);
    return 0;
}
typedef struct {
    sw_root root;
    sw_snapshot last, prior; /* prior is only a veto, never a source */
    sw_provider detail, grid, overview;
    ns_track *track;
    int kind, ov, cursor, progress, verify, verify_end, busy, changed, dirty, error, done, logged;
    unsigned torn, settings;
    int64_t start, first, last_col, quiet, due, card_due;
    int card_pending, file_overlay;
    int grid_page; /* next raw beat, zero when complete */
    char title[128], artist[128];
    /* A 3-band pass in a different display mode uses otherwise idle
     * transactions only. The observer never requests this buffer. */
    uint8_t *aux;
    int aux_n;
    unsigned revision; /* model inputs only, independent of display mode */
} sw_stream;
static inline void sw_release(ns_track *t)
{
    if (t && !--t->refs) nt_free(t), free(t);
}
static inline uint8_t *sw_buffer(ns_track *t)
{
    return t->rgb ? t->rgb : t->pwv5 ? t->pwv5 : t->pwv3;
}
static inline int sw_width(int kind) { return kind == SW_BANDS ? 3 : kind == SW_RGB ? 2 : 1; }
static inline ns_track *sw_new(int kind)
{
    ns_track *t = calloc(1, sizeof *t);
    if (!t) return NULL;
    /* Reserve the bounded maximum once. Only pages reached by a piece are
     * touched, no realloc while a picture holds a published prefix. */
    uint8_t *data = calloc(GT_MAX_COLS, sw_width(kind));
    if (!data) { free(t); return NULL; }
    if (kind == SW_BANDS) t->rgb = data;
    else if (kind == SW_RGB) t->pwv5 = data;
    else t->pwv3 = data;
    t->refs = 1;
    return t;
}
static inline ns_track *sw_timed_lane(ns_track *owner, const ns_track *timing)
{
    const size_t bytes = timing->td.extra ? 0 : timing->ntempo*sizeof(ns_tempo);
    ns_track *lane = malloc(sizeof *lane + bytes);
    if (!lane) return NULL;
    *lane = *owner, lane->owner = owner, owner->refs++;
    lane->grid_build = NULL;
    lane->td.extra = timing->td.extra;
    lane->ntempo = timing->ntempo;
    lane->tempo = timing->tempo;
    if (lane->td.extra) lane->td.extra->refs++;
    else if (bytes) {
        lane->tempo = (ns_tempo *)(lane + 1);
        memcpy(lane->tempo, timing->tempo, timing->ntempo*sizeof(ns_tempo));
    }
    if (timing != owner) {
        /* A verified file with columns but no PSSI keeps its own wave,
         * cues and metadata. Never put inferred runs on a USB donor. */
        lane->phrase_picture = timing->phrase_picture;
        lane->grid = timing->grid, lane->bpm = timing->bpm;
        lane->td.nbeats = timing->td.nbeats, lane->td.moved = 0;
        memcpy(lane->td.ms,timing->td.ms,sizeof lane->td.ms);
        memcpy(lane->td.bar,timing->td.bar,sizeof lane->td.bar);
        lane->nruns = timing->nruns, lane->td.end_beat = timing->td.end_beat;
        memcpy(lane->runs,timing->runs,sizeof lane->runs);
    }
    return lane;
}
static inline ns_track *sw_lane(ns_track *owner) { return sw_timed_lane(owner, owner); }
static inline int sw_diff(const sw_provider *a, const sw_provider *b)
{
    return a->uso != b->uso || a->content != b->content || a->version != b->version ||
        a->data != b->data || a->count != b->count || a->rate != b->rate ||
        a->offset != b->offset || a->bars != b->bars || a->nbar != b->nbar;
}
static inline int sw_string(br_vec *v, uint64_t a, char b[128])
{
    if (!sw_addr(a)) return 0;
    unsigned n = 4096 - (a & 4095);
    *v = (br_vec){ a, b, n < 127 ? n : 127 };
    return 1;
}
/* One turn, including ancillary data. A large grid defers the overview
 * to the next turn. Strings are optional and bounded to the page end. */
static inline int sw_update(sw_stream *w, sw_readv read, int deck, ns_tid want, unsigned modes)
{
    sw_tx tx;
    int err = sw_begin(&tx, read, &w->root, deck, want);
    if (err) {
        if (err == SW_WAIT && !want.id) { /* observer sees eject */
            if (w->last.id.id) w->prior = w->last;
            w->last = tx.s;
        }
        return err;
    }
    sw_snapshot *s = &tx.s;
    if (w->last.id.id && !sw_same_load(s, &w->last)) return SW_ID;
    /* A new TrackID can be installed before all the previous providers
     * have been cleared. Reject unchanged slots, including an old grid. */
    if (w->prior.id.id && (w->prior.id.media != s->id.media || w->prior.id.id != s->id.id)) {
        for (int i = 0; i < SW_PROVIDERS; i++)
            if (s->p[i].count && !sw_diff(&w->prior.p[i], &s->p[i]))
                s->p[i].count = 0, s->bad |= 1u << i;
    }
    const int kind = sw_detail(s, nt_mode(modes, deck, 0));
    const int ov = sw_overview(s, nt_mode(modes, deck, 1));
    if (!kind) {
        if (!sw_end(&tx, NULL, 0, deck)) return SW_TORN;
        w->last = *s;
        return s->bad ? SW_FORMAT : SW_WAIT;
    }
    const sw_provider *p = &s->p[kind], *grid = &s->p[SW_GRID], *overview = &s->p[ov];
    const int busy = s->analyzing || (sw_remote(s->media) && s->cache >= 0 && s->cache < .999999);
    const int version = sw_diff(p, &w->detail);
    /* During analysis EP replaces the whole Content with an extended
     * prefix. Check both ends of our prefix across a swap. On completion
     * recheck the interior too, in paced pieces (see verification below). */
    const int reset = !w->track || kind != w->kind || p->count < w->progress ||
        (version && !busy && !w->busy && p->count <= w->progress);
    int from = reset ? 0 : version || busy != w->busy ? w->progress : w->cursor;
    const int probe = from >= p->count && busy && w->progress < p->count;
    if (probe) from = w->progress; /* unchanged allocation: only probe its frontier */
    const sw_provider *bands = &s->p[SW_BANDS];
    const int revised = sw_diff(bands, &w->last.p[SW_BANDS]) || sw_diff(grid, &w->last.p[SW_GRID]) ||
        (busy && !w->busy) || (!w->kind && w->track);
    const int new_grid = reset || sw_diff(grid, &w->grid) || (w->busy && !busy);
    const int start = new_grid ? 0 : w->grid_page;
    int need_grid = grid->count >= 2 && (new_grid || start);
    int need_ov = ov && (reset || ov != w->ov || sw_diff(overview, &w->overview));
    int nb = grid->count - start;
    if (nb > TRACK_MAX_BEATS) nb = TRACK_MAX_BEATS;
    int bars = grid->nbar > start ? grid->nbar - start : 0;
    if (bars > nb) bars = nb;
    sw_beat beats[TRACK_MAX_BEATS];
    int32_t indices[TRACK_MAX_BEATS];
    uint8_t map[1200*12], detail[SW_POINTS*6], decoded[SW_POINTS*3], ends[2][16*6];
    char title[128] = "", artist[128] = "";
    br_vec v[8];
    int n = 0, left = SW_BYTES - 256;
    const int names = reset || s->title != w->last.title || s->artist != w->last.artist;
    if (names) {
        n += sw_string(&v[n], s->title, title);
        n += sw_string(&v[n], s->artist, artist);
    }
    const int stride = sw_types[kind].stride, width = sw_width(kind);
    const int edge = !reset && version ? (w->progress < 16 ? w->progress : 16) : 0;
    if (edge) {
        v[n++] = (br_vec){ p->data, ends[0], edge*stride };
        v[n++] = (br_vec){ p->data + (w->progress-edge)*stride, ends[1], edge*stride };
        left -= edge*stride*2;
    }
    if (need_grid) {
        v[n++] = (br_vec){ grid->data + start*16, beats, nb*16 };
        if (bars) v[n++] = (br_vec){ grid->bars + start*4, indices, bars*4 };
        left -= nb*16 + bars*4;
    }
    if (need_ov) {
        const int size = overview->count*sw_types[ov].stride;
        if (size > left - 1024) need_ov = 0;
        else v[n++] = (br_vec){ overview->data, map, size }, left -= size;
    }
    const int check = !reset && !busy && !version && from == p->count && w->verify < w->verify_end;
    if (check) from = w->verify;
    int count = (check ? w->verify_end : p->count) - from;
    if (probe && count > 256) count = 256;
    if (count > SW_POINTS) count = SW_POINTS;
    if (count > left / stride) count = left / stride;
    if (count > 0) v[n++] = (br_vec){ p->data + from*stride, detail, count*stride };
    int aux = 0;
    if (!n && !busy && !revised && kind != SW_BANDS && w->aux && w->aux_n < bands->count) {
        aux = bands->count - w->aux_n;
        if (aux > SW_POINTS) aux = SW_POINTS;
        v[n++] = (br_vec){ bands->data + 6*w->aux_n, detail, 6*aux };
    }
    if (!sw_end(&tx, v, n, deck)) return SW_TORN;
    if (aux) {
        if (sw_decode(SW_BANDS, detail, w->aux + 3*w->aux_n, aux) < 0) return SW_FORMAT;
        w->aux_n += aux;
    }
    for (int j = 0; edge && j < 2; j++) {
        if (sw_decode(kind, ends[j], decoded, edge) < 0 ||
            memcmp(decoded, sw_buffer(w->track) + j*(w->progress-edge)*width, edge*width)) {
            w->kind = 0; /* keep the shown snapshot until a new one is ready */
            return SW_TORN;
        }
    }
    int used = sw_decode(kind, detail, decoded, count);
    if (used < 0) return SW_FORMAT;
    if (check && memcmp(decoded, sw_buffer(w->track) + from*width, count*width)) {
        w->kind = 0;
        return SW_TORN;
    }
    if (reset) {
        ns_track *fresh = sw_new(kind);
        if (!fresh) return SW_NOMEM;
        sw_release(w->track);
        w->track = fresh, w->kind = kind, w->ov = 0;
        w->grid = w->overview = (sw_provider){ 0 };
        w->progress = w->cursor = w->verify = w->verify_end = 0;
        w->dirty = 1;
    } else if (version || (w->busy && !busy)) {
        w->verify = 0, w->verify_end = w->progress;
    }
    ns_track *t = w->track;
    if (revised) {
        w->revision++;
        free(w->aux);
        w->aux = NULL, w->aux_n = 0;
    }
    if (names) {
        utf8_finish(title, sizeof title), utf8_finish(artist, sizeof artist);
        title_compose(title), title_compose(artist);
        memcpy(w->title, title, sizeof title), memcpy(w->artist, artist, sizeof artist);
        w->dirty = 1;
    }
    if (check) w->verify += count;
    else {
        /* Zero heights are legitimate silence. With an unfinished
         * provider, keep the tail private until a later nonzero height
         * proves the gap, or the producer declares completion. */
        if (count) memcpy(sw_buffer(t) + from*width, decoded, count*width);
        w->cursor = probe && !used ? p->count : from + count;
        int end = busy ? (used ? from + used : w->progress) : w->cursor;
        if (end > w->progress) w->progress = t->n = end, w->dirty = 1;
    }
    int ms = s->ms ? s->ms : (p->count*1000LL + 149)/150;
    if (ms != t->stream_ms || s->key != w->last.key || s->media != w->last.media) w->dirty = 1;
    t->stream_ms = ms;
    sw_key(s->key, t->key);
    /* Each page passes sw_end's owner and version checks. Never expose a
     * prefix as a complete grid. Replacing the provider discards all pages. */
    if (new_grid) {
        if (t->grid) nt_grid_release(t), w->dirty = 1;
        free(t->grid_build), t->grid_build = NULL;
        w->grid_page = 0;
        w->grid = *grid;
    }
    if (need_grid) {
        sw_beat *all = beats;
        int32_t *index = indices;
        if (grid->count > TRACK_MAX_BEATS) {
            if (!start) t->grid_build = malloc(grid->count*sizeof *all + grid->nbar*sizeof *index);
            if (!t->grid_build) { w->grid = (sw_provider){0}; return SW_NOMEM; }
            all = t->grid_build;
            index = (int32_t *)(all + grid->count);
            memcpy(all + start, beats, nb*sizeof *beats);
            if (bars) memcpy(index + start, indices, bars*sizeof *indices);
        }
        if (start + nb < grid->count) w->grid_page = start + nb;
        else {
            if (sw_grid(t, grid, all, index, grid->count)) w->dirty = 1;
            free(t->grid_build), t->grid_build = NULL;
            w->grid_page = 0;
        }
    }
    if (need_ov) {
        sw_preview(t, ov, map, overview->count);
        w->ov = ov, w->overview = *overview, w->dirty = 1;
    }
    w->changed = revised || version || need_grid || need_ov || busy != w->busy || reset;
    w->last = *s, w->detail = *p, w->busy = busy;
    return SW_OK;
}
#define SW_MS 1000000LL
static inline int sw_tick(sw_stream *w, sw_readv read, int deck, ns_tid id, unsigned modes, int64_t (*clock_ns)(void))
{
    if (!w->start) w->start = clock_ns();
    w->settings = modes >> (4*deck) & 15;
    int rc = sw_update(w, read, deck, id, modes);
    const int64_t now = clock_ns();
    w->error = rc;
    w->done = 0;
    if (rc) {
        if (rc == SW_TORN) w->torn++;
        w->due = now + (rc == SW_TORN ? 24 : rc == SW_ROOT ? 500 : 100)*SW_MS;
        w->quiet = 0;
        if (rc == SW_LIMIT) w->done = 1;
        return rc;
    }
    if (w->progress && !w->first) w->first = now;
    if (w->changed) w->quiet = 0;
    /* A growing count can lag a known duration even before the
     * analyzing flag arrives. Allow one second of file rounding. */
    int full = w->progress == w->detail.count && w->progress + 150 >= (w->last.ms*150LL)/1000;
    if (!full || w->busy) w->last_col = 0;
    if (full && !w->busy && !w->last_col) w->last_col = now;
    int more = w->grid_page || w->cursor < w->detail.count || (!w->busy && w->verify < w->verify_end);
    if (full && !w->busy && !more) {
        if (!w->quiet) w->quiet = now;
        w->done = now - w->quiet >= (w->ov && w->track->grid ? 600 : 3000)*SW_MS;
    }
    w->due = more ? now : now + 120*SW_MS;
    return SW_OK;
}
static inline void sw_report(char *out, size_t cap, const sw_stream *w, int deck, uint32_t gen, ns_tid want)
{
    const sw_snapshot *s = &w->last;
    const sw_provider *p = s->p;
    const ns_tid id = s->id.id ? s->id : want;
    snprintf(out, cap, "deck %d load %u source=EP147/%s id=%016llx:%u serial=%u providers=%02x bad=%02x "
        "3B=%d RGB=%d Blue=%d OV3=%d OV1200=%d OV400=%d beats=%d bars=%d analyzing=%d cached=%d%% "
        "load_state=%u/%u mode=%d rev=%u points=%d/%d first_ms=%lld last_ms=%lld torn=%u state=%s", deck+1, gen,
        sw_source(s->media ? s->media : (id.media >> 32) & 31), (unsigned long long)id.media, id.id,
        s->serial, s->mask, s->bad, p[SW_BANDS].count, p[SW_RGB].count, p[SW_BLUE].count,
        p[SW_OV3].count, p[SW_OVRGB].count, p[SW_OV400].count, p[0].count, p[0].nbar, s->analyzing,
        s->id.id && s->cache >= 0 ? (int)(100*s->cache+.5) : -1, s->state, s->status, w->kind, w->detail.version,
        w->progress, w->detail.count,
        w->first ? (w->first-w->start)/SW_MS : -1LL, w->last_col ? (w->last_col-w->start)/SW_MS : -1LL,
        w->torn, w->error ? sw_reason[w->error] : w->done ? "whole" : "growing");
}
#endif
