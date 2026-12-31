/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef PILOT_SAFETY_H
#define PILOT_SAFETY_H
#include "tabscan.h"
#ifdef __APPLE__
#include <mach/mach.h>
#endif
static inline int pilot_mem(void *ctx, uintptr_t a, void *b, size_t n)
{
#ifdef __APPLE__
    (void)ctx;
    vm_size_t actual = 0;
    return vm_read_overwrite(mach_task_self(), a, n, (vm_address_t)b, &actual) || actual != n ? -1 : 0;
#else
    return tab_mem_read(ctx, a, b, n);
#endif
}
static inline uintptr_t pilot_word(uintptr_t a)
{
    uintptr_t v;
    return a < 0x10000 || (a & 7) || pilot_mem(NULL, a, &v, sizeof v) ? 0 : v;
}
#ifndef PC_TEST
#include "shared.h"
int pilot_wave_live(int d, const ns_wave_source *key);
#endif
typedef struct {
    int deck;
    unsigned seq, gen, grid, id;
#ifndef PC_TEST
    unsigned pad;
    int cue_ms, cue_loop;
    int64_t bad;
    ns_wave_map wave; /* immutable while claimed, version zero for a file */
#endif
} pilot_owner;
enum pilot_action { PILOT_JUMP, PILOT_PLAY, PILOT_CUE };
#ifdef PC_TEST
static inline void pilot_capture(int d, pilot_owner *o) { o->deck = d; }
static inline int pilot_capture_jump(int d, pilot_owner *o) { pilot_capture(d,o); return 1; }
static inline int pilot_permit(int d, const pilot_owner *p, int n, enum pilot_action action, uintptr_t actual)
{
    (void)d; (void)p; (void)n; (void)action; (void)actual;
    return 1;
}
static inline void pilot_returned(void) {}
#else
void pilot_capture(int d, pilot_owner *o);
int pilot_capture_jump(int d, pilot_owner *o);
int pilot_permit(int d, const pilot_owner *, int count, enum pilot_action action, uintptr_t actual);
void pilot_returned(void);
#endif
#endif
