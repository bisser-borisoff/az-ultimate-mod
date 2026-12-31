/* SPDX-License-Identifier: GPL-3.0-only
 * The panel's own clock: waits for its next vertical blank through the display driver (no mode is ever set). */
#ifndef GP_VBLANK_H
#define GP_VBLANK_H
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
typedef union { struct { uint32_t type, seq; unsigned long sig; } q; struct { uint32_t type, seq; long s, us; } r; } vb_arg;
#define VB_IOCTL _IOWR('d', 0x3a, vb_arg)
static int g_vb = -1, g_vb_pipe = -1;
static int vb_wait1(int pipe, int64_t *when) /* when: the blank's own time stamp (CLOCK_MONOTONIC) */
{
    vb_arg a;
    int rc;
    do {
        memset(&a, 0, sizeof a);
        a.q.type = 1u /* relative */ | (pipe == 1 ? 0x20000000u : (uint32_t)pipe << 1), a.q.seq = 1;
        rc = ioctl(g_vb, VB_IOCTL, &a);
    } while (rc && errno == EINTR);
    if (!rc && when) *when = a.r.s * 1000000000LL + a.r.us * 1000LL;
    return rc ? -1 : 0;
}
/* the display pipe that ticks at the panel's rate, or none (then the caller keeps the pace by the clock) */
static int vb_open(int64_t (*now)(void))
{
    g_vb = open("/dev/dri/card0", O_RDWR | O_CLOEXEC);
    for (int p = 0; g_vb >= 0 && p < 3; p++) {
        int ok = vb_wait1(p, 0) == 0;
        int64_t t = now();
        for (int i = 0; ok && i < 6; i++) ok = vb_wait1(p, 0) == 0;
        double ms = (double)(now() - t) * 1e-6 / 6;
        if (ok && ms > 14 && ms < 20) { g_vb_pipe = p; return 0; }
    }
    if (g_vb >= 0) close(g_vb), g_vb = -1;
    return -1;
}
#endif
