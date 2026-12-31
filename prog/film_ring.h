/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef NS_FILM_RING
#define NS_FILM_RING
#include <stdatomic.h>
#include "film.h"
#ifndef FILM_PATH
#define FILM_PATH "/dev/shm/next-screen.film"
#endif
#define FILM_MAGIC 0x3246534eU
/* Largest event is a file with all three encodings. */
#define FILM_MAX (20u<<20)
_Static_assert(sizeof(film_track) + GT_MAX_COLS * 6 <= FILM_MAX, "wave event fits");
#define FILM_INDEX 4096
static const unsigned film_mb[FL_CHANNELS] = { 20,4,1,1,1,1,4,16,8,24 };
typedef struct {
    _Atomic uint64_t seq, start;
    _Atomic unsigned size, kind;
} film_entry;
typedef struct {
    _Alignas(64) _Atomic uint64_t end, reserved;
    film_entry index[FILM_INDEX];
} film_log;
typedef struct {
    uint64_t epoch;
    uint32_t magic, bytes;
    _Atomic int done;
    film_log log[FL_CHANNELS];
    unsigned char data[];
} film_ring;
_Static_assert(ATOMIC_LLONG_LOCK_FREE == 2 && ATOMIC_LONG_LOCK_FREE == 2 && ATOMIC_INT_LOCK_FREE == 2,"need lock-free native words");
static inline size_t film_offset(int lane)
{
    size_t off = 0;
    for (int i=0;i<lane;i++) off += film_mb[i]<<20;
    return off;
}
static inline size_t film_bytes(void) { return sizeof(film_ring)+film_offset(FL_CHANNELS); }
extern film_ring *film_ram;
#endif
