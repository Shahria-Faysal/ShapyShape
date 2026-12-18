/*
 * src/compiler/semantic.c
 *
 * Semantic analysis. See include/semantic.h.
 *
 * The rules about properties live in ONE table (PROPERTY_SPECS): for each
 * property it says how many arguments it takes, what values are valid, which
 * shapes may use it and whether it may appear in a keyframe. The checking
 * code below just walks the AST and consults that table.
 */
#include "semantic.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

/* ------------------------------------------------------------------------
 * Property rules
 * ---------------------------------------------------------------------- */

#define SHAPE_BIT(kind) (1u << (kind))

#define ALL_SHAPES                                                          \
    (SHAPE_BIT(SHAPE_RECTANGLE) | SHAPE_BIT(SHAPE_CIRCLE) |                 \
     SHAPE_BIT(SHAPE_ELLIPSE) | SHAPE_BIT(SHAPE_LINE) | SHAPE_BIT(SHAPE_POLYGON))

/* A line has no interior, so everything except a line can be filled/placed. */
#define AREA_SHAPES (ALL_SHAPES & ~SHAPE_BIT(SHAPE_LINE))

#define PROPERTY_KIND_COUNT (PROP_OPACITY + 1)

typedef enum {
    CHECK_ANY,        /* any number                              */
    CHECK_POSITIVE,   /* number greater than 0                   */
    CHECK_PERCENT,    /* number from 0 to 100                    */
    CHECK_CORNERS,    /* whole number from MIN to MAX corners    */
    CHECK_COLOR       /* string "#RRGGBB"                        */
} ValueCheck;

typedef struct {
    PropertyKind kind;
    int          arg_count;
    ValueCheck   check;          /* applied to every argument            */
    unsigned     shapes;         /* bit mask of shapes that may use it   */
    bool         in_keyframe;    /* may appear inside a keyframe         */
    const char  *usage;          /* shown in error messages              */
    const char  *arg_names[2];   /* names for 2-argument properties      */
} PropertySpec;

static const PropertySpec PROPERTY_SPECS[] = {
    {PROP_POSITION,     2, CHECK_ANY,      AREA_SHAPES,                                   true,  "position(x, y)",       {"x", "y"}},
    {PROP_SIZE,         2, CHECK_POSITIVE, SHAPE_BIT(SHAPE_RECTANGLE),                    false, "size(width, height)",  {"width", "height"}},
    {PROP_RADIUS,       1, CHECK_POSITIVE, SHAPE_BIT(SHAPE_CIRCLE) | SHAPE_BIT(SHAPE_POLYGON), false, "radius(r)",       {NULL, NULL}},
    {PROP_RADIUS_X,     1, CHECK_POSITIVE, SHAPE_BIT(SHAPE_ELLIPSE),                      false, "radiusX(r)",           {NULL, NULL}},
    {PROP_RADIUS_Y,     1, CHECK_POSITIVE, SHAPE_BIT(SHAPE_ELLIPSE),                      false, "radiusY(r)",           {NULL, NULL}},
    {PROP_CORNERS,      1, CHECK_CORNERS,  SHAPE_BIT(SHAPE_POLYGON),                      false, "corners(n)",           {NULL, NULL}},
    {PROP_START,        2, CHECK_ANY,      SHAPE_BIT(SHAPE_LINE),                         false, "start(x, y)",          {"x", "y"}},
    {PROP_END,          2, CHECK_ANY,      SHAPE_BIT(SHAPE_LINE),                         false, "end(x, y)",            {"x", "y"}},
    {PROP_FILL,         1, CHECK_COLOR,    AREA_SHAPES,                                   false, "fill(\"#RRGGBB\")",    {NULL, NULL}},
    {PROP_STROKE,       1, CHECK_COLOR,    ALL_SHAPES,                                    false, "stroke(\"#RRGGBB\")",  {NULL, NULL}},
    {PROP_STROKE_WIDTH, 1, CHECK_POSITIVE, ALL_SHAPES,                                    false, "strokeWidth(w)",       {NULL, NULL}},
    {PROP_ROTATE,       1, CHECK_ANY,      ALL_SHAPES,                                    true,  "rotate(degrees)",      {NULL, NULL}},
    {PROP_SCALE,        1, CHECK_POSITIVE, ALL_SHAPES,                                    true,  "scale(factor)",        {NULL, NULL}},
    {PROP_OPACITY,      1, CHECK_PERCENT,  ALL_SHAPES,                                    true,  "opacity(percent)",     {NULL, NULL}},
};

