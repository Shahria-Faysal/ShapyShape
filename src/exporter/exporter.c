/*
 * src/exporter/exporter.c
 *
 * MP4 and GIF export through the external `ffmpeg` program.
 *
 * How the pixels reach FFmpeg
 *   popen() starts another program and returns a FILE* connected to that
 *   program's standard input. Whatever we fwrite() to it, FFmpeg reads as if
 *   it came from a file. We tell FFmpeg what the bytes are:
 *       -f rawvideo -pix_fmt rgba -video_size 800x600 -framerate 60 -i -
 *   ("raw RGBA pixels, this size, this many per second, from stdin") and it
 *   encodes them. popen() is POSIX, not C11; Windows has the same thing
 *   under the name _popen().
 */

/* popen()/pclose() are POSIX functions. Because the project compiles with
 * -std=c11 (no extensions), glibc hides them unless we ask for POSIX. This
 * must come before the first #include. Windows uses _popen() instead. */
#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#endif

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if !defined(_WIN32)
#include <sys/wait.h>     /* WIFEXITED / WEXITSTATUS for pclose() results */
#endif

#include "exporter.h"
#include "renderer.h"
#include "scene.h"

#if defined(_WIN32)
#define motionc_popen  _popen
#define motionc_pclose _pclose
#define PIPE_WRITE_MODE "wb"     /* "b" is essential: no "\n" -> "\r\n" changes */
#define NULL_DEVICE     "NUL"
#else
#define motionc_popen  popen
#define motionc_pclose pclose
#define PIPE_WRITE_MODE "w"      /* POSIX pipes are always binary */
#define NULL_DEVICE     "/dev/null"
#endif

/* ------------------------------------------------------------------------
 * Ctrl+C handling
 *
 * A signal handler may run at any moment, in the middle of any function, so
 * C only allows it to do something very small: set a variable of type
 * `volatile sig_atomic_t`. The frame loop checks that flag and stops
 * cleanly, which lets us delete the half-written file.
 * ---------------------------------------------------------------------- */

static volatile sig_atomic_t interrupted = 0;

static void on_interrupt(int signal_number)
{
    (void)signal_number;
    interrupted = 1;
}

/* ------------------------------------------------------------------------
 * Helpers
 * ---------------------------------------------------------------------- */

long exporter_frame_count(double fps, double duration)
{
    if (!(fps > 0.0) || !(duration > 0.0)) {
        return 1;
    }
    /* The small tolerance stops 0.1 * 30 = 3.0000000000000004 from becoming
     * 4 frames because of floating-point rounding. */
    double frames = ceil(duration * fps - 1e-9);
    return frames < 1.0 ? 1 : (long)frames;
}

double exporter_frame_time(long index, double fps)
{
    /* Computed from the index every time (not by adding 1/fps again and
     * again), so rounding errors cannot pile up over a long video. */
    return (double)index / fps;
}

double exporter_output_fps(ExportFormat format, double canvas_fps)
{
    if (format == EXPORT_FORMAT_GIF && canvas_fps > EXPORT_GIF_MAX_FPS) {
        return EXPORT_GIF_MAX_FPS;
    }
    return canvas_fps;
}

/* Case-insensitive "does `text` end with `suffix`?" */
static bool ends_with(const char *text, const char *suffix)
{
    size_t text_len   = strlen(text);
    size_t suffix_len = strlen(suffix);
    if (suffix_len >= text_len) {           /* ".mp4" alone is not a file name */
        return false;
    }
    const char *tail = text + text_len - suffix_len;
    for (size_t i = 0; i < suffix_len; i++) {
        if (tolower((unsigned char)tail[i]) != tolower((unsigned char)suffix[i])) {
            return false;
        }
    }
    /* "folder/.mp4" has no file name before the extension. */
    return tail[-1] != '/' && tail[-1] != '\\';
}

bool exporter_format_from_path(const char *path, ExportFormat *format)
{
    if (ends_with(path, ".mp4")) {
        *format = EXPORT_FORMAT_MP4;
        return true;
    }
    if (ends_with(path, ".gif")) {
        *format = EXPORT_FORMAT_GIF;
        return true;
    }
    return false;
}

