/*
 * src/compiler/ast.c
 *
 * AST creation, destruction and printing. See include/ast.h.
 */
#include "ast.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------------
 * Growable arrays
 * ---------------------------------------------------------------------- */

/* Make sure an array holding `count` elements has room for one more.
 * Returns the (possibly moved) array, or NULL if memory ran out - in that
 * case the old array is untouched and still owned by the caller. */
static void *array_reserve(void *items, size_t count, size_t *capacity,
                           size_t item_size)
{
    if (count < *capacity) {
        return items;
    }

    size_t new_capacity = (*capacity == 0) ? 4 : *capacity * 2;
    if (new_capacity > SIZE_MAX / item_size) {
        return NULL;
    }

    void *bigger = realloc(items, new_capacity * item_size);
    if (bigger == NULL) {
        return NULL;
    }
    *capacity = new_capacity;
    return bigger;
}

/* ------------------------------------------------------------------------
 * Creation
 * ---------------------------------------------------------------------- */

Program *ast_program_create(void)
{
    /* calloc gives zeroed memory: NULL pointers, counts of 0, false flags. */
    return calloc(1, sizeof(Program));
}

Shape *ast_program_add_shape(Program *program)
{
    Shape *items = array_reserve(program->shapes, program->shape_count,
                                 &program->shape_capacity, sizeof *items);
    if (items == NULL) {
        return NULL;
    }
    program->shapes = items;
    Shape *slot = &items[program->shape_count++];
    memset(slot, 0, sizeof *slot);
    return slot;
}

Property *ast_shape_add_property(Shape *shape)
{
    Property *items = array_reserve(shape->properties, shape->property_count,
                                    &shape->property_capacity, sizeof *items);
    if (items == NULL) {
        return NULL;
    }
    shape->properties = items;
    Property *slot = &items[shape->property_count++];
    memset(slot, 0, sizeof *slot);
    return slot;
}

Animation *ast_shape_add_animation(Shape *shape)
{
    Animation *items = array_reserve(shape->animations, shape->animation_count,
                                     &shape->animation_capacity, sizeof *items);
    if (items == NULL) {
        return NULL;
    }
    shape->animations = items;
    Animation *slot = &items[shape->animation_count++];
    memset(slot, 0, sizeof *slot);
    return slot;
}

Tween *ast_animation_add_tween(Animation *animation)
{
    Tween *items = array_reserve(animation->tweens, animation->tween_count,
                                 &animation->tween_capacity, sizeof *items);
    if (items == NULL) {
        return NULL;
    }
    animation->tweens = items;
    Tween *slot = &items[animation->tween_count++];
    memset(slot, 0, sizeof *slot);
    return slot;
}

Keyframe *ast_animation_add_keyframe(Animation *animation)
{
    Keyframe *items = array_reserve(animation->keyframes,
                                    animation->keyframe_count,
                                    &animation->keyframe_capacity, sizeof *items);
    if (items == NULL) {
        return NULL;
    }
    animation->keyframes = items;
    Keyframe *slot = &items[animation->keyframe_count++];
    memset(slot, 0, sizeof *slot);
    return slot;
}

Property *ast_keyframe_add_property(Keyframe *keyframe)
{
    Property *items = array_reserve(keyframe->properties,
                                    keyframe->property_count,
                                    &keyframe->property_capacity, sizeof *items);
    if (items == NULL) {
        return NULL;
    }
    keyframe->properties = items;
    Property *slot = &items[keyframe->property_count++];
    memset(slot, 0, sizeof *slot);
    return slot;
}

Value *ast_property_add_arg(Property *property)
{
    Value *items = array_reserve(property->args, property->arg_count,
                                 &property->arg_capacity, sizeof *items);
    if (items == NULL) {
        return NULL;
    }
    property->args = items;
    Value *slot = &items[property->arg_count++];
    memset(slot, 0, sizeof *slot);
    return slot;
}

/* ------------------------------------------------------------------------
 * Destruction
 *
 * Each function frees what a node OWNS (its arrays), never the node itself:
 * the node lives inside its parent's array, which the parent frees.
 * ---------------------------------------------------------------------- */

static void property_free(Property *property)
{
    free(property->args);
}

static void keyframe_free(Keyframe *keyframe)
{
    for (size_t i = 0; i < keyframe->property_count; i++) {
        property_free(&keyframe->properties[i]);
    }
    free(keyframe->properties);
}

