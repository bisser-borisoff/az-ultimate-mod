/* SPDX-License-Identifier: GPL-3.0-only
 * Whole BPM inside the mod (b.sr, 2026-12-28): with two decimals on the deck cards the tempo fader holds whole tempos a little (whole_bpm.h, tempo_ep.h, docs/whole-bpm.md).
 * One hook, TempoCtl::recompute, only where the bytes are the known ones; with one decimal every call goes straight to the stock code. Thanks to johnnycoombes for the study
 * of tempo-range, which found the function, its outputs and the deck's number. */
#ifndef NS_WHOLE_RUN_H
#define NS_WHOLE_RUN_H
#include <azmod-mod.h>
#include <stdint.h>
int wr_init(const az_core_v1 *core, const char *id); /* the last thing in init(): 1 the hook is there; 0 it is not, the log says why, and all else works */
void wr_deck(int deck);                              /* a load or an eject */
void wr_watch(void);                                 /* the watcher thread's, each 20 ms: whose grid it is, before the fader asks */
void wr_tick(int mode, int64_t t);                   /* the UI thread's: WB_OFF .. WB_STRONG */
int wr_ready(void);
unsigned wr_land(void);                              /* a bit for each deck where the fader lands on whole BPMs now: it is on, and the track's grid is a steady one */
#endif
