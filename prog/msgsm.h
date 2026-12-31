/* SPDX-License-Identifier: GPL-3.0-only
 * On WAVEFORM, wait MSG_GONE between a first and a confirming clear
 * look so that back-to-back boxes do not make our window dance. A short
 * gap can neither finish that wait nor start it over. Only failures of
 * WAVEFORM's own message walk get the old three-look cutoff.
 * The list reader already gates Browse. Its first verified clear wins. */
#ifndef NS_MSGSM_H
#define NS_MSGSM_H
#include <stdint.h>
#define MSG_GONE 150   /* ms */
#define MSG_BLIND 400
#define MSG_FAILS 3
enum { MSG_AWAY = -3, MSG_NOVIEW, MS_UNSURE, MS_NONE, MS_STRIP, MS_WHOLE };
typedef struct {
    int is, ever, fails, page; /* page: last observation was outside WAVEFORM */
    int64_t none, blind, last; /* first lower reading, first miss, last observation */
} msg_sm;
/* saw: what lies on the screen; error: the words of an error in a deck's field, "" none */
static inline int msg_step(msg_sm *m, int64_t now, int saw, const char *error)
{
    if (saw < 0) {
        if (!m->blind) m->blind = now;
        if (!m->ever || now - m->blind >= MSG_BLIND ||
            (saw == MS_UNSURE && ++m->fails >= MSG_FAILS)) m->is = MS_WHOLE, m->none = 0;
        return m->is;
    }
    if (now - m->last >= MSG_BLIND) m->none = 0;
    if (!m->ever) m->is = MS_NONE;
    m->last = now, m->blind = 0, m->fails = 0, m->ever = 1;
    if (error[0]) saw = MS_WHOLE;
    if (saw >= m->is) { m->is = saw, m->none = 0; return m->is; } /* the same, or more */
    if (!m->none) m->none = now;
    if (now - m->none >= MSG_GONE) m->is = saw, m->none = 0;
    return m->is;
}
static inline int msg_view(msg_sm *m, int64_t now, int wave, int saw, int strip, const char *error)
{
    /* Never carry a delay into or out of a positively inspected page. */
    if (saw >= 0 && (!wave || m->page))
        *m = (msg_sm){ .is = error[0] ? MS_WHOLE : saw, .ever = 1, .page = !wave, .last = now };
    else if (!wave && m->page && saw<0) {
        /* Do not independently tear down a covered page at 400 ms.
         * A positive warning stays in force until a clear observation. */
        if (!m->blind) m->blind=now;
        /* br_gate owns the one deadline. No extension of m->last. */
    } else msg_step(m, now, saw, error);
    /* A banner seen during an incomplete look takes the header at once.
     * It cannot release a question or renew the last complete observation. */
    if (saw < 0 && strip && m->is < MS_WHOLE) m->is = MS_STRIP, m->none = 0;
    return m->is;
}
#endif