static void animation_free(Animation *animation)
{
    free(animation->tweens);            /* a Tween owns nothing */
    for (size_t i = 0; i < animation->keyframe_count; i++) {
        keyframe_free(&animation->keyframes[i]);
    }
    free(animation->keyframes);
}

static void shape_free(Shape *shape)
{
    for (size_t i = 0; i < shape->property_count; i++) {
        property_free(&shape->properties[i]);
    }
    free(shape->properties);

    for (size_t i = 0; i < shape->animation_count; i++) {
        animation_free(&shape->animations[i]);
    }
    free(shape->animations);
}

void ast_program_destroy(Program *program)
{
    if (program == NULL) {
        return;
    }
    for (size_t i = 0; i < program->shape_count; i++) {
        shape_free(&program->shapes[i]);
    }
    free(program->shapes);
    free(program);
}

/* ------------------------------------------------------------------------
 * Names
 * ---------------------------------------------------------------------- */

const char *ast_shape_kind_name(ShapeKind kind)
{
    switch (kind) {
    case SHAPE_RECTANGLE: return "rectangle";
    case SHAPE_CIRCLE:    return "circle";
    case SHAPE_ELLIPSE:   return "ellipse";
    case SHAPE_LINE:      return "line";
    case SHAPE_POLYGON:   return "polygon";
    }
    return "unknown";
}

const char *ast_property_kind_name(PropertyKind kind)
{
    switch (kind) {
    case PROP_POSITION:     return "position";
    case PROP_SIZE:         return "size";
    case PROP_RADIUS:       return "radius";
    case PROP_RADIUS_X:     return "radiusX";
    case PROP_RADIUS_Y:     return "radiusY";
    case PROP_CORNERS:      return "corners";
    case PROP_START:        return "start";
    case PROP_END:          return "end";
    case PROP_FILL:         return "fill";
    case PROP_STROKE:       return "stroke";
    case PROP_STROKE_WIDTH: return "strokeWidth";
    case PROP_ROTATE:       return "rotate";
    case PROP_SCALE:        return "scale";
    case PROP_OPACITY:      return "opacity";
    }
    return "unknown";
}

const char *ast_easing_name(EasingKind kind)
{
    switch (kind) {
    case EASING_LINEAR:      return "linear";
    case EASING_EASE_IN:     return "easeIn";
    case EASING_EASE_OUT:    return "easeOut";
    case EASING_EASE_IN_OUT: return "easeInOut";
    }
    return "unknown";
}

/* ------------------------------------------------------------------------
 * Printing
 *
 * The tree is drawn with plain ASCII (|--, `--) so it looks the same in
 * every Windows console and terminal. `prefix` is the text drawn to the left
 * of a node's children: "|   " under a node that has later siblings,
 * "    " under the last one.
 * ---------------------------------------------------------------------- */

static void print_value(FILE *out, const Value *value)
{
    switch (value->kind) {
    case VALUE_NUMBER:
        fprintf(out, "%.10g", value->number);
        break;
    case VALUE_TIME:
        fprintf(out, "%.10gs", value->number);
        break;
    case VALUE_STRING:
        fprintf(out, "\"%.*s\"", (int)value->string.length, value->string.start);
        break;
    case VALUE_BOOL:
        fputs(value->boolean ? "true" : "false", out);
        break;
    case VALUE_EASING:
        fputs(ast_easing_name(value->easing), out);
        break;
    }
}

static void print_branch(FILE *out, const char *prefix, bool last)
{
    fprintf(out, "%s%s", prefix, last ? "`-- " : "|-- ");
}

static void child_prefix(char *dest, size_t size, const char *prefix, bool last)
{
    snprintf(dest, size, "%s%s", prefix, last ? "    " : "|   ");
}

static void print_location(FILE *out, SourceLocation loc)
{
    fprintf(out, "  [%d:%d]\n", loc.line, loc.column);
}

static void print_setting(FILE *out, const char *prefix, bool last,
                          const char *name, const Setting *setting)
{
    print_branch(out, prefix, last);
    fprintf(out, "%s ", name);
    print_value(out, &setting->value);
    print_location(out, setting->name_loc);
}