static const PropertySpec *find_spec(PropertyKind kind)
{
    for (size_t i = 0; i < sizeof PROPERTY_SPECS / sizeof PROPERTY_SPECS[0]; i++) {
        if (PROPERTY_SPECS[i].kind == kind) {
            return &PROPERTY_SPECS[i];
        }
    }
    return NULL;   /* cannot happen: every PropertyKind has a row */
}

/* Properties every shape of a kind must declare. */
static const PropertyKind REQUIRED_RECTANGLE[] = {PROP_POSITION, PROP_SIZE};
static const PropertyKind REQUIRED_CIRCLE[]    = {PROP_POSITION, PROP_RADIUS};
static const PropertyKind REQUIRED_ELLIPSE[]   = {PROP_POSITION, PROP_RADIUS_X, PROP_RADIUS_Y};
static const PropertyKind REQUIRED_LINE[]      = {PROP_START, PROP_END};
static const PropertyKind REQUIRED_POLYGON[]   = {PROP_POSITION, PROP_RADIUS, PROP_CORNERS};

static const PropertyKind *required_properties(ShapeKind kind, size_t *count)
{
    switch (kind) {
    case SHAPE_RECTANGLE: *count = 2; return REQUIRED_RECTANGLE;
    case SHAPE_CIRCLE:    *count = 2; return REQUIRED_CIRCLE;
    case SHAPE_ELLIPSE:   *count = 3; return REQUIRED_ELLIPSE;
    case SHAPE_LINE:      *count = 2; return REQUIRED_LINE;
    case SHAPE_POLYGON:   *count = 3; return REQUIRED_POLYGON;
    }
    *count = 0;
    return NULL;
}

/* Properties that animate blocks can drive with `name: from -> to;`. */
typedef enum {
    ANIM_X, ANIM_Y, ANIM_ROTATE, ANIM_SCALE, ANIM_OPACITY, ANIM_COUNT
} AnimTarget;

static const struct {
    const char *name;
    AnimTarget  target;
    ValueCheck  check;
} ANIM_TARGETS[] = {
    {"x",       ANIM_X,       CHECK_ANY},
    {"y",       ANIM_Y,       CHECK_ANY},
    {"rotate",  ANIM_ROTATE,  CHECK_ANY},
    {"scale",   ANIM_SCALE,   CHECK_POSITIVE},
    {"opacity", ANIM_OPACITY, CHECK_PERCENT},
};

#define ANIMATABLE_LIST "x, y, rotate, scale, opacity"
#define KEYFRAME_LIST   "position, rotate, scale, opacity"

/* ------------------------------------------------------------------------
 * Analyzer state and error reporting
 * ---------------------------------------------------------------------- */

typedef struct {
    SemanticResult *result;
    double          canvas_duration;   /* 0 when missing or invalid */
} Analyzer;

/* Which animate block / keyframe group already drives each property of the
 * shape being checked (0 = nobody yet). */
typedef struct {
    const Shape   *shape;
    int            owner[ANIM_COUNT];
    SourceLocation owner_loc[ANIM_COUNT];
} ShapeContext;

static void add_error(Analyzer *a, SourceLocation loc, const char *format, ...)
    MOTIONC_PRINTF(3, 4);

