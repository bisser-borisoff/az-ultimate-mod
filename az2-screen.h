/* SPDX-License-Identifier: GPL-3.0-only */
/* az2-screen.h: AZ2 (our fork, not in the official core): a mod whose window covers the stock WAVEFORM
 * screen asks the core to keep EP147 from painting what lies under it. Found with
 * dlsym(RTLD_DEFAULT, "az2_screen"); no such function: an official core, the mod works as before.
 * Not part of az_core_v1 on purpose, so that struct stays the official one. */
#ifndef AZ2_SCREEN_H
#define AZ2_SCREEN_H
#include "azmod-mod.h" /* az_rect */
#define AZ2_SCREEN_ABI 1
#define AZ2_LEASE_MAX_MS 1000
enum {              /* what */
    AZ2_BACK = 0,   /* give the stock screen back now (call it BEFORE hiding or shrinking the window) */
    AZ2_KEEP = 1,   /* our window covers `cover`, its picture is alive: keep it so for lease_ms */
    AZ2_LOST = 2,   /* as BACK, because the picture stopped: three of these in 10 minutes lock it */
    AZ2_UNLOCK = 3, /* the user switched it on again */
};
enum {              /* what comes back */
    AZ2_REFUSED = -1,
    AZ2_OPEN = 0,
    AZ2_PROVING = 1, /* asked for, the next stock paint decides */
    AZ2_CLOSED = 2,
    AZ2_RETURNING = 3,
    AZ2_LOCKED = 4,
    AZ2_ASIDE = 5, /* the deck shows something over its WAVEFORM screen: hide your window */
};
typedef struct {
    int abi, size;
    int what;
    unsigned long xid; /* shown with xwin_show by the same mod */
    int n;
    az_rect cover[2]; /* screen pixels, only what the window really hides */
    int lease_ms;     /* at most AZ2_LEASE_MAX_MS; runs out by itself */
} az2_screen_v1;
/* from tick() */
typedef int (*az2_screen_fn)(const char *id, const az2_screen_v1 *s);
#endif
