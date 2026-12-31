/* SPDX-License-Identifier: GPL-3.0-only
 * pos_map.h: where EP147 (XDJ-AZ fw 2.00, md5 8daa1de5...) keeps each deck's playing position. Read only: the mod in its own process (deckplace.h), tools/posprobe from another.
 * Everything starts at one fixed global, no heap search; each step is an object whose vtable word is known. How it was found: docs/az-mods-2/position-source/notes.md.
 * Never call EP147's own reader of it (0x15590f0): it holds a picture's lock, and the audio thread may then leave out an update. */
#ifndef POS_MAP_H
#define POS_MAP_H
#include <stdint.h>
#define PM_EP_MD5   "8daa1de55d7328f458f6d855cdc3cdde"
#define PM_EP_SIZE  62461736ll
#define PM_APP      0x40428f0ull  /* juce::JUCEApplicationBase::appInstance -> EP147Application */
#define PM_VT_APP   0x2cda800ull
#define PM_APP_COMBO 0xe0         /* -> combo_system::ComboSystem */
#define PM_VT_COMBO 0x293f1a0ull
#define PM_COMBO_AS 0xd0          /* -> combo_system::AudioSystem */
#define PM_VT_AS    0x293eb78ull
#define PM_AS_NODES 0x158         /* -> the graph's nodes (juce::ReferenceCountedArray) */
#define PM_AS_NNODES 0x168        /* s32 their count: 15 */
#define PM_VT_NODE  0x34df2e8ull
#define PM_NODE_PROC 0x28         /* -> the processor; four of them are dj_player::DjPlayerUnit */
#define PM_VT_UNIT  0x2bf2348ull
#define PM_UNIT_ST  0x1a0         /* -> dj_player::UnitStateServer */
#define PM_VT_ST    0x2bf49b8ull
#define PM_ST_DECK  0x1f18        /* u32 0..3 */
#define PM_ST_INDEX 0x1f08        /* u32 which of the two pictures is the last one */
#define PM_ST_COUNT 0x1f10        /* u64 how many have been made: one per block of 64 samples */
#define PM_SLOT(i)  (0x18 + (i) * 0xf78)
#define SL_COUNT    0x000         /* u64: this picture's own number */
#define SL_STATE    0x008
#define SL_LOCK     0xf70         /* s32: -1 while it is written, > 0 while EP147's own readers hold it */
/* in the state */
#define PS_POS      0x038         /* s64 the playing position in 44.1 kHz samples; INT64_MAX: no track */
#define PS_FADER    0x070         /* f32 the tempo fader: .13 = +13 % */
#define PS_SPEED    0x090         /* f32 the speed now, below 0 backwards */
#define PS_SLIP_ON  0xcf3         /* u8 */
#define PS_SLIP_POS 0xd10         /* s64 where the track goes on under a slip, else PS_POS */
/* the ALSA thread */
#define PM_AS_ADM   0x1c0         /* -> juce::AudioDeviceManager; one of its first words -> ALSAAudioIODevice */
#define PM_VT_ALSA  0x32255f8ull
#define PM_ALSA_THREAD 0x30       /* in the device */
#define AT_RATE     0x190         /* f64 */
#define AT_BLOCK    0x198         /* s32 */
#define AT_OUT      0x258         /* -> the output stream */
#define AO_CHANNELS 0x14          /* s32 */
#define AO_LATENCY  0x18          /* s32 (periods - 1) * period */
#define AO_XRUNS    0x1c          /* s32 how often the output ran dry */
#endif
