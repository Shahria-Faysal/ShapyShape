/*
 * src/renderer/renderer.c
 *
 * Draws IR shapes into a framebuffer. See include/renderer.h.
 *
 * For every pixel near a shape the renderer asks "how far is this pixel from
 * the shape's outline?" (a signed distance, see geometry.h) and turns the
 * answer into fill and stroke coverage between 0 and 1.
 */
#include "renderer.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "geometry.h"

/* ------------------------------------------------------------------------
 * Framebuffer
 * ---------------------------------------------------------------------- */

Framebuffer *framebuffer_create(int width, int height)
{
    if (width <= 0 || height <= 0) {
        return NULL;
    }
    /* Check the size before multiplying so a huge canvas cannot overflow. */
    if ((size_t)width > SIZE_MAX / 4 / (size_t)height) {
        return NULL;
    }

    Framebuffer *fb = malloc(sizeof *fb);
    if (fb == NULL) {
        return NULL;
    }
    fb->width  = width;
    fb->height = height;
    fb->pixels = malloc((size_t)width * (size_t)height * 4);
    if (fb->pixels == NULL) {
        free(fb);
        return NULL;
    }
    framebuffer_clear(fb, (IrColor){0, 0, 0});
    return fb;
}

void framebuffer_destroy(Framebuffer *framebuffer)
{
    if (framebuffer == NULL) {
        return;
    }
    free(framebuffer->pixels);
    free(framebuffer);
}

void framebuffer_clear(Framebuffer *framebuffer, IrColor color)
{
    size_t count = (size_t)framebuffer->width * (size_t)framebuffer->height;
    uint8_t *p   = framebuffer->pixels;
    for (size_t i = 0; i < count; i++) {
        *p++ = color.r;
        *p++ = color.g;
        *p++ = color.b;
        *p++ = 255;
    }
}

IrColor framebuffer_get_pixel(const Framebuffer *framebuffer, int x, int y)
{
    IrColor black = {0, 0, 0};
    if (x < 0 || y < 0 || x >= framebuffer->width || y >= framebuffer->height) {
        return black;
    }
    const uint8_t *p = framebuffer->pixels + ((size_t)y * (size_t)framebuffer->width + (size_t)x) * 4;
    IrColor color = {p[0], p[1], p[2]};
    return color;
}

/* ------------------------------------------------------------------------
 * Drawing
 * ---------------------------------------------------------------------- */

static double clamp01(double x)
{
    return x < 0 ? 0 : (x > 1 ? 1 : x);
}

/* Distance from `p` (local space) to the outline of the shape. `vertices`
 * holds the polygon corners when the shape is a polygon. */
static double local_distance(const IrShape *shape, const Point *vertices, Point p)
{
    switch (shape->kind) {
    case IR_SHAPE_RECTANGLE:
        return sdf_rectangle(p, shape->geometry.rectangle.width / 2,
                             shape->geometry.rectangle.height / 2);
    case IR_SHAPE_CIRCLE:
        return sdf_circle(p, shape->geometry.circle.radius);
    case IR_SHAPE_ELLIPSE:
        return sdf_ellipse(p, shape->geometry.ellipse.radius_x, shape->geometry.ellipse.radius_y);
    case IR_SHAPE_LINE: {
        Point a = {-shape->geometry.line.half_dx, -shape->geometry.line.half_dy};
        Point b = { shape->geometry.line.half_dx,  shape->geometry.line.half_dy};
        return sdf_segment(p, a, b);
    }
    case IR_SHAPE_POLYGON:
        return sdf_convex_polygon(p, vertices, shape->geometry.polygon.corners);
    }
    return INFINITY;
}

/* Largest distance from the center to any point of the shape, in local units. */
static double local_extent(const IrShape *shape)
{
    switch (shape->kind) {
    case IR_SHAPE_RECTANGLE:
        return hypot(shape->geometry.rectangle.width / 2, shape->geometry.rectangle.height / 2);
    case IR_SHAPE_CIRCLE:
        return shape->geometry.circle.radius;
    case IR_SHAPE_ELLIPSE:
        return fmax(shape->geometry.ellipse.radius_x, shape->geometry.ellipse.radius_y);
    case IR_SHAPE_LINE:
        return hypot(shape->geometry.line.half_dx, shape->geometry.line.half_dy);
    case IR_SHAPE_POLYGON:
        return shape->geometry.polygon.radius;
    }
    return 0;
}

/* Blend one pixel. `premult` is the shape's color already multiplied by its
 * alpha (0..255 scale) and `alpha` is that alpha (0..1). The framebuffer is
 * opaque, so "source over" simplifies to:  result = premult + dest * (1 - alpha). */
static void blend_pixel(uint8_t *dest, const double premult[3], double alpha)
{
    for (int c = 0; c < 3; c++) {
        double value = premult[c] + dest[c] * (1.0 - alpha);
        dest[c] = (uint8_t)(value < 0 ? 0 : (value > 255 ? 255 : value + 0.5));
    }
}

