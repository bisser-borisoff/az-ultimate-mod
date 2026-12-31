/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef NS_WINDOW_X_H
#define NS_WINDOW_X_H
#include "../window.h"
#include <X11/Xlib.h>

static inline void ns_window_name(const ns_shared *s, Display *d, Window w, const char *base)
{
    char name[NS_WINDOW_NAME];
    if (__atomic_load_n(&s->window_found, __ATOMIC_ACQUIRE) & NS_WIN_MANAGED)
        base = ns_window_title(name, base, __atomic_load_n(&s->gen, __ATOMIC_ACQUIRE));
    XStoreName(d, w, base);
}

static inline void ns_window_presented(ns_shared *s, Display *d, unsigned cards)
{
    if (!ns_window_claimed(s, NS_WIN_PREPARE)) return;
    const unsigned layout = s->whole ? cards & 7 : 1;
    if (!layout || layout == __atomic_load_n(&s->picture_ready, __ATOMIC_ACQUIRE)) return;
    XSync(d, False);
    __atomic_store_n(&s->picture_ready, (uint8_t)layout, __ATOMIC_RELEASE);
}

/* On the window's own display thread, including while hidden. Never
 * disturb an intentionally hidden window or lower one the UI just took.
 * Lower BEFORE mapping: a lost window may already be at x=0. */
static inline void ns_window_offer(const ns_shared *s, Display *d, Window w, unsigned bit,
                                   int64_t now, int64_t *next)
{
    if (!w || now < *next) return;
    *next = now + 1000000000LL;
    if (!(__atomic_load_n(&s->window_found, __ATOMIC_ACQUIRE) & NS_WIN_MANAGED) || ns_window_claimed(s, bit)) return;
    XWindowAttributes a;
    if (XGetWindowAttributes(d, w, &a) && a.map_state == IsUnmapped && !ns_window_claimed(s, bit)) {
        XLowerWindow(d, w);
        XMapWindow(d, w);
        XFlush(d);
    }
}
#endif
