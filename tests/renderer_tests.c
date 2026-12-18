/*
 * tests/renderer_tests.c
 *
 * Tests for the renderer. They need no window and no SDL: each test compiles
 * a tiny .motion program to IR, renders it into a framebuffer, and checks the
 * color of chosen pixels. Pixels are chosen well away from shape edges
 * (unless the test is about edges), so results do not depend on rounding.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ast.h"
#include "geometry.h"
#include "ir.h"
#include "parser.h"
#include "renderer.h"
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

/* ---- helpers ------------------------------------------------------------ */

static const IrColor BG     = {0x10, 0x20, 0x30};
static const IrColor RED    = {0xFF, 0x00, 0x00};
static const IrColor BLUE   = {0x00, 0x00, 0xFF};
static const IrColor GREEN  = {0x00, 0xFF, 0x00};
static const IrColor WHITE  = {0xFF, 0xFF, 0xFF};

static bool is_color(IrColor a, IrColor b)
{
    return a.r == b.r && a.g == b.g && a.b == b.b;
}

/* Is the pixel within `tolerance` of `expected` in every channel? */
static bool is_close(IrColor a, IrColor expected, int tolerance)
{
    return abs(a.r - expected.r) <= tolerance && abs(a.g - expected.g) <= tolerance &&
           abs(a.b - expected.b) <= tolerance;
}

#define PIXEL_IS(fb, x, y, color) is_color(framebuffer_get_pixel((fb), (x), (y)), (color))

