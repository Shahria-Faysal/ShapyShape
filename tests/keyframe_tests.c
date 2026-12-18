/*
 * tests/keyframe_tests.c
 *
 * Phase 8: keyframe animation and easing, checked as numbers (no SDL).
 *
 * Every expected value below was worked out by hand from the formula
 *
 *     u     = (t - A.time) / (B.time - A.time)       A, B = the keys around t
 *     value = A.value + (B.value - A.value) * ease(u)
 *
 * with ease(u) = u (linear), u*u (easeIn), u*(2-u) (easeOut) and
 * 2u^2 / 1-2(1-u)^2 (easeInOut). Easing restarts in every segment: it shapes
 * the movement between two neighbouring keyframes, not the whole animation.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "animation.h"
#include "ast.h"
#include "ir.h"
#include "parser.h"
#include "scene.h"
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

static void check_near_at(int line, const char *what, double actual, double expected,
                          double time)
{
    g_checks++;
    if (!(fabs(actual - expected) < 1e-9)) {
        g_failures++;
        fprintf(stderr, "  FAIL %s:%d: %s at t=%gs is %.12g, expected %.12g\n", __FILE__,
                line, what, time, actual, expected);
    }
}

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

/* One rectangle named box (static position 100,200), 10 s canvas, plus `body`. */
#define PROGRAM(body)                                                        \
    "canvas 800 600 { fps 30; duration: 10s; }\n"                            \
    "rectangle box {\n"                                                      \
    "    position(100, 200); size(50, 50); fill(\"#FF0000\");\n"             \
    body                                                                     \
    "}\n"

/* The example from the project brief (section 5.3); `ease_line` is optional. */
#define BRIEF_KEYFRAMES(ease_line)                                           \
    PROGRAM("animate {\n" ease_line                                          \
            "    keyframe 0s { position(100, 100); rotate(0); }\n"           \
            "    keyframe 2s { position(500, 100); rotate(90); }\n"          \
            "    keyframe 4s { position(500, 500); rotate(180); }\n"         \
            "}\n")

/* One row of an expectation table: at time t, the x, y and rotation. */
typedef struct {
    double t, x, y, rotate;
} Row;

#define ROW_COUNT(rows) (sizeof(rows) / sizeof((rows)[0]))

static void check_rows(const IrProgram *ir, const Row *rows, size_t count, int line)
{
    for (size_t i = 0; i < count; i++) {
        ShapeState s = shape_state_at(&ir->shapes[0], rows[i].t);
        check_near_at(line, "x", s.x, rows[i].x, rows[i].t);
        check_near_at(line, "y", s.y, rows[i].y, rows[i].t);
        check_near_at(line, "rotate", s.rotation, rows[i].rotate, rows[i].t);
    }
}

/* ------------------------------------------------------------------------
 * 1. Keyframe storage in the IR
 * ---------------------------------------------------------------------- */

static void test_storage(void)
{
    IrProgram *ir = compile(BRIEF_KEYFRAMES(""));
    CHECK(ir != NULL);
    if (ir == NULL) return;

    /* position(x, y) fills the X and Y tracks; rotate fills the rotate track;
     * properties no keyframe mentions have no track. */
    const IrShape *box = &ir->shapes[0];
    CHECK(box->tracks[IR_PROP_X].key_count == 3);
    CHECK(box->tracks[IR_PROP_Y].key_count == 3);
    CHECK(box->tracks[IR_PROP_ROTATE].key_count == 3);
    CHECK(box->tracks[IR_PROP_SCALE].key_count == 0);
    CHECK(box->tracks[IR_PROP_OPACITY].key_count == 0);

    const IrKey *x = box->tracks[IR_PROP_X].keys;
    CHECK(x[0].time == 0 && x[0].value == 100);
    CHECK(x[1].time == 2 && x[1].value == 500);
    CHECK(x[2].time == 4 && x[2].value == 500);
    const IrKey *rotate = box->tracks[IR_PROP_ROTATE].keys;
    CHECK(rotate[1].time == 2 && rotate[1].value == 90);
    CHECK(rotate[2].time == 4 && rotate[2].value == 180);
    CHECK(box->tracks[IR_PROP_X].length == 4);
    CHECK(box->tracks[IR_PROP_X].easing == IR_EASE_LINEAR);
    ir_destroy(ir);
}

/* ------------------------------------------------------------------------
 * 2. Finding the right pair of keyframes + 3. interpolating (linear)
 * ---------------------------------------------------------------------- */