static void add_error(Analyzer *a, SourceLocation loc, const char *format, ...)
{
    SemanticResult *result = a->result;

    if (result->error_count == result->error_capacity) {
        size_t         capacity = result->error_capacity == 0 ? 16 : result->error_capacity * 2;
        SemanticError *bigger   = realloc(result->errors, capacity * sizeof *bigger);
        if (bigger == NULL) {
            result->out_of_memory = true;
            return;
        }
        result->errors         = bigger;
        result->error_capacity = capacity;
    }

    SemanticError *error = &result->errors[result->error_count++];
    error->loc = loc;

    va_list args;
    va_start(args, format);
    vsnprintf(error->message, sizeof error->message, format, args);
    va_end(args);
}

/* ------------------------------------------------------------------------
 * Small helpers
 * ---------------------------------------------------------------------- */

static bool string_is(StringRef ref, const char *text)
{
    return ref.length == strlen(text) && memcmp(ref.start, text, ref.length) == 0;
}

static void describe_value(const Value *value, char *buffer, size_t size)
{
    switch (value->kind) {
    case VALUE_NUMBER:
        snprintf(buffer, size, "number %.10g", value->number);
        break;
    case VALUE_STRING: {
        int length = value->string.length > 40 ? 40 : (int)value->string.length;
        snprintf(buffer, size, "string \"%.*s\"", length, value->string.start);
        break;
    }
    case VALUE_TIME:
        snprintf(buffer, size, "time %.10gs", value->number);
        break;
    default:
        snprintf(buffer, size, "a value of the wrong kind");
        break;
    }
}

/* "rectangle, circle" from a shape bit mask. */
static void shape_list(unsigned mask, char *buffer, size_t size)
{
    size_t used = 0;
    buffer[0] = '\0';
    for (int kind = SHAPE_RECTANGLE; kind <= SHAPE_POLYGON; kind++) {
        if (mask & SHAPE_BIT(kind)) {
            int n = snprintf(buffer + used, size - used, "%s%s",
                             used > 0 ? ", " : "", ast_shape_kind_name((ShapeKind)kind));
            if (n < 0 || (size_t)n >= size - used) {
                return;
            }
            used += (size_t)n;
        }
    }
}

/* "#RRGGBB" with hexadecimal digits (upper or lower case). */
static bool is_valid_color(StringRef text)
{
    if (text.length != 7 || text.start[0] != '#') {
        return false;
    }
    for (size_t i = 1; i < 7; i++) {
        char c = text.start[i];
        bool hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
                   (c >= 'A' && c <= 'F');
        if (!hex) {
            return false;
        }
    }
    return true;
}

static void report_bad_color(Analyzer *a, SourceLocation loc, StringRef text)
{
    int length = text.length > 40 ? 40 : (int)text.length;
    add_error(a, loc,
              "Invalid color \"%.*s\": expected '#' followed by 6 hexadecimal "
              "digits, such as \"#FF5733\"", length, text.start);
}

/* Check a numeric value against a rule. `label` names the thing being
 * checked, e.g. "'size' height" or "Tween start value of 'opacity'". */
static bool check_number(Analyzer *a, SourceLocation loc, const char *label,
                         ValueCheck check, const Value *value)
{
    double x = value->number;

    switch (check) {
    case CHECK_POSITIVE:
        if (!(x > 0)) {
            add_error(a, loc, "%s must be greater than 0 (found %.10g)", label, x);
            return false;
        }
        break;
    case CHECK_PERCENT:
        if (x < 0 || x > 100) {
            add_error(a, loc, "%s must be between 0 and 100 (found %.10g)", label, x);
            return false;
        }
        break;
    case CHECK_CORNERS:
        if (!value->is_integer || x < SEMANTIC_MIN_CORNERS || x > SEMANTIC_MAX_CORNERS) {
            add_error(a, loc, "%s must be a whole number between %d and %d (found %.10g)",
                      label, SEMANTIC_MIN_CORNERS, SEMANTIC_MAX_CORNERS, x);
            return false;
        }
        break;
    case CHECK_ANY:
    case CHECK_COLOR:
        break;
    }
    return true;
}

