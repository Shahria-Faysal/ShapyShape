/*
 * src/main.c
 *
 * Entry point of the MotionC command-line tool.
 *
 * Phase 7: adds 'eval' (animation runtime, no window).
 * Phase 9: 'preview' plays the animation in real time in an SDL2 window (or
 * saves one frame as BMP).
 * Phase 10: 'export' writes an MP4 or GIF through FFmpeg.
 * Final integration: 'compile' runs every compiler stage and reports each.
 */
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ast.h"
#include "common.h"
#include "exporter.h"
#include "ir.h"
#include "lexer.h"
#include "parser.h"
#include "playback.h"
#include "preview.h"
#include "renderer.h"
#include "scene.h"
#include "semantic.h"

static void print_usage(FILE *out)
{
    fprintf(out,
            "Usage: motionc <command> <file.motion> [options]\n"
            "\n"
            "Main commands:\n"
            "  compile <file>                       run every compiler stage and report each\n"
            "  preview <file> [--loop]              play the animation in a window\n"
            "                                       (Space pause, R restart, Esc/Q quit)\n"
            "  preview <file> --save <out.bmp> [--time <seconds>]\n"
            "                                       save one frame, no window\n"
            "  export  <file> [--format mp4|gif] [--output <file.mp4|file.gif>]\n"
            "                 [--ffmpeg <path>] [--no-progress]\n"
            "                                       write a video (needs FFmpeg);\n"
            "                                       -o is short for --output\n"
            "\n"
            "Compiler stages, one at a time:\n"
            "  tokens  <file>                       lexer: the token stream\n"
            "  ast     <file>                       parser: the syntax tree\n"
            "  check   <file>                       semantic analysis + symbol table\n"
            "  ir      <file>                       intermediate representation\n"
            "  eval    <file> <seconds>...          runtime: shape values at those times\n"
            "\n"
            "  motionc --help | --version\n");
}

static void print_version(void)
{
    printf("%s %s\n", MOTIONC_NAME, MOTIONC_VERSION_STRING);
}

/* ------------------------------------------------------------------------
 * Stage 1: source file loading (shared by every command)
 * ---------------------------------------------------------------------- */

/* Read the whole .motion file into memory, or print why it cannot be read
 * ("No such file or directory", "Is a directory", ...) and return NULL. */
static char *load_source(const char *path)
{
    errno = 0;
    char *source = motionc_read_file(path);
    if (source == NULL) {
        fprintf(stderr, "motionc: cannot read file '%s': %s\n", path,
                errno != 0 ? strerror(errno) : "unknown error");
    }
    return source;
}

/* ------------------------------------------------------------------------
 * 'tokens' command (Phase 2)
 * ---------------------------------------------------------------------- */

static void print_token(const Token *token)
{
    if (token->type == TOKEN_EOF) {
        printf("%3d:%-3d  EOF\n", token->line, token->column);
        return;
    }

    char text[96];
    token_format_lexeme(token, text, sizeof text);

    bool numeric = token->type == TOKEN_INTEGER || token->type == TOKEN_FLOAT ||
                   token->type == TOKEN_TIME;
    bool has_extra = numeric || token->type == TOKEN_ERROR;

    printf("%3d:%-3d  %-16s ", token->line, token->column,
           token_type_name(token->type));
    if (has_extra) {
        printf("%-14s", text);          /* padded: more output follows */
    } else {
        printf("%s", text);
    }
    if (numeric) {
        printf(" value=%g", token->number);
    }
    if (token->type == TOKEN_ERROR) {
        printf(" error=%s", token->error);
    }
    putchar('\n');
}

/* Diagnostic format from the project brief:
 *   file:line:col
 *   Lexical Error: message: 'offending text'
 */
static void report_lexical_error(const char *filename, const Token *token)
{
    char text[96];
    token_format_lexeme(token, text, sizeof text);
    fprintf(stderr, "%s:%d:%d\nLexical Error: %s: '%s'\n",
            filename, token->line, token->column, token->error, text);
}