const char *exporter_format_name(ExportFormat format)
{
    return format == EXPORT_FORMAT_GIF ? "gif" : "mp4";
}

/* ------------------------------------------------------------------------
 * Building the command line
 *
 * The command goes through a shell (sh on Linux, cmd.exe on Windows), so
 * file names must be quoted: a space in "my video.mp4" would otherwise split
 * it into two arguments.
 * ---------------------------------------------------------------------- */

typedef struct {
    char  *data;
    size_t size;
    size_t length;
    bool   ok;          /* becomes false as soon as anything does not fit */
} CommandBuffer;

static void append(CommandBuffer *cmd, const char *text)
{
    size_t n = strlen(text);
    if (!cmd->ok || cmd->length + n + 1 > cmd->size) {
        cmd->ok = false;
        return;
    }
    memcpy(cmd->data + cmd->length, text, n + 1);
    cmd->length += n;
}

static void append_quoted(CommandBuffer *cmd, const char *text)
{
#if defined(_WIN32)
    /* cmd.exe: wrap in double quotes. A Windows file name cannot contain '"',
     * so seeing one means the name is not valid anyway. */
    if (strchr(text, '"') != NULL) {
        cmd->ok = false;
        return;
    }
    append(cmd, "\"");
    append(cmd, text);
    append(cmd, "\"");
#else
    /* sh: inside '...' nothing is special except the closing quote itself.
     * A ' in the name is written as '\'' (close, escaped quote, reopen). */
    append(cmd, "'");
    for (const char *c = text; *c != '\0'; c++) {
        if (*c == '\'') {
            append(cmd, "'\\''");
        } else {
            char one[2] = {*c, '\0'};
            append(cmd, one);
        }
    }
    append(cmd, "'");
#endif
}

static const char *ffmpeg_program(const ExportOptions *options)
{
    return options->ffmpeg_path != NULL ? options->ffmpeg_path : "ffmpeg";
}

bool exporter_build_command(const IrCanvas *canvas, const ExportOptions *options, double fps,
                            const char *temp_path, char *buffer, size_t size)
{
    CommandBuffer cmd = {buffer, size, 0, size > 0};
    if (size > 0) {
        buffer[0] = '\0';
    }
    char part[160];

#if defined(_WIN32)
    /* cmd.exe removes the first and the last '"' of the whole command when
     * the command starts with a quote. One extra pair around everything is
     * the standard way to keep the inner quotes intact. */
    append(&cmd, "\"");
#endif
    append_quoted(&cmd, ffmpeg_program(options));

    /* General: no banner, only real errors, no progress line from FFmpeg
     * (we print our own), overwrite the temporary file if it exists. */
    append(&cmd, " -hide_banner -loglevel error -nostats -y");

    /* Input: raw RGBA frames from standard input ("-i -"). */
    snprintf(part, sizeof part,
             " -f rawvideo -pix_fmt rgba -video_size %dx%d -framerate %.10g -i -",
             canvas->width, canvas->height, fps);
    append(&cmd, part);

    if (options->format == EXPORT_FORMAT_MP4) {
        /* H.264 in yuv420p is what every player and browser can show. That
         * format needs an even width and height, so an odd-sized canvas gets
         * one extra row/column on the right/bottom in the background color. */
        if (canvas->width % 2 != 0 || canvas->height % 2 != 0) {
            snprintf(part, sizeof part,
                     " -vf \"pad=ceil(iw/2)*2:ceil(ih/2)*2:color=0x%02X%02X%02X\"",
                     canvas->background.r, canvas->background.g, canvas->background.b);
            append(&cmd, part);
        }
        /* crf 18: visually lossless quality. +faststart: the video can start
         * playing before it has fully downloaded. */
        append(&cmd, " -c:v libx264 -preset medium -crf 18 -pix_fmt yuv420p"
                     " -movflags +faststart -f mp4 ");
    } else {
        /* GIF can show only 256 colors. palettegen looks at ALL frames and
         * picks the best 256; paletteuse then maps every frame to that palette.
         * split sends the frames to both. -loop 0 = repeat forever. */
        append(&cmd, " -vf \"split[a][b];[a]palettegen[p];[b][p]paletteuse\""
                     " -loop 0 -f gif ");
    }
    append_quoted(&cmd, temp_path);

#if defined(_WIN32)
    append(&cmd, "\"");
#endif
    return cmd.ok;
}

