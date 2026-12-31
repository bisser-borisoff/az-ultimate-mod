/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef NS_STEM_TRACE_H
#define NS_STEM_TRACE_H
#include "logfiles.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

/* One writer per file. Fixed-width lines can be sorted by monotonic
 * time alongside the existing blink log. No file I/O in GL. */
enum { STEM_EVENTS=256, STEM_LINE=80 };
typedef struct { int64_t now, checked; int deck; const char *why; } stem_event;
static inline void stem_write(const char *path, unsigned *slot, stem_event e)
{
#ifdef NS_RELEASE
    (void)path; (void)slot; (void)e;
#else
    char line[STEM_LINE];
    int n=snprintf(line,sizeof line,"%lld D%d %s age_us=%lld",
        (long long)(e.now/1000000),e.deck+1,e.why,
        e.checked ? (long long)((e.now-e.checked)/1000) : -1LL);
    if (n<0 || n>=STEM_LINE) return;
    memset(line+n,' ',sizeof line-n);
    line[STEM_LINE-1]='\n';
    int fd=ns_log_open(path);
    if (fd<0) return;
    if (!*slot && ftruncate(fd,0)) { close(fd); return; }
    if (pwrite(fd,line,sizeof line,(*slot%STEM_EVENTS)*STEM_LINE)==STEM_LINE) ++*slot;
    close(fd);
#endif
}
#endif