static void test_brief_example_linear(void)
{
    IrProgram *ir = compile(BRIEF_KEYFRAMES(""));
    CHECK(ir != NULL);
    if (ir == NULL) return;

    /* First segment (0s..2s): x 100->500, rotate 0->90.
     * Second segment (2s..4s): y 100->500, rotate 90->180. */
    static const Row rows[] = {
        {0.0,  100, 100,   0.0},
        {0.5,  200, 100,  22.5},
        {1.0,  300, 100,  45.0},
        {1.5,  400, 100,  67.5},
        {2.0,  500, 100,  90.0},    /* exactly on the middle keyframe        */
        {2.5,  500, 200, 112.5},
        {3.0,  500, 300, 135.0},
        {3.5,  500, 400, 157.5},
        {4.0,  500, 500, 180.0},    /* last keyframe                         */
        {4.5,  500, 500, 180.0},    /* final state is retained afterwards    */
        {10.0, 500, 500, 180.0},
        {1e6,  500, 500, 180.0},
    };
    check_rows(ir, rows, ROW_COUNT(rows), __LINE__);
    ir_destroy(ir);
}

static void test_pair_selection_uneven_keys(void)
{
    /* Five keys that are NOT evenly spaced: 0s=0, 1s=10, 1.5s=20, 4s=50, 10s=0. */
    IrProgram *ir = compile(PROGRAM(
        "animate {\n"
        "    keyframe 0s { rotate(0); }\n"
        "    keyframe 1s { rotate(10); }\n"
        "    keyframe 1.5s { rotate(20); }\n"
        "    keyframe 4s { rotate(50); }\n"
        "    keyframe 10s { rotate(0); }\n"
        "}\n"));
    CHECK(ir != NULL);
    if (ir == NULL) return;

    static const Row rows[] = {
        {0.5,   100, 200,  5.0},    /* 0 -> 10 over 1 s: halfway           */
        {1.0,   100, 200, 10.0},    /* on a key                            */
        {1.25,  100, 200, 15.0},    /* 10 -> 20 over 0.5 s: halfway        */
        {1.5,   100, 200, 20.0},
        {2.75,  100, 200, 35.0},    /* 20 -> 50 over 2.5 s: 1.25/2.5 = 0.5 */
        {4.0,   100, 200, 50.0},
        {7.0,   100, 200, 25.0},    /* 50 -> 0 over 6 s: halfway           */
        {10.0,  100, 200,  0.0},
        {12.0,  100, 200,  0.0},
    };
    check_rows(ir, rows, ROW_COUNT(rows), __LINE__);

    /* Just before and just after a key, the value is continuous (no jump). */
    double before = shape_state_at(&ir->shapes[0], 1.5 - 1e-12).rotation;
    double after  = shape_state_at(&ir->shapes[0], 1.5 + 1e-12).rotation;
    check_near_at(__LINE__, "rotate before key", before, 20.0, 1.5);
    check_near_at(__LINE__, "rotate after key", after, 20.0, 1.5);
    ir_destroy(ir);
}

/* ------------------------------------------------------------------------
 * 4-7. Easing: linear (above), ease-in, ease-out, ease-in-out
 * ---------------------------------------------------------------------- */

static void test_ease_in(void)
{
    /* ease(u) = u*u, restarted in each segment. */
    IrProgram *ir = compile(BRIEF_KEYFRAMES("    ease: easeIn;\n"));
    CHECK(ir != NULL);
    if (ir == NULL) return;

    static const Row rows[] = {
        {0.0,  100, 100,   0.0},
        {0.5,  125, 100,   5.625},     /* u = .25, ease = .0625 */
        {1.0,  200, 100,  22.5},       /* u = .5,  ease = .25   */
        {1.5,  325, 100,  50.625},     /* u = .75, ease = .5625 */
        {2.0,  500, 100,  90.0},
        {2.5,  500, 125,  95.625},     /* second segment starts slow again */
        {3.0,  500, 200, 112.5},
        {3.5,  500, 325, 140.625},
        {4.0,  500, 500, 180.0},
    };
    check_rows(ir, rows, ROW_COUNT(rows), __LINE__);
    ir_destroy(ir);
}

static void test_ease_out(void)
{
    /* ease(u) = u * (2 - u). */
    IrProgram *ir = compile(BRIEF_KEYFRAMES("    ease: easeOut;\n"));
    CHECK(ir != NULL);
    if (ir == NULL) return;

    static const Row rows[] = {
        {0.0,  100, 100,   0.0},
        {0.5,  275, 100,  39.375},     /* u = .25, ease = .4375 */
        {1.0,  400, 100,  67.5},       /* u = .5,  ease = .75   */
        {1.5,  475, 100,  84.375},     /* u = .75, ease = .9375 */
        {2.0,  500, 100,  90.0},
        {2.5,  500, 275, 129.375},
        {3.0,  500, 400, 157.5},
        {3.5,  500, 475, 174.375},
        {4.0,  500, 500, 180.0},
    };
    check_rows(ir, rows, ROW_COUNT(rows), __LINE__);
    ir_destroy(ir);
}

