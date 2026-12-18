/*
 * tests/exporter_tests.c
 *
 * Unit tests for the exporter (exporter.c). FFmpeg is NOT needed: the frame
 * stream is written to a temporary file instead of a pipe, and the command
 * line is checked as text. The real MP4/GIF files are tested by
 * check_export.cmake, which runs only when FFmpeg is installed.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ast.h"
#include "exporter.h"
#include "ir.h"
#include "parser.h"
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

static bool near(double a, double b)
{
    return fabs(a - b) < 1e-9;
}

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

/* ---- frame count and timestamps ------------------------------------------ */

static void test_frame_count(void)
{
    CHECK(exporter_frame_count(60, 5) == 300);      /* the example from the brief */
    CHECK(exporter_frame_count(30, 1) == 30);
    CHECK(exporter_frame_count(60, 4) == 240);
    CHECK(exporter_frame_count(24, 2.5) == 60);
    CHECK(exporter_frame_count(30, 0.1) == 3);      /* 3.0000000000000004 is still 3 */
    CHECK(exporter_frame_count(30, 1.25) == 38);    /* 37.5 -> 38: covers the whole duration */
    CHECK(exporter_frame_count(30, 0.01) == 1);     /* at least one frame */
    CHECK(exporter_frame_count(0, 5) == 1);         /* nonsense input stays safe */
}

static void test_frame_time(void)
{
    CHECK(near(exporter_frame_time(0, 60), 0.0));
    CHECK(near(exporter_frame_time(90, 60), 1.5));
    CHECK(near(exporter_frame_time(299, 60), 299.0 / 60.0));
    CHECK(near(exporter_frame_time(1, 30), 1.0 / 30.0));
}

static void test_output_fps(void)
{
    CHECK(near(exporter_output_fps(EXPORT_FORMAT_MP4, 60), 60));
    CHECK(near(exporter_output_fps(EXPORT_FORMAT_MP4, 120), 120));
    CHECK(near(exporter_output_fps(EXPORT_FORMAT_GIF, 30), 30));
    CHECK(near(exporter_output_fps(EXPORT_FORMAT_GIF, 50), 50));
    CHECK(near(exporter_output_fps(EXPORT_FORMAT_GIF, 60), 50));   /* capped */
}

static void test_format_from_path(void)
{
    ExportFormat f = EXPORT_FORMAT_GIF;
    CHECK(exporter_format_from_path("out.mp4", &f) && f == EXPORT_FORMAT_MP4);
    CHECK(exporter_format_from_path("C:\\videos\\Intro.MP4", &f) && f == EXPORT_FORMAT_MP4);
    CHECK(exporter_format_from_path("build/loop.gif", &f) && f == EXPORT_FORMAT_GIF);
    CHECK(exporter_format_from_path("A.GiF", &f) && f == EXPORT_FORMAT_GIF);
    CHECK(!exporter_format_from_path("out.avi", &f));
    CHECK(!exporter_format_from_path("out", &f));
    CHECK(!exporter_format_from_path(".mp4", &f));
    CHECK(!exporter_format_from_path("folder/.gif", &f));
    CHECK(!exporter_format_from_path("out.mp4.part", &f));
    CHECK(strcmp(exporter_format_name(EXPORT_FORMAT_MP4), "mp4") == 0);
    CHECK(strcmp(exporter_format_name(EXPORT_FORMAT_GIF), "gif") == 0);
}

/* ---- the FFmpeg command line ---------------------------------------------- */

