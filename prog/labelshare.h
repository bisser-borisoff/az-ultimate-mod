/* SPDX-License-Identifier: GPL-3.0-only
 * What Phrase Pilot's labels say, for a screen that covers them (New Screen draws them itself). A page in RAM, written by the UI
 * thread only; each deck's entry is whole when its seq is even and the same before and after the read. */
#ifndef PJ_LABELSHARE_H
#define PJ_LABELSHARE_H
#include <stdint.h>
#define PJ_LS_PATH  "/dev/shm/phrase-pilot.labels"
#define PJ_LS_MAGIC 0x314c5050u
typedef struct {
    uint32_t magic, size;
    int64_t beat_ns;                /* CLOCK_MONOTONIC of the last look: an old one means Phrase Pilot is gone or off */
    struct {
        uint32_t seq;
        int32_t has, state, icon, count; /* as pj_label (label.h): LB_*, LI_*, beats left or -1 */
        uint32_t chip;
        char words[40], suffix[16];
    } d[4];
} pj_labelshare;
#endif
