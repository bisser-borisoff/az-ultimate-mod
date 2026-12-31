/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef NS_LOGLINKS_H
#define NS_LOGLINKS_H
#include "logfiles.h"

/* symlink is exclusive, including for a dangling alias. A Reload starts
 * the deck program again in the same boot: our own link, with our own
 * file behind it, is taken up again. Nothing else that exists is touched. */
static inline unsigned long long ns_log_link(const char *target,const char *alias)
{
    struct stat st,own;
    int linked=0;
    if (!lstat(alias,&st)) {
        char to[128];
        ssize_t n=readlink(alias,to,sizeof to);
        if (n!=(ssize_t)strlen(target) || memcmp(to,target,(size_t)n) || st.st_uid!=geteuid()) return 0;
        linked=1;
        if (!lstat(target,&st)) {
            if (!ns_log_private(&st)) return 0;
            ns_files.device=st.st_dev;
            return st.st_ino;
        }
    } else if (errno!=ENOENT) return 0;
    /* A build from before the links left its log with this mode, and
     * perhaps with file names in it. */
    else if (strcmp(target,NS_START_LOG) && !lstat(target,&st) && S_ISREG(st.st_mode) && st.st_uid==geteuid() &&
             st.st_nlink==1 && (st.st_mode & 07777)==0644) unlink(target);
    int fd=open(target,O_WRONLY|O_CLOEXEC|O_NOFOLLOW|O_CREAT|O_EXCL,0600);
    if (fd<0) return 0;
    unsigned long long inode=0;
    if (!fstat(fd,&own) && ns_log_private(&own) && !lstat(target,&st) &&
        st.st_dev==own.st_dev && st.st_ino==own.st_ino && (linked || !symlink(target,alias))) {
        ns_files.device=own.st_dev;
        inode=own.st_ino;
    }
    close(fd);
    return inode;
}
static inline void ns_log_links(void)
{
    static const char *const alias[NS_NLOG]={
        "/tmp/azmod-next-screen.log", "/tmp/azmod-next-screen-stat.log",
#ifndef NS_RELEASE
        "/tmp/azmod-next-screen-stem-feed.log", "/tmp/azmod-next-screen-stem-draw.log",
#endif
        "/tmp/azmod-next-screen-start.log"
    };
    if (ns_files.managed) return;
    ns_files.managed=1;
    for(int i=0;i<NS_NLOG;i++) ns_files.inode[i]=ns_log_link(ns_paths[i],alias[i]);
}
/* The companion can be absent, its log can be mid-compaction, and the
 * core can have logging off. One UI writer, one short line per start. */
static inline void ns_start_log(const char *reason)
{
    /* A missed visit can become a successful one later. Keep one fixed
     * slot for this start, even across a power cut or a Reload. */
    static off_t slot=-1;
    static const char *last;
    if (!ns_files.managed || reason==last) return;
    last=reason;
    int fd=ns_log_open(NS_START_LOG);
    if (fd<0) return;
    char line[32];
    int n=snprintf(line,sizeof line,"welcome %-16.16s\n",reason);
    if (slot<0) slot=lseek(fd,0,SEEK_END);
    if (slot>=0 && slot<=16384-n && pwrite(fd,line,n,slot)!=n) slot=16384;
    close(fd);
}
#endif
