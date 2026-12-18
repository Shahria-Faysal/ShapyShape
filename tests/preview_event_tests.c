/*
 * tests/preview_event_tests.c
 *
 * Tests the SDL side of the preview: window close, Esc, Q, Space (pause) and
 * R (restart). While preview_play() runs in the main thread, SDL timers push
 * fake events into its queue, exactly as if a person had used the window.
 *
 * Pause and restart are checked through WALL-CLOCK time: a 1-second animation
 * normally ends after about 1 s; paused for 0.7 s it must take at least 1.7 s.
 * The checks only use lower bounds for slow cases (a slow machine can make a
 * run longer, never shorter) and generous upper bounds for the quick ones.
 *
 * Needs a video driver: run with SDL_VIDEODRIVER=dummy (the CMake test does).
 */
#define SDL_MAIN_HANDLED
#include <SDL.h>

#include <stdio.h>
#include <stdlib.h>

#include "ast.h"
#include "ir.h"
#include "parser.h"
#include "preview.h"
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

static IrProgram *compile(const char *source)
{
    ParseError error;
    Program   *program = parse_program(source, "test.motion", &error);
    if (program == NULL) {
        fprintf(stderr, "    does not parse: %d:%d %s\n", error.line, error.column, error.message);
        return NULL;
    }
    SemanticResult result;
    bool           valid = semantic_analyze(program, &result);
    IrProgram     *ir    = valid ? ir_generate(program) : NULL;
    semantic_result_free(&result);
    ast_program_destroy(program);
    return ir;
}

/* A fake input event, pushed `delay_ms` after the test case starts. */
typedef struct {
    Uint32 delay_ms;
    Uint32 type;       /* SDL_QUIT or SDL_KEYDOWN */
    SDL_Keycode key;   /* for SDL_KEYDOWN */
} FakeEvent;

static Uint32 push_event(Uint32 interval, void *param)
{
    (void)interval;
    const FakeEvent *fake = param;
    SDL_Event event;
    SDL_memset(&event, 0, sizeof event);
    event.type = fake->type;
    if (fake->type == SDL_KEYDOWN) {
        event.key.keysym.sym = fake->key;
        event.key.repeat     = 0;
    }
    SDL_PushEvent(&event);
    return 0;          /* one-shot timer */
}

/* Run the preview with the fake events scheduled; return the wall time in
 * seconds, or -1 if preview_play() failed. */
static double run_case(const IrProgram *ir, bool auto_close, const FakeEvent *events, int count)
{
    SDL_SetMainReady();
    if (SDL_Init(SDL_INIT_TIMER) != 0) {
        fprintf(stderr, "    SDL_Init(timer): %s\n", SDL_GetError());
        return -1;
    }
    Uint64 start = SDL_GetPerformanceCounter();
    for (int i = 0; i < count; i++) {
        SDL_AddTimer(events[i].delay_ms, push_event, (void *)&events[i]);
    }

    PreviewOptions options = {false, auto_close};
    bool           ok      = preview_play(ir, "event test", &options);   /* calls SDL_Quit */

    double seconds = (double)(SDL_GetPerformanceCounter() - start) /
                     (double)SDL_GetPerformanceFrequency();
    return ok ? seconds : -1;
}

/* 10 s long: it can only end early if our fake event closes the window. */
static const char *LONG_SCENE =
    "canvas 160 120 { duration: 10s; }\n"
    "rectangle r { position(20, 60); size(20, 20); fill(\"#FF0000\");\n"
    "  animate { x: 20 -> 140; duration: 10s; } }\n";

/* 1 s long. */
static const char *SHORT_SCENE =
    "canvas 160 120 { duration: 1s; }\n"
    "rectangle r { position(20, 60); size(20, 20); fill(\"#FF0000\");\n"
    "  animate { x: 20 -> 140; duration: 1s; } }\n";

static void test_quit_paths(void)
{
    IrProgram *ir = compile(LONG_SCENE);
    CHECK(ir != NULL);
    if (ir == NULL) return;

    FakeEvent close_button = {250, SDL_QUIT, 0};
    double t = run_case(ir, false, &close_button, 1);
    CHECK(t > 0.2 && t < 4.0);                    /* closed long before 10 s */

    FakeEvent escape = {250, SDL_KEYDOWN, SDLK_ESCAPE};
    t = run_case(ir, false, &escape, 1);
    CHECK(t > 0.2 && t < 4.0);

    FakeEvent q = {250, SDL_KEYDOWN, SDLK_q};
    t = run_case(ir, false, &q, 1);
    CHECK(t > 0.2 && t < 4.0);

    ir_destroy(ir);
}

static void test_space_pauses_the_clock(void)
{
    IrProgram *ir = compile(SHORT_SCENE);
    CHECK(ir != NULL);
    if (ir == NULL) return;

    /* Without events the 1 s animation ends after about 1 s. */
    double normal = run_case(ir, true, NULL, 0);
    CHECK(normal >= 0.95 && normal < 3.0);

    /* Paused from 0.2 s to 0.9 s: the clock stands still for 0.7 s, so the
     * run takes at least 1.0 + 0.7 seconds. */
    FakeEvent pause_resume[] = {{200, SDL_KEYDOWN, SDLK_SPACE}, {900, SDL_KEYDOWN, SDLK_SPACE}};
    double paused = run_case(ir, true, pause_resume, 2);
    CHECK(paused >= 1.6 && paused < 5.0);

    ir_destroy(ir);
}

static void test_r_restarts(void)
{
    IrProgram *ir = compile(SHORT_SCENE);
    CHECK(ir != NULL);
    if (ir == NULL) return;

    /* Restart at 0.6 s: the animation starts over, so the run takes at least
     * 0.6 + 1.0 seconds. */
    FakeEvent restart = {600, SDL_KEYDOWN, SDLK_r};
    double t = run_case(ir, true, &restart, 1);
    CHECK(t >= 1.5 && t < 5.0);

    ir_destroy(ir);
}

int main(void)
{
    test_quit_paths();
    test_space_pauses_the_clock();
    test_r_restarts();

    if (g_failures > 0) {
        fprintf(stderr, "preview_event_tests: %d of %d checks FAILED\n", g_failures, g_checks);
        return 1;
    }
    printf("preview_event_tests: all %d checks passed\n", g_checks);
    return 0;
}
