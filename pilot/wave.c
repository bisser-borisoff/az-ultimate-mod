/* SPDX-License-Identifier: GPL-3.0-only
 * Verify only the owners and provider headers. The beat times and the
 * bar index come from the same atomic publication as the ring's starts. */
#ifndef PC_TEST
#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#include "safety.h"
#include "../prog/stream_map.h"

#if defined(__linux__) && !defined(PILOT_READV)
#define PILOT_READV process_vm_readv
#endif
#ifdef PILOT_READV
#include <errno.h>
#include <sys/uio.h>
#include <unistd.h>
#endif
static int wave_read(const br_vec *v, int n)
{
#ifdef PILOT_READV
    /* Batch each fence on the worker, as in next-screen's own_read.
     * A short read is a veto. Only unavailable syscalls get a fallback. */
    struct iovec here[48], there[48];
    if (n < 1 || n > 48) return 0;
    ssize_t sum = 0;
    for (int j = 0; j < n; j++) {
        here[j] = (struct iovec){ v[j].to, v[j].n };
        there[j] = (struct iovec){ (void *)(uintptr_t)v[j].at, v[j].n };
        sum += v[j].n;
    }
    ssize_t got = PILOT_READV(getpid(), here, n, there, n, 0);
    if (got >= 0 || (errno != ENOSYS && errno != EPERM)) return got == sum ? n : 0;
#endif
    for (int j = 0; j < n; j++)
        if (pilot_mem(NULL, v[j].at, v[j].to, v[j].n)) return j;
    return n;
}

int pilot_wave_live(int d, const ns_wave_source *key)
{
    sw_tx tx;
    sw_root root = { 0 };
    if (sw_begin(&tx, wave_read, &root, d, key->id) || !sw_seekable(&tx.s)) return 0;
    const ns_wave_source live = sw_source_key(&tx.s);
    return !memcmp(key, &live, sizeof live) && sw_end(&tx, NULL, 0, d);
}
#endif
