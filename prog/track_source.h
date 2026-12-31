/* SPDX-License-Identifier: GPL-3.0-only
 * One implementation of the TrackID, mount, path and PPTH checks.
 * Each process supplies track_files() and owns its reader/cache. */
static int track_files(const idx_entry *, ns_track *, nt_io *);
/* a big file, in pieces with a sleep between (pace), so that it does not fill the memory bus while the waves are drawn */
#define PIECE (128 << 10)
static inline int rdbig(int fd, uint8_t *buf, size_t n, nt_io *io)
{
    for (size_t k = 0; k < n; k += PIECE) {
        if (k && io->pace) io->pace(0);
        if (io->cancel && io->cancel()) return -1;
        if (track_read(&fd, k, buf + k, n - k < PIECE ? n - k : PIECE)) return -1;
    }
    return 0;
}
/* Keep the checked descriptor. -1 absent or broken, -2 a conflicting path.
 * Only Browse can use a 2EX without its own path (older exports). */
static int analysis_open(const idx_entry *e, const char *ext, uint64_t *size, char *path, nt_io *io)
{
    char p[IDX_ROOT_MAX + 64];
    io->file = (struct stat){ 0 };
    if (idx_file(e, ext, p, sizeof p)) return -1;
    int fd = plain_open(p);
    if (fd < 0) return -1;
    if (!fstat(fd, &io->file) && io->file.st_size > 0) {
        *size = (uint64_t)io->file.st_size;
        if (anlz_ppth(track_read, &fd, *size, path, IDX_PATH_MAX) > 0) {
            if (idx_matches(e, path)) return fd;
            close(fd);
            return -2;
        }
        if (!e->source && !strcmp(ext, "2EX")) return fd;
    }
    close(fd);
    return -1;
}
/* Capture mount instances, not directory names left behind after eject.
 * Only direct children. EP147 also mounts streaming caches below them.
 * Non-deck fixtures supply a directory tree instead of a mount table. */
void nt_mounts(nt_media *m, const char *base)
{
    *m = (nt_media){ 0 };
    const size_t n = strlen(base);
    FILE *f = !strcmp(base, "/media/usb") ? fopen("/proc/self/mountinfo", "re") : NULL;
    DIR *d = strcmp(base, "/media/usb") ? opendir(base) : NULL;
    if (!d && !f) return;
    char line[4096], root[IDX_ROOT_MAX];
    unsigned mount = 0;
    for (;;) {
        if (f) {
            if (!fgets(line, sizeof line, f)) { if (ferror(f)) m->incomplete = 1; break; }
            if (!strchr(line, '\n')) {
                m->incomplete = 1;
                while (fgets(line, sizeof line, f) && !strchr(line, '\n')) {}
                continue;
            }
            char end;
            if (sscanf(line, "%u %*u %*s %*s %191s%c", &mount, root, &end) != 3 || end != ' ') {
                m->incomplete = 1;
                continue;
            }
            if (strncmp(root, base, n) || root[n] != '/' || strchr(root + n + 1, '/')) continue;
        } else {
            errno = 0;
            struct dirent *e = readdir(d);
            if (!e) { if (errno) m->incomplete = 1; break; }
            if (*e->d_name == '.') continue;
            if (snprintf(root, sizeof root, "%s/%s", base, e->d_name) >= (int)sizeof root) { m->incomplete = 1; continue; }
        }
        struct stat st;
        if (m->n == IDX_ROOTS) { m->incomplete = 1; break; }
        if (stat(root, &st)) { m->incomplete = 1; continue; }
        if (!S_ISDIR(st.st_mode)) continue;
        nt_root *r = &m->root[m->n++];
        strcpy(r->dir, root);
        r->dev = st.st_dev, r->ino = st.st_ino, r->mount = mount;
        r->port = usbport_of_mount(root, "/proc/mounts", "/sys/class/block");
    }
    if (f) fclose(f);
    if (d) closedir(d);
}
static int mounted(const nt_root *r)
{
    struct stat st;
    if (stat(r->dir, &st)) return -1;
    if (r->dev != (uint64_t)st.st_dev || r->ino != (uint64_t)st.st_ino) return 0;
    if (!r->mount) return 1;
    nt_media m;
    nt_mounts(&m, "/media/usb");
    for (int i = 0; i < m.n; i++)
        if (!strcmp(r->dir, m.root[i].dir)) return r->mount == m.root[i].mount;
    return !m.n || m.incomplete ? -1 : 0;
}
/* 01 00 00 00 02 01 01 00 is the local USB1 library in both captures.
 * Do not infer USB2, or map another player's track to a local number.
 * With two sticks require the core's path for this full TrackID. */
const nt_root *nt_source(const nt_media *m, const ns_order *p)
{
    if (p->oversized || !p->tid.id || (p->phase != ID_TRACK && p->phase != ID_ROW)) return NULL;
    if (p->phase == ID_TRACK && p->file[0]) {
        for (int i = 0; i < m->n; i++) {
            size_t n = strlen(m->root[i].dir);
            if (!strncmp(p->file, m->root[i].dir, n) && p->file[n] == '/') return &m->root[i];
        }
        return NULL;
    }
    /* A failed stat of USB1 cannot make an unknown port USB1. */
    if (m->n != 1 || (m->incomplete && m->root[0].port != 1)) return NULL;
    return p->tid.media == 0x0001010200000001ULL && m->root[0].port != 2 ? &m->root[0] : NULL;
}
/* This core caches paths in char[300]. A saturated answer identifies
 * the mount, never the missing suffix. Require the exact ID's complete
 * export path, a matching prefix and the analysis check on that path. */