static void test_ease_in_out(void)
{
    /* ease(u) = 2u^2 for u < .5, else 1 - 2(1-u)^2. */
    IrProgram *ir = compile(BRIEF_KEYFRAMES("    ease: easeInOut;\n"));
    CHECK(ir != NULL);
    if (ir == NULL) return;

    static const Row rows[] = {
        {0.0,  100, 100,   0.0},
        {0.5,  150, 100,  11.25},      /* u = .25, ease = .125 */
        {1.0,  300, 100,  45.0},       /* u = .5,  ease = .5   */
        {1.5,  450, 100,  78.75},      /* u = .75, ease = .875 */
        {2.0,  500, 100,  90.0},
        {2.5,  500, 150, 101.25},
        {3.0,  500, 300, 135.0},
        {3.5,  500, 450, 168.75},
        {4.0,  500, 500, 180.0},
    };
    check_rows(ir, rows, ROW_COUNT(rows), __LINE__);
    ir_destroy(ir);
}

static void test_ease_linear_explicit(void)
{
    /* Saying `ease: linear` is the same as saying nothing. */
    IrProgram *plain  = compile(BRIEF_KEYFRAMES(""));
    IrProgram *linear = compile(BRIEF_KEYFRAMES("    ease: linear;\n"));
    CHECK(plain != NULL && linear != NULL);
    if (plain != NULL && linear != NULL) {
        for (double t = 0; t <= 4.5; t += 0.25) {
            ShapeState a = shape_state_at(&plain->shapes[0], t);
            ShapeState b = shape_state_at(&linear->shapes[0], t);
            CHECK(a.x == b.x && a.y == b.y && a.rotation == b.rotation);
        }
    }
    ir_destroy(plain);
    ir_destroy(linear);
}

/* ------------------------------------------------------------------------
 * Several properties at once, and properties in only some keyframes
 * ---------------------------------------------------------------------- */

static void test_all_properties_at_once(void)
{
    IrProgram *ir = compile(PROGRAM(
        "animate {\n"
        "    keyframe 0s { position(0, 0);     rotate(0);   scale(1); opacity(100); }\n"
        "    keyframe 2s { position(200, 100); rotate(360); scale(3); opacity(0); }\n"
        "}\n"));
    CHECK(ir != NULL);
    if (ir == NULL) return;

    ShapeState s = shape_state_at(&ir->shapes[0], 0.5);       /* a quarter of the way */
    check_near_at(__LINE__, "x", s.x, 50, 0.5);
    check_near_at(__LINE__, "y", s.y, 25, 0.5);
    check_near_at(__LINE__, "rotate", s.rotation, 90, 0.5);
    check_near_at(__LINE__, "scale", s.scale, 1.5, 0.5);
    check_near_at(__LINE__, "opacity", s.opacity, 0.75, 0.5);  /* language 0..100, runtime 0..1 */

    s = shape_state_at(&ir->shapes[0], 1.0);
    check_near_at(__LINE__, "x", s.x, 100, 1.0);
    check_near_at(__LINE__, "scale", s.scale, 2, 1.0);
    check_near_at(__LINE__, "opacity", s.opacity, 0.5, 1.0);

    s = shape_state_at(&ir->shapes[0], 5.0);                   /* held at the end */
    check_near_at(__LINE__, "x", s.x, 200, 5.0);
    check_near_at(__LINE__, "rotate", s.rotation, 360, 5.0);
    check_near_at(__LINE__, "scale", s.scale, 3, 5.0);
    check_near_at(__LINE__, "opacity", s.opacity, 0, 5.0);
    ir_destroy(ir);
}

