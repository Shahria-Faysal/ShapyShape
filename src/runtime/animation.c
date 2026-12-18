/*
 * src/runtime/animation.c
 *
 * Evaluates IR animation tracks at a given time. See include/animation.h.
 *
 * Worked example (the program  x: 100 -> 900;  duration: 3s;  linear):
 *
 *   The IR turns the tween into a track with two keys:
 *       key 0: time 0 s, value 100
 *       key 1: time 3 s, value 900
 *
 *   t = 1.5 s  ->  u = (1.5 - 0) / (3 - 0) = 0.5
 *                  value = 100 + (900 - 100) * 0.5 = 500
 *   t = 2.0 s  ->  u = 2/3,  value = 100 + 800 * 2/3 = 633.33...
 *   t = 4.0 s  ->  past the last key: value = 900 (the final state is kept)
 *
 * The value depends only on t, so 2.0 s is the same at any frame rate.
 */
#include "animation.h"

#include <math.h>

#include "interpolation.h"

double track_evaluate(const IrTrack *track, double time, double static_value)
{
    if (track == NULL || track->keys == NULL || track->key_count == 0) {
        return static_value;                        /* not animated */
    }

    const IrKey *keys = track->keys;
    size_t       n    = track->key_count;

    /* Step 1: sanitize the time. Negative, NaN and infinite times count as 0,
     * so a bad input can never produce NaN output. */
    if (!isfinite(time) || time < 0.0) {
        time = 0.0;
    }

    /* Step 2: looping. fmod(t, length) is the remainder after dividing by the
     * length, so t = 7 with length 3 becomes 1: the animation restarts every
     * `length` seconds. */
    if (track->loop && track->length > 0.0) {
        time = fmod(time, track->length);
    }

    /* Step 3: outside the keys, hold the nearest end value. This is also
     * what makes the final state stay on screen after the animation ends. */
    if (n == 1 || time <= keys[0].time) {
        return keys[0].value;
    }
    if (time >= keys[n - 1].time) {
        return keys[n - 1].value;
    }

    /* Step 4: find the segment. Here keys[0].time < time < keys[n-1].time, so
     * the loop stops at some i in 1..n-1 with
     *     keys[i-1].time <= time < keys[i].time.
     * (Tracks are small, so a plain scan is fine.) */
    size_t i = 1;
    while (keys[i].time <= time) {
        i++;
    }
    const IrKey *a = &keys[i - 1];
    const IrKey *b = &keys[i];

    /* Step 5: u is how far we are through the segment (0 at a, 1 at b). The
     * IR guarantees b.time > a.time, so the division is safe. */
    double u = (time - a->time) / (b->time - a->time);

    return interpolation_lerp(a->value, b->value, interpolation_ease(track->easing, u));
}

ShapeState shape_state_initial(const IrShape *shape)
{
    ShapeState state;
    state.x        = shape->x;
    state.y        = shape->y;
    state.rotation = shape->rotation;
    state.scale    = shape->scale;
    state.opacity  = shape->opacity;
    return state;
}

ShapeState shape_state_at(const IrShape *shape, double time)
{
    /* Every property is evaluated on its own track, so any number of
     * properties animate at the same moment, independently. */
    ShapeState state;
    state.x        = track_evaluate(&shape->tracks[IR_PROP_X],       time, shape->x);
    state.y        = track_evaluate(&shape->tracks[IR_PROP_Y],       time, shape->y);
    state.rotation = track_evaluate(&shape->tracks[IR_PROP_ROTATE],  time, shape->rotation);
    state.scale    = track_evaluate(&shape->tracks[IR_PROP_SCALE],   time, shape->scale);
    state.opacity  = track_evaluate(&shape->tracks[IR_PROP_OPACITY], time, shape->opacity);
    return state;
}