void renderer_draw_shape(Framebuffer *framebuffer, const IrShape *shape, const ShapeState *state)
{
    double opacity = clamp01(state->opacity);
    double scale   = state->scale;
    if (!(scale > 0) || !(opacity > 0)) {
        return;                              /* invisible (also catches NaN) */
    }

    /* A line has no inside, so it never has a fill. */
    bool has_fill   = shape->fill.enabled && shape->kind != IR_SHAPE_LINE;
    bool has_stroke = shape->stroke.enabled;
    if (!has_fill && !has_stroke) {
        return;
    }

    /* Polygon corners are computed once, with trigonometry, in local space. */
    Point vertices[GEOMETRY_MAX_POLYGON_CORNERS];
    if (shape->kind == IR_SHAPE_POLYGON &&
        !polygon_vertices(shape->geometry.polygon.corners, shape->geometry.polygon.radius, vertices)) {
        return;
    }

    Transform transform = transform_make(state->x, state->y, state->rotation, scale);

    double half_stroke = has_stroke ? shape->stroke_width * scale / 2.0 : 0.0;   /* pixels */

    /* Only visit pixels that can possibly be touched: a square around the
     * center that is large enough for any rotation, plus 2 pixels of margin
     * for the soft edge. */
    double reach = local_extent(shape) * scale + half_stroke + 2.0;
    if (!isfinite(state->x) || !isfinite(state->y) || !isfinite(reach) ||
        state->x + reach < 0 || state->x - reach > framebuffer->width ||
        state->y + reach < 0 || state->y - reach > framebuffer->height) {
        return;                              /* nothing of it is on the canvas */
    }
    int x_first = (int)fmax(0, floor(state->x - reach));
    int y_first = (int)fmax(0, floor(state->y - reach));
    int x_last  = (int)fmin(framebuffer->width - 1, ceil(state->x + reach));
    int y_last  = (int)fmin(framebuffer->height - 1, ceil(state->y + reach));

    for (int y = y_first; y <= y_last; y++) {
        for (int x = x_first; x <= x_last; x++) {
            /* Sample at the pixel's center, then move into local space. */
            Point canvas = {x + 0.5, y + 0.5};
            Point local  = transform_to_local(&transform, canvas);

            /* Distance in pixels (local units times scale). Negative = inside. */
            double d = local_distance(shape, vertices, local) * scale;

            double fill_cover   = has_fill ? clamp01(0.5 - d) : 0.0;
            double stroke_cover = has_stroke ? clamp01(half_stroke + 0.5 - fabs(d)) : 0.0;
            if (fill_cover == 0.0 && stroke_cover == 0.0) {
                continue;
            }

            /* Combine fill and stroke (stroke over fill) into one color with
             * one alpha, then apply the shape's opacity once. */
            double color[3] = {0, 0, 0};    /* premultiplied */
            double alpha    = 0.0;
            if (fill_cover > 0) {
                color[0] = shape->fill.color.r * fill_cover;
                color[1] = shape->fill.color.g * fill_cover;
                color[2] = shape->fill.color.b * fill_cover;
                alpha    = fill_cover;
            }
            if (stroke_cover > 0) {
                color[0] = shape->stroke.color.r * stroke_cover + color[0] * (1.0 - stroke_cover);
                color[1] = shape->stroke.color.g * stroke_cover + color[1] * (1.0 - stroke_cover);
                color[2] = shape->stroke.color.b * stroke_cover + color[2] * (1.0 - stroke_cover);
                alpha    = stroke_cover + alpha * (1.0 - stroke_cover);
            }
            color[0] *= opacity;
            color[1] *= opacity;
            color[2] *= opacity;
            alpha    *= opacity;

            uint8_t *dest = framebuffer->pixels +
                            ((size_t)y * (size_t)framebuffer->width + (size_t)x) * 4;
            blend_pixel(dest, color, alpha);
        }
    }
}

void renderer_draw_scene(Framebuffer *framebuffer, const IrProgram *program,
                         const ShapeState *states)
{
    framebuffer_clear(framebuffer, program->canvas.background);
    for (size_t i = 0; i < program->shape_count; i++) {
        renderer_draw_shape(framebuffer, &program->shapes[i], &states[i]);
    }
}

Framebuffer *renderer_render_static(const IrProgram *program)
{
    Framebuffer *fb = framebuffer_create(program->canvas.width, program->canvas.height);
    if (fb == NULL) {
        return NULL;
    }
    framebuffer_clear(fb, program->canvas.background);

    for (size_t i = 0; i < program->shape_count; i++) {
        ShapeState state = shape_state_initial(&program->shapes[i]);
        renderer_draw_shape(fb, &program->shapes[i], &state);
    }
    return fb;
}
