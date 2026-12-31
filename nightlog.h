/* SPDX-License-Identifier: GPL-3.0-only
 * One bounded, chronological file per boot, even across a renderer
 * restart. Keep the beginning and the recent tail together for USB. */
#ifndef NS_NIGHTLOG_H
#define NS_NIGHTLOG_H
#include "loglinks.h"
#include <stdarg.h>
#include <stdatomic.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
enum { NL_CAP=256*1024, NL_KEEP=32*1024, NL_TAIL=128*1024, NL_LINE=4096 };
static _Atomic long g_logged;
static int ns_log_trim(int fd, off_t size)
{
    static const char gap[]="... older entries removed ...\n";
    static char tail[NL_TAIL];
    /* The first full line ending at or beyond NL_KEEP is stable even
     * across subsequent compactions. No split lines at either end. */
    if (size>NL_CAP || pread(fd,tail,NL_LINE,NL_KEEP-1)!=NL_LINE) return -1;
    char *start=memchr(tail,'\n',NL_LINE);
    if (!start) return -1;
    off_t pos=NL_KEEP+(start-tail);
    if (pread(fd,tail,sizeof tail,size-NL_TAIL)!=NL_TAIL) return -1;
    char *cut=memchr(tail,'\n',sizeof tail);
    if (!cut) return -1;
    size_t n=sizeof tail-(size_t)(++cut-tail);
    if (pwrite(fd,gap,sizeof gap-1,pos)!=sizeof gap-1) return -1;
    pos+=sizeof gap-1;
    if (pwrite(fd,cut,n,pos)!=(ssize_t)n || ftruncate(fd,pos+n)) return -1;
    return (int)(pos+n);
}
static void say(const char *fmt, ...)
{
    static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
    char line[NL_LINE];
    va_list ap;
    va_start(ap,fmt);
    int n=vsnprintf(line,sizeof line,fmt,ap);
    va_end(ap);
    if (n<0) return;
    if (n>=NL_LINE) n=NL_LINE-1;
    line[n++]='\n';
    pthread_mutex_lock(&lock);
    int fd=ns_log_open(NS_LOG);
    if (fd>=0) {
        off_t end=lseek(fd,0,SEEK_END);
        if (end>NL_CAP-n) end=ns_log_trim(fd,end);
        if (end>=0 && pwrite(fd,line,(size_t)n,end)==n) g_logged+=n;
        close(fd);
    }
    pthread_mutex_unlock(&lock);
}
static int ns_stat_write(const char *s)
{
    /* Keep the same inode. Publish one short sample in a single write. */
    int fd=ns_log_open(NS_STAT);
    if (fd<0) return 0;
    size_t n=strlen(s);
    int ok=pwrite(fd,s,n,0)==(ssize_t)n && !ftruncate(fd,(off_t)n);
    close(fd);
    return ok;
}
#endif
