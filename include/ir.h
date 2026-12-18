/*
 * include/ir.h
 *
 * Intermediate Representation (IR) for MotionC.
 *
 * The IR is the "compiled program": a small, flat, self-contained description
 * of the scene that the runtime can evaluate and the renderer can draw
 * WITHOUT ever seeing the .motion source text or the AST.
 *
 *   source text --> tokens --> AST --> semantic check --> IR --> runtime
 *
 * How the IR differs from the AST
 *   - Nothing here points into the source text or the AST. Names are copied,
 *     so the source buffer and the AST can be freed right after
 *     ir_generate() returns.
 *   - No source locations, no property "kinds" such as PROP_RADIUS_X:
 *     each shape kind has exactly the geometry it needs.
 *   - Everything is resolved to final values: colors are bytes (not
 *     "#FF5733" strings), times are seconds, opacity is 0..1 (not 0..100),
 *     and optional settings have their defaults filled in.
 *   - Tweens and keyframes are both turned into ONE form, the track (see
 *     IrTrack), so the runtime has a single code path for animation.
 *
 * Conventions (same as the language, see the project brief):
 *   - Origin (0,0) is the canvas top-left, +X right, +Y down.
 *   - (x, y) is the CENTER of a shape. Rotation (degrees) and scale are
 *     applied around that center. Positive rotation is clockwise on screen.
 *   - A line is stored as a center plus a half-vector, so it also has a
 *     center and rotates/scales around its midpoint like every other shape.
 *   - Shapes are drawn in the order they appear in IrProgram.shapes
 *     (declaration order; later shapes are drawn on top).
 *
 * Ownership: an IrProgram owns everything inside it. ir_destroy() frees all
 * of it in one call.
 */
#ifndef MOTIONC_IR_H
#define MOTIONC_IR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

/* ir_generate() takes an AST program, but ir.h deliberately does NOT include
 * ast.h: the runtime and renderer include this header and must not see the
 * AST at all. Repeating a typedef with the same type is allowed in C11. */
typedef struct Program Program;

/* ------------------------------------------------------------------------
 * Defaults for settings the program may leave out
 * ---------------------------------------------------------------------- */

#define IR_DEFAULT_FPS           30.0
#define IR_DEFAULT_STROKE_WIDTH  1.0
/* Default background is black; fill and stroke are off unless specified. */

/* ------------------------------------------------------------------------
 * Basic types
 * ---------------------------------------------------------------------- */

typedef enum {
    IR_SHAPE_RECTANGLE,
    IR_SHAPE_CIRCLE,
    IR_SHAPE_ELLIPSE,
    IR_SHAPE_LINE,
    IR_SHAPE_POLYGON
} IrShapeKind;

/* The properties that can be animated. Also the index into IrShape.tracks. */
typedef enum {
    IR_PROP_X,
    IR_PROP_Y,
    IR_PROP_ROTATE,     /* degrees                     */
    IR_PROP_SCALE,      /* uniform multiplier          */
    IR_PROP_OPACITY,    /* 0.0 (transparent) .. 1.0    */
    IR_PROP_COUNT
} IrProperty;

typedef enum {
    IR_EASE_LINEAR,
    IR_EASE_IN,
    IR_EASE_OUT,
    IR_EASE_IN_OUT
} IrEasing;

typedef struct {
    uint8_t r, g, b;
} IrColor;

/* A fill or a stroke: off, or on with a color. */
typedef struct {
    bool    enabled;
    IrColor color;
} IrPaint;

/* ------------------------------------------------------------------------
 * Animation tracks
 *
 * A track describes how ONE property of ONE shape changes over time. It is
 * a list of (time, value) keys sorted by strictly increasing time.
 *
 *   tween     x: 100 -> 900; duration: 3s;     becomes  (0s,100) (3s,900)
 *   keyframes keyframe 0s {rotate(0);}
 *             keyframe 2s {rotate(90);}        becomes  (0s,0) (2s,90)
 *
 * A keyframe track that does not start at 0s begins with an extra key
 * (0s, the shape's static value), so the property moves from its normal
 * value to the first keyframe:
 *             keyframe 3s {opacity(50);}       becomes  (0s,1.0) (3s,0.5)
 *             (shape opacity 100)
 * Because of this, every track's first key is at 0s.
 *
 * How the runtime is meant to evaluate a track at composition time t
 * (Phase 7; the IR only stores the data):
 *   1. If loop is true and length > 0, use  t = fmod(t, length).
 *   2. If t <= first key time, the value is the first key's value.
 *      If t >= last key time, the value is the last key's value (the
 *      animation holds its final state).
 *   3. Otherwise find the two keys around t, compute
 *      u = (t - a.time) / (b.time - a.time), apply `easing` to u, and
 *      return a.value + (b.value - a.value) * eased_u.
 *
 * A property with no track keeps the static value stored in the IrShape.
 * `easing` applies to every segment of the track.
 * ---------------------------------------------------------------------- */

