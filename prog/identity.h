/* SPDX-License-Identifier: GPL-3.0-only
 * Feeder, one writer per deck. Times in CLOCK_MONOTONIC ns.
 * Now             Sign (LoadState +e8)                   Next
 * any             0                                      EMPTY
 * any             new 2 or new 3 except 2 -> 3          ROW if steady, else WAIT
 * ROW, WAIT       2 -> 3 (even with old ID)              stay
 * loading         readable 4                             sound, start deadline
 * TRACK           4, ID disappears                       COPY, pin possible donors
 * ROW             4, same ID / other ID                  TRACK, keep / retire work
 * TRACK           4, different ID                        new TRACK
 * WAIT, COPY      4, ID                                  TRACK
 * WAIT, COPY, ROW 4, no ID after 2 s                     NAME (text only)
 * NAME            corrected file / positive ID           NAME / new TRACK
 * ROW, TRACK      reader reports conflict                new WAIT, recheck ID
 * active          unreadable                             freeze, veto touches
 * frozen          >= 1 s and two searches                BLIND, retire both
 * EMPTY, BLIND    readable 4                             fresh WAIT or TRACK
 * active          E-83xx for this generation             FAILED until eject/load
 * FAILED          4, ID, the words gone for 300 ms       TRACK
 * otherwise                                              stay
 * Reader proves export, mount and paths, or pins a verified copy.
 * Cards prepare the matching map. Drawing promotes both after 120 ms
 * grey and sound (ROW opt-in), or shows NONE at 1.8 s or known absence.
 * Ordinary touch rules grant a landing. Generation and play can veto it.
 */
#ifndef NS_IDENTITY_H
#define NS_IDENTITY_H
#include "scene.h"
#include <string.h>
#include <stdio.h>
#include <math.h>
#ifndef SHOW_CHOSEN_ROW
#define SHOW_CHOSEN_ROW 0
#endif
/* The recorder itself went 54 ms between two looks shortly before
 * a load. Require a history AND a fresh look immediately before it. */
#define ROW_STEADY_NS 60000000LL
#define ROW_FRESH_NS 20000000LL
#define BLIND_NS 1000000000LL
#define STILL_NS 120000000LL
#define NO_WAVE_NS 1800000000LL
#define NO_ID_NS 2000000000LL
typedef struct { ns_tid id, first; uint64_t ptr; int64_t since, last; int selected; } ns_choice;

/* Preserve all 16 bytes. The recording has 7e 00 00 00 in the last
 * word of the row and 00 00 00 00 in LoadedTrackInfo, even on a reload.
 * Compare the complete media/type word and record number across sources. */
static inline int same_id(ns_tid a, ns_tid b) { return a.media == b.media && a.id == b.id; }
static inline ns_tid chosen(ns_choice *c, uint64_t ptr, ns_tid id, int64_t now)
{
    const int fresh = now - c->last <= ROW_FRESH_NS;
    /* A record already there at startup could be a default. Wait for
     * BROWSE or an observed selection change before using it. */
    if (ptr && id.media && id.id) {
        if (!c->first.id) c->first = id;
        if (!same_id(c->first, id)) c->selected = 1;
    }
    if (!ptr || !id.id || !id.media || ptr != c->ptr || memcmp(&c->id, &id, sizeof id) ||
        now - c->last > ROW_STEADY_NS)
        c->id = id, c->ptr = ptr, c->since = now;
    c->last = now;
    return c->selected && ptr && fresh && now - c->since >= ROW_STEADY_NS ? id : (ns_tid){ 0 };
}
typedef struct {
    ns_order out;
    int state;
    int64_t blind;
    unsigned search;
    ns_tid former;
    char old_file[256];
} ns_identity;
static inline int id_active(unsigned phase) { return phase != ID_EMPTY && phase != ID_FAILED && phase != ID_BLIND; }
static inline void id_begin(ns_identity *s, unsigned phase, ns_tid id, int64_t now)
{
    ns_order *p = &s->out;
    s->former = p->tid;
    *p = (ns_order){ .gen = (p->gen + 1) | NS_NATIVE, .phase = phase, .tid = id, .at = now };
}
/* The row is frozen at the edge, never at the end of the read. The
 * previous track may still be named throughout 2 and even into 3. */
