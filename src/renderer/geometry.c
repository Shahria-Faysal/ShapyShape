/*
 * src/renderer/geometry.c
 *
 * Transforms, polygon vertices and signed-distance functions.
 * See include/geometry.h for the ideas behind them.
 */
#include "geometry.h"

#include <math.h>

static double clamp(double x, double low, double high)
{
    return x < low ? low : (x > high ? high : x);
}

/* ------------------------------------------------------------------------
 * Transform
 * ---------------------------------------------------------------------- */

Transform transform_make(double cx, double cy, double rotation_degrees, double scale)
{
    double angle = rotation_degrees * MOTIONC_PI / 180.0;   /* degrees -> radians */
    Transform t;
    t.cx    = cx;
    t.cy    = cy;
    t.cos_a = cos(angle);
    t.sin_a = sin(angle);
    t.scale = scale;
    return t;
}

Point transform_to_canvas(const Transform *t, Point local)
{
    Point p;
    p.x = (local.x * t->cos_a - local.y * t->sin_a) * t->scale + t->cx;
    p.y = (local.x * t->sin_a + local.y * t->cos_a) * t->scale + t->cy;
    return p;
}

Point transform_to_local(const Transform *t, Point canvas)
{
    /* Undo the steps in reverse order: move, un-scale, rotate by -angle.
     * Rotating by -angle swaps the sign of sin. */
    double dx = (canvas.x - t->cx) / t->scale;
    double dy = (canvas.y - t->cy) / t->scale;
    Point  p;
    p.x =  dx * t->cos_a + dy * t->sin_a;
    p.y = -dx * t->sin_a + dy * t->cos_a;
    return p;
}

/* ------------------------------------------------------------------------
 * Polygon
 * ---------------------------------------------------------------------- */

bool polygon_vertices(int corners, double radius, Point *out)
{
    if (corners < 3 || corners > GEOMETRY_MAX_POLYGON_CORNERS) {
        return false;
    }
    for (int i = 0; i < corners; i++) {
        double degrees = GEOMETRY_POLYGON_START_DEGREES + 360.0 * i / corners;
        double angle   = degrees * MOTIONC_PI / 180.0;
        out[i].x = radius * cos(angle);
        out[i].y = radius * sin(angle);
    }
    return true;
}

/* ------------------------------------------------------------------------
 * Signed distance functions
 * ---------------------------------------------------------------------- */

double sdf_rectangle(Point p, double half_width, double half_height)
{
    /* q is how far p lies beyond the rectangle's edges along each axis.
     * Outside: the distance to the nearest corner/edge is the length of
     * q's positive part. Inside: the (negative) distance to the nearest edge. */
    double qx = fabs(p.x) - half_width;
    double qy = fabs(p.y) - half_height;
    double outside = hypot(qx > 0 ? qx : 0, qy > 0 ? qy : 0);
    double inside  = fmin(fmax(qx, qy), 0);
    return outside + inside;
}

double sdf_circle(Point p, double radius)
{
    return hypot(p.x, p.y) - radius;
}

double sdf_ellipse(Point p, double radius_x, double radius_y)
{
    /* There is no simple exact formula. This first-order estimate
     * (k0 * (k0 - 1) / k1) is exact on the outline and very close near it,
     * which is where pixel coverage is decided. */
    double k0 = hypot(p.x / radius_x, p.y / radius_y);
    double k1 = hypot(p.x / (radius_x * radius_x), p.y / (radius_y * radius_y));
    if (k1 == 0) {
        return -fmin(radius_x, radius_y);     /* exactly at the center */
    }
    return k0 * (k0 - 1.0) / k1;
}

double sdf_segment(Point p, Point a, Point b)
{
    double bax = b.x - a.x, bay = b.y - a.y;
    double pax = p.x - a.x, pay = p.y - a.y;
    double length_squared = bax * bax + bay * bay;
    /* t is the position of p's projection along the segment: 0 at a, 1 at b. */
    double t = length_squared > 0 ? clamp((pax * bax + pay * bay) / length_squared, 0, 1) : 0;
    return hypot(pax - bax * t, pay - bay * t);
}

double sdf_convex_polygon(Point p, const Point *vertices, int count)
{
    double nearest   = INFINITY;   /* distance to the closest edge         */
    bool   all_left  = true;       /* p is left of every edge              */
    bool   all_right = true;       /* p is right of every edge             */

    for (int i = 0; i < count; i++) {
        Point a = vertices[i];
        Point b = vertices[(i + 1) % count];

        double d = sdf_segment(p, a, b);
        if (d < nearest) {
            nearest = d;
        }

        /* The sign of the cross product says on which side of edge a->b the
         * point lies. Inside a convex polygon it is the same for all edges. */
        double cross = (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
        if (cross < 0) all_left  = false;
        if (cross > 0) all_right = false;
    }

    bool inside = all_left || all_right;
    return inside ? -nearest : nearest;
}