static void test_property_in_some_keyframes(void)
{
    /* rotate appears in the first and last keyframe only, so it interpolates
     * straight between them and ignores the middle keyframe (which only has
     * opacity). Properties no keyframe mentions keep their static value. */
    IrProgram *ir = compile(PROGRAM(
        "animate {\n"
        "    keyframe 0s { rotate(0); }\n"
        "    keyframe 1s { opacity(50); }\n"
        "    keyframe 4s { rotate(120); opacity(100); }\n"
        "}\n"));
    CHECK(ir != NULL);
    if (ir == NULL) return;

    ShapeState s = shape_state_at(&ir->shapes[0], 2.0);
    check_near_at(__LINE__, "rotate", s.rotation, 60, 2.0);     /* halfway 0 -> 120 */
    /* opacity: keys at 1s (0.5) and 4s (1.0); at 2s it is 1/3 of the way. */
    check_near_at(__LINE__, "opacity", s.opacity, 0.5 + 0.5 / 3.0, 2.0);
    check_near_at(__LINE__, "x", s.x, 100, 2.0);                 /* static values */
    check_near_at(__LINE__, "y", s.y, 200, 2.0);
    check_near_at(__LINE__, "scale", s.scale, 1, 2.0);

    /* Rule (documented in ir.h): a track whose first keyframe is after 0s
     * starts from the shape's static value. Opacity is 1 at t = 0 and fades
     * to 0.5 at 1s: halfway (0.75) at 0.5s. */
    s = shape_state_at(&ir->shapes[0], 0.0);
    check_near_at(__LINE__, "opacity at t=0 (static value)", s.opacity, 1.0, 0.0);
    s = shape_state_at(&ir->shapes[0], 0.5);
    check_near_at(__LINE__, "opacity halfway to its first key", s.opacity, 0.75, 0.5);
    ir_destroy(ir);
}

static void test_first_keyframe_not_at_zero(void)
{
    IrProgram *ir = compile(PROGRAM(
        "animate {\n"
        "    keyframe 1s { rotate(10); }\n"
        "    keyframe 3s { rotate(50); }\n"
        "}\n"));
    CHECK(ir != NULL);
    if (ir == NULL) return;

    static const Row rows[] = {
        {0.0, 100, 200, 0.0},       /* starts from the static rotation (0)  */
        {0.5, 100, 200, 5.0},       /* ...and moves to the first keyframe   */
        {1.0, 100, 200, 10.0},
        {2.0, 100, 200, 30.0},
        {3.0, 100, 200, 50.0},
        {9.0, 100, 200, 50.0},
    };
    check_rows(ir, rows, ROW_COUNT(rows), __LINE__);
    ir_destroy(ir);
}

static void test_single_keyframe(void)
{
    IrProgram *ir = compile(PROGRAM("animate { keyframe 2s { rotate(30); } }\n"));
    CHECK(ir != NULL);
    if (ir == NULL) return;
    /* One keyframe at 2s: rotation goes from its static value (0) to 30. */
    static const Row rows[] = {{0.0, 100, 200, 0}, {1.0, 100, 200, 15}, {2.0, 100, 200, 30},
                               {7.0, 100, 200, 30}};
    check_rows(ir, rows, ROW_COUNT(rows), __LINE__);
    ir_destroy(ir);
}

/* ------------------------------------------------------------------------
 * Looping keyframes (regression: all properties must loop in step)
 * ---------------------------------------------------------------------- */

#define LOOP_PROGRAM                                                         \
    PROGRAM("animate {\n"                                                    \
            "    loop: true;\n"                                              \
            "    keyframe 0s { rotate(0);   opacity(0); }\n"                 \
            "    keyframe 2s { rotate(90);  opacity(100); }\n"               \
            "    keyframe 4s { rotate(180); }\n"                             \
            "}\n")

static void test_loop_keeps_properties_in_step(void)
{
    IrProgram *ir = compile(LOOP_PROGRAM);
    CHECK(ir != NULL);
    if (ir == NULL) return;

    /* opacity has no key at 4s, but the block is 4s long, so opacity must
     * hold 1.0 from 2s to 4s and only then restart together with rotate. */
    CHECK(ir->shapes[0].tracks[IR_PROP_ROTATE].length == 4);
    CHECK(ir->shapes[0].tracks[IR_PROP_OPACITY].length == 4);

    static const struct { double t, rotate, opacity; } expected[] = {
        {0.0, 0.0, 0.0},
        {1.0, 45.0, 0.5},
        {2.0, 90.0, 1.0},
        {3.0, 135.0, 1.0},     /* opacity holds: this was wrong before the fix */
        {3.9, 175.5, 1.0},
        {4.0, 0.0, 0.0},       /* both restart together                         */
        {5.0, 45.0, 0.5},
        {7.0, 135.0, 1.0},
        {8.5, 22.5, 0.25},     /* 8.5 mod 4 = 0.5 */
    };
    for (size_t i = 0; i < sizeof expected / sizeof expected[0]; i++) {
        ShapeState s = shape_state_at(&ir->shapes[0], expected[i].t);
        check_near_at(__LINE__, "rotate", s.rotation, expected[i].rotate, expected[i].t);
        check_near_at(__LINE__, "opacity", s.opacity, expected[i].opacity, expected[i].t);
    }
    ir_destroy(ir);
}

