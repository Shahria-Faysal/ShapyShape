/*
 * src/compiler/ir.c
 *
 * AST -> IR conversion, IR cleanup and the IR debug printer.
 * See include/ir.h for what the IR is and why it exists.
 *
 * Conversion works shape by shape:
 *   1. start from the defaults,
 *   2. copy every static property into the IR shape,
 *   3. turn every tween / keyframe into a track entry.
 * The semantic analyzer already guarantees that the program is valid, so
 * this file contains no error reporting: the only possible failure is
 * running out of memory.
 */
#include "ir.h"

#include "ast.h"      /* the converter reads the AST; ir.h itself does not */

#include <assert.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------------
 * Names
 * ---------------------------------------------------------------------- */

static const char *const SHAPE_KIND_NAMES[] = {
    "rectangle", "circle", "ellipse", "line", "polygon"
};

static const char *const PROPERTY_NAMES[IR_PROP_COUNT] = {
    "x", "y", "rotate", "scale", "opacity"
};

static const char *const EASING_NAMES[] = {
    "linear", "easeIn", "easeOut", "easeInOut"
};

const char *ir_shape_kind_name(IrShapeKind kind)
{
    return (unsigned)kind <= IR_SHAPE_POLYGON ? SHAPE_KIND_NAMES[kind] : "?";
}

const char *ir_property_name(IrProperty property)
{
    return (unsigned)property < IR_PROP_COUNT ? PROPERTY_NAMES[property] : "?";
}

const char *ir_easing_name(IrEasing easing)
{
    return (unsigned)easing <= IR_EASE_IN_OUT ? EASING_NAMES[easing] : "?";
}

const IrTrack *ir_shape_track(const IrShape *shape, IrProperty property)
{
    const IrTrack *track = &shape->tracks[property];
    return track->key_count > 0 ? track : NULL;
}

/* ------------------------------------------------------------------------
 * Small conversion helpers (AST value -> IR value)
 * ---------------------------------------------------------------------- */

/* Copy `ref` into a new NUL-terminated string. This copy is what lets the
 * IR outlive the source text. */
static char *copy_string(StringRef ref)
{
    char *copy = malloc(ref.length + 1);
    if (copy == NULL) {
        return NULL;
    }
    memcpy(copy, ref.start, ref.length);
    copy[ref.length] = '\0';
    return copy;
}

static int hex_digit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return c - 'A' + 10;     /* the analyzer guarantees 0-9, a-f or A-F */
}

/* "#RRGGBB" -> three bytes. The analyzer has already checked the format. */
static IrColor parse_color(StringRef text)
{
    assert(text.length == 7 && text.start[0] == '#');
    IrColor color;
    color.r = (uint8_t)(hex_digit(text.start[1]) * 16 + hex_digit(text.start[2]));
    color.g = (uint8_t)(hex_digit(text.start[3]) * 16 + hex_digit(text.start[4]));
    color.b = (uint8_t)(hex_digit(text.start[5]) * 16 + hex_digit(text.start[6]));
    return color;
}

static IrEasing convert_easing(EasingKind kind)
{
    switch (kind) {
    case EASING_LINEAR:      return IR_EASE_LINEAR;
    case EASING_EASE_IN:     return IR_EASE_IN;
    case EASING_EASE_OUT:    return IR_EASE_OUT;
    case EASING_EASE_IN_OUT: return IR_EASE_IN_OUT;
    }
    return IR_EASE_LINEAR;
}

static IrShapeKind convert_shape_kind(ShapeKind kind)
{
    switch (kind) {
    case SHAPE_RECTANGLE: return IR_SHAPE_RECTANGLE;
    case SHAPE_CIRCLE:    return IR_SHAPE_CIRCLE;
    case SHAPE_ELLIPSE:   return IR_SHAPE_ELLIPSE;
    case SHAPE_LINE:      return IR_SHAPE_LINE;
    case SHAPE_POLYGON:   return IR_SHAPE_POLYGON;
    }
    return IR_SHAPE_RECTANGLE;
}

/* The language writes opacity as 0..100; the IR stores 0..1. */
static double to_ir_value(IrProperty property, double value)
{
    return property == IR_PROP_OPACITY ? value / 100.0 : value;
}

/* ------------------------------------------------------------------------
 * Tracks
 * ---------------------------------------------------------------------- */

/* Append a key. Keys arrive in increasing time order because the analyzer
 * requires strictly increasing keyframe times inside one animate block, and
 * one property is driven by at most one block.
 *
 * shortcut: grows the array one key at a time (realloc per key); tracks are
 * tiny, so switch to capacity doubling only if profiling ever shows a need. */