/* ------------------------------------------------------------------------
 * Canvas
 * ---------------------------------------------------------------------- */

static void check_canvas(Analyzer *a, const Canvas *canvas)
{
    if (canvas->width.number <= 0) {
        add_error(a, canvas->width.loc, "Canvas width must be greater than 0 (found %.10g)",
                  canvas->width.number);
    } else if (canvas->width.number > SEMANTIC_MAX_CANVAS_SIZE) {
        add_error(a, canvas->width.loc, "Canvas width must be at most %d pixels (found %.10g)",
                  SEMANTIC_MAX_CANVAS_SIZE, canvas->width.number);
    }
    if (canvas->height.number <= 0) {
        add_error(a, canvas->height.loc, "Canvas height must be greater than 0 (found %.10g)",
                  canvas->height.number);
    } else if (canvas->height.number > SEMANTIC_MAX_CANVAS_SIZE) {
        add_error(a, canvas->height.loc, "Canvas height must be at most %d pixels (found %.10g)",
                  SEMANTIC_MAX_CANVAS_SIZE, canvas->height.number);
    }

    if (canvas->background.present) {
        const Value *value = &canvas->background.value;
        if (!is_valid_color(value->string)) {
            report_bad_color(a, value->loc, value->string);
        }
    }

    if (canvas->fps.present) {
        const Value *value = &canvas->fps.value;
        if (!(value->number > 0 && value->number <= SEMANTIC_MAX_FPS)) {
            add_error(a, value->loc, "fps must be greater than 0 and at most %d (found %.10g)",
                      SEMANTIC_MAX_FPS, value->number);
        }
    }

    if (!canvas->duration.present) {
        add_error(a, canvas->loc, "Canvas must specify a duration, such as 'duration: 5s;'");
    } else {
        const Value *value = &canvas->duration.value;
        if (value->number <= 0) {
            add_error(a, value->loc, "Canvas duration must be greater than 0s (found %.10gs)",
                      value->number);
        } else if (value->number > SEMANTIC_MAX_CANVAS_DURATION) {
            add_error(a, value->loc, "Canvas duration must not exceed %ds (found %.10gs)",
                      SEMANTIC_MAX_CANVAS_DURATION, value->number);
        } else {
            a->canvas_duration = value->number;
        }
    }
}

/* ------------------------------------------------------------------------
 * Properties (shape bodies and keyframes)
 * ---------------------------------------------------------------------- */

/* Returns true if the property is valid for this shape and context. */
static bool check_property(Analyzer *a, const Shape *shape, const Property *property,
                           bool in_keyframe)
{
    const PropertySpec *spec = find_spec(property->kind);
    const char         *name = ast_property_kind_name(property->kind);

    if (!(spec->shapes & SHAPE_BIT(shape->kind))) {
        char valid[96];
        shape_list(spec->shapes, valid, sizeof valid);
        add_error(a, property->loc,
                  "Property '%s' cannot be used on %s shapes (valid for: %s)", name,
                  ast_shape_kind_name(shape->kind), valid);
        return false;
    }

    if (in_keyframe && !spec->in_keyframe) {
        add_error(a, property->loc,
                  "Property '%s' cannot be used in a keyframe (allowed: " KEYFRAME_LIST ")",
                  name);
        return false;
    }

    if (property->arg_count != (size_t)spec->arg_count) {
        add_error(a, property->loc,
                  "Property '%s' takes %d argument%s, as in %s, but found %lu", name,
                  spec->arg_count, spec->arg_count == 1 ? "" : "s", spec->usage,
                  (unsigned long)property->arg_count);
        return false;
    }

    bool ok = true;
    for (size_t i = 0; i < property->arg_count; i++) {
        const Value *arg = &property->args[i];
        char         found[96];
        describe_value(arg, found, sizeof found);

        if (spec->check == CHECK_COLOR) {
            if (arg->kind != VALUE_STRING) {
                add_error(a, arg->loc,
                          "'%s' must be a color string such as \"#FF5733\", found %s",
                          name, found);
                ok = false;
            } else if (!is_valid_color(arg->string)) {
                report_bad_color(a, arg->loc, arg->string);
                ok = false;
            }
            continue;
        }

        char label[64];
        if (spec->arg_count == 2) {
            snprintf(label, sizeof label, "'%s' %s", name, spec->arg_names[i]);
        } else {
            snprintf(label, sizeof label, "'%s'", name);
        }

        if (arg->kind != VALUE_NUMBER) {
            add_error(a, arg->loc, "%s must be a number, found %s", label, found);
            ok = false;
        } else if (!check_number(a, arg->loc, label, spec->check, arg)) {
            ok = false;
        }
    }
    return ok;
}

