/* SPDX-License-Identifier: GPL-3.0-only
 * Included by stream_run.h only. The reader owns all scratch and results.
 * No GL work, file access or publication lock during the model pass. */
/* The SDK's GCC 7 does not enable loop vectorization at -O2 by default.
 * Limit the option to the model. The rest of the player keeps its flags. */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC push_options
#pragma GCC optimize ("tree-vectorize")
#endif
#include "phrases_wave.h"
#include "astra.h"
#include "wave_run.h"
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC pop_options
#endif

_Static_assert(TRACK_MAX_PHRASES == NS_WAVE_RUNS, "one map for the lane and Pilot");
_Static_assert(TRACK_MAX_BEATS == NS_WAVE_BEATS, "one grid for the lane and Pilot");
typedef struct {
    unsigned revision;
    int tried, pending, hold;
    ns_wave_map map;
} sw_analysis;
static sw_analysis g_analysis[4];

static void sw_revoke(int i)
{
    __atomic_store_n(&S->phrases[i].checked, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&S->phrases[i].declined, 0, __ATOMIC_RELEASE);
}

/* Sequence plus atomic payload words, including across a program restart
 * that interrupted a write. Refreshing a verified revision costs one store. */
static uint32_t sw_next_version(int i)
{
    uint32_t next = (ns_u32(&S->phrases[i].seq) | 1) + 1;
    return next ? next : 2;
}
static void sw_offer(int i, const sw_stream *w, uint32_t gen, int64_t now)
{
    ns_wave_slot *p = &S->phrases[i];
    ns_wave_map *map = &g_analysis[i].map;
    if (!map->n || !sw_seekable(&w->last)) {
        sw_revoke(i);
        if (!map->n && g_analysis[i].tried && sw_seekable(&w->last))
            __atomic_store_n(&p->declined, gen, __ATOMIC_RELEASE);
        return;
    }
    const ns_wave_source key = sw_source_key(&w->last);
    if (map->order != g_serial[i] || memcmp(&map->source, &key, sizeof key)) sw_revoke(i);
    if (!__atomic_load_n(&p->checked, __ATOMIC_RELAXED)) {
        map->version = sw_next_version(i);
        map->order = g_serial[i];
        map->source = key;
        uint32_t odd = map->version - 1;
        __atomic_store_n(&p->seq, odd, __ATOMIC_RELAXED);
        __atomic_thread_fence(__ATOMIC_RELEASE);
        __atomic_store_n(&p->gen, gen, __ATOMIC_RELAXED);
        for (unsigned j = 0; j < sizeof *map / 4; j++) {
            uint32_t word;
            memcpy(&word, (const uint8_t *)map + 4*j, 4);
            __atomic_store_n(&p->words[j], word, __ATOMIC_RELAXED);
        }
        __atomic_store_n(&p->seq, odd+1, __ATOMIC_RELEASE);
    }
    __atomic_store_n(&p->checked, now, __ATOMIC_RELEASE);
}

#include "wave_legacy.h"

static void sw_apply(ns_track *t, const ns_wave_map *map)
{
    t->phrase_picture = map->picture;
    t->nruns = map->n, t->td.end_beat = map->end_beat;
    for (int j = 0; j < t->nruns; j++) {
        const ns_wave_edge *e = &map->edge[j];
        t->runs[j] = wave_run(e->beat, e->fam);
    }
}

static int sw_complete_grid(const sw_stream *w)
{
    const track_data *td = &w->track->td;
    if (!w->track->grid || w->grid_page || td->extra || td->nbeats < 64 ||
        td->nbeats > w->grid.count || w->grid.count > NS_WAVE_BEATS ||
        sw_diff(&w->grid, &w->last.p[SW_GRID]) || !w->grid.nbar) return 0;
    /* A pickup can precede the first indexed downbeat. Every beat from
     * there, including the final partial bar, must have a known position. */
    int first = 0;
    while (first < 4 && !td->bar[first]) first++;
    if (first == 4 || td->nbeats - first < 64) return 0;
    for (int j = first; j < td->nbeats; j++)
        if (td->bar[j] != 1+(j-first)%4) return 0;
    return 1;
}

/* Bit 29 is independent of the two stutter trial bits and wave settings.
 * Sample it once per analysis. A settled picture stays until the next load. */
