/* SPDX-License-Identifier: GPL-3.0-only
 *
 * track: one track's data from its .DAT and .EXT (see ptrack.h).
 */
#include "ptrack.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define GRID_MAX_FIRST_MS 3600000u
#define CUE_SCAN 256 /* cues read from one file before the loops are picked out */

int track_read(void *ctx, uint64_t off, void *buf, size_t n)
{
    int fd = *(const int *)ctx;
    size_t k = 0;
    while (k < n) {
        ssize_t r = pread(fd, (char *)buf + k, n - k, (off_t)(off + k));
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) return -1;
        k += (size_t)r;
    }
    return 0;
}

/* Adds the loops of one file's cues to t. In the .DAT only memory loops count; hot cue loops
 * come from the .EXT. A loop already held (the same in both files) is not added twice. */
static void take_loops(track_data *t, const cue_entry *c, int n, int hot_too)
{
    for (int i = 0; i < n; i++) {
        const cue_entry *q = &c[i];
        if (q->type != 2 || (q->list != 0 && !(q->list == 1 && hot_too))) continue;
        if (q->end_ms == 0xFFFFFFFFu || q->end_ms <= q->start_ms) continue;
        int dup = 0;
        for (int j = 0; j < t->ncue && !dup; j++) {
            const cue_entry *h = &t->cue[j];
            dup = h->list == q->list && h->hot == q->hot && h->start_ms == q->start_ms &&
                  h->end_ms == q->end_ms;
        }
        if (dup || t->ncue == TRACK_MAX_CUES) continue;
        t->cue[t->ncue++] = *q;
    }
}

/* Notes the hot cue slots 1..8 one source stores (points and loops: a press of their pad moves the deck). Called in the order
 * DAT PCOB, EXT PCOB, EXT PCO2: a later source replaces an earlier one's slot (Gemini F6: the deck writes a live edit to the
 * .EXT, probe P4; a .DAT it may not rewrite never wins). Within one source the first entry of a slot counts. */
static void take_hot(track_data *t, const cue_entry *c, int n)
{
    uint8_t seen = 0;
    for (int i = 0; i < n; i++) {
        if (c[i].list != 1 || c[i].hot < 1 || c[i].hot > 8) continue;
        uint8_t bit = (uint8_t)(1u << (c[i].hot - 1));
        if (!(seen & bit)) t->hot_ms[c[i].hot - 1] = c[i].start_ms; /* a loop by its start */
        seen |= bit;
        t->hot |= bit;
    }
}

static int kind_ok(int mood, int kind)
{
    if (mood == 1) return kind == 1 || kind == 2 || kind == 3 || kind == 5 || kind == 6;
    return kind >= 1 && kind <= 10;
}

int track_space(track_data *t, int n, uint32_t **ms, uint8_t **bars)
{
    if (n < 2 || n > TRACK_BEAT_LIMIT) return 0;
    if (n <= TRACK_MAX_BEATS) {
        *ms = t->ms, *bars = t->bar;
    } else {
        t->extra = malloc(sizeof(track_grid) + (size_t)n * 5);
        if (!t->extra) return 0;
        t->extra->refs = 1, t->extra->capacity = (unsigned)n;
        *ms = t->extra->times, *bars = (uint8_t *)(*ms + n);
    }
    return 1;
}

int track_dat_limit(int fd, uint64_t size, track_data *t, int limit)
{
    cue_entry cues[CUE_SCAN];
    int n = anlz_pwav(track_read, &fd, size, t->wav, TRACK_WAV_COLS);
    t->nwav = n > 0 ? n : 0;
    n = anlz_cues(track_read, &fd, size, cues, CUE_SCAN);
    if (n > 0) take_loops(t, cues, n, 0), take_hot(t, cues, n);
    n = anlz_pqtz_count(track_read, &fd, size);
    if (n > limit) return -1;
    uint32_t *ms;
    uint8_t *bars;
    if (!track_space(t, n, &ms, &bars)) return 0;
    if (anlz_pqtz_bars(track_read, &fd, size, ms, bars, n) != n || ms[0] > GRID_MAX_FIRST_MS) {
        free(t->extra), t->extra = NULL;
        return 0;
    }
    t->nbeats = n, t->moved = anlz_pqtz_moved(track_read, &fd, size);
    return 0;
}

void track_ext(int fd, uint64_t size, track_data *t)
{
    cue_entry cues[CUE_SCAN];
    int n = anlz_cues(track_read, &fd, size, cues, CUE_SCAN);
    if (n > 0) take_loops(t, cues, n, 1), take_hot(t, cues, n);
    /* Preserve the lane's loop list from PCOB. PCO2 supplies the
     * edited pad positions and colours, not another lane overlay. */
    n = anlz_cues2(track_read, &fd, size, cues, CUE_SCAN);
    if (n > 0) take_hot(t, cues, n);
    if (anlz_hot_rgb(track_read, &fd, size, t->hot_rgb) != 0) memset(t->hot_rgb, 0, sizeof t->hot_rgb);
    if (!t->nbeats) return;
    int mood = 0, end = 0;
    n = anlz_pssi(track_read, &fd, size, &mood, &end, t->phr, TRACK_MAX_PHRASES);
    if (n < 1 || mood < 1 || mood > 3) return;
    int last = 0;
    for (int i = 0; i < n; i++) {
        int b = t->phr[i].beat;
        if (b < 1 || b > t->nbeats || b <= last || !kind_ok(mood, t->phr[i].kind)) return;
        last = b;
    }
    if (end < last) return;
    t->mood = mood;
    t->end_beat = end;
    t->nphr = n;
}
