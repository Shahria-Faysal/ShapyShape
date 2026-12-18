/*
 * tests/animation_tests.c
 *
 * Unit tests for the animation runtime (interpolation.c, animation.c,
 * scene.c). No SDL and no window: every test checks numbers.
 *
 * Two kinds of test:
 *   - hand-built tracks, to pin down the exact rules (hold, loop, edge cases)
 *   - programs compiled from .motion text, to prove the whole chain
 *     source -> IR -> runtime gives the expected values.
 *
 * Run under AddressSanitizer (-DMOTIONC_SANITIZE=ON) this also proves the
 * Scene frees everything it allocates.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "animation.h"
#include "ast.h"
#include "interpolation.h"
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

/* Compare with a tiny tolerance and print both numbers when it fails. */
#define CHECK_NEAR(actual, expected)                                         \
    do {                                                                     \
        double a_ = (actual), e_ = (expected);                               \
        g_checks++;                                                          \
        if (!(fabs(a_ - e_) < 1e-9)) {                                       \
            g_failures++;                                                    \
            fprintf(stderr, "  FAIL %s:%d: %s = %.12g, expected %.12g\n",    \
                    __FILE__, __LINE__, #actual, a_, e_);                    \
        }                                                                    \
    } while (0)

/* Parse, analyse and convert `source`; the front end is freed before return. */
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

/* One-shape program: canvas 10 s long, a rectangle named box, plus `body`. */
#define PROGRAM(body)                                                        \
    "canvas 800 600 { fps 30; duration: 10s; }\n"                            \
    "rectangle box {\n"                                                      \
    "    position(100, 200); size(50, 50); fill(\"#FF0000\");\n"             \
    body                                                                     \
    "}\n"

/* State of the first shape at `time`. */
static ShapeState state_at(const IrProgram *ir, double time)
{
    return shape_state_at(&ir->shapes[0], time);
}

/* ------------------------------------------------------------------------
 * interpolation.c
 * ---------------------------------------------------------------------- */

static void test_lerp(void)
{
    CHECK_NEAR(interpolation_lerp(100, 900, 0.0), 100);
    CHECK_NEAR(interpolation_lerp(100, 900, 1.0), 900);
    CHECK_NEAR(interpolation_lerp(100, 900, 0.5), 500);
    CHECK_NEAR(interpolation_lerp(100, 900, 0.25), 300);
    CHECK_NEAR(interpolation_lerp(900, 100, 0.25), 700);     /* counting down */
    CHECK_NEAR(interpolation_lerp(-50, 50, 0.5), 0);         /* negative values */
    CHECK_NEAR(interpolation_lerp(7, 7, 0.37), 7);           /* nothing to change */
}

static void test_easing(void)
{
    const IrEasing all[] = {IR_EASE_LINEAR, IR_EASE_IN, IR_EASE_OUT, IR_EASE_IN_OUT};

    for (size_t i = 0; i < sizeof all / sizeof all[0]; i++) {
        CHECK_NEAR(interpolation_ease(all[i], 0.0), 0.0);    /* every curve starts at 0 */
        CHECK_NEAR(interpolation_ease(all[i], 1.0), 1.0);    /* and ends at 1           */
        CHECK_NEAR(interpolation_ease(all[i], -3.0), 0.0);   /* u is clamped            */
        CHECK_NEAR(interpolation_ease(all[i], 7.0), 1.0);
        CHECK_NEAR(interpolation_ease(all[i], NAN), 0.0);

        /* Never decreasing: the animated value never moves backwards. */
        double previous = 0.0;
        for (int step = 1; step <= 100; step++) {
            double eased = interpolation_ease(all[i], step / 100.0);
            CHECK(eased >= previous - 1e-12);
            previous = eased;
        }
    }

    CHECK_NEAR(interpolation_ease(IR_EASE_LINEAR, 0.3), 0.3);
    CHECK_NEAR(interpolation_ease(IR_EASE_IN, 0.5), 0.25);      /* slow start */
    CHECK_NEAR(interpolation_ease(IR_EASE_OUT, 0.5), 0.75);     /* fast start */
    CHECK_NEAR(interpolation_ease(IR_EASE_IN_OUT, 0.5), 0.5);   /* symmetric  */
    CHECK_NEAR(interpolation_ease(IR_EASE_IN_OUT, 0.25), 0.125);
    CHECK_NEAR(interpolation_ease(IR_EASE_IN_OUT, 0.75), 0.875);
}

/* ------------------------------------------------------------------------
 * track_evaluate() on hand-built tracks
 * ---------------------------------------------------------------------- */

static void test_track_basics(void)
{
    IrKey keys[] = {{0.0, 100.0}, {3.0, 900.0}};
    IrTrack track = {IR_EASE_LINEAR, false, 3.0, keys, 2};

    CHECK_NEAR(track_evaluate(&track, 0.0, -1), 100);
    CHECK_NEAR(track_evaluate(&track, 1.5, -1), 500);
    CHECK_NEAR(track_evaluate(&track, 2.0, -1), 100 + 800.0 * 2.0 / 3.0);
    CHECK_NEAR(track_evaluate(&track, 0.75, -1), 300);
    CHECK_NEAR(track_evaluate(&track, 3.0, -1), 900);

    /* Final-state retention: after the end the value stays at the last key. */
    CHECK_NEAR(track_evaluate(&track, 3.0001, -1), 900);
    CHECK_NEAR(track_evaluate(&track, 100.0, -1), 900);
    CHECK_NEAR(track_evaluate(&track, 1e9, -1), 900);

    /* Odd inputs never produce NaN: they count as time 0. */
    CHECK_NEAR(track_evaluate(&track, -5.0, -1), 100);
    CHECK_NEAR(track_evaluate(&track, NAN, -1), 100);
    CHECK_NEAR(track_evaluate(&track, INFINITY, -1), 100);
}

static void test_track_not_animated(void)
{
    /* No track, or an empty one: the static value is returned unchanged. */
    CHECK_NEAR(track_evaluate(NULL, 2.0, 42.5), 42.5);

    IrTrack empty = {IR_EASE_LINEAR, false, 0.0, NULL, 0};
    CHECK_NEAR(track_evaluate(&empty, 2.0, 42.5), 42.5);
}

static void test_track_multiple_segments(void)
{
    /* Three keys: 0 -> 100 in the first two seconds, then 100 -> 40 in the next two. */
    IrKey keys[] = {{0.0, 0.0}, {2.0, 100.0}, {4.0, 40.0}};
    IrTrack track = {IR_EASE_LINEAR, false, 4.0, keys, 3};

    CHECK_NEAR(track_evaluate(&track, 1.0, 0), 50);
    CHECK_NEAR(track_evaluate(&track, 2.0, 0), 100);     /* exactly on a key */
    CHECK_NEAR(track_evaluate(&track, 3.0, 0), 70);      /* second segment   */
    CHECK_NEAR(track_evaluate(&track, 4.0, 0), 40);
    CHECK_NEAR(track_evaluate(&track, 9.0, 0), 40);

    /* The first key does not have to be at 0 s: before it, its value holds. */
    IrKey late_keys[] = {{1.0, 10.0}, {3.0, 30.0}};
    IrTrack late = {IR_EASE_LINEAR, false, 3.0, late_keys, 2};
    CHECK_NEAR(track_evaluate(&late, 0.0, 0), 10);
    CHECK_NEAR(track_evaluate(&late, 0.99, 0), 10);
    CHECK_NEAR(track_evaluate(&late, 2.0, 0), 20);

    /* A single key is a constant. */
    IrKey one_key[] = {{0.0, 5.0}};
    IrTrack single = {IR_EASE_LINEAR, true, 0.0, one_key, 1};
    CHECK_NEAR(track_evaluate(&single, 0.0, 0), 5);
    CHECK_NEAR(track_evaluate(&single, 3.0, 0), 5);
}

static void test_track_loop(void)
{
    IrKey keys[] = {{0.0, 0.0}, {2.0, 100.0}};
    IrTrack track = {IR_EASE_LINEAR, true, 2.0, keys, 2};

    CHECK_NEAR(track_evaluate(&track, 0.0, -1), 0);
    CHECK_NEAR(track_evaluate(&track, 1.0, -1), 50);
    CHECK_NEAR(track_evaluate(&track, 1.5, -1), 75);
    CHECK_NEAR(track_evaluate(&track, 2.0, -1), 0);      /* wrapped to the start */
    CHECK_NEAR(track_evaluate(&track, 2.5, -1), 25);     /* second round         */
    CHECK_NEAR(track_evaluate(&track, 3.0, -1), 50);
    CHECK_NEAR(track_evaluate(&track, 4.0, -1), 0);      /* third round starts   */
    CHECK_NEAR(track_evaluate(&track, 101.0, -1), 50);   /* 101 = 50 * 2 + 1     */

    /* The same track without loop holds its final value instead. */
    track.loop = false;
    CHECK_NEAR(track_evaluate(&track, 2.5, -1), 100);
    CHECK_NEAR(track_evaluate(&track, 101.0, -1), 100);
}

static void test_track_easing(void)
{
    IrKey keys[] = {{0.0, 0.0}, {2.0, 100.0}};
    IrTrack track = {IR_EASE_IN, false, 2.0, keys, 2};

    /* Halfway in time (u = 0.5) the eased value is ease(0.5) * 100. */
    CHECK_NEAR(track_evaluate(&track, 1.0, 0), 25);
    track.easing = IR_EASE_OUT;
    CHECK_NEAR(track_evaluate(&track, 1.0, 0), 75);
    track.easing = IR_EASE_IN_OUT;
    CHECK_NEAR(track_evaluate(&track, 1.0, 0), 50);
    CHECK_NEAR(track_evaluate(&track, 0.5, 0), 12.5);

    /* Easing never changes where the animation starts and ends. */
    CHECK_NEAR(track_evaluate(&track, 0.0, 0), 0);
    CHECK_NEAR(track_evaluate(&track, 2.0, 0), 100);
}

/* ------------------------------------------------------------------------
 * Programs compiled from source text
 * ---------------------------------------------------------------------- */

static void test_program_tween(void)
{
    IrProgram *ir = compile(PROGRAM("animate { x: 100 -> 900; duration: 3s; }"));
    CHECK(ir != NULL);
    if (ir == NULL) return;

    CHECK_NEAR(state_at(ir, 0.0).x, 100);
    CHECK_NEAR(state_at(ir, 1.5).x, 500);
    CHECK_NEAR(state_at(ir, 3.0).x, 900);
    CHECK_NEAR(state_at(ir, 8.0).x, 900);            /* held until the composition ends */

    /* Properties without a track keep the values written in the program. */
    ShapeState s = state_at(ir, 1.5);
    CHECK_NEAR(s.y, 200);
    CHECK_NEAR(s.rotation, 0);
    CHECK_NEAR(s.scale, 1);
    CHECK_NEAR(s.opacity, 1);
    ir_destroy(ir);
}

static void test_program_simultaneous_properties(void)
{
    /* Five properties, each with its own duration, animated at once. The
     * language declares opacity as 0..100; the IR (and so the runtime) uses 0..1. */
    IrProgram *ir = compile(PROGRAM(
        "animate { x: 100 -> 500; duration: 4s; }\n"
        "animate { y: 200 -> 0; duration: 2s; }\n"
        "animate { rotate: 0 -> 360; duration: 8s; }\n"
        "animate { scale: 1 -> 3; duration: 2s; }\n"
        "animate { opacity: 100 -> 0; duration: 5s; }\n"));
    CHECK(ir != NULL);
    if (ir == NULL) return;

    ShapeState s = state_at(ir, 1.0);
    CHECK_NEAR(s.x, 200);          /* 1/4 of the way */
    CHECK_NEAR(s.y, 100);          /* 1/2            */
    CHECK_NEAR(s.rotation, 45);    /* 1/8            */
    CHECK_NEAR(s.scale, 2);        /* 1/2            */
    CHECK_NEAR(s.opacity, 0.8);    /* 1/5 of the way from 1 to 0 */

    /* At 2 s the y and scale tweens are finished and hold; the rest go on. */
    s = state_at(ir, 2.0);
    CHECK_NEAR(s.x, 300);
    CHECK_NEAR(s.y, 0);
    CHECK_NEAR(s.rotation, 90);
    CHECK_NEAR(s.scale, 3);
    CHECK_NEAR(s.opacity, 0.6);

    s = state_at(ir, 6.0);         /* x, scale, y, opacity done; rotate at 6/8 */
    CHECK_NEAR(s.x, 500);
    CHECK_NEAR(s.y, 0);
    CHECK_NEAR(s.rotation, 270);
    CHECK_NEAR(s.scale, 3);
    CHECK_NEAR(s.opacity, 0);
    ir_destroy(ir);
}

static void test_program_two_properties_one_block(void)
{
    IrProgram *ir = compile(PROGRAM(
        "animate { x: 0 -> 100; y: 0 -> 50; duration: 2s; ease: easeIn; }"));
    CHECK(ir != NULL);
    if (ir == NULL) return;

    ShapeState s = state_at(ir, 1.0);
    CHECK_NEAR(s.x, 25);           /* easeIn at u = 0.5 is 0.25 */
    CHECK_NEAR(s.y, 12.5);
    ir_destroy(ir);
}

static void test_program_loop(void)
{
    IrProgram *ir = compile(PROGRAM("animate { x: 0 -> 100; duration: 2s; loop: true; }"));
    CHECK(ir != NULL);
    if (ir == NULL) return;

    CHECK_NEAR(state_at(ir, 1.0).x, 50);
    CHECK_NEAR(state_at(ir, 2.0).x, 0);              /* restarted */
    CHECK_NEAR(state_at(ir, 2.5).x, 25);
    CHECK_NEAR(state_at(ir, 5.0).x, 50);             /* 5 = 2 * 2 + 1 */
    ir_destroy(ir);
}

static void test_program_keyframes(void)
{
    IrProgram *ir = compile(PROGRAM(
        "animate {\n"
        "    keyframe 0s { position(100, 100); rotate(0); }\n"
        "    keyframe 2s { position(500, 100); rotate(90); }\n"
        "    keyframe 4s { position(500, 500); rotate(180); }\n"
        "}\n"));
    CHECK(ir != NULL);
    if (ir == NULL) return;

    ShapeState s = state_at(ir, 1.0);
    CHECK_NEAR(s.x, 300); CHECK_NEAR(s.y, 100); CHECK_NEAR(s.rotation, 45);

    s = state_at(ir, 2.0);
    CHECK_NEAR(s.x, 500); CHECK_NEAR(s.y, 100); CHECK_NEAR(s.rotation, 90);

    s = state_at(ir, 3.0);
    CHECK_NEAR(s.x, 500); CHECK_NEAR(s.y, 300); CHECK_NEAR(s.rotation, 135);

    s = state_at(ir, 4.0);
    CHECK_NEAR(s.x, 500); CHECK_NEAR(s.y, 500); CHECK_NEAR(s.rotation, 180);

    s = state_at(ir, 9.0);                           /* final state is kept */
    CHECK_NEAR(s.x, 500); CHECK_NEAR(s.y, 500); CHECK_NEAR(s.rotation, 180);
    ir_destroy(ir);
}

/* ------------------------------------------------------------------------
 * Time, not frames
 * ---------------------------------------------------------------------- */

static bool same_state(ShapeState a, ShapeState b)
{
    /* Exact (bit for bit) equality: the runtime must not drift. */
    return a.x == b.x && a.y == b.y && a.rotation == b.rotation &&
           a.scale == b.scale && a.opacity == b.opacity;
}

static void test_frame_rate_independence(void)
{
    IrProgram *ir = compile(PROGRAM(
        "animate { x: 100 -> 900; duration: 3s; ease: easeInOut; }\n"
        "animate { rotate: 0 -> 360; duration: 5s; loop: true; }\n"
        "animate { opacity: 100 -> 20; duration: 4s; }\n"));
    CHECK(ir != NULL);
    if (ir == NULL) return;

    /* The state at 2.0 s as a program sees it at different frame rates:
     * frame number 2 * fps, at time frame / fps. */
    const int rates[] = {24, 25, 30, 50, 60, 120, 144};
    ShapeState direct = state_at(ir, 2.0);
    for (size_t r = 0; r < sizeof rates / sizeof rates[0]; r++) {
        int    fps   = rates[r];
        double time  = (2.0 * fps) / fps;
        CHECK(time == 2.0);
        CHECK(same_state(state_at(ir, time), direct));
    }

    /* Every frame of a 30 FPS run lands on a frame of a 60 FPS run: the
     * states must be identical, not just close. */
    for (int frame = 0; frame <= 300; frame++) {
        double t30 = frame / 30.0;
        double t60 = (2.0 * frame) / 60.0;
        CHECK(t30 == t60);
        CHECK(same_state(state_at(ir, t30), state_at(ir, t60)));
    }

    /* No memory of earlier calls: ask for later times first, then 2.0 again. */
    Scene *scene = scene_create(ir);
    CHECK(scene != NULL);
    if (scene != NULL) {
        scene_evaluate(scene, 9.7);
        scene_evaluate(scene, 0.3);
        scene_evaluate(scene, 2.0);
        CHECK(same_state(scene->states[0], direct));

        Scene *fresh = scene_create(ir);
        CHECK(fresh != NULL);
        if (fresh != NULL) {
            scene_evaluate(fresh, 2.0);
            CHECK(same_state(fresh->states[0], scene->states[0]));
            scene_destroy(fresh);
        }
        scene_destroy(scene);
    }
    ir_destroy(ir);
}

/* ------------------------------------------------------------------------
 * Scene
 * ---------------------------------------------------------------------- */

static void test_scene(void)
{
    IrProgram *ir = compile(
        "canvas 400 300 { duration: 4s; }\n"
        "rectangle still {\n"
        "    position(10, 20); size(30, 40); fill(\"#112233\"); rotate(15); opacity(50);\n"
        "}\n"
        "circle mover {\n"
        "    position(0, 100); radius(10); fill(\"#445566\");\n"
        "    animate { x: 0 -> 400; duration: 4s; }\n"
        "}\n");
    CHECK(ir != NULL);
    if (ir == NULL) return;

    Scene *scene = scene_create(ir);
    CHECK(scene != NULL);
    if (scene == NULL) { ir_destroy(ir); return; }
    CHECK(scene->count == 2 && scene->program == ir);

    /* Right after creation the states are the static values. */
    CHECK(same_state(scene->states[0], shape_state_initial(&ir->shapes[0])));
    CHECK_NEAR(scene->states[0].rotation, 15);
    CHECK_NEAR(scene->states[0].opacity, 0.5);

    scene_evaluate(scene, 1.0);
    CHECK_NEAR(scene->states[0].x, 10);              /* static shape does not move */
    CHECK_NEAR(scene->states[0].rotation, 15);
    CHECK_NEAR(scene->states[1].x, 100);             /* the other shape does       */
    CHECK_NEAR(scene->states[1].y, 100);

    scene_evaluate(scene, 4.0);
    CHECK_NEAR(scene->states[1].x, 400);

    scene_destroy(scene);
    ir_destroy(ir);
}

static void test_scene_edge_cases(void)
{
    scene_destroy(NULL);                             /* allowed */
    CHECK(scene_create(NULL) == NULL);

    /* A program with no shapes still gives a valid (empty) scene. */
    IrProgram *ir = compile("canvas 100 100 { duration: 1s; }");
    CHECK(ir != NULL);
    if (ir == NULL) return;
    Scene *scene = scene_create(ir);
    CHECK(scene != NULL);
    if (scene != NULL) {
        CHECK(scene->count == 0);
        scene_evaluate(scene, 0.5);                  /* must not crash */
        scene_destroy(scene);
    }
    ir_destroy(ir);
}

/* ------------------------------------------------------------------------ */

int main(void)
{
    test_lerp();
    test_easing();
    test_track_basics();
    test_track_not_animated();
    test_track_multiple_segments();
    test_track_loop();
    test_track_easing();
    test_program_tween();
    test_program_simultaneous_properties();
    test_program_two_properties_one_block();
    test_program_loop();
    test_program_keyframes();
    test_frame_rate_independence();
    test_scene();
    test_scene_edge_cases();

    if (g_failures > 0) {
        fprintf(stderr, "animation_tests: %d of %d checks FAILED\n", g_failures, g_checks);
        return 1;
    }
    printf("animation_tests: all %d checks passed\n", g_checks);
    return 0;
}
