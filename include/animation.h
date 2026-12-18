/*
 * include/animation.h
 *
 * Animation evaluation: "what is the value of this property at time t?"
 *
 * The runtime reads the IR (ir.h) and nothing else. It does not use SDL, the
 * renderer, the AST or the source text, so the same code serves the preview
 * window and the video exporter.
 *
 * Time-based, never frame-based
 *   Every function here is a PURE function of (IR data, time in seconds). It
 *   keeps no counters and no "previous frame" memory. Asking for t = 2.0 s
 *   gives exactly the same answer whether you ask first or last, and whether
 *   the caller is drawing 30 or 60 frames per second. The caller's only job
 *   is to say what time it is:
 *
 *       preview:  t = seconds elapsed on the real clock
 *       export:   t = frame_index / fps
 *
 * How a track is evaluated at time t  (the full story is in animation.c)
 *   1. t < 0 (or not a number) counts as 0.
 *   2. If the track loops, wrap time:  t = fmod(t, length).
 *   3. Before the first key: the first key's value. After the last key: the
 *      last key's value (the final state is retained).
 *   4. Between two keys A and B:
 *          u     = (t - A.time) / (B.time - A.time)       how far along, 0..1
 *          value = A.value + (B.value - A.value) * ease(u)
 */
#ifndef MOTIONC_ANIMATION_H
#define MOTIONC_ANIMATION_H

#include "ir.h"

/* The values of one shape at one moment. The renderer draws from this; the
 * runtime fills it in. (It lives here, not in renderer.h, so that the runtime
 * does not depend on the renderer.) */
typedef struct {
    double x, y;        /* center, in canvas pixels */
    double rotation;    /* degrees                  */
    double scale;       /* multiplier               */
    double opacity;     /* 0..1                     */
} ShapeState;

/* The shape's static values from the program, with no animation applied. */
ShapeState shape_state_initial(const IrShape *shape);

/* Value of one track at `time` seconds. If `track` is NULL or has no keys
 * (the property is not animated), returns `static_value`. */
double track_evaluate(const IrTrack *track, double time, double static_value);

/* State of one shape at `time` seconds: every animated property comes from
 * its track, every other property keeps the shape's static value. */
ShapeState shape_state_at(const IrShape *shape, double time);

#endif /* MOTIONC_ANIMATION_H */
