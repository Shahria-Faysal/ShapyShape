/*
 * include/ast.h
 *
 * Abstract Syntax Tree (AST) for MotionC.
 *
 * Ownership rules:
 *   - A Program owns the whole tree. ast_program_destroy() frees every node
 *     and every array inside it, in one call.
 *   - Variable-size lists (shapes, properties, tweens, ...) are growable
 *     arrays. The ast_*_add_*() functions append a zero-initialised element
 *     and return a pointer to it, so a node is part of the tree from the
 *     moment it is created. If parsing fails half-way, destroying the
 *     Program still frees everything.
 *   - Names and strings are NOT copied: a StringRef points into the source
 *     text, so the source buffer must outlive the Program.
 */
#ifndef MOTIONC_AST_H
#define MOTIONC_AST_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

/* ------------------------------------------------------------------------
 * Basic building blocks
 * ---------------------------------------------------------------------- */

typedef struct {
    int line;     /* 1-based */
    int column;   /* 1-based */
} SourceLocation;

/* A piece of source text: pointer + length (NOT NUL-terminated). */
typedef struct {
    const char *start;
    size_t      length;
} StringRef;

typedef enum {
    VALUE_NUMBER,   /* 1280, 3.5, -15           */
    VALUE_STRING,   /* "#FF5733"                */
    VALUE_TIME,     /* 5s (number = seconds)    */
    VALUE_BOOL,     /* true / false             */
    VALUE_EASING    /* linear, easeIn, ...      */
} ValueKind;

typedef enum {
    EASING_LINEAR,
    EASING_EASE_IN,
    EASING_EASE_OUT,
    EASING_EASE_IN_OUT
} EasingKind;

/* A literal value. Which fields are meaningful depends on `kind`. */
typedef struct {
    ValueKind      kind;
    SourceLocation loc;          /* where the value starts               */
    double         number;       /* VALUE_NUMBER, VALUE_TIME (seconds)   */
    bool           is_integer;   /* VALUE_NUMBER: written without a '.'  */
    StringRef      string;       /* VALUE_STRING: text without quotes    */
    bool           boolean;      /* VALUE_BOOL                           */
    EasingKind     easing;       /* VALUE_EASING                         */
} Value;

/* An optional "name value;" setting, such as `fps 60;` or `loop: true;`. */
typedef struct {
    bool           present;      /* false if the setting was not written */
    SourceLocation name_loc;     /* location of the setting's name       */
    Value          value;
} Setting;

/* ------------------------------------------------------------------------
 * Nodes
 * ---------------------------------------------------------------------- */

typedef enum {
    PROP_POSITION,
    PROP_SIZE,
    PROP_RADIUS,
    PROP_RADIUS_X,
    PROP_RADIUS_Y,
    PROP_CORNERS,
    PROP_START,
    PROP_END,
    PROP_FILL,
    PROP_STROKE,
    PROP_STROKE_WIDTH,
    PROP_ROTATE,
    PROP_SCALE,
    PROP_OPACITY
} PropertyKind;

/* position(200, 300);  -- a property name followed by arguments. */
typedef struct {
    PropertyKind   kind;
    SourceLocation loc;          /* location of the property name */
    Value         *args;
    size_t         arg_count;
    size_t         arg_capacity;
} Property;

/* x: 200 -> 900;  -- one animated property, from a value to a value. */
typedef struct {
    SourceLocation loc;          /* location of the property name */
    StringRef      property;     /* "x", "y", "rotate", ...       */
    Value          from;
    Value          to;
} Tween;

/* keyframe 2s { position(500, 100); rotate(90); } */
typedef struct {
    SourceLocation loc;          /* location of the 'keyframe' keyword */
    Value          time;         /* VALUE_TIME                         */
    Property      *properties;
    size_t         property_count;
    size_t         property_capacity;
} Keyframe;

/* animate { duration: 3s; ease: linear; loop: true; x: 1 -> 2; keyframe ... } */
typedef struct {
    SourceLocation loc;          /* location of the 'animate' keyword */
    Setting        duration;     /* VALUE_TIME   */
    Setting        ease;         /* VALUE_EASING */
    Setting        loop;         /* VALUE_BOOL   */
    Tween         *tweens;
    size_t         tween_count;
    size_t         tween_capacity;
    Keyframe      *keyframes;
    size_t         keyframe_count;
    size_t         keyframe_capacity;
} Animation;

typedef enum {
    SHAPE_RECTANGLE,
    SHAPE_CIRCLE,
    SHAPE_ELLIPSE,
    SHAPE_LINE,
    SHAPE_POLYGON
} ShapeKind;

typedef struct {
    ShapeKind      kind;
    SourceLocation loc;          /* location of the shape keyword */
    StringRef      name;
    SourceLocation name_loc;
    Property      *properties;
    size_t         property_count;
    size_t         property_capacity;
    Animation     *animations;
    size_t         animation_count;
    size_t         animation_capacity;
} Shape;

typedef struct {
    SourceLocation loc;          /* location of the 'canvas' keyword */
    Value          width;        /* VALUE_NUMBER, always an integer  */
    Value          height;       /* VALUE_NUMBER, always an integer  */
    Setting        background;   /* VALUE_STRING */
    Setting        fps;          /* VALUE_NUMBER */
    Setting        duration;     /* VALUE_TIME   */
} Canvas;

/* The struct has a tag (`struct Program`) so that ir.h can mention the type
 * without including this whole header. */
typedef struct Program {
    Canvas  canvas;
    Shape  *shapes;
    size_t  shape_count;
    size_t  shape_capacity;
} Program;

/* ------------------------------------------------------------------------
 * Creation and destruction
 * ---------------------------------------------------------------------- */

/* Create an empty program. Returns NULL if memory runs out. */
Program *ast_program_create(void);

/* Free the program and everything it owns. NULL is allowed. */
void ast_program_destroy(Program *program);

/* Each function appends one zero-initialised element and returns a pointer
 * to it, or NULL if memory runs out. The pointer stays valid until the next
 * add on the SAME list (growing the list may move its elements). */
Shape     *ast_program_add_shape(Program *program);
Property  *ast_shape_add_property(Shape *shape);
Animation *ast_shape_add_animation(Shape *shape);
Tween     *ast_animation_add_tween(Animation *animation);
Keyframe  *ast_animation_add_keyframe(Animation *animation);
Property  *ast_keyframe_add_property(Keyframe *keyframe);
Value     *ast_property_add_arg(Property *property);

/* ------------------------------------------------------------------------
 * Debugging helpers
 * ---------------------------------------------------------------------- */

const char *ast_shape_kind_name(ShapeKind kind);
const char *ast_property_kind_name(PropertyKind kind);
const char *ast_easing_name(EasingKind kind);

/* Print the tree in a readable form, e.g.
 *   Program
 *   |-- Canvas 1280 x 720  [1:1]
 *   `-- Shape rectangle 'box'  [6:1]
 */
void ast_print(const Program *program, FILE *out);

#endif /* MOTIONC_AST_H */