/* ------------------------------------------------------------------------
 * Animations
 * ---------------------------------------------------------------------- */

/* Record that animation group `owner` drives property `target`. Two
 * different groups (or two tweens) driving the same property would fight
 * each other, so that is an error. */
static void claim(Analyzer *a, ShapeContext *context, AnimTarget target, int owner,
                  bool is_tween, SourceLocation loc, const char *label)
{
    if (context->owner[target] == 0) {
        context->owner[target]     = owner;
        context->owner_loc[target] = loc;
        return;
    }
    if (is_tween || context->owner[target] != owner) {
        add_error(a, loc,
                  "Property '%s' is animated more than once in shape '%.*s' "
                  "(first animated at line %d)", label,
                  (int)context->shape->name.length, context->shape->name.start,
                  context->owner_loc[target].line);
        context->owner[target]     = owner;   /* report a conflict only once */
        context->owner_loc[target] = loc;
    }
}

static void check_tween(Analyzer *a, ShapeContext *context, const Tween *tween, int owner)
{
    char name[48];
    size_t length = tween->property.length < sizeof name - 1 ? tween->property.length
                                                             : sizeof name - 1;
    memcpy(name, tween->property.start, length);
    name[length] = '\0';

    int index = -1;
    for (size_t i = 0; i < sizeof ANIM_TARGETS / sizeof ANIM_TARGETS[0]; i++) {
        if (string_is(tween->property, ANIM_TARGETS[i].name)) {
            index = (int)i;
        }
    }

    if (index < 0) {
        if (strcmp(name, "position") == 0) {
            add_error(a, tween->loc,
                      "Property 'position' cannot be animated with a tween; use "
                      "separate 'x' and 'y' tweens, or a keyframe with position(x, y)");
        } else {
            add_error(a, tween->loc,
                      "Property '%s' cannot be animated (animatable properties: "
                      ANIMATABLE_LIST ")", name);
        }
        return;
    }

    AnimTarget target = ANIM_TARGETS[index].target;

    if (context->shape->kind == SHAPE_LINE && (target == ANIM_X || target == ANIM_Y)) {
        add_error(a, tween->loc,
                  "Property '%s' cannot be animated on line shapes because lines have "
                  "no position (animate rotate, scale or opacity instead)", name);
        return;
    }

    char label[96];
    snprintf(label, sizeof label, "Tween start value of '%s'", name);
    bool ok = check_number(a, tween->from.loc, label, ANIM_TARGETS[index].check, &tween->from);
    snprintf(label, sizeof label, "Tween end value of '%s'", name);
    ok = check_number(a, tween->to.loc, label, ANIM_TARGETS[index].check, &tween->to) && ok;

    if (ok) {
        claim(a, context, target, owner, true, tween->loc, name);
    }
}