typedef struct {
    double time;    /* seconds from the start of the composition */
    double value;   /* already in IR units (opacity is 0..1)     */
} IrKey;

typedef struct {
    IrEasing  easing;
    bool      loop;
    double    length;      /* the loop period. Tween: its duration. Keyframes:
                              the time of the block's LAST keyframe, which can be
                              later than this track's own last key (the track holds
                              its last value until then). All tracks of one animate
                              block therefore loop in step.              */
    IrKey    *keys;        /* owned; NULL when the property is not animated */
    size_t    key_count;   /* 0 means "not animated"                      */
} IrTrack;

/* ------------------------------------------------------------------------
 * Shapes, canvas, program
 * ---------------------------------------------------------------------- */

typedef struct {
    IrShapeKind kind;
    char       *name;        /* owned copy of the shape name              */

    /* Static (initial) transform. Tracks override these while they play. */
    double x, y;             /* center                                    */
    double rotation;         /* degrees, default 0                        */
    double scale;            /* default 1                                 */
    double opacity;          /* 0..1, default 1                           */

    /* Shape-specific geometry, relative to the center. Only the member
     * that matches `kind` is meaningful. */
    union {
        struct { double width, height; }       rectangle;
        struct { double radius; }              circle;
        struct { double radius_x, radius_y; }  ellipse;
        struct { double half_dx, half_dy; }    line;     /* start = center - v, end = center + v */
        struct { double radius; int corners; } polygon;  /* regular polygon; the renderer places the vertices */
    } geometry;

    IrPaint fill;            /* off by default (always off for lines)     */
    IrPaint stroke;          /* off by default                            */
    double  stroke_width;    /* default IR_DEFAULT_STROKE_WIDTH           */

    IrTrack tracks[IR_PROP_COUNT];   /* indexed by IrProperty             */
} IrShape;

typedef struct {
    int     width;           /* pixels */
    int     height;
    IrColor background;
    double  fps;             /* frames per second */
    double  duration;        /* seconds           */
} IrCanvas;

typedef struct {
    IrCanvas  canvas;
    IrShape  *shapes;        /* owned array, in drawing order             */
    size_t    shape_count;
} IrProgram;

/* ------------------------------------------------------------------------
 * Create, inspect, destroy
 * ---------------------------------------------------------------------- */

/* Convert a program that has PASSED semantic analysis into IR.
 *
 * Precondition: semantic_analyze() returned true for `program`. The converter
 * relies on those checks (for example that colors are valid and that every
 * property is animated at most once) and does not repeat them.
 *
 * Returns NULL only if memory runs out; nothing is leaked in that case.
 * The result does not refer to `program` or to its source text, so both may
 * be freed immediately. Release the result with ir_destroy(). */
IrProgram *ir_generate(const Program *program);

/* Free the program and everything it owns. NULL is allowed. */
void ir_destroy(IrProgram *program);

/* The track that animates `property`, or NULL if that property is not
 * animated (the shape's static value applies). */
const IrTrack *ir_shape_track(const IrShape *shape, IrProperty property);

/* Readable names, e.g. "rectangle", "opacity", "easeInOut". Never NULL. */
const char *ir_shape_kind_name(IrShapeKind kind);
const char *ir_property_name(IrProperty property);
const char *ir_easing_name(IrEasing easing);

/* ------------------------------------------------------------------------
 * Debugging
 * ---------------------------------------------------------------------- */

/* Print the whole IR in a readable, stable text format (used by the
 * `motionc ir` command and by the golden tests). */
void ir_print(const IrProgram *program, FILE *out);

#endif /* MOTIONC_IR_H */