static bool track_add_key(IrTrack *track, double time, double value)
{
    assert(track->key_count == 0 || time > track->keys[track->key_count - 1].time);

    IrKey *bigger = realloc(track->keys, (track->key_count + 1) * sizeof *bigger);
    if (bigger == NULL) {
        return false;
    }
    track->keys = bigger;
    track->keys[track->key_count].time  = time;
    track->keys[track->key_count].value = value;
    track->key_count++;
    track->length = time;
    return true;
}

/* The shape's static value of an animated property, in IR units. */
static double static_value(const IrShape *shape, IrProperty property)
{
    switch (property) {
    case IR_PROP_X:       return shape->x;
    case IR_PROP_Y:       return shape->y;
    case IR_PROP_ROTATE:  return shape->rotation;
    case IR_PROP_SCALE:   return shape->scale;
    case IR_PROP_OPACITY: return shape->opacity;
    default:              return 0.0;
    }
}

/* Add a key to the track for `property`, creating the track on first use.
 *
 * A track whose first key is after 0s gets a starting key (0s, static value)
 * first, so `keyframe 3s { opacity(50); }` fades from the shape's normal
 * opacity instead of being 50% from the very beginning. Tweens and keyframes
 * at 0s already start at 0s, so they are unaffected. */
static bool shape_add_key(IrShape *shape, IrProperty property, IrEasing easing,
                          bool loop, double time, double ast_value)
{
    IrTrack *track = &shape->tracks[property];
    track->easing  = easing;
    track->loop    = loop;
    if (track->key_count == 0 && time > 0.0 &&
        !track_add_key(track, 0.0, static_value(shape, property))) {
        return false;
    }
    return track_add_key(track, time, to_ir_value(property, ast_value));
}

static bool property_from_name(StringRef name, IrProperty *out)
{
    for (int i = 0; i < IR_PROP_COUNT; i++) {
        if (name.length == strlen(PROPERTY_NAMES[i]) &&
            memcmp(name.start, PROPERTY_NAMES[i], name.length) == 0) {
            *out = (IrProperty)i;
            return true;
        }
    }
    return false;
}

/* One `animate { ... }` block -> track entries on the shape. */
static bool add_animation(IrShape *out, const Animation *animation)
{
    IrEasing easing = animation->ease.present
                          ? convert_easing(animation->ease.value.easing)
                          : IR_EASE_LINEAR;
    bool loop = animation->loop.present ? animation->loop.value.boolean : false;

    /* A tween `x: a -> b;` is a track with two keys: (0, a) and (duration, b). */
    for (size_t i = 0; i < animation->tween_count; i++) {
        const Tween *tween = &animation->tweens[i];
        IrProperty   property;
        bool         known = property_from_name(tween->property, &property);
        assert(known);                    /* checked by semantic analysis */
        if (!known) {
            continue;
        }
        double duration = animation->duration.value.number;
        if (!shape_add_key(out, property, easing, loop, 0.0, tween->from.number) ||
            !shape_add_key(out, property, easing, loop, duration, tween->to.number)) {
            return false;
        }
    }

    /* A keyframe adds one key to the track of every property it mentions.
     * `position(x, y)` is two properties, so it adds to the X and Y tracks.
     * (Semantic analysis rejects a `duration` setting next to keyframes:
     * keyframe times already say when everything happens.) */
    size_t keys_before[IR_PROP_COUNT];
    for (int p = 0; p < IR_PROP_COUNT; p++) {
        keys_before[p] = out->tracks[p].key_count;
    }
    for (size_t i = 0; i < animation->keyframe_count; i++) {
        const Keyframe *keyframe = &animation->keyframes[i];
        double          time     = keyframe->time.number;

        for (size_t p = 0; p < keyframe->property_count; p++) {
            const Property *property = &keyframe->properties[p];
            bool            ok       = true;

            switch (property->kind) {
            case PROP_POSITION:
                ok = shape_add_key(out, IR_PROP_X, easing, loop, time, property->args[0].number) &&
                     shape_add_key(out, IR_PROP_Y, easing, loop, time, property->args[1].number);
                break;
            case PROP_ROTATE:
                ok = shape_add_key(out, IR_PROP_ROTATE, easing, loop, time, property->args[0].number);
                break;
            case PROP_SCALE:
                ok = shape_add_key(out, IR_PROP_SCALE, easing, loop, time, property->args[0].number);
                break;
            case PROP_OPACITY:
                ok = shape_add_key(out, IR_PROP_OPACITY, easing, loop, time, property->args[0].number);
                break;
            default:
                break;   /* other properties are rejected inside keyframes */
            }
            if (!ok) {
                return false;
            }
        }
    }

    /* The whole block repeats as one unit, so every track it created gets the
     * block's length: the time of its LAST keyframe. Without this a property
     * missing from the last keyframe would loop earlier than the others and
     * drift out of step. (Between its own last key and the block's end, such a
     * track simply holds its last value.) */
    if (animation->keyframe_count > 0) {
        double block_length = animation->keyframes[animation->keyframe_count - 1].time.number;
        for (int p = 0; p < IR_PROP_COUNT; p++) {
            if (out->tracks[p].key_count > keys_before[p]) {
                out->tracks[p].length = block_length;
            }
        }
    }
    return true;
}

