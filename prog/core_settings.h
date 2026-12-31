/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef NS_CORE_SETTINGS_H
#define NS_CORE_SETTINGS_H
#include <stdio.h>
#include <string.h>
#include <strings.h>
#ifndef CONF
#define CONF "/home/root/settings/azmod.conf"
#endif

typedef struct {
    int clock, h24, seconds, privacy, straight;
    char zone[128];
} core_settings;
/* The core replaces this file atomically. A failed refresh must not
 * clear an existing privacy choice or reuse yesterday's clock. */
static inline int core_settings_read(core_settings *out)
{
    FILE *f = fopen(CONF, "re");
    if (!f) return 0;
    core_settings s = {.privacy=-1};
    char line[514], key[64], value[512];
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, " %63[^= \t] = %511s", key, value) != 2) continue;
        int on = !strcasecmp(value,"on") || !strcmp(value,"1") || !strcasecmp(value,"true");
        if (!strcmp(key,"hide-track-title")) {
            if (on || !strcasecmp(value,"off") || !strcmp(value,"0") || !strcasecmp(value,"false")) s.privacy = on;
        }
        else if (!strcmp(key,"deck-order-4deck")) s.straight = on;
        else if (!strcmp(key,"overlay-clock")) s.clock = on;
        else if (!strcmp(key,"overlay-clock-24h")) s.h24 = on;
        else if (!strcmp(key,"overlay-clock-seconds")) s.seconds = on;
        else if (!strcmp(key,"clock.tz")) strcpy(s.zone, strlen(value) < sizeof s.zone ? value : "..");
    }
    const int ok = !ferror(f);
    fclose(f);
    if (ok) *out = s;
    return ok;
}
#endif