static void check_keyframe_properties(Analyzer *a, ShapeContext *context,
                                      const Keyframe *keyframe, int owner)
{
    bool           seen[PROPERTY_KIND_COUNT];
    SourceLocation first[PROPERTY_KIND_COUNT];
    memset(seen, 0, sizeof seen);
    memset(first, 0, sizeof first);

    for (size_t i = 0; i < keyframe->property_count; i++) {
        const Property *property = &keyframe->properties[i];

        if (seen[property->kind]) {
            add_error(a, property->loc,
                      "Duplicate property '%s' in this keyframe (first declared at line %d)",
                      ast_property_kind_name(property->kind), first[property->kind].line);
            continue;
        }
        seen[property->kind]  = true;
        first[property->kind] = property->loc;

        if (!check_property(a, context->shape, property, true)) {
            continue;
        }

        switch (property->kind) {
        case PROP_POSITION:
            claim(a, context, ANIM_X, owner, false, property->loc, "position");
            claim(a, context, ANIM_Y, owner, false, property->loc, "position");
            break;
        case PROP_ROTATE:
            claim(a, context, ANIM_ROTATE, owner, false, property->loc, "rotate");
            break;
        case PROP_SCALE:
            claim(a, context, ANIM_SCALE, owner, false, property->loc, "scale");
            break;
        case PROP_OPACITY:
            claim(a, context, ANIM_OPACITY, owner, false, property->loc, "opacity");
            break;
        default:
            break;
        }
    }
}

static void check_animation(Analyzer *a, ShapeContext *context,
                            const Animation *animation, int animation_index)
{
    int tween_owner    = animation_index * 2 + 1;   /* non-zero, unique per group */
    int keyframe_owner = animation_index * 2 + 2;

    if (animation->duration.present && animation->duration.value.number <= 0) {
        add_error(a, animation->duration.value.loc,
                  "Animation duration must be greater than 0s (found %.10gs)",
                  animation->duration.value.number);
    }
    if (animation->tween_count > 0 && !animation->duration.present) {
        add_error(a, animation->loc,
                  "This animate block has tweens but no 'duration' setting, "
                  "such as 'duration: 3s;'");
    }

    /* In a block with only keyframes, the keyframe times already say when
     * things happen, so a 'duration' there would be silently ignored. */
    if (animation->keyframe_count > 0 && animation->tween_count == 0 &&
        animation->duration.present) {
        add_error(a, animation->duration.value.loc,
                  "'duration' has no effect in a block with keyframes; "
                  "the keyframe times set the timing");
    }

    for (size_t i = 0; i < animation->tween_count; i++) {
        check_tween(a, context, &animation->tweens[i], tween_owner);
    }

    for (size_t i = 0; i < animation->keyframe_count; i++) {
        const Keyframe *keyframe = &animation->keyframes[i];
        double          time     = keyframe->time.number;

        if (i > 0) {
            const Keyframe *previous = &animation->keyframes[i - 1];
            if (time <= previous->time.number) {
                add_error(a, keyframe->time.loc,
                          "Keyframe time %.10gs must be later than the previous keyframe "
                          "time %.10gs (line %d)", time, previous->time.number,
                          previous->time.loc.line);
            }
        }
        if (a->canvas_duration > 0 && time > a->canvas_duration) {
            add_error(a, keyframe->time.loc,
                      "Keyframe time %.10gs exceeds the canvas duration of %.10gs", time,
                      a->canvas_duration);
        }

        if (keyframe->property_count == 0) {
            add_error(a, keyframe->time.loc,
                      "Keyframe at %.10gs sets no properties; add position, rotate, "
                      "scale or opacity", time);
        }

        check_keyframe_properties(a, context, keyframe, keyframe_owner);
    }
}

/* ------------------------------------------------------------------------
 * Shapes
 * ---------------------------------------------------------------------- */

