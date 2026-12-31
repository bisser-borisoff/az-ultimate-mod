/* SPDX-License-Identifier: GPL-3.0-only
 *
 * panel_track: whether the deck's Beat FX panel is open, from where touches land. The core
 * does not expose the panel's state; a tap on the collapsed tab opens it and a tap on the
 * open panel's handle closes it. Each tap sets the state outright (never toggles), so a
 * wrong guess corrects itself at the next tap on either spot.
 */
#ifndef BEATFX_PANEL_TRACK_H
#define BEATFX_PANEL_TRACK_H

enum { PT_UNKNOWN = -1, PT_CLOSED = 0, PT_OPEN = 1 };

/* dy: how much lower the tab and the handle sit in the current view (0, or DECK4_DY on 4 DECK). */
int pt_on_touch(int state, int x, int y, int dy);

/* 1 for a landing on the tab or the handle in either layout (2 DECK or 4 DECK), else 0. */
int pt_in_zones(int x, int y);

#endif
