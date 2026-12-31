/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef PILOT_DISPLAY_H
#define PILOT_DISPLAY_H
#include "label.h"
#include <string.h>
/* Only the face changes. Keep the engine's full reason for its tests/log. */
static inline const char *reason_word(const char *w)
{
    static const struct { const char *longer, *shorter; } words[] = {
        {LBT_FIRST,"First"}, {LBT_LAST,"Last"}, {LBT_LOOP,"Loop"}, {LBT_NOANALYSIS,"Unanalysed"},
        {LBT_NOTRACK,"Empty"}, {LBT_NOTREADY,"Wait"}, {LBT_OFF,"Off"}, {LBT_MISSED,"Missed"},
        {LBT_SEARCHOFF,"Off"}, {LBT_NOPLAYING,"Stopped"}, {LBT_NOMASTER,"Master?"},
        {LBT_NA,"Unavailable"}, {LBT_STARTMISSED,"Missed"}, {LBT_CUEUNKNOWN,"Cue?"},
        {LBT_READING,"Reading"}, {LBT_NOTFOUND,"Missing"}, {LBT_NOGRID,"Grid?"},
        {LBT_PASTGRID,"End"}, {LBT_NOBAR,"Bar?"}, {LBT_QLOOP,"Quantize"},
        {LBT_LOOPGRID,"Offbeat"}, {LBT_SHORTLOOP,"Short"}, {LBT_WAITLOOP,"Wait"},
        {LBT_SAMELOOP,"Same"}, {LBT_CUEARMED,"Armed"}
    };
    for (size_t i=0; i<sizeof words/sizeof words[0]; i++)
        if (!strcmp(w,words[i].longer)) return words[i].shorter;
    if (strstr(w,"not found")) return "Missing";
    if (strstr(w,"no grid")) return "Grid?";
    if (strstr(w,"no phrases")) return "Unanalysed";
    if (strstr(w,"no bar")) return "Bar?";
    if (strstr(w,"reading")) return "Reading";
    return "Wait";
}
#endif
