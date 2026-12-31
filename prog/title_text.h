/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef NS_TITLE_TEXT_H
#define NS_TITLE_TEXT_H
#include <stddef.h>
#include <string.h>
#include "title_pairs.h"
static inline unsigned next_cp(const char **s) /* UTF-8, zero for a broken sequence */
{
    const unsigned char *p = (const unsigned char *)*s;
    unsigned c = *p++;
    *s = (const char *)p;
    if (c < 0x80) return c;
    if (c < 0xc2 || c > 0xf4) return 0;
    int n = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : 1;
    if ((c==0xe0 && *p<0xa0) || (c==0xed && *p>=0xa0) ||
        (c==0xf0 && *p<0x90) || (c==0xf4 && *p>=0x90)) return 0;
    c &= 0x3fu >> n;
    while (n-- > 0) { if ((*p & 0xc0) != 0x80) return 0; c = c << 6 | (*p++ & 0x3f); }
    *s = (const char *)p;
    return c;
}
static inline int title_in(unsigned c, const unsigned ranges[][2], size_t n)
{
    size_t lo = 0;
    while (lo < n) {
        size_t m = (lo + n) / 2;
        if (c < ranges[m][0]) n = m;
        else if (c > ranges[m][1]) lo = m + 1;
        else return 1;
    }
    return 0;
}
static inline int title_letter(unsigned c)
{
    /* INFORMATION SOURCE is an emoji despite its Unicode category Ll. */
    if (c == 0x2139) return 0;
    return title_in(c, ns_letters, sizeof ns_letters / sizeof *ns_letters);
}
/* Remaining marks (including selectors), format controls, Hangul fillers.
 * Keep them in comparison keys but give them neither ink nor tracking. */
static inline int title_zero(unsigned c)
{
    if (c < 0x530) return c == 0xad || c-0x300 < 0x70 || c-0x483 < 7;
    return c-0x115f < 2 || c == 0x3164 || c == 0xffa0 ||
        title_in(c, ns_marks, sizeof ns_marks / sizeof *ns_marks);
}
static inline unsigned paired(unsigned c, unsigned a)
{
    /* Modern Hangul L + V and LV + T. */
    if (c-0x1100 < 19 && a-0x1161 < 21) return 0xac00 + ((c-0x1100)*21 + a-0x1161)*28;
    if (c-0xac00 < 11172 && (c-0xac00)%28 == 0 && a-0x11a8 < 27) return c + a-0x11a7;
    if (!title_zero(a)) return 0;
    size_t lo = 0, hi = sizeof BPAIR / sizeof *BPAIR;
    while (lo < hi) {
        size_t m = (lo + hi) / 2;
        const unsigned *p = BPAIR[m];
        if (p[0] == c && p[1] == a) return p[2];
        if (p[0] < c || (p[0] == c && p[1] < a)) lo = m + 1;
        else hi = m;
    }
    return 0;
}
static inline size_t title_encode(char *out, unsigned c)
{
    if (c < 128) { out[0] = (char)c; return 1; }
    const size_t n = c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
    for (size_t j = n-1; j; j--) out[j] = (char)(0x80 | (c & 63)), c >>= 6;
    out[0] = (char)((n == 2 ? 0xc0 : n == 3 ? 0xe0 : 0xf0) | c);
    return n;
}
/* Only on a private, terminated copy at input. Each pair fits in the
 * original bytes. Map a JUCE code-point caret to the composed string,
 * including a caret between the base and its accent. Clear the old tail
 * for models compared by memcmp. Never apply to paths or search input. */
static inline int title_prepare(char *text, int caret)
{
    const char *s = text;
    char *out = text, *base = text;
    unsigned prev = 0;
    int pos = 0, mapped = caret;
    while (*s) {
        const char *start = s;
        const unsigned c = next_cp(&s);
        const unsigned joint = c >= 0x300 && prev ? paired(prev, c) : 0;
        if (joint) {
            out = base + title_encode(base, joint);
            prev = joint;
            if (pos < caret) mapped--;
        } else {
            base = out;
            prev = c;
            if (start != out) memmove(out, start, (size_t)(s-start));
            out += s-start;
        }
        pos++;
    }
    if (out < s) memset(out, 0, (size_t)(s-out));
    return mapped;
}
static inline void title_compose(char *text) { (void)title_prepare(text, 0); }
#endif