static void test_loop_with_easing(void)
{
    /* easeIn, looping every 2 s; the restart is a jump back to the first key. */
    IrProgram *ir = compile(PROGRAM(
        "animate {\n"
        "    ease: easeIn; loop: true;\n"
        "    keyframe 0s { scale(1); }\n"
        "    keyframe 1s { scale(3); }\n"
        "    keyframe 2s { scale(1); }\n"
        "}\n"));
    CHECK(ir != NULL);
    if (ir == NULL) return;

    static const struct { double t, scale; } expected[] = {
        {0.5, 1.5},      /* u = .5 -> .25 : 1 + 2 * .25         */
        {1.0, 3.0},
        {1.5, 2.5},      /* u = .5 -> .25 : 3 + (1 - 3) * .25   */
        {2.0, 1.0},      /* wrapped to 0                        */
        {2.5, 1.5},      /* second round                        */
        {101.5, 2.5},    /* 101.5 mod 2 = 1.5                   */
    };
    for (size_t i = 0; i < sizeof expected / sizeof expected[0]; i++) {
        ShapeState s = shape_state_at(&ir->shapes[0], expected[i].t);
        check_near_at(__LINE__, "scale", s.scale, expected[i].scale, expected[i].t);
    }
    ir_destroy(ir);
}

/* ------------------------------------------------------------------------
 * Existing tweens still work, also next to keyframes
 * ---------------------------------------------------------------------- */

static void test_tween_unchanged_and_mixed_blocks(void)
{
    /* x is a tween with easing; rotate and opacity use keyframes in another block. */
    IrProgram *ir = compile(PROGRAM(
        "animate { x: 0 -> 400; duration: 4s; ease: easeIn; }\n"
        "animate {\n"
        "    keyframe 0s { rotate(0); opacity(100); }\n"
        "    keyframe 2s { rotate(90); opacity(0); }\n"
        "}\n"));
    CHECK(ir != NULL);
    if (ir == NULL) return;

    ShapeState s = shape_state_at(&ir->shapes[0], 2.0);
    check_near_at(__LINE__, "x", s.x, 100, 2.0);         /* u = .5, ease = .25: 0 + 400 * .25 */
    check_near_at(__LINE__, "rotate", s.rotation, 90, 2.0);
    check_near_at(__LINE__, "opacity", s.opacity, 0, 2.0);

    s = shape_state_at(&ir->shapes[0], 1.0);
    check_near_at(__LINE__, "x", s.x, 25, 1.0);          /* u = .25, ease = .0625 */
    check_near_at(__LINE__, "rotate", s.rotation, 45, 1.0);
    check_near_at(__LINE__, "opacity", s.opacity, 0.5, 1.0);

    s = shape_state_at(&ir->shapes[0], 6.0);
    check_near_at(__LINE__, "x", s.x, 400, 6.0);         /* tween finished, held */
    check_near_at(__LINE__, "rotate", s.rotation, 90, 6.0);
    ir_destroy(ir);
}

/* ------------------------------------------------------------------------
 * Time, not frames
 * ---------------------------------------------------------------------- */

static void test_frame_rate_independent(void)
{
    IrProgram *ir = compile(BRIEF_KEYFRAMES("    ease: easeInOut;\n"));
    CHECK(ir != NULL);
    if (ir == NULL) return;

    /* Frame i at 30 FPS and frame 2i at 60 FPS are the same instant. */
    for (int frame = 0; frame <= 150; frame++) {
        ShapeState a = shape_state_at(&ir->shapes[0], frame / 30.0);
        ShapeState b = shape_state_at(&ir->shapes[0], (2.0 * frame) / 60.0);
        CHECK(a.x == b.x && a.y == b.y && a.rotation == b.rotation);
    }
    ir_destroy(ir);
}

/* ------------------------------------------------------------------------ */

int main(void)
{
    test_storage();
    test_brief_example_linear();
    test_pair_selection_uneven_keys();
    test_ease_in();
    test_ease_out();
    test_ease_in_out();
    test_ease_linear_explicit();
    test_all_properties_at_once();
    test_property_in_some_keyframes();
    test_first_keyframe_not_at_zero();
    test_single_keyframe();
    test_loop_keeps_properties_in_step();
    test_loop_with_easing();
    test_tween_unchanged_and_mixed_blocks();
    test_frame_rate_independent();

    if (g_failures > 0) {
        fprintf(stderr, "keyframe_tests: %d of %d checks FAILED\n", g_failures, g_checks);
        return 1;
    }
    printf("keyframe_tests: all %d checks passed\n", g_checks);
    return 0;
}
