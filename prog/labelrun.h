/* SPDX-License-Identifier: GPL-3.0-only
 * Phrase Pilot's labels (labelshare.h) as they are now, as a copy. Its file is not ours: cut short, or with no room behind it on a full /dev/shm, it would
 * end a program that has it mapped with a SIGBUS. A read only comes back short. Two small reads a picture, about 1 us each: a deck's entry counts when both found the
 * same and nobody was writing; else the last whole one stays. */
#ifndef NS_LABELRUN_H
#define NS_LABELRUN_H
#include <fcntl.h>
#include <string.h>
#include <unistd.h>
#include "labelshare.h"
#ifndef LR_PATH
#define LR_PATH PJ_LS_PATH
#endif
#define LR_OLD_NS 1000000000LL /* nothing new for so long: Phrase Pilot is gone, or it writes to another file by now */
static const pj_labelshare *labels(int64_t now) /* NULL: none */
{
    static pj_labelshare good, a, b;
    static int fd = -1;
    static int64_t next;
    if (fd < 0) {
        if (now < next) return NULL;
        next = now + LR_OLD_NS;
        if ((fd = open(LR_PATH, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK)) < 0) return NULL;
        memset(&good, 0, sizeof good);
    }
    if (pread(fd, &a, sizeof a, 0) != (ssize_t)sizeof a || pread(fd, &b, sizeof b, 0) != (ssize_t)sizeof b || b.magic != PJ_LS_MAGIC || b.size != sizeof b || b.beat_ns <= 0 || b.beat_ns > now + 10000000LL || now - b.beat_ns > LR_OLD_NS) {
        close(fd), fd = -1;
        return NULL;
    }
    good.magic = b.magic, good.size = b.size, good.beat_ns = b.beat_ns;
    for (int i = 0; i < 4; i++) if (!(a.d[i].seq & 1) && !memcmp(&a.d[i], &b.d[i], sizeof a.d[i])) good.d[i] = b.d[i];
    for (int i=0; i<4; i++) good.d[i].words[39] = good.d[i].suffix[15] = 0;
    return &good;
}
#endif