/* ------------------------------------------------------------------------
 * Shapes
 * ---------------------------------------------------------------------- */

static bool convert_shape(IrShape *out, const Shape *shape)
{
    /* `out` is zero-initialised by the caller, so every track starts empty
     * and the name starts NULL (which makes cleanup after a failure safe). */
    out->kind         = convert_shape_kind(shape->kind);
    out->scale        = 1.0;
    out->opacity      = 1.0;
    out->stroke_width = IR_DEFAULT_STROKE_WIDTH;

    out->name = copy_string(shape->name);
    if (out->name == NULL) {
        return false;
    }

    /* Static properties. A line has start/end instead of a position, so
     * they are collected first and turned into center + half-vector below. */
    double start_x = 0, start_y = 0, end_x = 0, end_y = 0;

    for (size_t i = 0; i < shape->property_count; i++) {
        const Property *property = &shape->properties[i];
        const Value    *a        = property->args;      /* first argument  */

        switch (property->kind) {
        case PROP_POSITION:     out->x = a[0].number; out->y = a[1].number; break;
        case PROP_SIZE:
            out->geometry.rectangle.width  = a[0].number;
            out->geometry.rectangle.height = a[1].number;
            break;
        case PROP_RADIUS:
            if (out->kind == IR_SHAPE_POLYGON) {
                out->geometry.polygon.radius = a[0].number;
            } else {
                out->geometry.circle.radius = a[0].number;
            }
            break;
        case PROP_RADIUS_X:     out->geometry.ellipse.radius_x = a[0].number; break;
        case PROP_RADIUS_Y:     out->geometry.ellipse.radius_y = a[0].number; break;
        case PROP_CORNERS:      out->geometry.polygon.corners = (int)a[0].number; break;
        case PROP_START:        start_x = a[0].number; start_y = a[1].number; break;
        case PROP_END:          end_x   = a[0].number; end_y   = a[1].number; break;
        case PROP_FILL:
            out->fill.enabled = true;
            out->fill.color   = parse_color(a[0].string);
            break;
        case PROP_STROKE:
            out->stroke.enabled = true;
            out->stroke.color   = parse_color(a[0].string);
            break;
        case PROP_STROKE_WIDTH: out->stroke_width = a[0].number; break;
        case PROP_ROTATE:       out->rotation = a[0].number; break;
        case PROP_SCALE:        out->scale    = a[0].number; break;
        case PROP_OPACITY:      out->opacity  = to_ir_value(IR_PROP_OPACITY, a[0].number); break;
        }
    }

    if (out->kind == IR_SHAPE_LINE) {
        out->x = (start_x + end_x) / 2.0;
        out->y = (start_y + end_y) / 2.0;
        out->geometry.line.half_dx = (end_x - start_x) / 2.0;
        out->geometry.line.half_dy = (end_y - start_y) / 2.0;
    }

    for (size_t i = 0; i < shape->animation_count; i++) {
        if (!add_animation(out, &shape->animations[i])) {
            return false;
        }
    }
    return true;
}

/* ------------------------------------------------------------------------
 * Create and destroy
 * ---------------------------------------------------------------------- */

void ir_destroy(IrProgram *program)
{
    if (program == NULL) {
        return;
    }
    for (size_t i = 0; i < program->shape_count; i++) {
        IrShape *shape = &program->shapes[i];
        free(shape->name);
        for (int p = 0; p < IR_PROP_COUNT; p++) {
            free(shape->tracks[p].keys);
        }
    }
    free(program->shapes);
    free(program);
}

