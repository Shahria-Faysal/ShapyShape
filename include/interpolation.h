/*
 * include/interpolation.h
 *
 * The two smallest building blocks of animation:
 *
 *   lerp   "linear interpolation": the number that lies a fraction u of the
 *          way from a to b.
 *   ease   reshapes the fraction u (0..1) so motion can speed up or slow
 *          down instead of running at constant speed.
 *
 * Pure math: no state, no SDL, no compiler types (only the IrEasing enum).
 */
#ifndef MOTIONC_INTERPOLATION_H
#define MOTIONC_INTERPOLATION_H

#include "ir.h"

/* a + (b - a) * u.   u = 0 gives a, u = 1 gives b, u = 0.5 the midpoint.
 * u is NOT clamped here; callers pass u in 0..1. */
double interpolation_lerp(double a, double b, double u);

/* Apply an easing curve to u. u is clamped to 0..1 first, and the result is
 * always in 0..1 with ease(0) = 0 and ease(1) = 1.
 *
 *   linear     u                        constant speed
 *   easeIn     u * u                    starts slow, ends fast
 *   easeOut    u * (2 - u)              starts fast, ends slow
 *   easeInOut  2u^2            (u < 0.5)
 *              1 - 2(1 - u)^2  (u >= 0.5)   slow at both ends
 */
double interpolation_ease(IrEasing easing, double u);

#endif /* MOTIONC_INTERPOLATION_H */
