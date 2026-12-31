/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef NS_PILOT_H
#define NS_PILOT_H
#include "azmod-mod.h"
#include "tabwatch.h"
#include "shared.h"

/* Screen-only tests include next-screen.c and supply no Pilot or firmware. */
#ifdef NS_PILOT
int pilot_init(const az_core_v1 *, ns_shared *, tw_watch *, az_surface *);
void pilot_end(void);
void pilot_cover(void);
void pilot_switch(ns_contact);
void pilot_tick(int layout, int info, int covered);
void pilot_deck(int deck, int what);
void pilot_frame(int bus, unsigned char *f, int n);
int pilot_watching(void);
unsigned pilot_event(int deck);
void pilot_sampled(int deck, unsigned event);
void pilot_screen(int up);
void pilot_pad_change(int deck);
void pilot_grid(int d, uintptr_t ls);
void pilot_objects(us_read_fn, void *, const uintptr_t units[4]);
void pilot_fourth(az_draw *, az_rect);
#else
static inline int pilot_init(const az_core_v1 *c, ns_shared *s, tw_watch *w, az_surface *a)
{ (void)c; (void)s; (void)w; (void)a; return 1; }
static inline void pilot_cover(void) {}
static inline void pilot_switch(ns_contact c) { (void)c; }
static inline void pilot_tick(int l,int i,int u) { (void)l; (void)i; (void)u; }
static inline void pilot_deck(int d,int w) { (void)d; (void)w; }
static inline void pilot_frame(int b,unsigned char *f,int n) { (void)b; (void)f; (void)n; }
static inline unsigned pilot_event(int d) { (void)d; return 0; }
static inline void pilot_sampled(int d,unsigned e) { (void)d; (void)e; }
static inline void pilot_pad_change(int d) { (void)d; }
static inline void pilot_screen(int up) { (void)up; }
static inline int pilot_watching(void) { return 0; }
static inline void pilot_grid(int d,uintptr_t ls) { (void)d; (void)ls; }
static inline void pilot_objects(us_read_fn r,void *c,const uintptr_t u[4]) { (void)r; (void)c; (void)u; }
static inline void pilot_fourth(az_draw *d,az_rect a) { (void)d; (void)a; }
#endif
#endif
