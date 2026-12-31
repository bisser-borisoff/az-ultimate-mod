/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef PILOT_SETTINGS_H
#define PILOT_SETTINGS_H
#include "menupage.h"
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <sys/stat.h>

/* The reader resolves the same stick as the core. Never take settings from
 * a second music stick. Plain row values take precedence in either order. */
typedef struct { int value[MS_LABEL+1]; unsigned seen; } pilot_settings;
static int pilot_settings_read(const char *assets, pilot_settings *out)
{
    const char *suffix = "/community-mods/next-screen/assets";
    const char *end = assets ? strstr(assets, suffix) : NULL;
    if (!end || end - assets > 480) return 0;
    const char *tail = end+strlen(suffix);
    while (*tail=='/') ++tail;
    if (*tail) return 0;
    char path[512], line[512];
    snprintf(path, sizeof path, "%.*s/azmods.cfg", (int)(end-assets), assets);
    char root[512];
    snprintf(root,sizeof root,"%.*s",(int)(end-assets),assets);
    struct stat before, after;
    if (stat(root,&before)) return 0;
    FILE *f = fopen(path, "re");
    unsigned rows = 0;
    out->seen = 0;
    if (!f) return errno == ENOENT && !stat(assets,&after) && before.st_dev==after.st_dev &&
                   !stat(root,&after) && before.st_dev==after.st_dev && before.st_ino==after.st_ino;
    while (fgets(line, sizeof line, f)) {
        char key[64], tail;
        int v;
        if (sscanf(line, " phrase-pilot:%63[a-z.-] = %1d %c", key, &v, &tail) != 2) continue;
        int cfg = !strncmp(key, "cfg.", 4);
        for (int i = 0; i <= MS_LABEL; i++) {
            if (strcmp(key + 4*cfg, MP_SETTINGS[i].key) || v < 0 || v >= MP_SETTINGS[i].nchoices) continue;
            unsigned bit = 1u << i;
            if (cfg && (rows & bit)) continue;
            if (!cfg) rows |= bit;
            out->value[i] = v;
            out->seen |= bit;
        }
    }
    int ok = !ferror(f);
    fclose(f);
    return ok && !stat(root,&after) && before.st_dev==after.st_dev && before.st_ino==after.st_ino;
}
#endif
