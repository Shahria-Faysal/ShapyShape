/*
 * tests/ir_tests.c
 *
 * Unit tests for the IR: AST -> IR conversion, defaults, tracks, and the
 * rule that the IR does not depend on the source text or the AST.
 * Run under AddressSanitizer this also proves ir_destroy() frees everything.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ast.h"
#include "ir.h"
#include "parser.h"
#include "semantic.h"

static int g_checks   = 0;
static int g_failures = 0;

#define CHECK(condition)                                                     \
    do {                                                                     \
        g_checks++;                                                          \
        if (!(condition)) {                                                  \
            g_failures++;                                                    \
            fprintf(stderr, "  FAIL %s:%d: %s\n", __FILE__, __LINE__,        \
                    #condition);                                             \
        }                                                                    \
    } while (0)

static bool near(double a, double b)
{
    return fabs(a - b) < 1e-9;
}

/* Parse, analyse (must be valid) and convert `source`; free the front end. */
static IrProgram *compile(const char *source)
{
    ParseError error;
    Program   *program = parse_program(source, "test.motion", &error);
    if (program == NULL) {
        fprintf(stderr, "    test program does not parse: %d:%d %s\n", error.line,
                error.column, error.message);
        CHECK(program != NULL);
        return NULL;
    }

    SemanticResult result;
    bool           valid = semantic_analyze(program, &result);
    if (!valid) {
        fprintf(stderr, "    test program is not semantically valid:\n");
        semantic_errors_print(&result, "test.motion", stderr);
    }
    CHECK(valid);

    IrProgram *ir = valid ? ir_generate(program) : NULL;
    CHECK(!valid || ir != NULL);

    semantic_result_free(&result);
    ast_program_destroy(program);
    return ir;
}

#define CANVAS(extra) "canvas 800 600 { duration: 4s; " extra " }\n"

static void test_canvas(void)
{
    IrProgram *ir = compile("canvas 1280 720 { background \"#1a2B3c\"; fps 60; duration: 5s; }");
    CHECK(ir != NULL);
    if (ir == NULL) return;
    CHECK(ir->canvas.width == 1280 && ir->canvas.height == 720);
    CHECK(ir->canvas.background.r == 0x1A && ir->canvas.background.g == 0x2B &&
          ir->canvas.background.b == 0x3C);
    CHECK(near(ir->canvas.fps, 60) && near(ir->canvas.duration, 5));
    CHECK(ir->shape_count == 0 && ir->shapes == NULL);
    ir_destroy(ir);

    /* Defaults: black background, 30 fps. */
    ir = compile("canvas 100 50 { duration: 0.5s; }");
    CHECK(ir != NULL);
    if (ir == NULL) return;
    CHECK(ir->canvas.background.r == 0 && ir->canvas.background.g == 0 &&
          ir->canvas.background.b == 0);
    CHECK(near(ir->canvas.fps, IR_DEFAULT_FPS) && near(ir->canvas.duration, 0.5));
    ir_destroy(ir);
}

static void test_defaults_and_static_values(void)
{
    IrProgram *ir = compile(CANVAS("")
        "rectangle box { position(200, 300); size(150, 100); }\n"
        "rectangle styled { position(1, 2); size(3, 4); fill(\"#FF5733\");\n"
        "  stroke(\"#ffffff\"); strokeWidth(2.5); rotate(15); scale(1.5); opacity(90); }\n");
    CHECK(ir != NULL);
    if (ir == NULL) return;
    CHECK(ir->shape_count == 2);

    const IrShape *box = &ir->shapes[0];
    CHECK(box->kind == IR_SHAPE_RECTANGLE && strcmp(box->name, "box") == 0);
    CHECK(near(box->x, 200) && near(box->y, 300));
    CHECK(near(box->geometry.rectangle.width, 150) && near(box->geometry.rectangle.height, 100));
    CHECK(!box->fill.enabled && !box->stroke.enabled);
    CHECK(near(box->rotation, 0) && near(box->scale, 1) && near(box->opacity, 1));
    CHECK(near(box->stroke_width, IR_DEFAULT_STROKE_WIDTH));
    for (int p = 0; p < IR_PROP_COUNT; p++) {
        CHECK(ir_shape_track(box, (IrProperty)p) == NULL);
    }

    const IrShape *styled = &ir->shapes[1];
    CHECK(strcmp(styled->name, "styled") == 0);
    CHECK(styled->fill.enabled && styled->fill.color.r == 0xFF &&
          styled->fill.color.g == 0x57 && styled->fill.color.b == 0x33);
    CHECK(styled->stroke.enabled && styled->stroke.color.r == 0xFF &&
          styled->stroke.color.g == 0xFF && styled->stroke.color.b == 0xFF);
    CHECK(near(styled->stroke_width, 2.5));
    CHECK(near(styled->rotation, 15) && near(styled->scale, 1.5));
    CHECK(near(styled->opacity, 0.9));            /* 0..100 became 0..1 */
    ir_destroy(ir);
}

