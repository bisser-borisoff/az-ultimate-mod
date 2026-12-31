/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef NS_WAVE_RUN_H
#define NS_WAVE_RUN_H
#include "phrase.h"

/* The inferred lane and Pilot must agree even on adjacent repeats. */
static inline phrase_run wave_run(int beat, unsigned fam)
{
    static const int kind[] = { [FAM_INTRO]=1, [FAM_UP]=2, [FAM_DOWN]=3, [FAM_CHORUS]=5, [FAM_OUTRO]=6 };
    const pssi_entry entry = { .kind = fam <= FAM_OUTRO ? kind[fam] : 0 };
    return (phrase_run){ beat, phrase_rgb(1, &entry), (int)fam };
}
#endif