static inline const char *identify(ns_identity *s, int state, int valid, ns_tid id, ns_tid row,
                                    const char *file, int64_t now, uint32_t failed, uint32_t conflict, unsigned searches)
{
    ns_order *p = &s->out;
    const int was = s->state;
    const int edge = (state == 2 && was != 2) || (state == 3 && was != 2 && was != 3);
    const char *why = NULL;
    /* 0, 2 and 3 are actionable without a readable LoadedTrackInfo.
     * A torn 4 must never restore a picture or release a prediction. */
    if (state != 0 && state != 2 && state != 3 && !(state == 4 && valid)) {
        if (!s->blind) s->blind = now, s->search = searches;
        if (!id_active(p->phase) || now - s->blind < BLIND_NS || searches - s->search < 2) return NULL;
        id_begin(s, ID_BLIND, (ns_tid){ 0 }, now);
        s->state = -1;
        return "native reading lost";
    }
    s->blind = 0;
    s->state = state;
    if (!state) {
        if (p->gen && p->phase == ID_EMPTY) return NULL;
        id_begin(s, ID_EMPTY, (ns_tid){ 0 }, now);
        return "empty";
    }
    if (edge) {
        snprintf(s->old_file, sizeof s->old_file, "%s", file);
        id_begin(s, row.id ? ID_ROW : ID_WAIT, row, now);
        why = row.id ? "chosen row" : "no steady row";
    } else if (failed && failed == p->gen && id_active(p->phase)) {
        id_begin(s, ID_FAILED, (ns_tid){ 0 }, now);
        return "E-83xx";
    } else if (p->phase == ID_FAILED) {
        if (failed != NS_NOT_FAILED || state != 4 || !id.id) return NULL;
        id_begin(s, ID_WAIT, (ns_tid){ 0 }, now); /* the deck has a track and says no error: it was not this load that failed */
    }
    else if (conflict && conflict == p->gen) {
        const int64_t sound = p->ready;
        id_begin(s, ID_WAIT, (ns_tid){ 0 }, p->at);
        p->ready = sound;
        why = "source changed";
    }
    if (state != 4) return why;
    if (p->phase == ID_EMPTY || p->phase == ID_BLIND) {
        id_begin(s, ID_WAIT, (ns_tid){ 0 }, now);
        why = "ready";
    }
    if (!p->ready) p->ready = now, why = "sound";
    if (id.id) {
        if (p->phase == ID_TRACK && same_id(p->tid, id)) return why;
        const int wrong = p->phase == ID_ROW && !same_id(p->tid, id);
        if (wrong || p->phase == ID_TRACK || p->phase == ID_NAME) {
            /* A correction belongs to the original mount snapshot and
             * sound deadline. Only a missed sign starts a new clock. */
            const int missed = p->phase == ID_TRACK;
            const int64_t sound = missed ? now : p->ready;
            id_begin(s, ID_TRACK, id, missed ? now : p->at);
            p->ready = sound, p->copy = missed;
        }
        p->tid = id, p->phase = ID_TRACK;
        return wrong ? "row mismatch" : "TrackID";
    }
    if (p->phase == ID_TRACK) {
        snprintf(s->old_file, sizeof s->old_file, "%s", file);
        id_begin(s, ID_COPY, (ns_tid){ 0 }, now);
        p->ready = now, p->copy = 1;
        return "ID gap";
    }
    if (!strcmp(s->old_file, file)) file = "";
    if (now - p->at >= NO_ID_NS && (p->phase != ID_NAME || (*file && strcmp(file, p->file)))) {
        if (p->phase == ID_ROW || (p->phase == ID_NAME && *p->file)) {
            const int64_t sound = p->ready, at = p->at;
            id_begin(s, ID_NAME, (ns_tid){ 0 }, now);
            p->ready = sound, p->at = at;
        }
        p->phase = ID_NAME, p->copy = 0;
        const size_t n = strnlen(file, sizeof p->file - 1);
        memcpy(p->file, file, n), p->file[n] = 0;
        return "no ID, file";
    }
    return why;
}
static inline uint64_t order_gate(const ns_order *p)
{
    return (uint64_t)p->gen << 32 | p->phase | (p->ready ? NS_SOUND : 0);
}
static inline void load_publish(ns_shared *s, int i, const ns_order *p)
{
    ns_load *l = &s->load[i];
    const uint32_t q = __atomic_load_n(&l->seq, __ATOMIC_RELAXED);
    const int changed = ns_generation(s, i) != p->gen;
    __atomic_store_n(&l->seq, q + 1, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    for (unsigned j = 0; j < sizeof *p/8; j++) {
        uint64_t word;
        memcpy(&word, (const char *)p + j*8, 8);
        __atomic_store_n(&l->words[j], word, __ATOMIC_RELAXED);
    }
    __atomic_store_n(&l->gate, order_gate(p), __ATOMIC_RELEASE);
    if (changed) __atomic_fetch_add(&s->touch.tracks[i], 1, __ATOMIC_RELEASE);
    __atomic_store_n(&l->seq, q + 2, __ATOMIC_RELEASE);
}
/* Clear the veto only after publishing any replacement. */
static inline void load_update(ns_shared *s, int i, const ns_identity *d, const char *why)
{
    if (why) load_publish(s, i, &d->out);
    const int blind = d->out.gen && d->blind;
    if (blind != ns_uncertain(s, i)) __atomic_store_n(&s->load[i].uncertain, blind, __ATOMIC_RELEASE);
}
static inline int can_show(unsigned phase, int predict)
{
    return phase == ID_TRACK || (predict && phase == ID_ROW);
}
/* A finished miss, or a disk that has not answered in time. A late
 * success can still replace NONE, without a second loading picture. */
static inline int wave_stage(const ns_order *p, int64_t now, int whole, int wave, int predict)
{
    if (!p->ready) return LD_WORDS;
    if (whole && can_show(p->phase, predict)) return wave ? LD_LIVE : LD_NONE;
    return now - p->ready >= NO_WAVE_NS ? LD_NONE : LD_WORDS;
}
#endif