IrProgram *ir_generate(const Program *program)
{
    IrProgram *ir = calloc(1, sizeof *ir);
    if (ir == NULL) {
        return NULL;
    }

    const Canvas *canvas = &program->canvas;
    ir->canvas.width      = (int)canvas->width.number;
    ir->canvas.height     = (int)canvas->height.number;
    ir->canvas.background = canvas->background.present
                                ? parse_color(canvas->background.value.string)
                                : (IrColor){0, 0, 0};
    ir->canvas.fps        = canvas->fps.present ? canvas->fps.value.number : IR_DEFAULT_FPS;
    ir->canvas.duration   = canvas->duration.value.number;

    if (program->shape_count > 0) {
        ir->shapes = calloc(program->shape_count, sizeof *ir->shapes);
        if (ir->shapes == NULL) {
            ir_destroy(ir);
            return NULL;
        }
        /* Set the count up front: the array is zeroed, so ir_destroy() can
         * safely walk shapes that were never converted. */
        ir->shape_count = program->shape_count;
    }

    for (size_t i = 0; i < program->shape_count; i++) {
        if (!convert_shape(&ir->shapes[i], &program->shapes[i])) {
            ir_destroy(ir);
            return NULL;
        }
    }
    return ir;
}

/* ------------------------------------------------------------------------
 * Debug printer
 * ---------------------------------------------------------------------- */

static void print_color(FILE *out, IrColor color)
{
    fprintf(out, "#%02X%02X%02X", color.r, color.g, color.b);
}

static void print_geometry(FILE *out, const IrShape *shape)
{
    switch (shape->kind) {
    case IR_SHAPE_RECTANGLE:
        fprintf(out, "  size        %g x %g\n", shape->geometry.rectangle.width,
                shape->geometry.rectangle.height);
        break;
    case IR_SHAPE_CIRCLE:
        fprintf(out, "  radius      %g\n", shape->geometry.circle.radius);
        break;
    case IR_SHAPE_ELLIPSE:
        fprintf(out, "  radii       %g x %g\n", shape->geometry.ellipse.radius_x,
                shape->geometry.ellipse.radius_y);
        break;
    case IR_SHAPE_LINE:
        fprintf(out, "  half-vector (%g, %g)\n", shape->geometry.line.half_dx,
                shape->geometry.line.half_dy);
        break;
    case IR_SHAPE_POLYGON:
        fprintf(out, "  polygon     %d corners, radius %g\n", shape->geometry.polygon.corners,
                shape->geometry.polygon.radius);
        break;
    }
}

static void print_paint(FILE *out, const char *label, const IrPaint *paint, double width)
{
    fprintf(out, "  %-11s ", label);
    if (!paint->enabled) {
        fprintf(out, "none\n");
        return;
    }
    print_color(out, paint->color);
    if (width > 0) {
        fprintf(out, ", width %g", width);
    }
    fputc('\n', out);
}

void ir_print(const IrProgram *program, FILE *out)
{
    const IrCanvas *canvas = &program->canvas;

    fprintf(out, "IR Program\n");
    fprintf(out, "Canvas\n");
    fprintf(out, "  size        %d x %d\n", canvas->width, canvas->height);
    fprintf(out, "  background  ");
    print_color(out, canvas->background);
    fprintf(out, "\n  fps         %g\n", canvas->fps);
    fprintf(out, "  duration    %gs\n", canvas->duration);
    fprintf(out, "Shapes: %lu\n", (unsigned long)program->shape_count);

    for (size_t i = 0; i < program->shape_count; i++) {
        const IrShape *shape = &program->shapes[i];

        fprintf(out, "\nShape %lu: %s \"%s\"\n", (unsigned long)i,
                ir_shape_kind_name(shape->kind), shape->name);
        fprintf(out, "  center      (%g, %g)\n", shape->x, shape->y);
        print_geometry(out, shape);
        print_paint(out, "fill", &shape->fill, 0);
        print_paint(out, "stroke", &shape->stroke, shape->stroke_width);
        fprintf(out, "  rotation    %g\n", shape->rotation);
        fprintf(out, "  scale       %g\n", shape->scale);
        fprintf(out, "  opacity     %g\n", shape->opacity);

        bool any = false;
        for (int p = 0; p < IR_PROP_COUNT; p++) {
            const IrTrack *track = ir_shape_track(shape, (IrProperty)p);
            if (track == NULL) {
                continue;
            }
            if (!any) {
                fprintf(out, "  tracks\n");
                any = true;
            }
            fprintf(out, "    %-8s ease=%s loop=%s length=%gs keys=%lu\n",
                    ir_property_name((IrProperty)p), ir_easing_name(track->easing),
                    track->loop ? "true" : "false", track->length,
                    (unsigned long)track->key_count);
            for (size_t k = 0; k < track->key_count; k++) {
                fprintf(out, "      [%lu] t=%gs value=%g\n", (unsigned long)k,
                        track->keys[k].time, track->keys[k].value);
            }
        }
        if (!any) {
            fprintf(out, "  tracks      none\n");
        }
    }
}