static void test_shape_geometry(void)
{
    IrProgram *ir = compile(CANVAS("")
        "circle c { position(10, 20); radius(60); }\n"
        "ellipse e { position(30, 40); radiusX(90); radiusY(50); }\n"
        "line l { start(100, 100); end(400, 250); stroke(\"#FFFFFF\"); }\n"
        "polygon p { corners(6); radius(80); position(5, 6); }\n");
    CHECK(ir != NULL);
    if (ir == NULL) return;
    CHECK(ir->shape_count == 4);

    CHECK(ir->shapes[0].kind == IR_SHAPE_CIRCLE && near(ir->shapes[0].geometry.circle.radius, 60));
    CHECK(near(ir->shapes[0].x, 10) && near(ir->shapes[0].y, 20));

    CHECK(ir->shapes[1].kind == IR_SHAPE_ELLIPSE);
    CHECK(near(ir->shapes[1].geometry.ellipse.radius_x, 90) &&
          near(ir->shapes[1].geometry.ellipse.radius_y, 50));

    /* A line becomes a center plus a half-vector. */
    const IrShape *line = &ir->shapes[2];
    CHECK(line->kind == IR_SHAPE_LINE);
    CHECK(near(line->x, 250) && near(line->y, 175));
    CHECK(near(line->geometry.line.half_dx, 150) && near(line->geometry.line.half_dy, 75));

    const IrShape *polygon = &ir->shapes[3];
    CHECK(polygon->kind == IR_SHAPE_POLYGON);
    CHECK(polygon->geometry.polygon.corners == 6 && near(polygon->geometry.polygon.radius, 80));
    ir_destroy(ir);
}

static void test_tween_becomes_track(void)
{
    IrProgram *ir = compile(CANVAS("")
        "rectangle box { position(100, 300); size(100, 100);\n"
        "  animate { x: 100 -> 900; opacity: 100 -> 20; duration: 3s; ease: easeInOut; loop: true; } }\n");
    CHECK(ir != NULL);
    if (ir == NULL) return;
    const IrShape *box = &ir->shapes[0];

    const IrTrack *x = ir_shape_track(box, IR_PROP_X);
    CHECK(x != NULL);
    if (x != NULL) {
        CHECK(x->key_count == 2);
        CHECK(x->easing == IR_EASE_IN_OUT && x->loop);
        CHECK(near(x->length, 3));
        CHECK(near(x->keys[0].time, 0) && near(x->keys[0].value, 100));
        CHECK(near(x->keys[1].time, 3) && near(x->keys[1].value, 900));
    }

    const IrTrack *opacity = ir_shape_track(box, IR_PROP_OPACITY);
    CHECK(opacity != NULL && opacity->key_count == 2);
    if (opacity != NULL && opacity->key_count == 2) {
        CHECK(near(opacity->keys[0].value, 1.0) && near(opacity->keys[1].value, 0.2));
    }

    CHECK(ir_shape_track(box, IR_PROP_Y) == NULL);       /* not animated */
    CHECK(near(box->y, 300));                            /* keeps its static value */
    ir_destroy(ir);
}

/* All tracks of one keyframe block loop with the block's length (its last
 * keyframe), even a property that is missing from the last keyframe. */
static void test_keyframe_block_loop_length(void)
{
    IrProgram *ir = compile(CANVAS("")
        "rectangle r { position(0, 0); size(1, 1);\n"
        "  animate { loop: true;\n"
        "    keyframe 0s { rotate(0); opacity(0); }\n"
        "    keyframe 2s { rotate(90); opacity(100); }\n"
        "    keyframe 4s { rotate(180); } } }\n");
    CHECK(ir != NULL);
    if (ir == NULL) return;
    const IrShape *r = &ir->shapes[0];
    CHECK(near(r->tracks[IR_PROP_ROTATE].length, 4));
    CHECK(near(r->tracks[IR_PROP_OPACITY].length, 4));      /* its own last key is at 2s */
    CHECK(r->tracks[IR_PROP_OPACITY].key_count == 2);
    ir_destroy(ir);
}