static void test_command(void)
{
    IrCanvas      canvas = {800, 600, {0x10, 0x18, 0x20}, 60.0, 5.0};
    ExportOptions mp4    = {EXPORT_FORMAT_MP4, "out.mp4", NULL, false};
    char          cmd[2048];

    CHECK(exporter_build_command(&canvas, &mp4, 60.0, "out.mp4.part", cmd, sizeof cmd));
    CHECK(strstr(cmd, "-f rawvideo -pix_fmt rgba -video_size 800x600 -framerate 60 -i -") != NULL);
    CHECK(strstr(cmd, "-c:v libx264") != NULL);
    CHECK(strstr(cmd, "-pix_fmt yuv420p") != NULL);
    CHECK(strstr(cmd, "-f mp4") != NULL);
    CHECK(strstr(cmd, "out.mp4.part") != NULL);
    CHECK(strstr(cmd, "pad=") == NULL);              /* even size: no padding */
    CHECK(strstr(cmd, "palettegen") == NULL);

    /* An odd size is padded to even, in the background color. */
    IrCanvas odd = {321, 241, {0x10, 0x18, 0x20}, 30.0, 1.0};
    CHECK(exporter_build_command(&odd, &mp4, 30.0, "out.mp4.part", cmd, sizeof cmd));
    CHECK(strstr(cmd, "-video_size 321x241") != NULL);
    CHECK(strstr(cmd, "pad=ceil(iw/2)*2:ceil(ih/2)*2:color=0x101820") != NULL);

    /* GIF: palette filter, loop forever, gif muxer, the given fps. */
    ExportOptions gif = {EXPORT_FORMAT_GIF, "loop.gif", "/opt/ffmpeg/bin/ffmpeg", false};
    CHECK(exporter_build_command(&canvas, &gif, 50.0, "loop.gif.part", cmd, sizeof cmd));
    CHECK(strstr(cmd, "/opt/ffmpeg/bin/ffmpeg") != NULL);
    CHECK(strstr(cmd, "-framerate 50") != NULL);
    CHECK(strstr(cmd, "split[a][b];[a]palettegen[p];[b][p]paletteuse") != NULL);
    CHECK(strstr(cmd, "-loop 0 -f gif") != NULL);
    CHECK(strstr(cmd, "libx264") == NULL);

    /* A fractional frame rate is written exactly. */
    CHECK(exporter_build_command(&canvas, &mp4, 29.97, "o.mp4.part", cmd, sizeof cmd));
    CHECK(strstr(cmd, "-framerate 29.97 ") != NULL);

    /* Names with spaces are quoted as ONE argument. */
    CHECK(exporter_build_command(&canvas, &mp4, 60.0, "my video.mp4.part", cmd, sizeof cmd));
#if defined(_WIN32)
    CHECK(strstr(cmd, "\"my video.mp4.part\"") != NULL);
#else
    CHECK(strstr(cmd, "'my video.mp4.part'") != NULL);
    /* A quote inside the name cannot end the quoting early. */
    CHECK(exporter_build_command(&canvas, &mp4, 60.0, "it's.mp4.part", cmd, sizeof cmd));
    CHECK(strstr(cmd, "'it'\\''s.mp4.part'") != NULL);
#endif

    /* Too small a buffer is reported, never overrun. */
    char tiny[16];
    CHECK(!exporter_build_command(&canvas, &mp4, 60.0, "out.mp4.part", tiny, sizeof tiny));
}

/* ---- the frame stream: same runtime + renderer as the preview ------------- */

static void test_frame_stream(void)
{
    /* 2 s at 10 fps -> 20 frames of 40x20 RGBA. */
    IrProgram *ir = compile(
        "canvas 40 20 { background: \"#000000\"; fps: 10; duration: 2s; }\n"
        "rectangle box {\n"
        "    position(5, 10); size(6, 6); fill(\"#FF0000\");\n"
        "    animate { x: 5 -> 35; duration: 2s; }\n"
        "}\n");
    if (ir == NULL) {
        return;
    }

    FILE *out = tmpfile();
    CHECK(out != NULL);
    if (out == NULL) {
        ir_destroy(ir);
        return;
    }

    const long   frames      = exporter_frame_count(ir->canvas.fps, ir->canvas.duration);
    const size_t frame_bytes = 40 * 20 * 4;
    CHECK(frames == 20);
    CHECK(exporter_write_frames(ir, ir->canvas.fps, frames, out, false));

    /* Exactly frames * width * height * 4 bytes were written. */
    CHECK(fseek(out, 0, SEEK_END) == 0);
    CHECK(ftell(out) == (long)(frames * (long)frame_bytes));

    /* Frame i must be byte-identical to what the preview draws at t = i / fps. */
    Scene         *scene    = scene_create(ir);
    Framebuffer   *expected = framebuffer_create(40, 20);
    unsigned char *got      = malloc(frame_bytes);
    const long     check[]  = {0, 1, 7, 10, 19};

    for (size_t k = 0; scene && expected && got && k < sizeof check / sizeof check[0]; k++) {
        long i = check[k];
        scene_evaluate(scene, (double)i / 10.0);
        renderer_draw_scene(expected, ir, scene->states);

        CHECK(fseek(out, i * (long)frame_bytes, SEEK_SET) == 0);
        CHECK(fread(got, 1, frame_bytes, out) == frame_bytes);
        CHECK(memcmp(got, expected->pixels, frame_bytes) == 0);
    }

    /* And the frames really differ over time (the box moves). */
    unsigned char *first = malloc(frame_bytes);
    if (first != NULL && got != NULL) {
        CHECK(fseek(out, 0, SEEK_SET) == 0);
        CHECK(fread(first, 1, frame_bytes, out) == frame_bytes);
        CHECK(fseek(out, 19 * (long)frame_bytes, SEEK_SET) == 0);
        CHECK(fread(got, 1, frame_bytes, out) == frame_bytes);
        CHECK(memcmp(first, got, frame_bytes) != 0);
    }

    free(first);
    free(got);
    framebuffer_destroy(expected);
    scene_destroy(scene);
    fclose(out);
    ir_destroy(ir);
}

int main(void)
{
    test_frame_count();
    test_frame_time();
    test_output_fps();
    test_format_from_path();
    test_command();
    test_frame_stream();

    if (g_failures > 0) {
        fprintf(stderr, "exporter_tests: %d of %d checks FAILED\n", g_failures, g_checks);
        return 1;
    }
    printf("exporter_tests: all %d checks passed\n", g_checks);
    return 0;
}