/* ------------------------------------------------------------------------
 * Rendering the frames
 * ---------------------------------------------------------------------- */

static void print_progress(long done, long total, int *last_percent)
{
    int percent = (int)(done * 100 / total);
    if (percent != *last_percent || done == total) {
        /* '\r' moves back to the start of the line, so the line updates in
         * place instead of printing hundreds of lines. */
        fprintf(stderr, "\rExporting: frame %ld/%ld (%d%%)", done, total, percent);
        fflush(stderr);
        *last_percent = percent;
    }
}

bool exporter_write_frames(const IrProgram *program, double fps, long frame_count, FILE *out,
                           bool show_progress)
{
    Scene       *scene = scene_create(program);
    Framebuffer *frame = framebuffer_create(program->canvas.width, program->canvas.height);
    bool         ok    = true;

    if (scene == NULL || frame == NULL) {
        fprintf(stderr, "motionc: out of memory (canvas too large?)\n");
        ok = false;
    }

    const size_t frame_bytes = (size_t)program->canvas.width * (size_t)program->canvas.height * 4;
    int          last_percent = -1;

    for (long i = 0; ok && i < frame_count; i++) {
        if (interrupted) {
            ok = false;
            break;
        }
        /* Exactly what the preview does, but t comes from the frame number,
         * not from the real clock. */
        scene_evaluate(scene, exporter_frame_time(i, fps));
        renderer_draw_scene(frame, program, scene->states);

        if (fwrite(frame->pixels, 1, frame_bytes, out) != frame_bytes) {
            ok = false;              /* FFmpeg stopped reading (it failed) */
            break;
        }
        if (show_progress) {
            print_progress(i + 1, frame_count, &last_percent);
        }
    }
    if (show_progress && last_percent >= 0) {
        fputc('\n', stderr);
    }

    framebuffer_destroy(frame);
    scene_destroy(scene);
    return ok;
}

/* ------------------------------------------------------------------------
 * Running FFmpeg
 * ---------------------------------------------------------------------- */

/* Run "ffmpeg -version" quietly to find out whether FFmpeg can be started. */
static bool ffmpeg_available(const ExportOptions *options)
{
    char          buffer[1200];
    CommandBuffer cmd = {buffer, sizeof buffer, 0, true};
    buffer[0] = '\0';
#if defined(_WIN32)
    append(&cmd, "\"");
#endif
    append_quoted(&cmd, ffmpeg_program(options));
    append(&cmd, " -version >" NULL_DEVICE " 2>&1");
#if defined(_WIN32)
    append(&cmd, "\"");
#endif
    return cmd.ok && system(buffer) == 0;
}

/* pclose() returns the program's exit status in a system-specific form. */
static int exit_code_of(int pclose_result)
{
#if defined(_WIN32)
    return pclose_result;
#else
    if (pclose_result != -1 && WIFEXITED(pclose_result)) {
        return WEXITSTATUS(pclose_result);
    }
    return pclose_result == 0 ? 0 : -1;
#endif
}

/* Move the finished temporary file to its real name. On Windows rename()
 * fails if the destination already exists, so remove the old file first. */
static bool move_into_place(const char *temp_path, const char *final_path)
{
    if (rename(temp_path, final_path) == 0) {
        return true;
    }
    remove(final_path);
    return rename(temp_path, final_path) == 0;
}

