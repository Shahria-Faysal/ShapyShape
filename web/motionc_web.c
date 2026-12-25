/*
 * web/motionc_web.c
 *
 * The bridge between the browser page (web/app.js) and the MotionC C code.
 *
 * Emscripten compiles this file TOGETHER WITH the normal compiler, runtime
 * and renderer sources into WebAssembly. Nothing in the compiler is
 * rewritten for the web: the page calls the functions below, and they call
 * exactly the same C functions as the `motionc` command-line program.
 *
 *   mc_compile(source)   lexer -> parser -> AST -> semantic -> IR (driver.c)
 *   mc_text(kind)        the compile report, errors, tokens, AST, symbols, IR
 *   mc_render(t)         scene_evaluate(t) + renderer_draw_scene -> RGBA pixels
 *   mc_gif_*             export an animated GIF (gif_encoder.c)
 *
 * The SDL2 window and the FFmpeg exporter are not used here: the browser
 * shows the pixels in a <canvas>, and records video itself.
 *
 * Text output: the compiler prints its reports to a FILE*. Here they go to
 * temporary files (tmpfile(), standard C; Emscripten keeps them in memory),
 * which are then read back into strings for JavaScript.
 */
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ast.h"
#include "driver.h"
#include "exporter.h"      /* EXPORT_GIF_MAX_FPS only (no FFmpeg code is linked) */
#include "gif_encoder.h"
#include "ir.h"
#include "lexer.h"
#include "parser.h"
#include "renderer.h"
#include "scene.h"
#include "semantic.h"
#include "symbol_table.h"
#include "motionc_web.h"

/* EMSCRIPTEN_KEEPALIVE stops the linker from removing a function that only
 * JavaScript calls. Compiled natively (for the unit tests) it does nothing. */
#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>
#define WEB_EXPORT EMSCRIPTEN_KEEPALIVE
#else
#define WEB_EXPORT
#endif

#define FILENAME "program.motion"   /* the name used in error messages */

/* ------------------------------------------------------------------------
 * State kept between calls (the page has one program at a time)
 * ---------------------------------------------------------------------- */

static char        *g_text[MC_TEXT_COUNT];   /* owned strings, NULL = empty */
static IrProgram   *g_ir;                    /* last program that compiled  */
static Scene       *g_scene;
static Framebuffer *g_frame;

static GifEncoder  *g_gif;                   /* export in progress, or NULL */
static Scene       *g_gif_scene;
static Framebuffer *g_gif_frame;
static double       g_gif_fps;
static long         g_gif_total, g_gif_done;

/* ------------------------------------------------------------------------
 * Helpers
 * ---------------------------------------------------------------------- */

/* Read everything written to `file` into a new string and close the file. */
static char *take_text(FILE *file)
{
    if (file == NULL) {
        return NULL;
    }
    char *text = NULL;
    if (fflush(file) == 0 && fseek(file, 0, SEEK_END) == 0) {
        long size = ftell(file);
        if (size >= 0 && fseek(file, 0, SEEK_SET) == 0) {
            text = malloc((size_t)size + 1);
            if (text != NULL) {
                size_t got = fread(text, 1, (size_t)size, file);
                text[got] = '\0';
            }
        }
    }
    fclose(file);
    return text;
}

static void set_text(int kind, char *text)
{
    free(g_text[kind]);
    g_text[kind] = text;
}

/* Count frames like the desktop exporter: ceil(duration * fps), at least 1. */
static long frame_count(double fps, double duration)
{
    double frames = ceil(duration * fps - 1e-9);
    return frames < 1.0 ? 1 : (long)frames;
}

/* ------------------------------------------------------------------------
 * Compiling
 * ---------------------------------------------------------------------- */

/* The five "compiler stage" views shown in the page's tabs. Each runs its
 * own stage again on the source; that takes microseconds for these files. */
