/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef NS_LOGFILES_H
#define NS_LOGFILES_H
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "shared.h"
#ifndef NS_STEM_TRACE
#define NS_STEM_TRACE "/dev/shm/next-screen.stem-"
#endif

/* Targets are all on the same /dev/shm. Only files created exclusively
 * by this module count, even if another file also has our uid and mode.
 * Pass identities through launch, never through an untrusted /tmp file. */
#define NS_START_LOG "/dev/shm/next-screen.start"
#ifdef NS_RELEASE
enum { NS_NLOG=3 }; /* no stem traces in a build for others */
#else
enum { NS_NLOG=5 };
#endif
static const char *const ns_paths[NS_NLOG]={
    NS_LOG, NS_STAT,
#ifndef NS_RELEASE
    NS_STEM_TRACE "feed", NS_STEM_TRACE "draw",
#endif
    NS_START_LOG
};
static struct {
    int managed;
    unsigned long long device, inode[5];
} ns_files;
static inline int ns_log_private(const struct stat *st)
{
    return S_ISREG(st->st_mode) && st->st_uid==geteuid() &&
        st->st_nlink==1 && (st->st_mode & 07777)==0600;
}
static inline int ns_log_matches(const struct stat *s,int i)
{
    return ns_log_private(s) && (!ns_files.managed ||
        (i<NS_NLOG && ns_files.inode[i] && ns_files.device==(unsigned long long)s->st_dev &&
         ns_files.inode[i]==s->st_ino));
}
static inline int ns_log_open(const char *path)
{
    const int flags=O_RDWR|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK;
    int i=0;
    while (i<NS_NLOG && strcmp(path,ns_paths[i])) i++;
    struct stat s;
    int fd;
    if (!lstat(path,&s)) {
        if (!ns_log_matches(&s,i)) return -1;
        fd=open(path,flags);
    } else {
        /* Standalone renderer (including the host replay tools). */
        if (ns_files.managed || errno!=ENOENT) return -1;
        fd=open(path,flags|O_CREAT|O_EXCL,0600);
    }
    if (fd<0) return -1;
    if (!fstat(fd,&s) && ns_log_matches(&s,i)) return fd;
    close(fd);
    return -1;
}
static inline const char *ns_log_arg(void)
{
    static char ids[112];
    if (!ns_files.managed) return NULL;
    snprintf(ids,sizeof ids,"logs=%llx,%llx,%llx,%llx,%llx",ns_files.device,
        ns_files.inode[0],ns_files.inode[1],ns_files.inode[2],ns_files.inode[3]);
    return ids;
}
static inline void ns_log_adopt(const char *ids)
{
    ns_files.managed=1;
    if (!ids || sscanf(ids,"logs=%16llx,%16llx,%16llx,%16llx,%16llx",&ns_files.device,
        &ns_files.inode[0],&ns_files.inode[1],&ns_files.inode[2],&ns_files.inode[3])!=5)
        memset(ns_files.inode,0,sizeof ns_files.inode);
}
#endif