#define LEGACY_PHRASES_OPT 536870912
static int sw_legacy(void)
{
    return (atomic_load_explicit(&g_opt,memory_order_relaxed) & LEGACY_PHRASES_OPT) != 0;
}

static int sw_cancelled(void *context)
{
    int deck = *(const int *)context;
    if (g_quit || ns_uncertain(S,deck) || ns_generation(S,deck) != g_order[deck].gen) return 1;
    /* Give a new load on ANY deck its turn. The reader refreshes g_serial
     * in watch() before retrying. Never publish or cache an interrupted run. */
    for (int j = 0; j < 4; j++) if (ns_u32(&S->load[j].seq) != g_serial[j]) return 1;
    return 0;
}

static float sw_astra_map(ns_wave_map *map, const track_data *td, const pw_run *r, int count)
{
    static const int family[] = { FAM_INTRO, FAM_UP, FAM_DOWN, FAM_CHORUS, FAM_OUTRO };
    if (count < 2 || count > NS_WAVE_RUNS) return 0;
    float sum = 0;
    for (int j = 0; j < count; j++) {
        const int beat = r[j].beat, label = r[j].label;
        if ((unsigned)beat >= (unsigned)td->nbeats || (unsigned)label > PW_OUTRO) return 0;
        if (j) sum += r[j].confidence;
        /* Manual NEXT follows the ring. Flag the more certain subset
         * separately, without suppressing a start for its name. */
        const int jump = j && r[j].confidence >= .95f;
        map->edge[j] = (ns_wave_edge){td->ms[beat],beat+1,family[label],jump,r[j].confidence,r[j].drop};
    }
    map->n = count;
    map->end_beat = td->nbeats+1;
    memcpy(map->ms,td->ms,td->nbeats*sizeof *td->ms);
    memcpy(map->bar,td->bar,td->nbeats);
    return sum/(count-1);
}

/* Once per verified revision, including a rejected prediction. */
static int sw_infer(ns_wave_map *map, const ns_track *t, const uint8_t *wave, int cols,
                    int deck, uint32_t gen)
{
    *map = (ns_wave_map){0};
    const track_data *td = &t->td;
    if (td->extra || td->nphr || td->nbeats > NS_WAVE_BEATS) return 1;
    const int legacy = sw_legacy();
    const char *model = legacy ? "legacy" : "astra";
    pw_cancel cancel = {sw_cancelled,&deck};
    enum { CAP = TRACK_MAX_BEATS/4+1 };
    pw_run runs[CAP];
    int n = 0;
    float mean = 0;
    const int64_t start = now_ns();
    if (legacy) {
        const int size = td->nbeats/4+1;
        pw_work *work = malloc(size*sizeof *work);
        if (work) {
            n = phrases_wave(wave,cols,td->ms,td->bar,td->nbeats,work,size,runs,CAP,cancel);
            if (n > 0) mean = sw_legacy_select(map,td,runs,n,work);
            free(work);
        }
    } else {
        n = astra_predict(wave,cols,td->ms,td->bar,td->nbeats,runs,CAP,1,cancel);
        if (n > 0) mean = sw_astra_map(map,td,runs,n);
    }
    if (n < 0 || pw_stopped(cancel)) {
        *map = (ns_wave_map){0};
        return 0;
    }
    /* Every decoded start, including any hidden by the legacy filters.
     * Split long lists rather than losing the last places in the log. */
    char line[1400];
    int at = 0;
    unsigned e = 0;
    for (int j = 0; j < n; j++) {
        if (at > (int)sizeof line-80) {
            say("deck %d raw places: %s %u%s",deck+1,model,gen,line);
            at = 0;
        }
        while (e < map->n && (int)map->edge[e].beat < runs[j].beat+1) e++;
        const int on = e < map->n && (int)map->edge[e].beat == runs[j].beat+1;
        const unsigned ms = td->ms[runs[j].beat];
        const char *name = on ? phrase_name(map->edge[e].fam) : phrase_name(runs[j].label);
        at += snprintf(line+at,sizeof line-(size_t)at," %s%u:%02u(b%d)%s %.3f/%.3f",on ? "*" : "",
                       ms/60000,ms/1000%60,runs[j].beat/4+1,name,runs[j].confidence,runs[j].drop);
    }
    line[at < 0 || (size_t)at >= sizeof line ? sizeof line - 1 : (size_t)at] = 0;
    say("deck %d raw places: %s %u%s",deck+1,model,gen,line);
    unsigned jumps = 0, drops = 0;
    for (unsigned j = 1; j < map->n; j++) jumps += map->edge[j].jump, drops += map->edge[j].drop > 0;
    say("deck %d load %u phrases=wave beats=%d runs=%u/%d drops=%u jumps=%u mean_start=%.3f ms=%.3f model=%s",
        deck+1,gen,td->nbeats,map->n,n,drops,jumps,mean,(now_ns()-start)/1e6,model);
    return 1;
}

