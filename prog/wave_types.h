/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef NS_WAVE_TYPES_H
#define NS_WAVE_TYPES_H

enum pw_label { PW_INTRO, PW_UP, PW_DOWN, PW_CHORUS, PW_OUTRO, PW_VERSE, PW_BRIDGE };
typedef struct {
    int beat, end, label;            /* zero based, end exclusive */
    float confidence, drop;          /* probability of a start / new Drop */
} pw_run;

typedef struct {
    int (*stop)(void *);
    void *context;
} pw_cancel;

static inline int pw_stopped(pw_cancel cancel)
{
    return cancel.stop && cancel.stop(cancel.context);
}
#endif
