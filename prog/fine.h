/* SPDX-License-Identifier: GPL-3.0-only
 * The look (the mod's row "Look"): 0 "Current", as in 0.12.5; 1 "Finer" (b.sr, 2026-12-27: "a little closer to professional"; docs/az-mods-2/fine-2026-12-27, F-1): smaller corners,
 * thinner frames, less shine, standing numbers in their digits' own widths. Read from the shared page once, before the first picture: the mod starts the program anew for the other one.
 * The BEAT FX tab is the same in both. FINE(now, finer) */
#ifndef NS_FINE_H
#define NS_FINE_H
__attribute__((weak)) int ns_look; /* one for the whole program, whichever of its parts a test is built from */
#define FINE(now, finer) (ns_look ? (finer) : (now))
#endif
