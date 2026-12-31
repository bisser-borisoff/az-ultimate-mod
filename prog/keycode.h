/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef NS_KEYCODE_H
#define NS_KEYCODE_H
#include <stdint.h>
#include <string.h>
#define KEY_MT_OFF 0x999999
/* ---- keys: 1A 1B 2A .. 12B = 1 .. 24 ---- */
static const char *const CLASSIC[24] = { "Abm", "B", "Ebm", "F#", "Bbm", "Db", "Fm", "Ab", "Cm", "Eb", "Gm", "Bb", "Dm", "F", "Am", "C", "Em", "G", "Bm", "D", "F#m", "A", "Dbm", "E" }; /* as EP147 writes them */
static inline int br_key_of(const char *s)
{
    int n = 0;
    const char *t = s;
    while (*t >= '0' && *t <= '9' && n < 13) n = n * 10 + *t++ - '0';
    if (n) return n <= 12 && (t[0] == 'A' || t[0] == 'B') && !t[1] ? 2 * n - (t[0] == 'A') : 0;
    static const struct { char n[4]; uint8_t k; } ALSO[] = { { "G#m", 1 }, { "Cb", 2 }, { "D#m", 3 }, { "Gb", 4 }, { "A#m", 5 }, { "C#", 6 }, { "G#", 8 }, { "D#", 10 }, { "A#", 12 }, { "Gbm", 21 }, { "C#m", 23 } };
    for (int i = 0; i < 24; i++) if (!strcmp(s, CLASSIC[i])) return i + 1;
    for (unsigned i = 0; i < sizeof ALSO / sizeof ALSO[0]; i++) if (!strcmp(s, ALSO[i].n)) return ALSO[i].k;
    return 0;
}
#endif