static int source_path(const nt_root *r, const ns_order *p, const char *source)
{
    if (!p->file[0]) return 1;
    const char *path = p->file + strlen(r->dir);
    if (strlen(p->file) == 299 && strlen(source) > strlen(path) && !strncmp(source, path, strlen(path))) {
        struct stat st;
        if (!lstat(p->file, &st)) {
            if (S_ISDIR(st.st_mode)) return 1;
        } else if (errno == ENOENT || errno == EILSEQ) return 1;
    }
    return idx_same(r->dir, path, source);
}
int nt_verify(const nt_media *m, const ns_order *p, const ns_track *t)
{
    const nt_root *r = nt_source(m, p);
    if (!r) return -1;
    if (strcmp(r->dir, t->root)) return 0;
    const int ok = mounted(r);
    return ok == 1 ? source_path(r, p, t->td.ppth) : ok;
}
int nt_bound(const nt_media *m, const ns_order *p, const ns_track *t)
{
    return nt_verify(m, p, t) == 1;
}
int nt_same_file(const struct stat *a, const struct stat *b)
{
#ifdef __APPLE__
    const struct timespec x = a->st_mtimespec, y = b->st_mtimespec;
#else
    const struct timespec x = a->st_mtim, y = b->st_mtim;
#endif
    return a->st_dev == b->st_dev && a->st_ino == b->st_ino && a->st_size == b->st_size &&
           x.tv_sec == y.tv_sec && x.tv_nsec == y.tv_nsec;
}
/* Read one export in bounded pieces. No retained buffer after eject. */
static int load_path(const char *, const char *, uint64_t, const char *, ns_track *, nt_io *);
static int exact(const nt_root *r, const ns_order *p, ns_track *t, nt_io *io)
{
    char name[320];
    struct stat st, after;
    int fd = -1;
    for (int k = 0; k < 2 && fd < 0; k++) {
        snprintf(name, sizeof name, "%s/%sPIONEER/rekordbox/export.pdb", r->dir, k ? "." : "");
        fd = plain_open(name);
    }
    if (fd < 0) return -1;
    if (fstat(fd, &io->file) || io->file.st_size <= 0 || io->file.st_size >= PDB_LIMIT) { close(fd); return -1; }
    st = io->file;
    const size_t size = (size_t)st.st_size;
    pdb_track tr = { .id = p->tid.id };
    pdb_info info;
    char source[IDX_PATH_MAX];
    const int found = pdb_source_fd(fd, size, &tr, &info, source, io->pace, io->cancel);
    close(fd);
    if (!found || (io->cancel && io->cancel()) || source_path(r, p, source) != 1) return -1;
    if (!*tr.rel) memset(t,0,sizeof *t);
    const int rc = *tr.rel ? load_path(r->dir, tr.rel, tr.path, source, t, io) : 1;
    if (stat(name, &after) || !nt_same_file(&st, &after)) {
        nt_free(t);
        return -1;
    }
    strcpy(t->td.ppth, source); /* verified spelling for late paths and donors */
    t->info = info, t->usb = r->port;
    strcpy(t->root, r->dir);
    key_camelot(info.key, t->key, sizeof t->key);
    return rc;
}
int nt_read(const nt_media *m, const ns_order *p, ns_track *t, nt_io *io)
{
    const nt_root *r = nt_source(m, p);
    if (!r || mounted(r) != 1) return -2;
    const int rc = exact(r, p, t, io ? io : &(nt_io){ 0 });
    if ((io && io->cancel && io->cancel()) || mounted(r) != 1) { nt_free(t); return -2; }
    return rc;
}
int nt_load(const char *root, const char *rel, uint64_t path_hash, ns_track *t, void (*pace)(int))
{
    return load_path(root, rel, path_hash, NULL, t, &(nt_io){ .pace = pace, .spare = 1 });
}
static int load_path(const char *root, const char *rel, uint64_t path_hash, const char *source, ns_track *t, nt_io *io)
{
    memset(t, 0, sizeof *t);
    idx_entry e = { .root = root, .rel = rel, .path_hash = path_hash, .source = source };
    if (!*rel || strlen(rel) >= 24 || strlen(root) >= IDX_ROOT_MAX || idx_usbanlz(root, e.usbanlz, sizeof e.usbanlz)) return -1;
    return track_files(&e, t, io);
}
void nt_grid_release(ns_track *t)
{
    /* Stream snapshots pin the long grid and its tempo runs together. */
    if (!t->td.extra || !--t->td.extra->refs) {
        free(t->td.extra);
        free(t->tempo);
    }
    t->td.extra = NULL, t->tempo = NULL;
    t->grid = t->ntempo = t->td.nbeats = 0;
    t->bpm = t->solo = 0;
}
void nt_free(ns_track *t) { nt_grid_release(t), free(t->grid_build), free(t->rgb), free(t->pwv5), free(t->pwv3), free(t->avg), free(t->voc), free(t->voc_r), memset(t, 0, sizeof *t); }