static void sw_release_aux(sw_stream *w)
{
    free(w->aux);
    w->aux = NULL, w->aux_n = 0;
}

/* Return false to keep the last published lane AND card. Initial prefixes
 * still show at once. After inference require another guarded transaction
 * before publishing: EP147 may have changed providers during the pass. */
static int sw_phrases(int i, sw_stream *w, uint32_t gen, int64_t now)
{
    sw_analysis *a = &g_analysis[i];
    if (w->revision != a->revision) {
        sw_revoke(i);
        /* More than one grid or wave revision can arrive before the
         * replacement is ready. Carry the veto across all of them. */
        if (a->map.n || a->tried) a->hold = 1;
        a->revision = w->revision;
        a->tried = a->pending = 0;
        a->map = (ns_wave_map){ 0 };
    }
    if (!w->done) return !a->hold && !a->map.n;
    const sw_provider *b = &w->last.p[SW_BANDS];
    /* The model and the shared map must agree on every beat. A long
     * replacement retires the previous picture even without a new map. */
    if (w->grid.count > NS_WAVE_BEATS && !a->tried) {
        say("deck %d load %u phrases declined: %d beats (limit %d)", i+1, gen, w->grid.count, NS_WAVE_BEATS);
        a->tried = a->pending = 1;
        a->hold = 0;
    }
    const int whole = b->count && b->count + 150 >= w->last.ms*150LL/1000 && sw_complete_grid(w);
    if (!whole && w->aux) sw_release_aux(w);
    if (!whole && (a->hold || a->map.n)) {
        /* The displayed provider can be finished before its companion
         * 3-band wave or bar list. The old picture grants no jumps. */
        sw_revoke(i);
        w->due = now + 500*SW_MS;
        return 0;
    }
    if (!a->tried && whole) {
        /* Only one auxiliary 3-band copy may coexist with inference.
         * The displayed wave is borrowed. Budget the larger of the two
         * models even if the option changes during the incremental read.
         * Reserve 60 kB for the stack, including the output and log. */
        for (int j = 0; j < 4; j++) if (j != i && g_stream[j].aux) {
            w->due = now+12*SW_MS;
            return !a->hold;
        }
        int ready = 1;
        if (w->kind != SW_BANDS && w->aux_n < b->count) {
            size_t need = 3u*b->count + astra_bytes((w->track->td.nbeats+3)/4);
            if (!w->aux && need <= 940000u) w->aux = malloc(3u*b->count);
            if (w->aux) { w->due = now; return !a->hold; }
            say("deck %d load %u phrases declined: auxiliary wave budget", i+1,gen);
        } else {
            ready = sw_infer(&a->map,w->track,w->kind == SW_BANDS ? w->track->rgb : w->aux,b->count,i,gen);
        }
        sw_release_aux(w);
        w->due = now;
        if (ready) a->tried = a->pending = 1;
        return 0;
    }
    if (a->pending || a->hold || (a->map.n && !w->track->nruns)) {
        if (a->pending && a->map.n) {
            /* A picture can be shown without ever acquiring seek permission.
             * Its successor must still wait for a fresh frame acknowledgement. */
            static uint32_t picture[4];
            if (!picture[i]) picture[i] = ns_u32(&S->phrases[i].shown);
            if (!++picture[i]) ++picture[i];
            a->map.picture = picture[i];
        }
        sw_apply(w->track, &a->map);
        w->dirty = 1;
    }
    a->pending = a->hold = 0;
    w->due = now + 2500*SW_MS; /* metadata fences only while unchanged */
    return 1;
}
