/*
 * tests/playback_tests.c
 *
 * Unit tests for the composition timer (playback.c). No SDL, no real clock:
 * every test feeds in exact dt values, so the results are exact.
 */
#include <math.h>
#include <stdio.h>

#include "playback.h"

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

static void test_init(void)
{
    Playback pb;
    playback_init(&pb, 4.0, false);
    CHECK(pb.state == PLAYBACK_PLAYING && near(pb.time, 0) && near(pb.duration, 4));
    CHECK(pb.completions == 0 && !pb.loop);
}

static void test_advance_and_finish(void)
{
    Playback pb;
    playback_init(&pb, 2.0, false);

    playback_advance(&pb, 0.5);
    playback_advance(&pb, 0.5);
    CHECK(near(pb.time, 1.0) && pb.state == PLAYBACK_PLAYING && pb.completions == 0);

    /* Passing the end stops exactly at the duration (never beyond it). */
    playback_advance(&pb, 5.0);
    CHECK(near(pb.time, 2.0) && pb.state == PLAYBACK_FINISHED && pb.completions == 1);

    /* A finished composition does not move any more. */
    playback_advance(&pb, 1.0);
    CHECK(near(pb.time, 2.0) && pb.completions == 1);
}

static void test_exact_end(void)
{
    Playback pb;
    playback_init(&pb, 1.0, false);
    playback_advance(&pb, 1.0);                 /* lands exactly on the duration */
    CHECK(near(pb.time, 1.0) && pb.state == PLAYBACK_FINISHED);
}

static void test_pause_and_resume(void)
{
    Playback pb;
    playback_init(&pb, 10.0, false);
    playback_advance(&pb, 1.0);

    playback_toggle_pause(&pb);
    CHECK(pb.state == PLAYBACK_PAUSED);
    playback_advance(&pb, 3.0);                 /* time passes, the animation does not */
    CHECK(near(pb.time, 1.0));

    playback_toggle_pause(&pb);
    CHECK(pb.state == PLAYBACK_PLAYING);
    playback_advance(&pb, 0.5);
    CHECK(near(pb.time, 1.5));                  /* resumes where it stopped */
}

static void test_restart(void)
{
    Playback pb;
    playback_init(&pb, 2.0, false);
    playback_advance(&pb, 1.5);
    playback_restart(&pb);
    CHECK(near(pb.time, 0) && pb.state == PLAYBACK_PLAYING);

    /* Restarting after the end plays it again. */
    playback_advance(&pb, 9.0);
    CHECK(pb.state == PLAYBACK_FINISHED);
    playback_restart(&pb);
    CHECK(near(pb.time, 0) && pb.state == PLAYBACK_PLAYING);

    /* Space on a finished composition also replays it. */
    playback_advance(&pb, 9.0);
    playback_toggle_pause(&pb);
    CHECK(near(pb.time, 0) && pb.state == PLAYBACK_PLAYING);

    /* Restarting while paused starts playing again. */
    playback_toggle_pause(&pb);
    CHECK(pb.state == PLAYBACK_PAUSED);
    playback_restart(&pb);
    CHECK(pb.state == PLAYBACK_PLAYING);
}

static void test_loop(void)
{
    Playback pb;
    playback_init(&pb, 2.0, true);
    playback_advance(&pb, 1.5);
    playback_advance(&pb, 1.0);                 /* passes the end by 0.5 */
    CHECK(pb.state == PLAYBACK_PLAYING);
    CHECK(near(pb.time, 0.5));                  /* the leftover carries over */
    CHECK(pb.completions == 1);

    playback_advance(&pb, 4.25);                /* two more laps and a bit */
    CHECK(near(pb.time, 0.75) && pb.completions == 2);
    CHECK(pb.time >= 0 && pb.time < pb.duration);
}

static void test_bad_dt_is_ignored(void)
{
    Playback pb;
    playback_init(&pb, 5.0, false);
    playback_advance(&pb, 1.0);
    playback_advance(&pb, -2.0);
    playback_advance(&pb, NAN);
    playback_advance(&pb, INFINITY);
    playback_advance(&pb, 0.0);
    CHECK(near(pb.time, 1.0) && pb.state == PLAYBACK_PLAYING);
}

static void test_zero_duration(void)
{
    Playback pb;
    playback_init(&pb, 0.0, true);              /* even looping cannot loop nothing */
    playback_advance(&pb, 0.1);
    CHECK(near(pb.time, 0) && pb.state == PLAYBACK_FINISHED);
}

/* The point of time-based playback: the same real time gives the same
 * composition time at any frame rate. */
static void test_frame_rate_independence(void)
{
    Playback at30, at60, at144;
    playback_init(&at30, 5.0, false);
    playback_init(&at60, 5.0, false);
    playback_init(&at144, 5.0, false);

    for (int i = 0; i < 90; i++)  playback_advance(&at30, 1.0 / 30.0);    /* 3 s */
    for (int i = 0; i < 180; i++) playback_advance(&at60, 1.0 / 60.0);
    for (int i = 0; i < 432; i++) playback_advance(&at144, 1.0 / 144.0);

    CHECK(fabs(at30.time - 3.0) < 1e-9);
    CHECK(fabs(at60.time - 3.0) < 1e-9);
    CHECK(fabs(at144.time - 3.0) < 1e-9);
}

int main(void)
{
    test_init();
    test_advance_and_finish();
    test_exact_end();
    test_pause_and_resume();
    test_restart();
    test_loop();
    test_bad_dt_is_ignored();
    test_zero_duration();
    test_frame_rate_independence();

    if (g_failures > 0) {
        fprintf(stderr, "playback_tests: %d of %d checks FAILED\n", g_failures, g_checks);
        return 1;
    }
    printf("playback_tests: all %d checks passed\n", g_checks);
    return 0;
}
