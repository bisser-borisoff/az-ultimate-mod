/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef PILOT_INPUT_H
#define PILOT_INPUT_H
#include <stdint.h>
#include <string.h>
/* The core delivers RAW and edit in that order on the ERP thread.
 * Defer publishing even the first SHIFT edge until its edit is certain.
 * If RAW is alone, it can never arm. If edit is alone, it can never
 * apply a previous frame's hidden bits. */
typedef struct {
    unsigned reads, edits, slow[2];
    int len;
    unsigned char bytes[256];
} pilot_pair;
static inline int pair_read(pilot_pair *p,const unsigned char *f,int n)
{
    if (p->reads != p->edits || n <= 0 || n > (int)sizeof p->bytes) return 0;
    memcpy(p->bytes, f, (size_t)n);
    p->len = n;
    p->reads++;
    return 1;
}
static inline int pair_edit(pilot_pair *p,int n)
{
    if (p->reads != p->edits + 1u || n != p->len) return 0;
    p->edits++;
    return 1;
}
static inline int pair_time(pilot_pair *p,int edit,int64_t ns)
{
    /* Give the core 10 us of headroom for the entry and return. */
    return ns <= 190000 || ++p->slow[edit] < 7;
}
#endif
