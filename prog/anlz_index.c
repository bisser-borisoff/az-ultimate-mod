/* SPDX-License-Identifier: GPL-3.0-only
 *
 * Locate one analysis and check the paths stored in its files. */
#include "anlz_index.h"
#include "anlz.h"
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

int idx_usbanlz(const char *root, char *out, size_t cap)
{
    static const char *const NAMES[] = { "PIONEER", ".PIONEER" };
    for (size_t i = 0; i < sizeof NAMES / sizeof NAMES[0]; i++) {
        struct stat st;
        int n = snprintf(out, cap, "%s/%s/USBANLZ", root, NAMES[i]);
        if (n > 0 && (size_t)n < cap && stat(out, &st) == 0 && S_ISDIR(st.st_mode)) return 0;
    }
    if (cap) out[0] = 0;
    return -1;
}

int idx_file(const idx_entry *e, const char *ext, char *out, size_t cap)
{
    int n = snprintf(out, cap, "%s/%s/ANLZ0000.%s", e->usbanlz, e->rel, ext);
    return n > 0 && (size_t)n < cap ? 0 : -1;
}

/* Resolve a differing spelling one component at a time. No symlink
 * or parent in an untrusted export can take this lookup off the stick. */
static int audio_stat(const char *root, const char *path, struct stat *st)
{
    int fd = open(root, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) return 0;
    char part[IDX_PATH_MAX];
    strcpy(part, path + 1);
    char *p = part, *q;
    while ((q = strchr(p, '/'))) {
        *q = 0;
        int next = openat(fd, p, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        close(fd);
        if (next < 0) return 0;
        fd = next, p = q + 1;
    }
    const int ok = !fstatat(fd, p, st, AT_SYMLINK_NOFOLLOW) && S_ISREG(st->st_mode);
    close(fd);
    return ok;
}
int idx_same(const char *root, const char *a, const char *b)
{
    if (*a != '/' || *b != '/' || !a[1] || !b[1] || strlen(a) >= IDX_PATH_MAX || strlen(b) >= IDX_PATH_MAX ||
        strstr(a, "/../") || strstr(b, "/../") || a[strlen(a)-1] == '/' || b[strlen(b)-1] == '/') return 0;
    if (!strcmp(a, b)) return 1;
    struct stat stick, x, y;
    if (stat(root, &stick) || !audio_stat(root, a, &x) || !audio_stat(root, b, &y)) return -1;
    return x.st_dev == stick.st_dev && x.st_dev == y.st_dev && x.st_ino == y.st_ino;
}
int idx_matches(const idx_entry *e, const char *ppth)
{
    return e->source ? idx_same(e->root, e->source, ppth) == 1 :
                       anlz_hash(ppth, strlen(ppth)) == e->path_hash;
}