static void build_stage_texts(const char *source, const IrProgram *ir)
{
    /* Tokens (lexer) */
    FILE *out = tmpfile();
    if (out != NULL) {
        Lexer lexer;
        lexer_init(&lexer, source, FILENAME);
        for (;;) {
            Token token = lexer_next_token(&lexer);
            token_print(&token, out);
            if (token.type == TOKEN_EOF) {
                break;
            }
        }
    }
    set_text(MC_TEXT_TOKENS, take_text(out));

    /* AST (parser) and symbol table (semantic analysis) */
    FILE *ast_out = tmpfile();
    FILE *sym_out = tmpfile();
    ParseError error;
    Program   *program = parse_program(source, FILENAME, &error);
    if (program == NULL) {
        if (ast_out) fprintf(ast_out, "(no syntax tree: the program has a syntax error)\n");
        if (sym_out) fprintf(sym_out, "(no symbol table: the program has a syntax error)\n");
    } else {
        if (ast_out) ast_print(program, ast_out);
        SemanticResult result;
        if (semantic_analyze(program, &result)) {
            if (sym_out) symtab_print(result.symbols, sym_out);
        } else if (sym_out) {
            fprintf(sym_out, "(the program has semantic errors; see Messages)\n\n");
            symtab_print(result.symbols, sym_out);
        }
        semantic_result_free(&result);
        ast_program_destroy(program);
    }
    set_text(MC_TEXT_AST, take_text(ast_out));
    set_text(MC_TEXT_SYMBOLS, take_text(sym_out));

    /* IR */
    out = tmpfile();
    if (out != NULL) {
        if (ir != NULL) {
            ir_print(ir, out);
        } else {
            fprintf(out, "(no IR: the program did not compile)\n");
        }
    }
    set_text(MC_TEXT_IR, take_text(out));
}

WEB_EXPORT int mc_compile(const char *source)
{
    FILE *report = tmpfile();
    FILE *errors = tmpfile();
    if (report == NULL || errors == NULL) {
        if (report) fclose(report);
        if (errors) fclose(errors);
        set_text(MC_TEXT_REPORT, NULL);
        set_text(MC_TEXT_ERRORS, NULL);
        return 0;
    }

    fprintf(report, "Compiling %s\n", FILENAME);
    IrProgram *ir = driver_compile(source, FILENAME, report, errors);
    if (ir != NULL) {
        const IrCanvas *c = &ir->canvas;
        fprintf(report, "Output: %dx%d, %g fps, %gs = %ld frames\nCompilation succeeded.\n",
                c->width, c->height, c->fps, c->duration, frame_count(c->fps, c->duration));
    }
    set_text(MC_TEXT_REPORT, take_text(report));
    set_text(MC_TEXT_ERRORS, take_text(errors));
    build_stage_texts(source, ir);

    if (ir == NULL) {
        return 0;               /* keep showing the last program that worked */
    }

    /* The new program replaces the old one. A GIF export of the old one
     * cannot continue, because its IR is about to be freed. */
    Scene       *scene = scene_create(ir);
    Framebuffer *frame = framebuffer_create(ir->canvas.width, ir->canvas.height);
    if (scene == NULL || frame == NULL) {
        scene_destroy(scene);
        framebuffer_destroy(frame);
        ir_destroy(ir);
        return 0;
    }
    mc_gif_free();
    scene_destroy(g_scene);
    framebuffer_destroy(g_frame);
    ir_destroy(g_ir);
    g_ir    = ir;
    g_scene = scene;
    g_frame = frame;
    return 1;
}

WEB_EXPORT const char *mc_text(int kind)
{
    if (kind < 0 || kind >= MC_TEXT_COUNT || g_text[kind] == NULL) {
        return "";
    }
    return g_text[kind];
}

WEB_EXPORT int    mc_width(void)    { return g_ir ? g_ir->canvas.width : 0; }
WEB_EXPORT int    mc_height(void)   { return g_ir ? g_ir->canvas.height : 0; }
WEB_EXPORT double mc_fps(void)      { return g_ir ? g_ir->canvas.fps : 0.0; }
WEB_EXPORT double mc_duration(void) { return g_ir ? g_ir->canvas.duration : 0.0; }

WEB_EXPORT int mc_background(void)
{
    if (g_ir == NULL) {
        return 0;
    }
    const IrColor *c = &g_ir->canvas.background;
    return (c->r << 16) | (c->g << 8) | c->b;
}

/* ------------------------------------------------------------------------
 * Rendering: the same two calls as the preview window and the exporter
 * ---------------------------------------------------------------------- */

WEB_EXPORT uint8_t *mc_render(double time)
{
    if (g_ir == NULL) {
        return NULL;
    }
    scene_evaluate(g_scene, time);
    renderer_draw_scene(g_frame, g_ir, g_scene->states);
    return g_frame->pixels;
}

