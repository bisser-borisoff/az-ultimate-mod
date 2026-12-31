/* SPDX-License-Identifier: GPL-3.0-only
 * The fader in isolation. x = -1..1, slot = 0/1/2, result is a pitch
 * fraction (0.01 = +1%). No state, no rounding to the stock staircase.
 */
#ifndef NS_WHOLE_BPM_H
#define NS_WHOLE_BPM_H

enum { WB_OFF, WB_SOFT, WB_MIDDLE, WB_STRONG, WB_DEFAULT = WB_OFF };
#define WB_TRAVEL_MM 100.0  /* printed scale measured by b.sr */

/* For diagnostics only. Use the live deck_info double,
 * never infer the played tempo from a fader position or a tenth. */
static inline int wb_hundredths(double live)
{
    return live > 1. && live < 1000. ? (int)(live * 100. + .5) : -1;
}

static inline double wb_range(unsigned slot)
{
    return slot == 0 ? .06 : slot == 1 ? .10 : slot == 2 ? .16 : 1.;
}

/* Fraction of the distance from one integer to the next. At close
 * spacing, shrink both the hold and the easing, all the way to linear. */
static inline double wb_fraction(double spacing, int strength)
{
    const double mm = strength == WB_SOFT ? .55 : strength == WB_MIDDLE ? .85 :
                      strength == WB_STRONG ? 1.10 : 0.;
    if (spacing <= 1.65) return 0.;
    const double t = spacing >= 3.40 ? 1. : (spacing - 1.65) / 1.75;
    const double h = mm / spacing * t * t * (3. - 2. * t);
    return h < .23 ? h : .23;
}

static inline double wb_peak(double h) { return (1. - .5 * h) / (1. - 2. * h); }

/* Integral of a trapezoidal speed profile. The four pieces have slopes
 * 0, 0..v, v, v..1. Their areas add to one. Hence adjacent cells and
 * untouched portions meet at the same value AND speed. */
static inline double wb_ease(double u, double h)
{
    if (h <= 0. || u >= 1.) return u;
    if (u <= h) return 0.;
    const double v = wb_peak(h);
    if (u < 2. * h) return .5 * v * (u - h) * (u - h) / h;
    if (u <= 1. - h) return v * (u - 1.5 * h);
    const double z = 1. - u;
    return u - .5 * (v - 1.) * z * z / h;
}

static inline double wb_pitch(double x, unsigned slot, double bpm, int strength)
{
    const double range = wb_range(slot), p = range * x;
    if (slot > 2 || !strength || !(bpm >= 60. && bpm <= 200.) ||
        !(x > -1. && x < 1.) || x == 0.) return p;
    const double span = bpm * range;
    const double h = wb_fraction(WB_TRAVEL_MM / (2. * span), strength);
    if (!h) return p;
    const double raw = bpm + bpm * p;
    const int whole = (int)(raw + .5);
    const double offset = whole - bpm;
    /* Shorten the cell on the side facing a non-integral zero or stop.
     * A target outside this half of the travel cannot pull on the fader. */
    if (offset > span || offset < -span || x * offset < 0.) return p;
    const double d = raw - whole;
    double radius = d < 0. ? (offset > 0. ? offset : span + offset)
                           : (offset < 0. ? -offset : span - offset);
    if (radius > .5) radius = .5;
    const double distance = d < 0. ? -d : d;
    if (distance >= radius) return p;
    const double eased = radius * wb_ease(distance / radius, h);
    return (offset + (d < 0. ? -eased : eased)) / bpm;
}
#endif