static void print_property(FILE *out, const char *prefix, bool last,
                           const Property *property)
{
    print_branch(out, prefix, last);
    fprintf(out, "Property %s(", ast_property_kind_name(property->kind));
    for (size_t i = 0; i < property->arg_count; i++) {
        if (i > 0) {
            fputs(", ", out);
        }
        print_value(out, &property->args[i]);
    }
    fputc(')', out);
    print_location(out, property->loc);
}

static void print_tween(FILE *out, const char *prefix, bool last,
                        const Tween *tween)
{
    print_branch(out, prefix, last);
    fprintf(out, "Tween %.*s: ", (int)tween->property.length, tween->property.start);
    print_value(out, &tween->from);
    fputs(" -> ", out);
    print_value(out, &tween->to);
    print_location(out, tween->loc);
}

static void print_keyframe(FILE *out, const char *prefix, bool last,
                           const Keyframe *keyframe)
{
    print_branch(out, prefix, last);
    fputs("Keyframe ", out);
    print_value(out, &keyframe->time);
    print_location(out, keyframe->loc);

    char next[128];
    child_prefix(next, sizeof next, prefix, last);
    for (size_t i = 0; i < keyframe->property_count; i++) {
        print_property(out, next, i + 1 == keyframe->property_count,
                       &keyframe->properties[i]);
    }
}

static void print_animation(FILE *out, const char *prefix, bool last,
                            const Animation *animation)
{
    print_branch(out, prefix, last);
    fputs("Animation", out);
    print_location(out, animation->loc);

    char next[128];
    child_prefix(next, sizeof next, prefix, last);

    const Setting *settings[3] = {&animation->duration, &animation->ease,
                                  &animation->loop};
    const char *names[3] = {"duration", "ease", "loop"};

    size_t total = animation->tween_count + animation->keyframe_count;
    for (int i = 0; i < 3; i++) {
        if (settings[i]->present) {
            total++;
        }
    }

    size_t index = 0;
    for (int i = 0; i < 3; i++) {
        if (settings[i]->present) {
            print_setting(out, next, ++index == total, names[i], settings[i]);
        }
    }
    for (size_t i = 0; i < animation->tween_count; i++) {
        print_tween(out, next, ++index == total, &animation->tweens[i]);
    }
    for (size_t i = 0; i < animation->keyframe_count; i++) {
        print_keyframe(out, next, ++index == total, &animation->keyframes[i]);
    }
}

static void print_shape(FILE *out, const char *prefix, bool last,
                        const Shape *shape)
{
    print_branch(out, prefix, last);
    fprintf(out, "Shape %s '%.*s'", ast_shape_kind_name(shape->kind),
            (int)shape->name.length, shape->name.start);
    print_location(out, shape->loc);

    char next[128];
    child_prefix(next, sizeof next, prefix, last);

    size_t total = shape->property_count + shape->animation_count;
    size_t index = 0;
    for (size_t i = 0; i < shape->property_count; i++) {
        print_property(out, next, ++index == total, &shape->properties[i]);
    }
    for (size_t i = 0; i < shape->animation_count; i++) {
        print_animation(out, next, ++index == total, &shape->animations[i]);
    }
}

static void print_canvas(FILE *out, const char *prefix, bool last,
                         const Canvas *canvas)
{
    print_branch(out, prefix, last);
    fputs("Canvas ", out);
    print_value(out, &canvas->width);
    fputs(" x ", out);
    print_value(out, &canvas->height);
    print_location(out, canvas->loc);

    char next[128];
    child_prefix(next, sizeof next, prefix, last);

    const Setting *settings[3] = {&canvas->background, &canvas->fps,
                                  &canvas->duration};
    const char *names[3] = {"background", "fps", "duration"};

    size_t total = 0;
    for (int i = 0; i < 3; i++) {
        if (settings[i]->present) {
            total++;
        }
    }
    size_t index = 0;
    for (int i = 0; i < 3; i++) {
        if (settings[i]->present) {
            print_setting(out, next, ++index == total, names[i], settings[i]);
        }
    }
}

void ast_print(const Program *program, FILE *out)
{
    fputs("Program\n", out);

    bool   has_canvas = program->canvas.loc.line > 0;
    size_t total      = (has_canvas ? 1 : 0) + program->shape_count;
    size_t index      = 0;

    if (has_canvas) {
        print_canvas(out, "", ++index == total, &program->canvas);
    }
    for (size_t i = 0; i < program->shape_count; i++) {
        print_shape(out, "", ++index == total, &program->shapes[i]);
    }
}
