/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef PC_TEST
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../prog/view.h"
#include "native.h"
#include "usbport.h"
#include "grid.h"
#include "../prog/track_source.h"

/* No waveform columns or 2EX. The jump part needs only DAT and EXT.
 * The path checks and the decoders are the same as the screen's. */
static int track_files(const idx_entry *e, ns_track *t, nt_io *io)
{
    uint64_t size;
    char path[IDX_PATH_MAX];
    int fd = analysis_open(e, "DAT", &size, path, io);
    if (fd < 0) return -1;
    /* Pilot copies tracks by value. Its worker only owns inline beats. */
    int grid = track_dat_limit(fd, size, &t->td, TRACK_MAX_BEATS);
    close(fd);
    if (io->cancel && io->cancel()) return -1;
    if (grid < 0) return -4;
    fd = analysis_open(e, "EXT", &size, path, io);
    if (fd == -2) return -1;
    if (fd >= 0) {
        if (t->td.nbeats >= 2) track_ext(fd, size, &t->td);
        close(fd);
    }
    return 0;
}

static void yield_io(int unused) { (void)unused; usleep(1000); }
int pilot_read(const char *base, const ns_order *p, track_data *td, int *usb, int (*cancel)(void))
{
    static ns_track t;
    nt_media media;
    if (!p->gen || !p->ready || p->phase != ID_TRACK || !p->tid.media) return -1;
    nt_mounts(&media, base);
    nt_io io = { .pace = yield_io, .cancel = cancel };
    int rc = nt_read(&media, p, &t, &io);
    if (rc == -4) { *td = (track_data){0}; return -4; }
    if (rc == 1) return -3; /* verified row explicitly without analysis */
    if (rc) return -1;
    *td = t.td;
    *usb = t.usb;
    if (!grid_move(td->ms, td->nbeats, 0, td->moved)) return -2;
    return td->nphr ? 0 : -3;
}
#endif