bool export_program(const IrProgram *program, const ExportOptions *options)
{
    const IrCanvas *canvas      = &program->canvas;
    const char     *output_path = options->output_path;

    /* 1-2. Frame rate and number of frames. */
    const double fps         = exporter_output_fps(options->format, canvas->fps);
    const long   frame_count = exporter_frame_count(fps, canvas->duration);

    if (fps != canvas->fps) {
        fprintf(stderr,
                "motionc: note: GIF supports at most %g fps; exporting at %g fps instead of %g\n",
                EXPORT_GIF_MAX_FPS, fps, canvas->fps);
    }

    /* The temporary file: "<output>.part". */
    size_t temp_size = strlen(output_path) + sizeof ".part";
    char  *temp_path = malloc(temp_size);
    char  *command   = malloc(4096 + 4 * temp_size);   /* room for quoting */
    if (temp_path == NULL || command == NULL) {
        fprintf(stderr, "motionc: out of memory\n");
        free(temp_path);
        free(command);
        return false;
    }
    snprintf(temp_path, temp_size, "%s.part", output_path);

    bool ok = false;

    /* Check the output location before starting anything, so a wrong folder
     * name gives a clear message instead of an FFmpeg error. */
    FILE *probe = fopen(temp_path, "wb");
    if (probe == NULL) {
        fprintf(stderr, "motionc: cannot write '%s': %s\n", output_path, strerror(errno));
        goto done;
    }
    fclose(probe);
    remove(temp_path);

    if (!ffmpeg_available(options)) {
        fprintf(stderr,
                "motionc: cannot run FFmpeg ('%s'). Install FFmpeg and make sure it is on "
                "the PATH, or pass --ffmpeg <path to ffmpeg>. See README.md.\n",
                ffmpeg_program(options));
        goto done;
    }

    if (!exporter_build_command(canvas, options, fps, temp_path, command,
                                4096 + 4 * temp_size)) {
        fprintf(stderr, "motionc: the output file name cannot be used: '%s'\n", output_path);
        goto done;
    }

    printf("Exporting %s: %dx%d, %g fps, %gs -> %ld frames\n",
           exporter_format_name(options->format), canvas->width, canvas->height, fps,
           canvas->duration, frame_count);
    fflush(stdout);   /* print before FFmpeg can print anything */

    /* If FFmpeg exits early, writing to the pipe raises SIGPIPE on Linux,
     * which would kill motionc on the spot. Ignoring it turns that into a
     * normal fwrite() error that we can report. */
#if defined(SIGPIPE)
    void (*old_sigpipe)(int) = signal(SIGPIPE, SIG_IGN);
#endif
    void (*old_sigint)(int) = signal(SIGINT, on_interrupt);
    interrupted = 0;

    /* 3-6. Start FFmpeg, then render and stream every frame to it. */
    FILE *pipe = motionc_popen(command, PIPE_WRITE_MODE);
    if (pipe == NULL) {
        fprintf(stderr, "motionc: cannot start FFmpeg: %s\n", strerror(errno));
    } else {
        bool frames_ok = exporter_write_frames(program, fps, frame_count, pipe,
                                               options->show_progress);
        /* pclose() closes FFmpeg's input ("no more frames"), waits until it
         * has finished writing the file, and returns its exit status. */
        int code = exit_code_of(motionc_pclose(pipe));

        if (interrupted) {
            fprintf(stderr, "motionc: export cancelled\n");
        } else if (code != 0) {
            fprintf(stderr, "motionc: FFmpeg failed (exit code %d); its message is above\n",
                    code);
        } else if (!frames_ok) {
            fprintf(stderr, "motionc: could not send all frames to FFmpeg\n");
        } else if (!move_into_place(temp_path, output_path)) {
            fprintf(stderr, "motionc: cannot rename '%s' to '%s': %s\n", temp_path,
                    output_path, strerror(errno));
        } else {
            printf("Exported %ld frames to %s\n", frame_count, output_path);
            ok = true;
        }
    }

    signal(SIGINT, old_sigint);
#if defined(SIGPIPE)
    signal(SIGPIPE, old_sigpipe);
#endif

done:
    if (!ok) {
        remove(temp_path);    /* never leave a half-written file behind */
    }
    free(command);
    free(temp_path);
    return ok;
}
