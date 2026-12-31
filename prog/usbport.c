/* SPDX-License-Identifier: GPL-3.0-only */
#include "usbport.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

int usbport_of_sysfs(const char *real)
{
    const char *h = real;
    while ((h = strstr(h, "/host")) != NULL && !(h[5] >= '0' && h[5] <= '9')) h++;
    if (!h) return 0;
    const char *b = h; /* the "/" before the interface, then the one before the device */
    while (b > real && *--b != '/') {}
    const char *a = b;
    while (a > real && *--a != '/') {}
    if (a == b || *a != '/' || b - a != 4) return 0;
    if (memcmp(a, "/1-1", 4) == 0 || memcmp(a, "/3-1", 4) == 0) return 1;
    if (memcmp(a, "/2-1", 4) == 0 || memcmp(a, "/4-1", 4) == 0) return 2;
    return 0;
}

int usbport_of_mount(const char *root, const char *mounts, const char *sysblock)
{
    FILE *f = fopen(mounts, "re");
    if (!f) return 0;
    char line[1024], dev[128], mp[512];
    int port = 0;
    while (!port && fgets(line, sizeof line, f)) {
        if (sscanf(line, "%127s %511s", dev, mp) != 2 || strncmp(dev, "/dev/", 5) != 0 || strcmp(mp, root) != 0) continue;
        char sys[256], real[PATH_MAX];
        if (snprintf(sys, sizeof sys, "%s/%s", sysblock, dev + 5) < (int)sizeof sys && realpath(sys, real)) port = usbport_of_sysfs(real);
    }
    fclose(f);
    return port;
}