static void test_keyframes_become_tracks(void)
{
    IrProgram *ir = compile(CANVAS("")
        "rectangle box { position(0, 0); size(10, 10);\n"
        "  animate {\n"
        "    keyframe 0s { position(100, 100); rotate(0); }\n"
        "    keyframe 1s { rotate(45); }\n"
        "    keyframe 2.5s { position(500, 100); rotate(90); opacity(50); }\n"
        "  } }\n");
    CHECK(ir != NULL);
    if (ir == NULL) return;
    const IrShape *box = &ir->shapes[0];

    /* position(x, y) feeds both the X and the Y track. */
    const IrTrack *x = ir_shape_track(box, IR_PROP_X);
    const IrTrack *y = ir_shape_track(box, IR_PROP_Y);
    CHECK(x != NULL && x->key_count == 2 && y != NULL && y->key_count == 2);
    if (x != NULL && x->key_count == 2 && y != NULL && y->key_count == 2) {
        CHECK(near(x->keys[0].value, 100) && near(x->keys[1].value, 500));
        CHECK(near(y->keys[0].value, 100) && near(y->keys[1].value, 100));
        CHECK(near(x->keys[1].time, 2.5) && near(x->length, 2.5));
    }

    /* A keyframe only adds keys for the properties it mentions. */
    const IrTrack *rotate = ir_shape_track(box, IR_PROP_ROTATE);
    CHECK(rotate != NULL && rotate->key_count == 3);
    if (rotate != NULL && rotate->key_count == 3) {
        CHECK(near(rotate->keys[1].time, 1) && near(rotate->keys[1].value, 45));
        CHECK(rotate->easing == IR_EASE_LINEAR && !rotate->loop);
    }

    const IrTrack *opacity = ir_shape_track(box, IR_PROP_OPACITY);
    /* The first opacity keyframe is at 2.5s, so the track starts at 0s with
     * the shape's static opacity (1.0). */
    CHECK(opacity != NULL && opacity->key_count == 2);
    if (opacity != NULL && opacity->key_count == 2) {
        CHECK(near(opacity->keys[0].time, 0) && near(opacity->keys[0].value, 1.0));
        CHECK(near(opacity->keys[1].time, 2.5) && near(opacity->keys[1].value, 0.5));
    }
    CHECK(ir_shape_track(box, IR_PROP_SCALE) == NULL);
    ir_destroy(ir);
}

/* A track that starts after 0s begins at the shape's static value. */
static void test_implicit_start_key(void)
{
    IrProgram *ir = compile(CANVAS("")
        "rectangle a { position(40, 60); size(10, 10); opacity(80); rotate(15); scale(2);\n"
        "  animate { keyframe 3s { opacity(50); position(100, 70); scale(4); } } }\n"
        "rectangle b { position(40, 60); size(10, 10);\n"
        "  animate { keyframe 0s { opacity(50); } keyframe 2s { opacity(100); } } }\n"
        "rectangle c { position(40, 60); size(10, 10); opacity(40);\n"
        "  animate { opacity: 100 -> 0; duration: 2s; } }\n"
        "line d { start(10, 10); end(30, 50); stroke(\"#FFFFFF\"); rotate(30);\n"
        "  animate { keyframe 1s { rotate(90); } } }\n");
    CHECK(ir != NULL);
    if (ir == NULL) return;

    /* a: every animated property gets (0s, static) first; others stay untracked. */
    const IrShape *a = &ir->shapes[0];
    const IrTrack *opacity = ir_shape_track(a, IR_PROP_OPACITY);
    const IrTrack *x       = ir_shape_track(a, IR_PROP_X);
    const IrTrack *y       = ir_shape_track(a, IR_PROP_Y);
    const IrTrack *scale   = ir_shape_track(a, IR_PROP_SCALE);
    CHECK(opacity != NULL && opacity->key_count == 2 && x != NULL && x->key_count == 2 &&
          y != NULL && y->key_count == 2 && scale != NULL && scale->key_count == 2);
    if (opacity != NULL && opacity->key_count == 2) {
        CHECK(near(opacity->keys[0].time, 0) && near(opacity->keys[0].value, 0.8));
        CHECK(near(opacity->keys[1].time, 3) && near(opacity->keys[1].value, 0.5));
        CHECK(near(opacity->length, 3));
    }
    if (x != NULL && x->key_count == 2 && y != NULL && y->key_count == 2) {
        CHECK(near(x->keys[0].value, 40) && near(x->keys[1].value, 100));
        CHECK(near(y->keys[0].value, 60) && near(y->keys[1].value, 70));
    }
    if (scale != NULL && scale->key_count == 2) {
        CHECK(near(scale->keys[0].value, 2) && near(scale->keys[1].value, 4));
    }
    CHECK(ir_shape_track(a, IR_PROP_ROTATE) == NULL);

    /* b: the first keyframe is already at 0s, so nothing is added. */
    const IrTrack *b_opacity = ir_shape_track(&ir->shapes[1], IR_PROP_OPACITY);
    CHECK(b_opacity != NULL && b_opacity->key_count == 2);
    if (b_opacity != NULL && b_opacity->key_count == 2) {
        CHECK(near(b_opacity->keys[0].value, 0.5));
    }

    /* c: a tween starts at 0s with its own `from` value, not the static one. */
    const IrTrack *c_opacity = ir_shape_track(&ir->shapes[2], IR_PROP_OPACITY);
    CHECK(c_opacity != NULL && c_opacity->key_count == 2 && near(c_opacity->keys[0].value, 1.0));

    /* d: lines follow the same rule. */
    const IrTrack *d_rotate = ir_shape_track(&ir->shapes[3], IR_PROP_ROTATE);
    CHECK(d_rotate != NULL && d_rotate->key_count == 2);
    if (d_rotate != NULL && d_rotate->key_count == 2) {
        CHECK(near(d_rotate->keys[0].value, 30) && near(d_rotate->keys[1].value, 90));
    }
    ir_destroy(ir);
}

