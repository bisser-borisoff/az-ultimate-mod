/* SPDX-License-Identifier: GPL-3.0-only */
#include "panel_track.h"

#include "geometry.h"

int pt_on_touch(int state, int x, int y, int dy)
{
    y -= dy;
    if (x >= TAB_TOUCH_X0 && y >= TAB_Y0 && y <= TAB_Y1) return PT_OPEN;
    if (x >= HANDLE_X0 && x <= HANDLE_X1 && y >= HANDLE_Y0 && y <= HANDLE_Y1) return PT_CLOSED;
    return state;
}

int pt_in_zones(int x, int y)
{
    return pt_on_touch(PT_UNKNOWN, x, y, 0) != PT_UNKNOWN || pt_on_touch(PT_UNKNOWN, x, y, DECK4_DY) != PT_UNKNOWN;
}
