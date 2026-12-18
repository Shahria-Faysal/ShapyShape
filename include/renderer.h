/*
 * include/renderer.h
 *
 * Software renderer: draws IR shapes into a framebuffer (a block of RGBA
 * pixels in memory). It does not open windows and does not use SDL; showing
 * or saving the pixels is the job of preview.h.
 *
 * Why a software renderer?
 *   SDL2's own drawing calls cannot do what MotionC needs: lines are 1 pixel
 *   wide, there are no filled circles or ellipses, no rotated rectangles and
 *   no anti-aliasing. Computing the pixels ourselves handles every shape the
 *   same way, gives identical output for the preview window and for the
 *   future MP4/GIF export, and lets us test rendering without any display.
 *
 * The renderer includes only ir.h, animation.h (for ShapeState) and geometry.h. It never sees the source
 * text, the tokens or the AST.
 *
 * Drawing rules
 *   - Shapes are drawn in order; later shapes cover earlier ones.
 *   - Within a shape the fill is drawn first, then the stroke on top. The
 *     stroke is centered on the outline (half inside, half outside).
 *   - Opacity applies to the shape as a whole: fill and stroke are combined
 *     first, so overlapping fill/stroke does not look darker.
 *   - Scale also scales the stroke width. Lines have round ends.
 *   - Rotation and scale are around the shape's center.
 */
#ifndef MOTIONC_RENDERER_H
#define MOTIONC_RENDERER_H

#include <stdint.h>

#include "animation.h"   /* ShapeState: the per-frame values the runtime computes */
#include "ir.h"

/* Pixels are stored row by row, starting at the TOP-left pixel, 4 bytes per
 * pixel in the order R, G, B, A. The alpha byte is always 255. */
typedef struct {
    int      width;
    int      height;
    uint8_t *pixels;     /* owned; width * height * 4 bytes */
} Framebuffer;

/* Create a black framebuffer. Returns NULL if the size is not positive or
 * memory runs out. */
Framebuffer *framebuffer_create(int width, int height);

/* Free a framebuffer. NULL is allowed. */
void framebuffer_destroy(Framebuffer *framebuffer);

/* Fill every pixel with one color. */
void framebuffer_clear(Framebuffer *framebuffer, IrColor color);

/* The color of one pixel. Coordinates outside the framebuffer give black. */
IrColor framebuffer_get_pixel(const Framebuffer *framebuffer, int x, int y);

/* Draw one shape using `state` for its transform and opacity. Parts of the
 * shape outside the framebuffer are clipped. */
void renderer_draw_shape(Framebuffer *framebuffer, const IrShape *shape,
                         const ShapeState *state);

/* Draw one complete frame: clear the framebuffer to the canvas background,
 * then draw every shape with its entry in `states` (states[i] belongs to
 * program->shapes[i], exactly what scene_evaluate() produces). The
 * framebuffer must have the canvas size.
 *
 * This is THE per-frame call: the live preview and the future video exporter
 * both do  scene_evaluate(scene, t);  renderer_draw_scene(fb, program,
 * scene->states);  and differ only in how they pick t. */
void renderer_draw_scene(Framebuffer *framebuffer, const IrProgram *program,
                         const ShapeState *states);

/* Render the whole program as a still picture: a framebuffer of the canvas
 * size, cleared to the background color, with every shape drawn at its
 * initial state. Animations are ignored. Returns NULL if memory runs out. */
Framebuffer *renderer_render_static(const IrProgram *program);

#endif /* MOTIONC_RENDERER_H */
