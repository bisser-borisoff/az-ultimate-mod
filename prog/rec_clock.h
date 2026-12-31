/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef NS_REC_CLOCK_H
#define NS_REC_CLOCK_H
#include "core_settings.h"
/* The core 1.2.9 pure readers (az-mods-2/src/azmod). No process-wide TZ. */
#include "core/clock_set.h"
#include <sys/stat.h>
typedef struct {
    int on, h24, seconds, valid, utc, same_boot;
    struct ctz zone;
    struct cs_rec manual;
} rec_clock;
static inline void rec_set_zone(rec_clock *c, const char *name)
{
    c->valid = 0;
    if (*name == '/' || strstr(name, "..")) return;
    c->utc = !*name || !strcmp(name, "Etc/UTC") || !strcmp(name, "UTC");
    char path[192];
    snprintf(path, sizeof path, "/usr/share/zoneinfo/%s", *name ? name : "Etc/UTC");
    FILE *f = fopen(path, "rbe");
    if (!f) return;
    static unsigned char data[65536];
    size_t n = fread(data, 1, sizeof data, f);
    c->valid = !ferror(f) && n && n < sizeof data && !ctz_parse(data, n, &c->zone);
    fclose(f);
}
static inline void rec_refresh(rec_clock *c)
{
    core_settings s;
    *c = (rec_clock){0};
    if (!core_settings_read(&s) || !s.clock) return;
    c->on = 1, c->h24 = s.h24, c->seconds = s.seconds;
    rec_set_zone(c, s.zone);
    FILE *f = fopen("/home/root/settings/azmod-clock-set","rbe");
    if (!f) return;
    struct stat st;
    char data[CS_REC_MAX];
    size_t n = fread(data, 1, sizeof data, f);
    if (!ferror(f) && n < sizeof data && !fstat(fileno(f), &st))
        cs_rec_parse(data, n, st.st_mtime, &c->manual);
    fclose(f);
    if (!c->manual.has || !c->manual.boot[0]) return;
    if ((f = fopen("/proc/sys/kernel/random/boot_id","re"))) {
        c->same_boot = fread(data,1,CS_BOOT_LEN,f) == CS_BOOT_LEN &&
                       !memcmp(data,c->manual.boot,CS_BOOT_LEN);
        fclose(f);
    }
}
static inline void rec_format(const rec_clock *c, int64_t now, int sync, int64_t boot, char out[20])
{
    int64_t shown;
    int32_t off;
    *out = 0;
    if (!c->on || !c->valid || !cs_shown(sync, &c->manual, c->same_boot, now, boot, &shown) ||
        ctz_offset(&c->zone, shown, &off)) return;
    ctz_format(out, 20, shown, off, c->h24, c->seconds);
    if (c->utc) strcat(out, " UTC");
}
#endif
