/* SPDX-License-Identifier: GPL-3.0-only
 * The mod's own hand on a stock button that the program holds down (shared.h: pr_down), for a program that was killed or stands still in the middle: one word to the X server's
 * XTEST over its socket. The program does the same by itself when it ends or crashes (prog/press.c); after a SIGKILL nobody else is left to do it. Blocks for 0.6 s at most: a thread of
 * its own */
#ifndef NS_LETGO_H
#define NS_LETGO_H
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>
#ifndef SOCK_CLOEXEC /* tests/hard on the Mac */
#define SOCK_CLOEXEC 0
#endif
static int lg_rd(int s, void *b, size_t n) { for (size_t k = 0; k < n;) { const ssize_t r = recv(s, (char *)b + k, n - k, 0); if (r <= 0) return 0; k += (size_t)r; } return 1; }
/* kind 1: where it is; 2: with the pointer away from the button first (640, y), so that it is no click. 1 = the X server has it */
static int lg_let_go(int kind, int y)
{
    struct sockaddr_un at = { .sun_family = AF_UNIX };
    const char *d = getenv("DISPLAY");
    snprintf(at.sun_path, sizeof at.sun_path, "/tmp/.X11-unix/X%d", d && d[0] == ':' ? atoi(d + 1) : 0);
    const int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (s < 0) return 0;
    const struct timeval tv = { 0, 200000 };
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv), setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    uint8_t h[12] = { 'l', 0, 11, 0 }, e[16] = { 98, 0, 4, 0, 5, 0, 0, 0, 'X', 'T', 'E', 'S', 'T' }, query[8] = { 38, 0, 2, 0 };
    uint8_t r[32], q[72], b[256];
    uint16_t n;
    int ok = 0;
    if (connect(s, (void *)&at, sizeof at) || send(s, h, 12, MSG_NOSIGNAL) != 12 || !lg_rd(s, r, 8) || r[0] != 1) goto out;
    memcpy(&n, r + 6, 2);
    /* QueryPointer on the first root is both a fence and proof of lift. */
    size_t root=0, size=(size_t)n*4;
    for (size_t off=0; off<size;) {
        const size_t m=size-off<sizeof b ? size-off : sizeof b;
        if (!lg_rd(s,b,m)) goto out;
        if (!off) {
            if (m<32 || !b[20]) goto out;
            root=32+(((unsigned)b[16]+((unsigned)b[17]<<8)+3)&~3u)+8*b[21];
            if (root+4>size) goto out;
        }
        if (root>=off && root<off+m) memcpy(query+4,b+(root-off),4);
        off+=m;
    }
    if (send(s, e, 16, MSG_NOSIGNAL) != 16 || !lg_rd(s, r, 32) || r[0] != 1 || !r[8]) goto out;
    memset(q, 0, sizeof q);
    q[0] = q[36] = r[9], q[1] = q[37] = 2, q[2] = q[38] = 9; /* FakeInput */
    q[4] = 6, q[24] = 640 & 255, q[25] = 640 >> 8, q[26] = (uint8_t)(y & 255), q[27] = (uint8_t)(y >> 8);
    q[40] = 5, q[41] = 1; /* ButtonRelease 1 */
    const uint8_t *from = kind == 1 ? q + 36 : q;
    const size_t len = kind == 1 ? 36 : 72;
    ok = send(s, from, len, MSG_NOSIGNAL) == (ssize_t)len && send(s, query, 8, MSG_NOSIGNAL) == 8 &&
         lg_rd(s,r,32) && r[0]==1 && r[2]==(kind==1 ? 3 : 4) && !r[3] && !(r[25]&1);
out:
    close(s);
    return ok;
}
#endif