static void test_two_animate_blocks(void)
{
    /* Different properties in different blocks, each with its own settings. */
    IrProgram *ir = compile(CANVAS("")
        "circle c { position(10, 10); radius(5);\n"
        "  animate { x: 0 -> 100; duration: 1s; ease: easeIn; }\n"
        "  animate { rotate: 0 -> 360; duration: 2s; loop: true; } }\n");
    CHECK(ir != NULL);
    if (ir == NULL) return;
    const IrTrack *x      = ir_shape_track(&ir->shapes[0], IR_PROP_X);
    const IrTrack *rotate = ir_shape_track(&ir->shapes[0], IR_PROP_ROTATE);
    CHECK(x != NULL && rotate != NULL);
    if (x != NULL && rotate != NULL) {
        CHECK(x->easing == IR_EASE_IN && !x->loop && near(x->length, 1));
        CHECK(rotate->easing == IR_EASE_LINEAR && rotate->loop && near(rotate->length, 2));
    }
    ir_destroy(ir);
}

/* The core promise: after ir_generate() the IR needs neither the source text
 * nor the AST. We overwrite the source and free the AST, then read the IR.
 * AddressSanitizer would flag any leftover pointer into either of them. */
static void test_ir_is_independent_of_source(void)
{
    const char *text =
        "canvas 640 480 { background \"#102030\"; fps 24; duration: 2s; }\n"
        "rectangle someVeryLongShapeName { position(1, 2); size(3, 4); fill(\"#FF0000\");\n"
        "  animate { x: 1 -> 2; duration: 1s; } }\n";

    char *source = malloc(strlen(text) + 1);
    CHECK(source != NULL);
    if (source == NULL) return;
    strcpy(source, text);

    ParseError error;
    Program   *program = parse_program(source, "test.motion", &error);
    CHECK(program != NULL);
    if (program == NULL) { free(source); return; }

    SemanticResult result;
    CHECK(semantic_analyze(program, &result));
    IrProgram *ir = ir_generate(program);
    CHECK(ir != NULL);

    semantic_result_free(&result);
    ast_program_destroy(program);
    memset(source, 'X', strlen(source));     /* destroy the source text... */
    free(source);                            /* ...and release it          */

    if (ir == NULL) return;
    CHECK(strcmp(ir->shapes[0].name, "someVeryLongShapeName") == 0);
    CHECK(ir->shapes[0].fill.color.r == 0xFF);
    CHECK(ir->canvas.background.b == 0x30 && near(ir->canvas.fps, 24));
    const IrTrack *x = ir_shape_track(&ir->shapes[0], IR_PROP_X);
    CHECK(x != NULL && x->key_count == 2 && near(x->keys[1].value, 2));
    ir_destroy(ir);
}

static void test_names_and_destroy(void)
{
    CHECK(strcmp(ir_shape_kind_name(IR_SHAPE_POLYGON), "polygon") == 0);
    CHECK(strcmp(ir_property_name(IR_PROP_OPACITY), "opacity") == 0);
    CHECK(strcmp(ir_easing_name(IR_EASE_IN_OUT), "easeInOut") == 0);
    ir_destroy(NULL);                        /* must be allowed */
}

int main(void)
{
    test_canvas();
    test_defaults_and_static_values();
    test_shape_geometry();
    test_tween_becomes_track();
    test_keyframes_become_tracks();
    test_implicit_start_key();
    test_keyframe_block_loop_length();
    test_two_animate_blocks();
    test_ir_is_independent_of_source();
    test_names_and_destroy();

    if (g_failures > 0) {
        fprintf(stderr, "ir_tests: %d of %d checks FAILED\n", g_failures, g_checks);
        return 1;
    }
    printf("ir_tests: all %d checks passed\n", g_checks);
    return 0;
}
