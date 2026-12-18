/*
 * tests/frame_tests.c
 *
 * Whole-frame tests: .motion text -> IR -> Playback -> scene_evaluate ->
 * renderer_draw_scene -> pixels. This is exactly the per-frame work of the
 * live preview, minus the SDL window, so it can run anywhere.
 *
 * The main test has several shapes moving and rotating at the same time and
 * checks where their pixels are at three moments.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ast.h"
#include "ir.h"
#include "parser.h"
#include "playback.h"
#include "renderer.h"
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

static const IrColor BG    = {0x10, 0x20, 0x30};
static const IrColor RED   = {0xFF, 0x00, 0x00};
static const IrColor GREEN = {0x00, 0xFF, 0x00};
static const IrColor BLUE  = {0x00, 0x00, 0xFF};

#define PIXEL_IS(fb, x, y, c)                                                \
    (framebuffer_get_pixel((fb), (x), (y)).r == (c).r &&                     \
     framebuffer_get_pixel((fb), (x), (y)).g == (c).g &&                     \
     framebuffer_get_pixel((fb), (x), (y)).b == (c).b)

static IrProgram *compile(const char *source)
{
    ParseError error;
    Program   *program = parse_program(source, "test.motion", &error);
    if (program == NULL) {
        fprintf(stderr, "    does not parse: %d:%d %s\n", error.line, error.column, error.message);
        CHECK(program != NULL);
        return NULL;
    }
    SemanticResult result;
    bool           valid = semantic_analyze(program, &result);
    if (!valid) {
        semantic_errors_print(&result, "test.motion", stderr);
    }
    CHECK(valid);
    IrProgram *ir = valid ? ir_generate(program) : NULL;
    semantic_result_free(&result);
    ast_program_destroy(program);
    return ir;
}

/* One frame at composition time `t`, exactly as the preview does it. */
static void draw_frame(const IrProgram *ir, Scene *scene, Framebuffer *fb, double t)
{
    scene_evaluate(scene, t);
    renderer_draw_scene(fb, ir, scene->states);
}

/* Three shapes, three kinds of simultaneous change over 2 seconds:
 *   bar     slides right AND turns a quarter turn
 *   ball    moves down AND (separately) keeps its x
 *   spinner turns half a turn AND grows 1x -> 2x
 */
static const char *SCENE =
    "canvas 500 450 { background \"#102030\"; duration: 2s; }\n"
    "rectangle bar { position(100, 100); size(120, 20); fill(\"#FF0000\");\n"
    "  animate { x: 100 -> 300; rotate: 0 -> 90; duration: 2s; } }\n"
    "circle ball { position(150, 200); radius(20); fill(\"#00FF00\");\n"
    "  animate { y: 200 -> 400; duration: 2s; } }\n"
    "rectangle spinner { position(400, 300); size(100, 10); fill(\"#0000FF\");\n"
    "  animate { rotate: 0 -> 180; scale: 1 -> 2; duration: 2s; } }\n";

static void test_simultaneous_motion(void)
{
    IrProgram *ir = compile(SCENE);
    CHECK(ir != NULL);
    if (ir == NULL) return;
    Scene       *scene = scene_create(ir);
    Framebuffer *fb    = framebuffer_create(ir->canvas.width, ir->canvas.height);
    CHECK(scene != NULL && fb != NULL);
    if (scene == NULL || fb == NULL) return;

    /* t = 0: everything at its starting place, bar horizontal. */
    draw_frame(ir, scene, fb, 0.0);
    CHECK(PIXEL_IS(fb, 140, 100, RED));        /* bar: horizontal, 120 long */
    CHECK(PIXEL_IS(fb, 100, 130, BG));
    CHECK(PIXEL_IS(fb, 150, 200, GREEN));      /* ball at y = 200           */
    CHECK(PIXEL_IS(fb, 150, 300, BG));
    CHECK(PIXEL_IS(fb, 440, 300, BLUE));       /* spinner: 100 long, flat   */
    CHECK(PIXEL_IS(fb, 400, 330, BG));

    /* t = 1: halfway. Bar at x = 200, turned 45 degrees (clockwise: its right
     * end is lower). Ball at y = 300. Spinner turned 90 degrees (vertical) and
     * 1.5 times bigger: 150 long. */
    draw_frame(ir, scene, fb, 1.0);
    CHECK(PIXEL_IS(fb, 200 + 30, 100 + 30, RED));
    CHECK(PIXEL_IS(fb, 200 - 30, 100 - 30, RED));
    CHECK(PIXEL_IS(fb, 200 + 30, 100 - 30, BG));
    CHECK(PIXEL_IS(fb, 100 + 40, 100, BG));    /* where the bar was at t = 0 */
    CHECK(PIXEL_IS(fb, 150, 300, GREEN));
    CHECK(PIXEL_IS(fb, 150, 200, BG));         /* the ball left its first place */
    CHECK(PIXEL_IS(fb, 400, 300 + 70, BLUE));  /* vertical, half-length 75  */
    CHECK(PIXEL_IS(fb, 400, 300 - 70, BLUE));
    CHECK(PIXEL_IS(fb, 400 + 40, 300, BG));

    /* t = 2: the end. Bar at x = 300 and vertical; ball at y = 400; spinner
     * flat again (180 degrees) and twice as long: 200. */
    draw_frame(ir, scene, fb, 2.0);
    CHECK(PIXEL_IS(fb, 300, 100 + 50, RED));
    CHECK(PIXEL_IS(fb, 300 + 40, 100, BG));
    CHECK(PIXEL_IS(fb, 150, 400, GREEN));
    CHECK(PIXEL_IS(fb, 400 + 90, 300, BLUE));
    CHECK(PIXEL_IS(fb, 400, 300 + 30, BG));

    /* Time is not "remembered": going back to t = 0 reproduces the first
     * frame exactly. Compare against a fresh scene to prove it. */
    Framebuffer *again = framebuffer_create(ir->canvas.width, ir->canvas.height);
    Scene       *fresh = scene_create(ir);
    CHECK(again != NULL && fresh != NULL);
    if (again != NULL && fresh != NULL) {
        draw_frame(ir, scene, fb, 0.0);
        draw_frame(ir, fresh, again, 0.0);
        CHECK(memcmp(fb->pixels, again->pixels, (size_t)fb->width * (size_t)fb->height * 4) == 0);
    }
    framebuffer_destroy(again);
    scene_destroy(fresh);

    framebuffer_destroy(fb);
    scene_destroy(scene);
    ir_destroy(ir);
}