static void check_shape(Analyzer *a, const Shape *shape)
{
    SemanticResult *result   = a->result;
    const Symbol   *existing = NULL;

    SymtabStatus status = symtab_declare(result->symbols, shape->name, shape->kind,
                                         shape->loc, shape, &existing);
    if (status == SYMTAB_DUPLICATE) {
        add_error(a, shape->name_loc, "Shape name '%.*s' is already declared at line %d",
                  (int)shape->name.length, shape->name.start, existing->loc.line);
    } else if (status == SYMTAB_OUT_OF_MEMORY) {
        result->out_of_memory = true;
    }

    ShapeContext context;
    memset(&context, 0, sizeof context);
    context.shape = shape;

    bool           seen[PROPERTY_KIND_COUNT];
    SourceLocation first[PROPERTY_KIND_COUNT];
    memset(seen, 0, sizeof seen);
    memset(first, 0, sizeof first);

    for (size_t i = 0; i < shape->property_count; i++) {
        const Property *property = &shape->properties[i];

        if (seen[property->kind]) {
            add_error(a, property->loc,
                      "Duplicate property '%s' in shape '%.*s' (first declared at line %d)",
                      ast_property_kind_name(property->kind), (int)shape->name.length,
                      shape->name.start, first[property->kind].line);
            continue;
        }
        seen[property->kind]  = true;
        first[property->kind] = property->loc;

        check_property(a, shape, property, false);
    }

    size_t                 required_count = 0;
    const PropertyKind    *required       = required_properties(shape->kind, &required_count);
    for (size_t i = 0; i < required_count; i++) {
        if (!seen[required[i]]) {
            add_error(a, shape->loc,
                      "Shape '%.*s' is missing required property '%s', as in %s",
                      (int)shape->name.length, shape->name.start,
                      ast_property_kind_name(required[i]), find_spec(required[i])->usage);
        }
    }

    for (size_t i = 0; i < shape->animation_count; i++) {
        check_animation(a, &context, &shape->animations[i], (int)i);
    }
}

/* ------------------------------------------------------------------------
 * Public functions
 * ---------------------------------------------------------------------- */

/* Errors are found shape by shape, not in file order (for example a shape's
 * animations are checked after its properties). A stable insertion sort puts
 * them in source order; error lists are small, so this is fast enough. */
static void sort_errors(SemanticError *errors, size_t count)
{
    for (size_t i = 1; i < count; i++) {
        SemanticError key = errors[i];
        size_t        j   = i;
        while (j > 0 && (errors[j - 1].loc.line > key.loc.line ||
                         (errors[j - 1].loc.line == key.loc.line &&
                          errors[j - 1].loc.column > key.loc.column))) {
            errors[j] = errors[j - 1];
            j--;
        }
        errors[j] = key;
    }
}

bool semantic_analyze(const Program *program, SemanticResult *result)
{
    memset(result, 0, sizeof *result);

    result->symbols = symtab_create();
    if (result->symbols == NULL) {
        result->out_of_memory = true;
        return false;
    }

    Analyzer analyzer;
    analyzer.result          = result;
    analyzer.canvas_duration = 0.0;

    check_canvas(&analyzer, &program->canvas);
    for (size_t i = 0; i < program->shape_count; i++) {
        check_shape(&analyzer, &program->shapes[i]);
    }

    sort_errors(result->errors, result->error_count);
    return result->error_count == 0 && !result->out_of_memory;
}

void semantic_result_free(SemanticResult *result)
{
    symtab_destroy(result->symbols);
    free(result->errors);
    memset(result, 0, sizeof *result);
}

void semantic_errors_print(const SemanticResult *result, const char *filename, FILE *out)
{
    for (size_t i = 0; i < result->error_count; i++) {
        const SemanticError *error = &result->errors[i];
        fprintf(out, "%s:%d:%d\nSemantic Error: %s\n", filename, error->loc.line,
                error->loc.column, error->message);
    }
    if (result->out_of_memory) {
        fprintf(out, "%s\nSemantic Error: out of memory; the analysis is incomplete\n", filename);
    }
}
