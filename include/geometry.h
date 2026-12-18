/*
 * include/geometry.h
 *
 * Pure math for the renderer: coordinate transforms, regular-polygon
 * vertices, and "signed distance" functions for each shape.
 *
 * Signed distance (the key idea of the renderer)
 *   For a point p and a shape, distance(p) is
 *       < 0   if p is inside the shape,
 *       = 0   if p is exactly on its outline,
 *       > 0   if p is outside,
 *   and its size is how far p is from the outline. With it:
 *       fill coverage of a pixel   = clamp(0.5 - d, 0, 1)
 *       stroke coverage of a pixel = clamp(half_width + 0.5 - |d|, 0, 1)
 *   The 0.5 values make edges one pixel soft, which is anti-aliasing.
 *
 * Every shape is described in LOCAL space: centered on (0, 0), not rotated
 * and not scaled. A Transform maps between canvas pixels and local space, so
 * the five shape functions never have to think about rotation or scale.
 *
 * Conventions: origin top-left, +X right, +Y down, angles in degrees,
 * positive rotation is clockwise on screen.
 *
 * This header has no dependency on the compiler, the IR or SDL.
 */
#ifndef MOTIONC_GEOMETRY_H
#define MOTIONC_GEOMETRY_H

#include <stdbool.h>

/* M_PI is not part of C11, so we define our own. */
#define MOTIONC_PI 3.14159265358979323846

/* Largest polygon the renderer draws (same limit as semantic analysis). */
#define GEOMETRY_MAX_POLYGON_CORNERS 64

/* Angle (degrees) of the first polygon vertex, measured from the +X axis.
 * 0 follows the project brief: angle(i) = 2*PI*i/n starts at "3 o'clock".
 * Use -90 to make polygons point up instead. */
#define GEOMETRY_POLYGON_START_DEGREES 0.0

typedef struct {
    double x, y;
} Point;

/* Placement of a shape on the canvas. Build it with transform_make(). */
typedef struct {
    double cx, cy;        /* center in canvas pixels                */
    double cos_a, sin_a;  /* cosine/sine of the rotation angle      */
    double scale;         /* uniform scale factor, greater than 0   */
} Transform;

Transform transform_make(double cx, double cy, double rotation_degrees, double scale);

/* Local -> canvas:   rotate by the angle, scale, then move to the center.
 *     x' = (x*cos - y*sin) * scale + cx
 *     y' = (x*sin + y*cos) * scale + cy
 * (With +Y pointing down this turns shapes clockwise for positive angles.) */
Point transform_to_canvas(const Transform *t, Point local);

/* Canvas -> local: the exact inverse of transform_to_canvas(). */
Point transform_to_local(const Transform *t, Point canvas);

/* Vertices of a regular polygon centered on (0, 0), computed with sin/cos:
 *     angle(i) = start + 360 * i / corners          (degrees)
 *     x(i) = radius * cos(angle(i)),  y(i) = radius * sin(angle(i))
 * Writes `corners` points into `out`. Returns false (and writes nothing) if
 * corners is below 3 or above GEOMETRY_MAX_POLYGON_CORNERS. */
bool polygon_vertices(int corners, double radius, Point *out);

/* Signed distances in local space (see the top of this file). */
double sdf_rectangle(Point p, double half_width, double half_height);
double sdf_circle(Point p, double radius);
double sdf_ellipse(Point p, double radius_x, double radius_y);  /* close approximation */
double sdf_segment(Point p, Point a, Point b);                   /* distance only (>= 0) */
double sdf_convex_polygon(Point p, const Point *vertices, int count);

#endif /* MOTIONC_GEOMETRY_H */
