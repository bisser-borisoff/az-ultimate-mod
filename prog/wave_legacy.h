/* SPDX-License-Identifier: GPL-3.0-only */
/* Validation rule in docs/wave-phrases.md: the PLACES decide, not the
 * names (b.sr, 2026-12-28). A start below the limit is left out and the
 * previous phrase goes on over it. Returns the mean of all, for the log. */
/* Task 59's default confidence already scores heard starts (wave
 * contrast and inferred family change). A raw Drop needs both scores.
 * The stricter jump flag is independent of these display thresholds. */
#define SW_START .85f
#define SW_FIRST .65f
#define SW_DIP .78f
#define SW_LAST .70f
#define SW_HALF .50f
#define SW_ANY .15f
#define SW_CHANGE .20f /* of the loudest four bars, in one of the three bands */
#define SW_INTRO 72 /* beats: 18 bars */
static float sw_legacy_select(ns_wave_map *map, const track_data *td, const pw_run *r, int count, const pw_work *work)
{
    *map = (ns_wave_map){ 0 };
    if (count < 2 || td->extra || td->nbeats > NS_WAVE_BEATS) return 0;
    double sum = 0;
    for (int j = 1; j < count; j++) sum += r[j].confidence;
    const float mean = (float)(sum / (count-1));
    if (r[0].label == PW_CHORUS) return mean;

    static const int family[] = { FAM_INTRO, FAM_UP, FAM_DOWN, FAM_CHORUS, FAM_OUTRO };
    int kept = 0, down = 0, tail = 0;
    while (down < 3 && td->bar[down] != 1) down++;
    for (int j = 0; j < count; j++) {
        const int k = r[j].label;
        if ((unsigned)k > PW_OUTRO) return mean; /* verse/bridge evidence */
        /* The name never decides: 426 places of 630 tracks were left out because it was not certain that they are a drop, and 96 % of them
         * were right to the beat. b.sr saw it at once on "House Music": the bass came at 0:15, our intro went on to 0:46 (2026-12-28).
         * The first place, the end of the intro, is asked for less: right in 71 % of the tracks and not in 36, all places 95.0 % exact. */
        /* A short dip right before a sure drop: without it the sharp drop after it is one green with the part before ("Sambei", 1:09, b.sr) */
        const int dip = (k == PW_UP || k == PW_DOWN) && j + 1 < count && r[j+1].label == PW_CHORUS && r[j+1].confidence >= .95f;
        /* The end of the track: the outro, and the place before it where the wave plainly changes (b.sr on "Sambei", 4:31 and not 4:46) */
        const int out = k == PW_OUTRO && j && r[j-1].label != k, fall = j + 1 < count && r[j+1].label == PW_OUTRO && k != PW_OUTRO &&
                        work[(r[j].beat - down) / 4].contrast >= SW_CHANGE;
        const float need = kept == 1 && r[j].beat <= SW_INTRO ? SW_FIRST : out || fall ? SW_LAST : dip ? SW_DIP : SW_START;
        if (j && r[j].confidence < need) continue;
        if (kept == NS_WAVE_RUNS) return mean;
        tail = j;
        const int jump = j && r[j].confidence >= .90f && (k != PW_CHORUS || r[j].drop >= .95f);
        map->edge[kept++] = (ns_wave_edge){ td->ms[r[j].beat], r[j].beat+1, family[k], jump,
                                              r[j].confidence, r[j].drop };
    }
    /* No song ends with a drop (b.sr, 2026-12-28). When the last part shown is one, the outro is looked for from the end back: the first place
     * that the model is half sure of, at least eight bars before the end ("You & Me" 5:23, "Let Me Drive" 3:35); if there is none, the best
     * one behind the drop. On 630 tracks rekordbox's outro is shown in 64 % and not in 56; my own signs in the wave gave no more than this. */
    if (kept > 1 && kept < NS_WAVE_RUNS && r[tail].label == PW_CHORUS) {
        int o = 0, best = 0;
        for (int j = count - 1; j > tail && !o; j--) {
            if (td->nbeats - r[j].beat < 32) continue;
            if (r[j].confidence >= SW_HALF) o = j;
            else if (r[j].confidence >= SW_ANY && (!best || r[j].confidence >= r[best].confidence)) best = j;
        }
        if (!o) o = best;
        if (o) map->edge[kept++] = (ns_wave_edge){ td->ms[r[o].beat], r[o].beat+1, FAM_OUTRO, 0, r[o].confidence, 0 };
    }
    if (kept >= 4) {
        map->n = kept, map->end_beat = td->nbeats + 1;
        memcpy(map->ms, td->ms, td->nbeats * sizeof *td->ms);
        memcpy(map->bar, td->bar, td->nbeats);
    }
    return mean;
}
