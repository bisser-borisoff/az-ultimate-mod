/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef NS_UTF8_H
#define NS_UTF8_H
#include <stddef.h>
#include <string.h>
/* Last complete character in a bounded read, including a cut at a page edge.
 * Never consume a partial sequence, surrogate, overlong or out-of-range value. */
static inline size_t utf8_span(const char *s, size_t n)
{
    const unsigned char *p = (const unsigned char *)s;
    size_t i = 0;
    while (i < n && p[i]) {
        unsigned a = p[i];
        if (a < 128) { i++; continue; }
        unsigned k = a < 194 ? 0 : a < 224 ? 2 : a < 240 ? 3 : a <= 244 ? 4 : 0;
        if (!k || k > n-i || (a == 224 && p[i+1] < 160) || (a == 237 && p[i+1] >= 160) ||
            (a == 240 && p[i+1] < 144) || (a == 244 && p[i+1] >= 144)) break;
        for (unsigned j = 1; j < k; j++) if ((p[i+j] & 192) != 128) return i;
        i += k;
    }
    return i;
}
static inline void utf8_finish(char *s, size_t n)
{
    if (n) s[utf8_span(s, n-1)] = 0;
}
static inline void utf8_copy(char *out, size_t n, const char *s)
{
    if (!n) return;
    size_t k = utf8_span(s, n-1);
    memmove(out, s, k);
    out[k] = 0;
}
#endif
