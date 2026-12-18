/*
 * include/exporter.h
 *
 * Video export: turns a compiled program into an MP4 or GIF file.
 *
 * MotionC does not contain a video codec. It draws every frame itself, with
 * the SAME runtime and renderer calls the preview window uses, and hands the
 * raw pixels to the external `ffmpeg` program, which does the encoding:
 *
 *   for frame i = 0 .. N-1:
 *       t = i / fps                       exact timestamp, never a real clock
 *       scene_evaluate(scene, t)          runtime  (same as preview)
 *       renderer_draw_scene(fb, ...)      renderer (same as preview)
 *       write fb->pixels to ffmpeg        raw RGBA bytes through a pipe
 *
 * Frames are streamed through a pipe, so no image files are written to disk.
 * FFmpeg writes the video to a temporary file "<output>.part", which is
 * renamed to <output> only when everything succeeded and deleted otherwise.
 *
 * This module does not use SDL and does not see the source text or the AST.
 */
#ifndef MOTIONC_EXPORTER_H
#define MOTIONC_EXPORTER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#include "ir.h"

typedef enum {
    EXPORT_FORMAT_MP4,
    EXPORT_FORMAT_GIF
} ExportFormat;

/* GIF stores the delay between frames in 1/100 s, and browsers slow down
 * delays shorter than 2/100 s. So a GIF never uses more than 50 frames per
 * second; a faster canvas is exported at this rate instead. */
#define EXPORT_GIF_MAX_FPS 50.0

typedef struct {
    ExportFormat format;
    const char  *output_path;   /* the file to create, e.g. "out.mp4"          */
    const char  *ffmpeg_path;   /* NULL means "ffmpeg" found on the PATH       */
    bool         show_progress; /* print "frame 120/300 (40%)" while exporting */
} ExportOptions;

/* ------------------------------------------------------------------------
 * Small helpers (pure functions, unit-tested without FFmpeg)
 * ---------------------------------------------------------------------- */

/* Number of frames that cover `duration` seconds at `fps`:
 * ceil(duration * fps), at least 1.  5 s at 60 fps -> 300 frames. */
long exporter_frame_count(double fps, double duration);

/* Timestamp of frame `index` in seconds: index / fps. */
double exporter_frame_time(long index, double fps);

/* The frame rate actually written: the canvas fps for MP4, at most
 * EXPORT_GIF_MAX_FPS for GIF. */
double exporter_output_fps(ExportFormat format, double canvas_fps);

/* Format from the file extension (".mp4" or ".gif", any letter case).
 * Returns false for any other name. */
bool exporter_format_from_path(const char *path, ExportFormat *format);

/* "mp4" or "gif". Never NULL. */
const char *exporter_format_name(ExportFormat format);

/* Build the full FFmpeg command line that reads raw frames of `canvas` at
 * `fps` from standard input and writes `temp_path`. Returns false if the
 * command does not fit in `buffer` or a path cannot be quoted safely. */
bool exporter_build_command(const IrCanvas *canvas, const ExportOptions *options, double fps,
                            const char *temp_path, char *buffer, size_t size);

/* ------------------------------------------------------------------------
 * Export
 * ---------------------------------------------------------------------- */

/* Render `frame_count` frames at `fps` and write their raw RGBA bytes to
 * `out` (width * height * 4 bytes per frame, top row first). This is the
 * whole rendering half of the exporter; export_program() points `out` at
 * FFmpeg. Returns false if writing fails or the user pressed Ctrl+C. */
bool exporter_write_frames(const IrProgram *program, double fps, long frame_count, FILE *out,
                           bool show_progress);

/* Export the whole composition to options->output_path. Prints what went
 * wrong and returns false on any failure; no output file or temporary file
 * is left behind in that case. */
bool export_program(const IrProgram *program, const ExportOptions *options);

#endif /* MOTIONC_EXPORTER_H */
