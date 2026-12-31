/* SPDX-License-Identifier: GPL-3.0-only
 * One analysis folder, located by the library row. */
#ifndef PHRASE_ANLZ_INDEX_H
#define PHRASE_ANLZ_INDEX_H
#include <stddef.h>
#include <stdint.h>

#define IDX_ROOTS 4
#define IDX_ROOT_MAX 192
#define IDX_PATH_MAX 1024
typedef struct {
    const char *root, *rel, *source; /* full source path on a native read */
    uint64_t path_hash;              /* Browse knows its hash */
    char usbanlz[IDX_ROOT_MAX + 24];
} idx_entry;

int idx_usbanlz(const char *root, char *out, size_t cap);
int idx_file(const idx_entry *e, const char *ext, char *out, size_t cap);
/* Different spellings must identify one regular file on this stick.
 * 1 match, 0 proven mismatch, -1 unable to verify. */
int idx_same(const char *root, const char *a, const char *b);
int idx_matches(const idx_entry *e, const char *ppth);
#endif