/* Playback + runtime + renderer together: the same real time gives the same
 * picture whether it was reached in 30 or in 144 steps. */
static void test_same_picture_at_any_frame_rate(void)
{
    IrProgram *ir = compile(SCENE);
    CHECK(ir != NULL);
    if (ir == NULL) return;
    Scene       *scene = scene_create(ir);
    Framebuffer *a     = framebuffer_create(ir->canvas.width, ir->canvas.height);
    Framebuffer *b     = framebuffer_create(ir->canvas.width, ir->canvas.height);
    CHECK(scene != NULL && a != NULL && b != NULL);
    if (scene == NULL || a == NULL || b == NULL) return;

    Playback slow, fast;
    playback_init(&slow, 2.0, false);
    playback_init(&fast, 2.0, false);
    for (int i = 0; i < 45; i++)  playback_advance(&slow, 1.0 / 30.0);    /* 1.5 s */
    for (int i = 0; i < 216; i++) playback_advance(&fast, 1.0 / 144.0);

    draw_frame(ir, scene, a, slow.time);
    draw_frame(ir, scene, b, fast.time);

    /* Allow 1 unit of rounding difference in a pixel channel. */
    size_t bad = 0;
    for (size_t i = 0; i < (size_t)a->width * (size_t)a->height * 4; i++) {
        if (abs((int)a->pixels[i] - (int)b->pixels[i]) > 1) {
            bad++;
        }
    }
    CHECK(bad == 0);

    framebuffer_destroy(a);
    framebuffer_destroy(b);
    scene_destroy(scene);
    ir_destroy(ir);
}

/* After the end the picture holds its last frame; a looping animation keeps
 * moving until the composition ends. */
static void test_hold_and_loop(void)
{
    IrProgram *ir = compile(
        "canvas 200 100 { background \"#102030\"; duration: 4s; }\n"
        "rectangle once { position(20, 25); size(20, 20); fill(\"#FF0000\");\n"
        "  animate { x: 20 -> 100; duration: 1s; } }\n"
        "rectangle again { position(20, 75); size(20, 20); fill(\"#00FF00\");\n"
        "  animate { x: 20 -> 100; duration: 1s; loop: true; } }\n");
    CHECK(ir != NULL);
    if (ir == NULL) return;
    Scene       *scene = scene_create(ir);
    Framebuffer *fb    = framebuffer_create(ir->canvas.width, ir->canvas.height);
    CHECK(scene != NULL && fb != NULL);
    if (scene == NULL || fb == NULL) return;

    draw_frame(ir, scene, fb, 2.5);            /* the 1s tween is long over */
    CHECK(PIXEL_IS(fb, 100, 25, RED));         /* holds its final place     */
    CHECK(PIXEL_IS(fb, 60, 75, GREEN));        /* looping: 0.5 s into a lap -> x = 60 */
    CHECK(PIXEL_IS(fb, 100, 75, BG));

    framebuffer_destroy(fb);
    scene_destroy(scene);
    ir_destroy(ir);
}

int main(void)
{
    test_simultaneous_motion();
    test_same_picture_at_any_frame_rate();
    test_hold_and_loop();

    if (g_failures > 0) {
        fprintf(stderr, "frame_tests: %d of %d checks FAILED\n", g_failures, g_checks);
        return 1;
    }
    printf("frame_tests: all %d checks passed\n", g_checks);
    return 0;
}
