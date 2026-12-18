/*
 * src/runtime/interpolation.c
 *
 * Linear interpolation and easing curves. See include/interpolation.h.
 */
#include "interpolation.h"

double interpolation_lerp(double a, double b, double u)
{
    /* Start at a, then walk the fraction u of the distance (b - a). */
    return a + (b - a) * u;
}

double interpolation_ease(IrEasing easing, double u)
{
    /* The negated comparison also catches NaN, which becomes 0. */
    if (!(u > 0.0)) {
        u = 0.0;
    } else if (u > 1.0) {
        u = 1.0;
    }

    switch (easing) {
    case IR_EASE_LINEAR:
        return u;
    case IR_EASE_IN:
        return u * u;
    case IR_EASE_OUT:
        return u * (2.0 - u);
    case IR_EASE_IN_OUT:
        if (u < 0.5) {
            return 2.0 * u * u;
        } else {
            double v = 1.0 - u;
            return 1.0 - 2.0 * v * v;
        }
    }
    return u;   /* unknown value: behave like linear */
}
