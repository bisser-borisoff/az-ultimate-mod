/* SPDX-License-Identifier: GPL-3.0-only
 * A small JPEG reader for the covers on a stick: what rekordbox writes there, baseline with 8 bits, grey or Y Cb Cr. The file may be anybody's: it
 * reads only inside the bytes given, makes no more memory than JP_MAX x JP_MAX x 3 bytes, and gives up on anything it does not know (progressive,
 * arithmetic, 12 bits, CMYK). Tried with broken files under the sanitizers: tests/test_jpeg.c. */
#ifndef NS_JPEG_H
#define NS_JPEG_H
#include <stddef.h>
#include <stdint.h>
#define JP_MAX 1024            /* pixels a side */
#define JP_FILE (2 << 20)      /* bytes: a larger file is not read at all */
/* the picture as 0x00RRGGBB, w x h, malloc'd; NULL: none. A file that ends too early gives what was there, the rest grey, if at least half of it was */
uint32_t *jpeg_read(const uint8_t *d, size_t len, int *w, int *h);
#endif