static int cmd_tokens(const char *path)
{
    char *source = load_source(path);
    if (source == NULL) {
        return EXIT_FAILURE;
    }

    Lexer lexer;
    lexer_init(&lexer, source, path);

    int error_count = 0;
    for (;;) {
        Token token = lexer_next_token(&lexer);
        print_token(&token);

        if (token.type == TOKEN_ERROR) {
            report_lexical_error(path, &token);
            error_count++;
        }
        if (token.type == TOKEN_EOF) {
            break;
        }
    }

    /* Tokens point into `source`, so free it only after the loop is done. */
    free(source);

    if (error_count > 0) {
        fprintf(stderr, "%d lexical error(s)\n", error_count);
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}

/* ------------------------------------------------------------------------
 * 'ast' command (Phase 3)
 * ---------------------------------------------------------------------- */

static int cmd_ast(const char *path)
{
    char *source = load_source(path);
    if (source == NULL) {
        return EXIT_FAILURE;
    }

    ParseError error;
    Program   *program = parse_program(source, path, &error);

    int status = EXIT_SUCCESS;
    if (program == NULL) {
        parse_error_print(&error, path, stderr);
        status = EXIT_FAILURE;
    } else {
        ast_print(program, stdout);
        ast_program_destroy(program);   /* the tree points into `source`...   */
    }
    free(source);                       /* ...so the source is freed last     */
    return status;
}

/* ------------------------------------------------------------------------
 * 'check' command (Phase 4)
 *
 * source text -> tokens -> AST (syntax errors stop here)
 *             -> semantic analysis (all semantic errors are reported)
 * ---------------------------------------------------------------------- */

static int cmd_check(const char *path)
{
    char *source = load_source(path);
    if (source == NULL) {
        return EXIT_FAILURE;
    }

    ParseError error;
    Program   *program = parse_program(source, path, &error);
    if (program == NULL) {
        parse_error_print(&error, path, stderr);
        free(source);
        return EXIT_FAILURE;
    }

    SemanticResult result;
    int            status = EXIT_SUCCESS;

    if (semantic_analyze(program, &result)) {
        symtab_print(result.symbols, stdout);
        printf("No semantic errors.\n");
    } else {
        semantic_errors_print(&result, path, stderr);
        fprintf(stderr, "%lu semantic error(s)\n", (unsigned long)result.error_count);
        status = EXIT_FAILURE;
    }

    /* Free in reverse order of dependence: the symbol table points into the
     * AST, and the AST points into the source text. */
    semantic_result_free(&result);
    ast_program_destroy(program);
    free(source);
    return status;
}

/* ------------------------------------------------------------------------
 * Front end shared by 'ir' and 'preview' (Phase 5)
 *
 * source text -> AST -> semantic analysis -> IR
 *
 * The IR does not point into the source text or the AST, so the whole front
 * end is freed BEFORE this function returns. That is the proof that later
 * stages (runtime, renderer) never need the original .motion source.
 * Returns NULL (after printing the errors) if the program is invalid.
 * ---------------------------------------------------------------------- */

static IrProgram *compile_to_ir(const char *path)
{
    char *source = load_source(path);
    if (source == NULL) {
        return NULL;
    }

    ParseError error;
    Program   *program = parse_program(source, path, &error);
    if (program == NULL) {
        parse_error_print(&error, path, stderr);
        free(source);
        return NULL;
    }

    IrProgram     *ir = NULL;
    SemanticResult result;
    if (semantic_analyze(program, &result)) {
        ir = ir_generate(program);
        if (ir == NULL) {
            fprintf(stderr, "motionc: out of memory while building the IR\n");
        }
    } else {
        semantic_errors_print(&result, path, stderr);
        fprintf(stderr, "%lu semantic error(s)\n", (unsigned long)result.error_count);
    }

    semantic_result_free(&result);
    ast_program_destroy(program);
    free(source);
    return ir;
}

static int cmd_ir(const char *path)
{
    IrProgram *ir = compile_to_ir(path);
    if (ir == NULL) {
        return EXIT_FAILURE;
    }
    ir_print(ir, stdout);
    ir_destroy(ir);
    return EXIT_SUCCESS;
}

/* ------------------------------------------------------------------------
 * 'compile' command (final integration)
 *
 * Runs every compiler stage one by one and reports what each produced:
 *   source -> tokens -> AST -> semantic analysis + symbol table -> IR
 * It stops at the first stage that fails and says which one. The IR stays
 * in memory (preview and export compile the file again themselves), so this
 * command writes no output file: it is the "does my program compile?" check.
 * ---------------------------------------------------------------------- */

/* Print one progress line and flush it at once, so it appears BEFORE any
 * error message on stderr (in MSYS2's terminal stdout is fully buffered). */
#define STAGE(...) (printf(__VA_ARGS__), fflush(stdout))

static int compile_failed(int stage, const char *name)
{
    fprintf(stderr, "Compilation failed at stage %d (%s).\n", stage, name);
    return EXIT_FAILURE;
}

static int cmd_compile(const char *path)
{
    STAGE("Compiling %s\n", path);

    /* 1. Source file loading */
    char *source = load_source(path);
    if (source == NULL) {
        return compile_failed(1, "source loading");
    }
    size_t bytes = strlen(source);
    size_t lines = 0;
    for (const char *c = source; *c != '\0'; c++) {
        lines += *c == '\n';
    }
    if (bytes > 0 && source[bytes - 1] != '\n') {
        lines++;                          /* last line without a newline */
    }
    STAGE("  1. Source loaded       %lu bytes, %lu lines\n", (unsigned long)bytes,
           (unsigned long)lines);

    /* 2. Lexical analysis: one full pass so every lexical error is listed. */
    Lexer lexer;
    lexer_init(&lexer, source, path);
    unsigned long tokens = 0, lexical_errors = 0;
    for (;;) {
        Token token = lexer_next_token(&lexer);
        if (token.type == TOKEN_ERROR) {
            report_lexical_error(path, &token);
            lexical_errors++;
        }
        if (token.type == TOKEN_EOF) {
            break;
        }
        tokens++;
    }
    if (lexical_errors > 0) {
        fprintf(stderr, "%lu lexical error(s)\n", lexical_errors);
        free(source);
        return compile_failed(2, "lexical analysis");
    }
    STAGE("  2. Lexical analysis    %lu tokens\n", tokens);

    /* 3-4. Parsing builds the AST (recursive descent). */
    ParseError error;
    Program   *program = parse_program(source, path, &error);
    if (program == NULL) {
        parse_error_print(&error, path, stderr);
        free(source);
        return compile_failed(3, "parsing");
    }
    unsigned long animations = 0, tweens = 0, keyframes = 0;
    for (size_t s = 0; s < program->shape_count; s++) {
        const Shape *shape = &program->shapes[s];
        animations += shape->animation_count;
        for (size_t a = 0; a < shape->animation_count; a++) {
            tweens    += shape->animations[a].tween_count;
            keyframes += shape->animations[a].keyframe_count;
        }
    }
    STAGE("  3. Parsing             OK\n");
    STAGE("  4. AST                 canvas + %lu shape(s), %lu animate block(s), "
           "%lu tween(s), %lu keyframe(s)\n",
           (unsigned long)program->shape_count, animations, tweens, keyframes);

    /* 5-6. Semantic analysis fills the symbol table. */
    SemanticResult result;
    if (!semantic_analyze(program, &result)) {
        semantic_errors_print(&result, path, stderr);
        fprintf(stderr, "%lu semantic error(s)\n", (unsigned long)result.error_count);
        semantic_result_free(&result);
        ast_program_destroy(program);
        free(source);
        return compile_failed(5, "semantic analysis");
    }
    STAGE("  5. Semantic analysis   no errors\n");
    STAGE("  6. Symbol table        %lu symbol(s):", (unsigned long)symtab_count(result.symbols));
    for (size_t i = 0; i < symtab_count(result.symbols); i++) {
        const Symbol *symbol = symtab_at(result.symbols, i);
        printf("%s %.*s (%s)", i == 0 ? "" : ",", (int)symbol->name.length, symbol->name.start,
               ast_shape_kind_name(symbol->kind));
    }
    putchar('\n');
    fflush(stdout);

    /* 7. IR generation. After this the source, AST and symbol table are no
     *    longer needed, exactly as in preview and export. */
    IrProgram *ir = ir_generate(program);
    semantic_result_free(&result);
    ast_program_destroy(program);
    free(source);
    if (ir == NULL) {
        fprintf(stderr, "motionc: out of memory while building the IR\n");
        return compile_failed(7, "IR generation");
    }
    unsigned long tracks = 0;
    for (size_t s = 0; s < ir->shape_count; s++) {
        for (int p = 0; p < IR_PROP_COUNT; p++) {
            tracks += ir->shapes[s].tracks[p].key_count > 0;
        }
    }
    STAGE("  7. IR generation       %lu shape(s), %lu animation track(s)\n",
           (unsigned long)ir->shape_count, tracks);

    const IrCanvas *canvas = &ir->canvas;
    printf("Output: %dx%d, %g fps, %gs = %ld frames\n", canvas->width, canvas->height,
           canvas->fps, canvas->duration, exporter_frame_count(canvas->fps, canvas->duration));
    printf("Compilation succeeded. Next: 'motionc preview %s' or 'motionc export %s'\n", path,
           path);
    ir_destroy(ir);
    return EXIT_SUCCESS;
}

/* Parse a time in seconds ("1.5"). Rejects text, negatives and huge numbers. */
static bool parse_seconds(const char *text, double *out)
{
    char  *end   = NULL;
    double value = strtod(text, &end);
    if (end == text || *end != '\0' || !(value >= 0.0) || value > 1e9) {
        return false;
    }
    *out = value;
    return true;
}

/* ------------------------------------------------------------------------
 * 'eval' command (Phase 7: animation runtime)
 *
 *   motionc eval <file> <seconds> [<seconds> ...]
 *
 * IR -> scene -> state of every shape at the given times. No window and no
 * renderer: this shows exactly the numbers the runtime hands to the renderer.
 * ---------------------------------------------------------------------- */

static int cmd_eval(int argc, char **argv)
{
    /* Check every time argument first, so a typo fails before any output. */
    for (int i = 3; i < argc; i++) {
        double time;
        if (!parse_seconds(argv[i], &time)) {
            fprintf(stderr, "motionc: '%s' is not a valid time in seconds\n", argv[i]);
            return EXIT_FAILURE;
        }
    }

    IrProgram *ir = compile_to_ir(argv[2]);
    if (ir == NULL) {
        return EXIT_FAILURE;
    }
    Scene *scene = scene_create(ir);
    if (scene == NULL) {
        fprintf(stderr, "motionc: out of memory\n");
        ir_destroy(ir);
        return EXIT_FAILURE;
    }

    for (int i = 3; i < argc; i++) {
        double time = strtod(argv[i], NULL);
        scene_evaluate(scene, time);
        printf("t = %gs\n", time);
        for (size_t s = 0; s < scene->count; s++) {
            const ShapeState *state = &scene->states[s];
            printf("  %-12s x=%g y=%g rotate=%g scale=%g opacity=%g\n",
                   ir->shapes[s].name, state->x, state->y, state->rotation,
                   state->scale, state->opacity);
        }
    }

    scene_destroy(scene);
    ir_destroy(ir);
    return EXIT_SUCCESS;
}

/* ------------------------------------------------------------------------
 * 'preview' command (Phase 9: real-time animation)
 *
 *   motionc preview <file> [--loop] [--auto-close]     play in a window
 *   motionc preview <file> --save <out.bmp> [--time <seconds>]   one frame
 *
 * IR -> runtime (scene_evaluate at the composition time) -> renderer -> window.
 * Both forms use exactly the same scene_evaluate() + renderer_draw_scene()
 * calls that the video exporter (export command) uses.
 * ---------------------------------------------------------------------- */

static const char *base_name(const char *path)
{
    const char *name = path;
    for (const char *c = path; *c != '\0'; c++) {
        if (*c == '/' || *c == '\\') {
            name = c + 1;
        }
    }
    return name;
}

/* Draw the frame at `time` seconds and save it as a BMP (no window). */
static int save_frame(const IrProgram *ir, double time, const char *save_path)
{
    Scene       *scene = scene_create(ir);
    Framebuffer *frame = framebuffer_create(ir->canvas.width, ir->canvas.height);
    int          status = EXIT_FAILURE;

    if (scene == NULL || frame == NULL) {
        fprintf(stderr, "motionc: out of memory (canvas too large?)\n");
    } else {
        scene_evaluate(scene, time);
        renderer_draw_scene(frame, ir, scene->states);
        if (preview_save_bmp(frame, save_path)) {
            printf("Saved %dx%d frame at t=%gs to %s\n", frame->width, frame->height, time,
                   save_path);
            status = EXIT_SUCCESS;
        }
    }
    framebuffer_destroy(frame);
    scene_destroy(scene);
    return status;
}

static int cmd_preview(int argc, char **argv)
{
    const char     *path      = argv[2];
    const char     *save_path = NULL;
    double          time      = 0.0;
    bool            time_given = false;
    PreviewOptions  options   = {false, false};

    for (int i = 3; i < argc; i++) {
        if (strcmp(argv[i], "--save") == 0 && i + 1 < argc) {
            save_path = argv[++i];
        } else if (strcmp(argv[i], "--time") == 0 && i + 1 < argc) {
            if (!parse_seconds(argv[++i], &time)) {
                fprintf(stderr, "motionc: '%s' is not a valid time in seconds\n", argv[i]);
                return EXIT_FAILURE;
            }
            time_given = true;
        } else if (strcmp(argv[i], "--loop") == 0) {
            options.loop = true;
        } else if (strcmp(argv[i], "--auto-close") == 0) {
            options.auto_close = true;
        } else {
            fprintf(stderr, "motionc: unknown option '%s'\n\n", argv[i]);
            print_usage(stderr);
            return EXIT_FAILURE;
        }
    }
    if (time_given && save_path == NULL) {
        fprintf(stderr, "motionc: --time only works together with --save\n");
        return EXIT_FAILURE;
    }

    IrProgram *ir = compile_to_ir(path);
    if (ir == NULL) {
        return EXIT_FAILURE;
    }

    int status;
    if (save_path != NULL) {
        status = save_frame(ir, time, save_path);
    } else {
        char title[256];
        snprintf(title, sizeof title, "MotionC - %s", base_name(path));
        status = preview_play(ir, title, &options) ? EXIT_SUCCESS : EXIT_FAILURE;
    }

    ir_destroy(ir);
    return status;
}

/* ------------------------------------------------------------------------
 * 'export' command (Phase 10: MP4 / GIF through FFmpeg)
 *
 *   motionc export <file> [-o <out.mp4|out.gif>] [--format mp4|gif]
 *                         [--ffmpeg <path>] [--no-progress]
 *
 * The format comes from --format or from the output's extension. Without
 * -o the video is written next to the source: examples/x.motion -> examples/x.mp4.
 * ---------------------------------------------------------------------- */

/* "examples/intro.motion" + "gif" -> "examples/intro.gif" (newly allocated). */
static char *default_output_path(const char *input, const char *extension)
{
    const char *name = base_name(input);
    const char *dot  = strrchr(name, '.');
    size_t      stem = dot != NULL && dot != name ? (size_t)(dot - input) : strlen(input);

    char *path = malloc(stem + strlen(extension) + 2);
    if (path != NULL) {
        memcpy(path, input, stem);
        sprintf(path + stem, ".%s", extension);
    }
    return path;
}

static int cmd_export(int argc, char **argv)
{
    const char *path        = argv[2];
    const char *output      = NULL;
    const char *format_text = NULL;
    ExportOptions options   = {EXPORT_FORMAT_MP4, NULL, NULL, true};

    for (int i = 3; i < argc; i++) {
        if ((strcmp(argv[i], "-o") == 0 || strcmp(argv[i], "--output") == 0) && i + 1 < argc) {
            output = argv[++i];
        } else if (strcmp(argv[i], "--format") == 0 && i + 1 < argc) {
            format_text = argv[++i];
        } else if (strcmp(argv[i], "--ffmpeg") == 0 && i + 1 < argc) {
            options.ffmpeg_path = argv[++i];
        } else if (strcmp(argv[i], "--no-progress") == 0) {
            options.show_progress = false;
        } else {
            fprintf(stderr, "motionc: unknown option '%s'\n\n", argv[i]);
            print_usage(stderr);
            return EXIT_FAILURE;
        }
    }

    /* Decide the format: --format, else the output's extension, else MP4. */
    bool format_given = false;
    if (format_text != NULL) {
        if (strcmp(format_text, "mp4") == 0) {
            options.format = EXPORT_FORMAT_MP4;
        } else if (strcmp(format_text, "gif") == 0) {
            options.format = EXPORT_FORMAT_GIF;
        } else {
            fprintf(stderr, "motionc: unknown format '%s' (use mp4 or gif)\n", format_text);
            return EXIT_FAILURE;
        }
        format_given = true;
    }
    if (output != NULL) {
        ExportFormat from_name;
        if (!exporter_format_from_path(output, &from_name)) {
            fprintf(stderr, "motionc: the output file must end in .mp4 or .gif: '%s'\n", output);
            return EXIT_FAILURE;
        }
        if (format_given && from_name != options.format) {
            fprintf(stderr, "motionc: --format %s does not match the output file '%s'\n",
                    format_text, output);
            return EXIT_FAILURE;
        }
        options.format = from_name;
    }

    IrProgram *ir = compile_to_ir(path);
    if (ir == NULL) {
        return EXIT_FAILURE;
    }

    char *made_path = NULL;
    if (output == NULL) {
        made_path = default_output_path(path, exporter_format_name(options.format));
        if (made_path == NULL) {
            fprintf(stderr, "motionc: out of memory\n");
            ir_destroy(ir);
            return EXIT_FAILURE;
        }
        output = made_path;
    }
    options.output_path = output;

    int status = export_program(ir, &options) ? EXIT_SUCCESS : EXIT_FAILURE;

    free(made_path);
    ir_destroy(ir);
    return status;
}

/* ------------------------------------------------------------------------
 * main
 * ---------------------------------------------------------------------- */

int main(int argc, char **argv)
{
    if (argc < 2) {
        print_usage(stderr);
        return EXIT_FAILURE;
    }

    const char *command = argv[1];

    if (strcmp(command, "--help") == 0 || strcmp(command, "-h") == 0) {
        print_usage(stdout);
        return EXIT_SUCCESS;
    }

    if (strcmp(command, "--version") == 0 || strcmp(command, "-v") == 0) {
        print_version();
        return EXIT_SUCCESS;
    }

    if (strcmp(command, "tokens") == 0 || strcmp(command, "ast") == 0 ||
        strcmp(command, "check") == 0 || strcmp(command, "ir") == 0) {
        if (argc != 3) {
            fprintf(stderr, "motionc: '%s' needs exactly one file.\n\n", command);
            print_usage(stderr);
            return EXIT_FAILURE;
        }
        if (strcmp(command, "tokens") == 0) {
            return cmd_tokens(argv[2]);
        }
        if (strcmp(command, "ast") == 0) {
            return cmd_ast(argv[2]);
        }
        return strcmp(command, "check") == 0 ? cmd_check(argv[2]) : cmd_ir(argv[2]);
    }

    if (strcmp(command, "eval") == 0) {
        if (argc < 4) {
            fprintf(stderr, "motionc: 'eval' needs a file and at least one time in seconds.\n\n");
            print_usage(stderr);
            return EXIT_FAILURE;
        }
        return cmd_eval(argc, argv);
    }

    if (strcmp(command, "preview") == 0) {
        if (argc < 3) {
            fprintf(stderr, "motionc: 'preview' needs a file.\n\n");
            print_usage(stderr);
            return EXIT_FAILURE;
        }
        return cmd_preview(argc, argv);
    }

    if (strcmp(command, "export") == 0) {
        if (argc < 3) {
            fprintf(stderr, "motionc: 'export' needs a file.\n\n");
            print_usage(stderr);
            return EXIT_FAILURE;
        }
        return cmd_export(argc, argv);
    }

    if (strcmp(command, "compile") == 0) {
        if (argc != 3) {
            fprintf(stderr, "motionc: 'compile' needs exactly one file.\n\n");
            print_usage(stderr);
            return EXIT_FAILURE;
        }
        return cmd_compile(argv[2]);
    }

    fprintf(stderr, "motionc: unknown command '%s'\n\n", command);
    print_usage(stderr);
    return EXIT_FAILURE;
}