/* Compile `source` (shapes only; the canvas is prepended) and render it. */
static Framebuffer *render(int width, int height, const char *shapes)
{
    char source[4096];
    snprintf(source, sizeof source,
             "canvas %d %d { background \"#102030\"; duration: 1s; }\n%s", width, height, shapes);

    ParseError error;
    Program   *program = parse_program(source, "test.motion", &error);
    if (program == NULL) {
        fprintf(stderr, "    test program does not parse: %d:%d %s\n", error.line, error.column,
                error.message);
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
    if (ir == NULL) {
        return NULL;
    }

    Framebuffer *fb = renderer_render_static(ir);
    CHECK(fb != NULL);
    ir_destroy(ir);
    return fb;
}

/* ---- geometry ----------------------------------------------------------- */

static void test_transform(void)
{
    /* Rotating the local point (10, 0) by 90 degrees about (100, 100) must
     * land at (100, 110): +Y points down, so positive rotation is clockwise. */
    Transform t = transform_make(100, 100, 90, 1);
    Point     p = transform_to_canvas(&t, (Point){10, 0});
    CHECK(near(p.x, 100) && near(p.y, 110));

    /* Scale multiplies distances from the center. */
    t = transform_make(0, 0, 0, 3);
    p = transform_to_canvas(&t, (Point){2, 5});
    CHECK(near(p.x, 6) && near(p.y, 15));

    /* transform_to_local is the exact inverse. */
    t = transform_make(40, -7, 33, 2.5);
    Point original = {12.5, -3.25};
    Point back     = transform_to_local(&t, transform_to_canvas(&t, original));
    CHECK(near(back.x, original.x) && near(back.y, original.y));
}

static void test_polygon_vertices(void)
{
    Point v[GEOMETRY_MAX_POLYGON_CORNERS];

    /* A square: the four corners are 90 degrees apart, starting at +X. */
    CHECK(polygon_vertices(4, 10, v));
    CHECK(near(v[0].x, 10) && near(v[0].y, 0));
    CHECK(near(v[1].x, 0) && near(v[1].y, 10));      /* +Y is down */
    CHECK(near(v[2].x, -10) && near(v[2].y, 0));
    CHECK(near(v[3].x, 0) && near(v[3].y, -10));

    /* Every vertex of any regular polygon is exactly `radius` from the center. */
    CHECK(polygon_vertices(GEOMETRY_MAX_POLYGON_CORNERS, 7.5, v));
    bool all_on_circle = true;
    for (int i = 0; i < GEOMETRY_MAX_POLYGON_CORNERS; i++) {
        all_on_circle = all_on_circle && near(hypot(v[i].x, v[i].y), 7.5);
    }
    CHECK(all_on_circle);

    CHECK(!polygon_vertices(2, 10, v));
    CHECK(!polygon_vertices(GEOMETRY_MAX_POLYGON_CORNERS + 1, 10, v));
}

static void test_distance_functions(void)
{
    CHECK(near(sdf_circle((Point){3, 4}, 5), 0));            /* on the outline */
    CHECK(near(sdf_circle((Point){0, 0}, 5), -5));           /* center: inside */
    CHECK(near(sdf_rectangle((Point){0, 0}, 10, 4), -4));    /* nearest edge is 4 away */
    CHECK(near(sdf_rectangle((Point){13, 0}, 10, 4), 3));
    CHECK(near(sdf_rectangle((Point){13, 8}, 10, 4), 5));    /* nearest is the corner */
    CHECK(near(sdf_ellipse((Point){8, 0}, 8, 3), 0));        /* outline, on the long axis */
    CHECK(near(sdf_ellipse((Point){0, 3}, 8, 3), 0));        /* outline, on the short axis */
    CHECK(near(sdf_segment((Point){5, 3}, (Point){0, 0}, (Point){10, 0}), 3));
    CHECK(near(sdf_segment((Point){13, 4}, (Point){0, 0}, (Point){10, 0}), 5));   /* past the end */
}

/* ---- rendering: canvas -------------------------------------------------- */

static void test_canvas_and_background(void)
{
    Framebuffer *fb = render(120, 80, "");
    CHECK(fb != NULL);
    if (fb == NULL) return;
    CHECK(fb->width == 120 && fb->height == 80);
    CHECK(PIXEL_IS(fb, 0, 0, BG) && PIXEL_IS(fb, 119, 79, BG) && PIXEL_IS(fb, 60, 40, BG));
    CHECK(fb->pixels[3] == 255);                     /* alpha is always opaque */
    framebuffer_destroy(fb);

    CHECK(framebuffer_create(0, 10) == NULL);
    CHECK(framebuffer_create(10, -1) == NULL);
}

/* ---- rendering: the five shapes ----------------------------------------- */

static void test_rectangle(void)
{
    Framebuffer *fb = render(300, 200,
        "rectangle r { position(150, 100); size(100, 60); fill(\"#FF0000\"); }");
    CHECK(fb != NULL);
    if (fb == NULL) return;
    CHECK(PIXEL_IS(fb, 150, 100, RED));              /* center                */
    CHECK(PIXEL_IS(fb, 105, 75, RED));               /* just inside a corner  */
    CHECK(PIXEL_IS(fb, 194, 125, RED));
    CHECK(PIXEL_IS(fb, 90, 100, BG));                /* left of it (x=100 is the edge) */
    CHECK(PIXEL_IS(fb, 150, 60, BG));                /* above it  (y=70 is the edge)   */
    CHECK(PIXEL_IS(fb, 210, 140, BG));
    framebuffer_destroy(fb);
}

static void test_circle(void)
{
    Framebuffer *fb = render(200, 200,
        "circle c { position(100, 100); radius(50); fill(\"#00FF00\"); }");
    CHECK(fb != NULL);
    if (fb == NULL) return;
    CHECK(PIXEL_IS(fb, 100, 100, GREEN));
    CHECK(PIXEL_IS(fb, 145, 100, GREEN));            /* 45 from the center: inside  */
    CHECK(PIXEL_IS(fb, 55, 100, GREEN));
    CHECK(PIXEL_IS(fb, 100, 55, GREEN));
    CHECK(PIXEL_IS(fb, 134, 134, GREEN));            /* distance 48.1: inside       */
    CHECK(PIXEL_IS(fb, 154, 100, BG));               /* 54: outside                 */
    CHECK(PIXEL_IS(fb, 137, 137, BG));               /* distance 52.3: outside      */
    framebuffer_destroy(fb);
}

static void test_ellipse(void)
{
    Framebuffer *fb = render(300, 200,
        "ellipse e { position(150, 100); radiusX(80); radiusY(30); fill(\"#0000FF\"); }");
    CHECK(fb != NULL);
    if (fb == NULL) return;
    CHECK(PIXEL_IS(fb, 150, 100, BLUE));
    CHECK(PIXEL_IS(fb, 150 + 72, 100, BLUE));        /* long axis, inside           */
    CHECK(PIXEL_IS(fb, 150 + 85, 100, BG));          /* long axis, outside          */
    CHECK(PIXEL_IS(fb, 150, 100 + 26, BLUE));        /* short axis, inside          */
    CHECK(PIXEL_IS(fb, 150, 100 + 36, BG));          /* short axis, outside         */
    CHECK(PIXEL_IS(fb, 150 + 60, 100 + 15, BLUE));   /* (60/80)^2 + (15/30)^2 = 0.81 */
    CHECK(PIXEL_IS(fb, 150 + 70, 100 + 20, BG));     /* 0.766 + 0.444 = 1.21        */
    framebuffer_destroy(fb);
}

static void test_line(void)
{
    Framebuffer *fb = render(300, 100,
        "line l { start(50, 50); end(250, 50); stroke(\"#FFFFFF\"); strokeWidth(10); }");
    CHECK(fb != NULL);
    if (fb == NULL) return;
    CHECK(PIXEL_IS(fb, 150, 50, WHITE));             /* on the line                 */
    CHECK(PIXEL_IS(fb, 150, 53, WHITE));             /* within half the width (5)   */
    CHECK(PIXEL_IS(fb, 150, 46, WHITE));
    CHECK(PIXEL_IS(fb, 150, 58, BG));                /* 8 away: outside the stroke  */
    CHECK(PIXEL_IS(fb, 150, 40, BG));
    CHECK(PIXEL_IS(fb, 30, 50, BG));                 /* before the start            */
    CHECK(PIXEL_IS(fb, 270, 50, BG));                /* after the end               */
    framebuffer_destroy(fb);

    /* A diagonal line passes through its midpoint. */
    fb = render(200, 200,
        "line l { start(20, 20); end(180, 180); stroke(\"#FFFFFF\"); strokeWidth(6); }");
    CHECK(fb != NULL);
    if (fb == NULL) return;
    CHECK(PIXEL_IS(fb, 100, 100, WHITE) && PIXEL_IS(fb, 60, 60, WHITE));
    CHECK(PIXEL_IS(fb, 150, 50, BG) && PIXEL_IS(fb, 50, 150, BG));
    framebuffer_destroy(fb);
}

static void test_polygon(void)
{
    /* Hexagon, radius 80. The first vertex is at "3 o'clock" (brief's formula),
     * so it reaches 80 to the right, but only 80*sin(60) = 69.3 up and down. */
    Framebuffer *fb = render(300, 300,
        "polygon p { position(150, 150); radius(80); corners(6); fill(\"#FF0000\"); }");
    CHECK(fb != NULL);
    if (fb == NULL) return;
    CHECK(PIXEL_IS(fb, 150, 150, RED));
    CHECK(PIXEL_IS(fb, 150 + 76, 150, RED));         /* toward a vertex             */
    CHECK(PIXEL_IS(fb, 150 + 84, 150, BG));
    CHECK(PIXEL_IS(fb, 150, 150 + 65, RED));         /* toward a flat side          */
    CHECK(PIXEL_IS(fb, 150, 150 + 73, BG));
    CHECK(PIXEL_IS(fb, 150, 150 - 73, BG));
    framebuffer_destroy(fb);

    /* Triangle: vertices at 0, 120 and 240 degrees; the center is inside, and
     * the side opposite the first vertex (x = -r/2) is a flat edge. */
    fb = render(300, 300,
        "polygon t { position(150, 150); radius(100); corners(3); fill(\"#FF0000\"); }");
    CHECK(fb != NULL);
    if (fb == NULL) return;
    CHECK(PIXEL_IS(fb, 150, 150, RED));
    CHECK(PIXEL_IS(fb, 150 + 90, 150, RED));         /* near the right-hand tip     */
    CHECK(PIXEL_IS(fb, 150 - 45, 150, RED));         /* inside the flat left side   */
    CHECK(PIXEL_IS(fb, 150 - 56, 150, BG));          /* beyond the flat left side (x = -50) */
    framebuffer_destroy(fb);
}

/* ---- rendering: properties ---------------------------------------------- */

static void test_stroke(void)
{
    /* Stroke is centered on the outline: width 10 => 5 inside, 5 outside. */
    Framebuffer *fb = render(300, 200,
        "rectangle r { position(150, 100); size(100, 60); fill(\"#FF0000\"); "
        "stroke(\"#0000FF\"); strokeWidth(10); }");
    CHECK(fb != NULL);
    if (fb == NULL) return;
    CHECK(PIXEL_IS(fb, 150, 100, RED));              /* fill in the middle          */
    CHECK(PIXEL_IS(fb, 100, 100, BLUE));             /* left edge x = 100: stroke   */
    CHECK(PIXEL_IS(fb, 96, 100, BLUE));              /* 4 outside the edge          */
    CHECK(PIXEL_IS(fb, 104, 100, BLUE));             /* 4 inside the edge           */
    CHECK(PIXEL_IS(fb, 108, 100, RED));              /* 8 inside: fill again        */
    CHECK(PIXEL_IS(fb, 92, 100, BG));                /* 8 outside: background       */
    framebuffer_destroy(fb);

    /* Stroke only (no fill): the inside stays empty. */
    fb = render(300, 200,
        "circle c { position(150, 100); radius(60); stroke(\"#FFFFFF\"); strokeWidth(6); }");
    CHECK(fb != NULL);
    if (fb == NULL) return;
    CHECK(PIXEL_IS(fb, 150, 100, BG));
    CHECK(PIXEL_IS(fb, 150 + 60, 100, WHITE));
    CHECK(PIXEL_IS(fb, 150 + 40, 100, BG));
    framebuffer_destroy(fb);
}

static void test_rotation(void)
{
    /* A wide bar rotated by 90 degrees becomes a tall bar. */
    Framebuffer *fb = render(300, 300,
        "rectangle r { position(150, 150); size(160, 20); fill(\"#FF0000\"); rotate(90); }");
    CHECK(fb != NULL);
    if (fb == NULL) return;
    CHECK(PIXEL_IS(fb, 150, 150 + 70, RED));         /* now extends vertically      */
    CHECK(PIXEL_IS(fb, 150, 150 - 70, RED));
    CHECK(PIXEL_IS(fb, 150 + 70, 150, BG));
    CHECK(PIXEL_IS(fb, 150 - 70, 150, BG));
    framebuffer_destroy(fb);

    /* At 45 degrees the bar lies along a diagonal. With +Y down, positive
     * rotation is clockwise, so the right end moves DOWN (toward +Y). */
    fb = render(300, 300,
        "rectangle r { position(150, 150); size(160, 20); fill(\"#FF0000\"); rotate(45); }");
    CHECK(fb != NULL);
    if (fb == NULL) return;
    CHECK(PIXEL_IS(fb, 150 + 50, 150 + 50, RED));    /* lower right: on the bar     */
    CHECK(PIXEL_IS(fb, 150 - 50, 150 - 50, RED));    /* upper left: on the bar      */
    CHECK(PIXEL_IS(fb, 150 + 50, 150 - 50, BG));     /* upper right: off the bar    */
    CHECK(PIXEL_IS(fb, 150 + 70, 150, BG));          /* where it was unrotated      */
    framebuffer_destroy(fb);

    /* Rotation is around the shape's own center, not the canvas origin. */
    fb = render(300, 300,
        "rectangle r { position(220, 80); size(40, 40); fill(\"#FF0000\"); rotate(45); }");
    CHECK(fb != NULL);
    if (fb == NULL) return;
    CHECK(PIXEL_IS(fb, 220, 80, RED));
    CHECK(PIXEL_IS(fb, 220, 80 - 25, RED));          /* a 45-degree square has a tip 28 above center */
    CHECK(PIXEL_IS(fb, 220 - 18, 80 - 18, BG));      /* where the unrotated corner was */
    framebuffer_destroy(fb);
}

static void test_scale(void)
{
    /* Radius 20 at scale 2 behaves like radius 40. */
    Framebuffer *fb = render(200, 200,
        "circle c { position(100, 100); radius(20); fill(\"#FF0000\"); scale(2); }");
    CHECK(fb != NULL);
    if (fb == NULL) return;
    CHECK(PIXEL_IS(fb, 100 + 35, 100, RED));
    CHECK(PIXEL_IS(fb, 100 + 45, 100, BG));
    framebuffer_destroy(fb);

    /* Scale also scales the stroke: width 4 at scale 3 is 12 pixels wide. */
    fb = render(300, 100,
        "line l { start(100, 50); end(200, 50); stroke(\"#FFFFFF\"); strokeWidth(4); scale(3); }");
    CHECK(fb != NULL);
    if (fb == NULL) return;
    CHECK(PIXEL_IS(fb, 150, 50 + 5, WHITE));         /* half-width is 6             */
    CHECK(PIXEL_IS(fb, 150, 50 + 9, BG));
    CHECK(PIXEL_IS(fb, 150 + 60, 50, WHITE));        /* the line is 3x longer: half-length 150 */
    framebuffer_destroy(fb);
}

static void test_opacity(void)
{
    /* 50% white over the background (#102030): the average of both. */
    Framebuffer *fb = render(200, 200,
        "rectangle r { position(100, 100); size(100, 100); fill(\"#FFFFFF\"); opacity(50); }");
    CHECK(fb != NULL);
    if (fb == NULL) return;
    IrColor expected = {(0x10 + 0xFF) / 2 + 1, (0x20 + 0xFF) / 2 + 1, (0x30 + 0xFF) / 2 + 1};
    CHECK(is_close(framebuffer_get_pixel(fb, 100, 100), expected, 1));
    framebuffer_destroy(fb);

    /* Opacity 0 draws nothing. */
    fb = render(200, 200,
        "rectangle r { position(100, 100); size(100, 100); fill(\"#FFFFFF\"); opacity(0); }");
    CHECK(fb != NULL);
    if (fb == NULL) return;
    CHECK(PIXEL_IS(fb, 100, 100, BG));
    framebuffer_destroy(fb);

    /* Opacity applies to the shape as a whole: where the stroke overlaps the
     * fill, the result is the plain 50% stroke color, not a double blend. */
    fb = render(300, 200,
        "rectangle r { position(150, 100); size(100, 60); fill(\"#FF0000\"); "
        "stroke(\"#0000FF\"); strokeWidth(10); opacity(50); }");
    CHECK(fb != NULL);
    if (fb == NULL) return;
    IrColor half_blue = {(0x10) / 2, (0x20) / 2, (0xFF + 0x30) / 2 + 1};
    CHECK(is_close(framebuffer_get_pixel(fb, 104, 100), half_blue, 1));   /* inner half of the stroke  */
    CHECK(is_close(framebuffer_get_pixel(fb, 96, 100), half_blue, 1));    /* outer half of the stroke  */
    framebuffer_destroy(fb);
}

static void test_coordinates_and_order(void)
{
    /* Origin top-left, +X right, +Y down: this square sits near the top-right. */
    Framebuffer *fb = render(200, 100,
        "rectangle r { position(170, 20); size(20, 20); fill(\"#FF0000\"); }");
    CHECK(fb != NULL);
    if (fb == NULL) return;
    CHECK(PIXEL_IS(fb, 170, 20, RED));
    CHECK(PIXEL_IS(fb, 30, 20, BG));                 /* same row, far left          */
    CHECK(PIXEL_IS(fb, 170, 80, BG));                /* same column, near the bottom */
    framebuffer_destroy(fb);

    /* Drawing order: a later shape covers an earlier one. */
    fb = render(200, 200,
        "rectangle back { position(100, 100); size(100, 100); fill(\"#FF0000\"); }\n"
        "rectangle front { position(120, 120); size(100, 100); fill(\"#0000FF\"); }\n");
    CHECK(fb != NULL);
    if (fb == NULL) return;
    CHECK(PIXEL_IS(fb, 60, 60, RED));                /* only the back shape (x,y < 70) */
    CHECK(PIXEL_IS(fb, 110, 110, BLUE));             /* overlap: front wins         */
    CHECK(PIXEL_IS(fb, 160, 160, BLUE));
    framebuffer_destroy(fb);
}

static void test_edges_and_clipping(void)
{
    /* Anti-aliasing: an edge that cuts a pixel in half gives about half the
     * color. This rectangle's left edge is at x = 10.5, the middle of pixel 10. */
    Framebuffer *fb = render(60, 60,
        "rectangle r { position(20.5, 30.5); size(20, 20); fill(\"#FFFFFF\"); }");
    CHECK(fb != NULL);
    if (fb == NULL) return;
    IrColor edge = framebuffer_get_pixel(fb, 10, 30);
    CHECK(edge.r > 0x60 && edge.r < 0xB0);           /* between background and white */
    CHECK(PIXEL_IS(fb, 20, 30, WHITE));
    framebuffer_destroy(fb);

    /* Shapes partly or fully outside the canvas must not crash or draw outside. */
    fb = render(100, 100,
        "circle a { position(0, 0); radius(30); fill(\"#FF0000\"); }\n"
        "circle b { position(-500, 50); radius(30); fill(\"#FF0000\"); }\n"
        "circle c { position(5000, 5000); radius(30); fill(\"#FF0000\"); }\n"
        "rectangle d { position(100, 100); size(80, 80); fill(\"#00FF00\"); }\n");
    CHECK(fb != NULL);
    if (fb == NULL) return;
    CHECK(PIXEL_IS(fb, 0, 0, RED));                  /* the corner circle is clipped */
    CHECK(PIXEL_IS(fb, 99, 99, GREEN));
    CHECK(PIXEL_IS(fb, 50, 50, BG));
    framebuffer_destroy(fb);
}

static void test_destroy(void)
{
    framebuffer_destroy(NULL);       /* must be allowed */
    CHECK(true);
}

int main(void)
{
    test_transform();
    test_polygon_vertices();
    test_distance_functions();
    test_canvas_and_background();
    test_rectangle();
    test_circle();
    test_ellipse();
    test_line();
    test_polygon();
    test_stroke();
    test_rotation();
    test_scale();
    test_opacity();
    test_coordinates_and_order();
    test_edges_and_clipping();
    test_destroy();

    if (g_failures > 0) {
        fprintf(stderr, "renderer_tests: %d of %d checks FAILED\n", g_failures, g_checks);
        return 1;
    }
    printf("renderer_tests: all %d checks passed\n", g_checks);
    return 0;
}
