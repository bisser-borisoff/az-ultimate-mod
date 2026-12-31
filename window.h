/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef NS_WINDOW_H
#define NS_WINDOW_H
#include "shared.h"
#include <stdio.h>

/* The UI owns found_gen and window_found. Keep a window claimed even
 * when hidden. The renderer owns picture_ready. Standalone renderers
 * (no managing mod) retain their ordinary titles and drawing policy. */
enum {
    NS_WIN_WAVE = 1, NS_WIN_BROWSE = 2, NS_WIN_INFO = 4,
    NS_WIN_X = 8, NS_WIN_TOP = 16, NS_WIN_PREPARE = 32, NS_WIN_MANAGED = 64
};
/* Share the existing post-swap preparation check. No extra poll on
 * ordinary frames once the UI retires the request. */
#define NS_WIN_WELCOME 128
#define NS_WINDOW_NAME 48
static inline const char *ns_window_title(char name[NS_WINDOW_NAME], const char *base, uint32_t gen)
{
    /* The SDK matches a prefix. A fixed width keeps 1 distinct from 16. */
    snprintf(name, NS_WINDOW_NAME, "%s-%08x", base, (unsigned)gen);
    return name;
}

static inline void ns_window_start(ns_shared *s)
{
    /* execv inherits the previous RUNNING page. Retire it BEFORE opening
     * any X connection, even if the UI sleeps through the entire start. */
    __atomic_store_n(&s->state, NS_ST_STARTING, __ATOMIC_RELEASE);
    __atomic_store_n(&s->welcome_up, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&s->picture_ready, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&s->msg_sample, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&s->msg_banner, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&s->msg_beat, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&s->br_look, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&s->br_beat, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&s->br_ib, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&s->top_show, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&s->top_beat, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&s->in_ready, 0, __ATOMIC_RELEASE);
    __atomic_fetch_add(&s->gen, 1, __ATOMIC_RELEASE);
}
static inline int ns_window_claimed(const ns_shared *s, unsigned bit)
{
    return __atomic_load_n(&s->found_gen, __ATOMIC_ACQUIRE) == __atomic_load_n(&s->gen, __ATOMIC_ACQUIRE) &&
           (__atomic_load_n(&s->window_found, __ATOMIC_ACQUIRE) & bit);
}
static inline int ns_window_draw(const ns_shared *s)
{
    const uint32_t gen = __atomic_load_n(&s->found_gen, __ATOMIC_ACQUIRE);
    const unsigned found = __atomic_load_n(&s->window_found, __ATOMIC_ACQUIRE);
    if ((found & NS_WIN_MANAGED) && gen != __atomic_load_n(&s->gen, __ATOMIC_ACQUIRE)) return 0;
    return (found & NS_WIN_PREPARE) || __atomic_load_n(&s->visible, __ATOMIC_ACQUIRE);
}
#endif