/* ------------------------------------------------------------------------
 * GIF export
 *
 * The page calls mc_gif_begin(), then mc_gif_add() a few frames at a time
 * (so it can show progress and stay responsive), then mc_gif_finish().
 * ---------------------------------------------------------------------- */

static void render_gif_frame(long index)
{
    scene_evaluate(g_gif_scene, (double)index / g_gif_fps);
    renderer_draw_scene(g_gif_frame, g_ir, g_gif_scene->states);
}

WEB_EXPORT long mc_gif_begin(void)
{
    mc_gif_free();
    if (g_ir == NULL) {
        return -1;
    }
    /* Same frame rate rule as the desktop exporter (GIF: at most 50 fps). */
    g_gif_fps   = g_ir->canvas.fps > EXPORT_GIF_MAX_FPS ? EXPORT_GIF_MAX_FPS : g_ir->canvas.fps;
    g_gif_total = frame_count(g_gif_fps, g_ir->canvas.duration);
    g_gif_done  = 0;

    g_gif       = gif_encoder_create(g_ir->canvas.width, g_ir->canvas.height, g_gif_fps);
    g_gif_scene = scene_create(g_ir);
    g_gif_frame = framebuffer_create(g_ir->canvas.width, g_ir->canvas.height);
    if (g_gif == NULL || g_gif_scene == NULL || g_gif_frame == NULL) {
        mc_gif_free();
        return -1;
    }

    /* Pass 1: count colors on up to about 30 frames spread over the whole
     * animation, always including the last one. */
    long step = g_gif_total > 30 ? g_gif_total / 30 : 1;
    for (long i = 0; i < g_gif_total; i += step) {
        render_gif_frame(i);
        gif_encoder_sample(g_gif, g_gif_frame->pixels);
    }
    if ((g_gif_total - 1) % step != 0) {
        render_gif_frame(g_gif_total - 1);
        gif_encoder_sample(g_gif, g_gif_frame->pixels);
    }
    if (!gif_encoder_build_palette(g_gif)) {
        mc_gif_free();
        return -1;
    }
    return g_gif_total;
}

/* Encode up to `count` more frames. Returns the number of frames done so
 * far, or -1 if there is no export (or memory ran out). */
WEB_EXPORT long mc_gif_add(int count)
{
    if (g_gif == NULL) {
        return -1;
    }
    for (int k = 0; k < count && g_gif_done < g_gif_total; k++) {
        render_gif_frame(g_gif_done);
        if (!gif_encoder_add_frame(g_gif, g_gif_frame->pixels)) {
            mc_gif_free();
            return -1;
        }
        g_gif_done++;
    }
    return g_gif_done;
}

/* Finish the file. Returns a pointer to its bytes (size: mc_gif_size()),
 * valid until mc_gif_free() or the next mc_gif_begin()/mc_compile(). */
WEB_EXPORT const uint8_t *mc_gif_finish(void)
{
    if (g_gif == NULL || g_gif_done < g_gif_total || !gif_encoder_finish(g_gif)) {
        return NULL;
    }
    size_t size;
    return gif_encoder_data(g_gif, &size);
}

WEB_EXPORT long mc_gif_size(void)
{
    if (g_gif == NULL) {
        return 0;
    }
    size_t size;
    gif_encoder_data(g_gif, &size);
    return (long)size;
}

WEB_EXPORT double mc_gif_fps(void)
{
    return g_gif_fps;
}

WEB_EXPORT void mc_gif_free(void)
{
    gif_encoder_destroy(g_gif);
    scene_destroy(g_gif_scene);
    framebuffer_destroy(g_gif_frame);
    g_gif       = NULL;
    g_gif_scene = NULL;
    g_gif_frame = NULL;
}

/* Release everything (used by the tests to check for memory leaks). */
WEB_EXPORT void mc_shutdown(void)
{
    mc_gif_free();
    scene_destroy(g_scene);
    framebuffer_destroy(g_frame);
    ir_destroy(g_ir);
    g_scene = NULL;
    g_frame = NULL;
    g_ir    = NULL;
    for (int i = 0; i < MC_TEXT_COUNT; i++) {
        set_text(i, NULL);
    }
}
