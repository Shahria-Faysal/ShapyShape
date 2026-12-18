/*
 * include/preview.h
 *
 * The only part of MotionC that uses SDL2. It plays a compiled program in a
 * window in real time, and can save a picture as an image file.
 *
 * What happens on every frame of the preview window:
 *
 *   1. SDL events        close, Esc/Q, Space, R
 *   2. elapsed time      dt = real seconds since the previous frame
 *   3. playback_advance  the composition timer moves forward by dt
 *   4. scene_evaluate    runtime: composition time -> state of every shape
 *   5. renderer_draw_scene   renderer: states -> pixels
 *   6. SDL texture + present show the pixels
 *
 * Steps 3 and 4 are the runtime (no SDL), step 5 is the renderer (no SDL).
 * This module only supplies the clock and the window.
 */
#ifndef MOTIONC_PREVIEW_H
#define MOTIONC_PREVIEW_H

#include <stdbool.h>

#include "ir.h"
#include "renderer.h"

typedef struct {
    bool loop;         /* restart from 0 whenever the end is reached        */
    bool auto_close;   /* close the window once the composition has played
                        * through once (used by automated tests)           */
} PreviewOptions;

/* Open a window and play `program` in real time until the user closes it.
 *
 * Controls:  Space = pause / resume (or replay when finished),
 *            R = restart,  Esc or Q or the close button = quit.
 *
 * Without `loop` the composition plays once and then holds its last frame
 * (the window title says "finished"). The window can be resized; the picture
 * is scaled to fit and keeps its proportions. If the canvas is larger than
 * the screen, the window starts smaller than the canvas.
 *
 * `program` is only read and must stay alive while this runs. All SDL
 * resources, the scene and the frame buffer are released before returning.
 * On exit a line with the frame count and average frame rate is printed.
 * Returns false (after printing the error) if anything cannot be created. */
bool preview_play(const IrProgram *program, const char *title, const PreviewOptions *options);

/* Save the framebuffer as a 24-bit BMP file. Does not need a window or a
 * display. Returns false (after printing the SDL error) on failure. */
bool preview_save_bmp(const Framebuffer *framebuffer, const char *path);

#endif /* MOTIONC_PREVIEW_H */
