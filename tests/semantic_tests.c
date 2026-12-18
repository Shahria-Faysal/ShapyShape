/*
 * tests/semantic_tests.c
 *
 * Unit tests for the symbol table and the semantic analyzer. Every test
 * program is parsed first (it must be syntactically valid), then analysed;
 * the tests compare the exact list of semantic errors, with line/column.
 * Run under AddressSanitizer this also proves that the AST, the symbol
 * table and the error list are freed correctly.
 */
#include <stdio.h>
#include <string.h>

#include "ast.h"
#include "parser.h"
#include "semantic.h"
#include "symbol_table.h"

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

typedef struct {
    int         line;
    int         column;
    const char *fragment;     /* must appear in the message */
} Expected;

/* Parse + analyse `source` and compare the semantic errors with `expected`
 * (in order; errors come out sorted by position). */
static void run(const char *source, const Expected *expected, size_t count)
{
    ParseError parse_error;
    Program   *program = parse_program(source, "test.motion", &parse_error);
    if (program == NULL) {
        fprintf(stderr, "    test program does not parse: %d:%d %s\n    source: %s\n",
                parse_error.line, parse_error.column, parse_error.message, source);
        CHECK(program != NULL);
        return;
    }

    SemanticResult result;
    bool           ok = semantic_analyze(program, &result);
    CHECK(ok == (count == 0));
    CHECK(!result.out_of_memory);

    bool match = result.error_count == count;
    for (size_t i = 0; match && i < count; i++) {
        match = result.errors[i].loc.line == expected[i].line &&
                result.errors[i].loc.column == expected[i].column &&
                strstr(result.errors[i].message, expected[i].fragment) != NULL;
    }
    CHECK(match);
    if (!match) {
        fprintf(stderr, "    source:\n%s\n    expected %lu error(s):\n", source,
                (unsigned long)count);
        for (size_t i = 0; i < count; i++) {
            fprintf(stderr, "      %d:%d ...%s...\n", expected[i].line,
                    expected[i].column, expected[i].fragment);
        }
        fprintf(stderr, "    got %lu error(s):\n", (unsigned long)result.error_count);
        for (size_t i = 0; i < result.error_count; i++) {
            fprintf(stderr, "      %d:%d %s\n", result.errors[i].loc.line,
                    result.errors[i].loc.column, result.errors[i].message);
        }
    }

    /* The right order: result first (it points into the AST), then the AST. */
    semantic_result_free(&result);
    ast_program_destroy(program);
}

#define EXPECT_OK(source) run((source), NULL, 0)

#define EXPECT_ERRORS(source, ...)                                           \
    do {                                                                     \
        static const Expected list_[] = {__VA_ARGS__};                       \
        run((source), list_, sizeof list_ / sizeof list_[0]);                \
    } while (0)

/* Program skeletons. The line where `extra`/`body` lands is noted. */
#define CANVAS "canvas 100 100 { duration: 5s; }\n"

#define SRC_RECT(extra) \
    CANVAS "rectangle r {\n    position(1, 2);\n    size(3, 4);\n" extra "\n}\n"      /* extra: line 5 */
#define SRC_CIRCLE(extra) \
    CANVAS "circle c {\n    position(1, 2);\n    radius(5);\n" extra "\n}\n"          /* extra: line 5 */
#define SRC_ELLIPSE(extra) \
    CANVAS "ellipse e {\n    position(1, 2);\n    radiusX(5);\n    radiusY(6);\n" extra "\n}\n"   /* line 6 */
#define SRC_LINE(extra) \
    CANVAS "line l {\n    start(0, 0);\n    end(1, 1);\n" extra "\n}\n"              /* extra: line 5 */
#define SRC_RECT_ANIM(body) \
    CANVAS "rectangle r {\n    position(1, 2);\n    size(3, 4);\n    animate {\n" body "\n    }\n}\n"  /* animate: line 5, body: line 6 */

/* ---------------------------------------------------------------------- */
/* Valid programs                                                          */
/* ---------------------------------------------------------------------- */

static void test_valid_programs(void)
{
    EXPECT_OK(
        CANVAS
        "rectangle r { position(1, 2); size(3, 4); fill(\"#FF5733\"); stroke(\"#abcdef\");"
        " strokeWidth(2); rotate(-45); scale(1.5); opacity(100); }\n"
        "circle c { position(1, 2); radius(5); opacity(0); }\n"
        "ellipse e { position(1, 2); radiusX(5); radiusY(6); }\n"
        "line l { start(0, 0); end(10, 10); stroke(\"#FFFFFF\"); strokeWidth(1); rotate(10);"
        " scale(2); opacity(50); }\n"
        "polygon lo { position(1, 2); radius(5); corners(3); }\n"
        "polygon hi { position(1, 2); radius(5); corners(64); }\n");

    /* Boundary values and optional canvas settings. */
    EXPECT_OK("canvas 1 1 { background \"#000000\"; fps 1; duration: 3600s; }");
    EXPECT_OK("canvas 100 100 { fps 120; duration: 0.5s; }");
    EXPECT_OK("canvas 100 100 { fps 29.97; duration: 5s; }");

    /* The example files in examples/ are checked by the CLI tests. */
}

static void test_valid_animations(void)
{
    EXPECT_OK(SRC_RECT_ANIM(
        "        x: 0 -> 1;\n"
        "        y: 0 -> 1;\n"
        "        rotate: -90 -> 90;\n"
        "        scale: 0.5 -> 2;\n"
        "        opacity: 100 -> 0;\n"
        "        duration: 1s;"));

    /* Keyframes: increasing times, the last one exactly at the canvas end,
     * the same properties repeated in every keyframe. */
    EXPECT_OK(SRC_RECT_ANIM(
        "        keyframe 0s { position(1, 2); rotate(0); }\n"
        "        keyframe 2s { position(3, 4); rotate(90); }\n"
        "        keyframe 5s { opacity(50); scale(2); }"));

    /* Two shapes may animate the same property; so may a line rotate. */
    EXPECT_OK(
        CANVAS
        "rectangle a { position(1, 2); size(3, 4); animate { x: 0 -> 1; duration: 1s; } }\n"
        "rectangle b { position(1, 2); size(3, 4); animate { x: 0 -> 1; duration: 1s; } }\n"
        "line l { start(0, 0); end(1, 1); animate { rotate: 0 -> 90; duration: 1s; } }\n");

    /* Different properties in different blocks are fine. */
    EXPECT_OK(CANVAS
        "rectangle r {\n    position(1, 2);\n    size(3, 4);\n"
        "    animate { x: 0 -> 1; duration: 1s; }\n"
        "    animate { opacity: 0 -> 100; duration: 2s; }\n}\n");
}

/* ---------------------------------------------------------------------- */
/* 6. Canvas: dimensions, fps, duration                                    */
/* ---------------------------------------------------------------------- */

static void test_canvas_errors(void)
{
    EXPECT_ERRORS("canvas 0 100 { duration: 5s; }",
                  {1, 8, "Canvas width must be greater than 0 (found 0)"});
    EXPECT_ERRORS("canvas 100 0 { duration: 5s; }",
                  {1, 12, "Canvas height must be greater than 0 (found 0)"});
    EXPECT_ERRORS("canvas 0 0 { duration: 5s; }",
                  {1, 8, "Canvas width"}, {1, 10, "Canvas height"});

    EXPECT_ERRORS("canvas 100 100 {}",
                  {1, 1, "Canvas must specify a duration"});

    EXPECT_ERRORS("canvas 100 100 { fps 0; duration: 5s; }",
                  {1, 22, "fps must be greater than 0 and at most 120 (found 0)"});
    EXPECT_ERRORS("canvas 100 100 { fps -5; duration: 5s; }",
                  {1, 22, "fps must be greater than 0 and at most 120 (found -5)"});
    EXPECT_ERRORS("canvas 100 100 { fps 121; duration: 5s; }",
                  {1, 22, "(found 121)"});
    EXPECT_OK("canvas 100 100 { fps 0.5; duration: 5s; }");   /* anything above 0 is fine */
}

static void test_canvas_errors_2(void)
{
    EXPECT_ERRORS("canvas 100 100 { duration: 0s; }",
                  {1, 28, "Canvas duration must be greater than 0s (found 0s)"});
    EXPECT_ERRORS("canvas 100 100 { duration: 3601s; }",
                  {1, 28, "Canvas duration must not exceed 3600s (found 3601s)"});
    EXPECT_ERRORS("canvas 100 100 { background \"#12345\"; duration: 5s; }",
                  {1, 29, "Invalid color \"#12345\""});
    EXPECT_ERRORS("canvas 100 100 { background \"blue\"; fps 0; duration: 0s; }",
                  {1, 29, "Invalid color \"blue\""},
                  {1, 41, "fps must be greater than 0"},
                  {1, 54, "Canvas duration must be greater than 0s"});
}

/* ---------------------------------------------------------------------- */
/* 5. Colors                                                               */
/* ---------------------------------------------------------------------- */

static void test_colors(void)
{
    static const char *const bad[] = {
        "#12345", "123456", "#GGGGGG", "#1234567", "", "red", "#FF573G", "# FF573",
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        char source[256];
        snprintf(source, sizeof source, SRC_CIRCLE("    fill(\"%s\");"), bad[i]);
        static const Expected expected[] = {{5, 10, "Invalid color"}};
        run(source, expected, 1);
    }

    static const char *const good[] = {"#FF5733", "#ff5733", "#aBcDeF", "#000000", "#123456"};
    for (size_t i = 0; i < sizeof good / sizeof good[0]; i++) {
        char source[256];
        snprintf(source, sizeof source, SRC_CIRCLE("    fill(\"%s\");"), good[i]);
        EXPECT_OK(source);
    }

    EXPECT_ERRORS(SRC_CIRCLE("    stroke(\"#xx\");"), {5, 12, "Invalid color \"#xx\""});
    EXPECT_ERRORS(SRC_CIRCLE("    fill(5);"),
                  {5, 10, "'fill' must be a color string such as \"#FF5733\", found number 5"});
}

/* ---------------------------------------------------------------------- */
/* 3. Dimensions and radii, 4. opacity, 2. corners                         */
/* ---------------------------------------------------------------------- */

static void test_dimensions_and_radii(void)
{
    EXPECT_ERRORS(CANVAS "rectangle r {\n    position(1, 2);\n    size(0, 5);\n}\n",
                  {4, 10, "'size' width must be greater than 0 (found 0)"});
    EXPECT_ERRORS(CANVAS "rectangle r {\n    position(1, 2);\n    size(5, -3);\n}\n",
                  {4, 13, "'size' height must be greater than 0 (found -3)"});
    EXPECT_ERRORS(CANVAS "rectangle r {\n    position(1, 2);\n    size(0, 0);\n}\n",
                  {4, 10, "'size' width"}, {4, 13, "'size' height"});

    EXPECT_ERRORS(CANVAS "circle c {\n    position(1, 2);\n    radius(0);\n}\n",
                  {4, 12, "'radius' must be greater than 0 (found 0)"});
    EXPECT_ERRORS(CANVAS "circle c {\n    position(1, 2);\n    radius(-5);\n}\n",
                  {4, 12, "'radius' must be greater than 0 (found -5)"});

    EXPECT_ERRORS(CANVAS "ellipse e {\n    position(1, 2);\n    radiusX(0);\n    radiusY(6);\n}\n",
                  {4, 13, "'radiusX' must be greater than 0 (found 0)"});
    EXPECT_ERRORS(CANVAS "ellipse e {\n    position(1, 2);\n    radiusX(5);\n    radiusY(-1);\n}\n",
                  {5, 13, "'radiusY' must be greater than 0 (found -1)"});

    EXPECT_ERRORS(CANVAS "polygon p {\n    position(1, 2);\n    radius(0);\n    corners(5);\n}\n",
                  {4, 12, "'radius' must be greater than 0"});

    EXPECT_ERRORS(SRC_RECT("    strokeWidth(0);"),
                  {5, 17, "'strokeWidth' must be greater than 0 (found 0)"});
    EXPECT_ERRORS(SRC_RECT("    scale(0);"),
                  {5, 11, "'scale' must be greater than 0 (found 0)"});
    EXPECT_ERRORS(SRC_RECT("    scale(-1);"),
                  {5, 11, "'scale' must be greater than 0 (found -1)"});
}

static void test_opacity(void)
{
    EXPECT_ERRORS(SRC_RECT("    opacity(101);"),
                  {5, 13, "'opacity' must be between 0 and 100 (found 101)"});
    EXPECT_ERRORS(SRC_RECT("    opacity(-1);"),
                  {5, 13, "'opacity' must be between 0 and 100 (found -1)"});
    EXPECT_ERRORS(SRC_RECT("    opacity(100.5);"),
                  {5, 13, "(found 100.5)"});
    EXPECT_OK(SRC_RECT("    opacity(0);"));
    EXPECT_OK(SRC_RECT("    opacity(100);"));
    EXPECT_OK(SRC_RECT("    opacity(33.3);"));
}

static void test_corners(void)
{
    static const char *const bad[] = {"2", "1", "0", "65", "100", "5.5", "-3"};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        char source[256];
        char fragment[96];
        snprintf(source, sizeof source,
                 CANVAS "polygon p {\n    position(1, 2);\n    radius(5);\n    corners(%s);\n}\n",
                 bad[i]);
        snprintf(fragment, sizeof fragment,
                 "'corners' must be a whole number between 3 and 64 (found %s)", bad[i]);
        Expected expected[1] = {{5, 13, fragment}};
        run(source, expected, 1);
    }
    static const char *const good[] = {"3", "4", "5", "63", "64"};
    for (size_t i = 0; i < sizeof good / sizeof good[0]; i++) {
        char source[256];
        snprintf(source, sizeof source,
                 CANVAS "polygon p {\n    position(1, 2);\n    radius(5);\n    corners(%s);\n}\n",
                 good[i]);
        EXPECT_OK(source);
    }
}

/* ---------------------------------------------------------------------- */
/* Argument counts and types                                               */
/* ---------------------------------------------------------------------- */

static void test_argument_count_and_type(void)
{
    EXPECT_ERRORS(CANVAS "circle c {\n    position(1);\n    radius(5);\n}\n",
                  {3, 5, "Property 'position' takes 2 arguments, as in position(x, y), but found 1"});
    EXPECT_ERRORS(CANVAS "circle c {\n    position(1, 2, 3);\n    radius(5);\n}\n",
                  {3, 5, "Property 'position' takes 2 arguments"});
    EXPECT_ERRORS(CANVAS "circle c {\n    position(1, 2);\n    radius(5, 6);\n}\n",
                  {4, 5, "Property 'radius' takes 1 argument, as in radius(r), but found 2"});

    EXPECT_ERRORS(CANVAS "circle c {\n    position(\"a\", 2);\n    radius(5);\n}\n",
                  {3, 14, "'position' x must be a number, found string \"a\""});
    EXPECT_ERRORS(CANVAS "circle c {\n    position(1, 2);\n    radius(\"big\");\n}\n",
                  {4, 12, "'radius' must be a number, found string \"big\""});
}

/* ---------------------------------------------------------------------- */
/* 7. Properties on incompatible shapes                                    */
/* ---------------------------------------------------------------------- */

static void test_incompatible_properties(void)
{
    EXPECT_ERRORS(SRC_RECT("    radius(5);"),
                  {5, 5, "Property 'radius' cannot be used on rectangle shapes (valid for: circle, polygon)"});
    EXPECT_ERRORS(SRC_CIRCLE("    size(1, 2);"),
                  {5, 5, "Property 'size' cannot be used on circle shapes (valid for: rectangle)"});
    EXPECT_ERRORS(SRC_LINE("    fill(\"#FFFFFF\");"),
                  {5, 5, "Property 'fill' cannot be used on line shapes (valid for: rectangle, circle, ellipse, polygon)"});
    EXPECT_ERRORS(SRC_LINE("    position(1, 2);"),
                  {5, 5, "Property 'position' cannot be used on line shapes"});
    EXPECT_ERRORS(SRC_CIRCLE("    corners(5);"),
                  {5, 5, "(valid for: polygon)"});
    EXPECT_ERRORS(SRC_RECT("    start(0, 0);"),
                  {5, 5, "(valid for: line)"});
    EXPECT_ERRORS(SRC_ELLIPSE("    radius(5);"),
                  {6, 5, "cannot be used on ellipse shapes"});

    /* An incompatible property is reported once, not once per bad argument. */
    EXPECT_ERRORS(SRC_CIRCLE("    size(0, 0);"), {5, 5, "cannot be used on circle shapes"});
}

static void test_duplicate_and_required_properties(void)
{
    EXPECT_ERRORS(SRC_RECT("    size(9, 9);"),
                  {5, 5, "Duplicate property 'size' in shape 'r' (first declared at line 4)"});
    EXPECT_ERRORS(SRC_RECT("    size(0, 0);"),
                  {5, 5, "Duplicate property 'size'"});

    EXPECT_ERRORS(CANVAS "rectangle r {\n    position(1, 2);\n}\n",
                  {2, 1, "Shape 'r' is missing required property 'size', as in size(width, height)"});
    EXPECT_ERRORS(CANVAS "polygon p {\n}\n",
                  {2, 1, "required property 'position'"},
                  {2, 1, "required property 'radius'"},
                  {2, 1, "required property 'corners'"});
    EXPECT_ERRORS(CANVAS "line l {\n    start(0, 0);\n}\n",
                  {2, 1, "required property 'end'"});
    EXPECT_ERRORS(CANVAS "ellipse e {\n    position(1, 2);\n    radiusX(5);\n}\n",
                  {2, 1, "required property 'radiusY'"});
}

/* ---------------------------------------------------------------------- */
/* 1. Duplicate shape names                                                */
/* ---------------------------------------------------------------------- */

static void test_duplicate_shape_names(void)
{
    EXPECT_ERRORS(
        CANVAS
        "circle a { position(1, 2); radius(5); }\n"
        "circle b { position(1, 2); radius(5); }\n"
        "circle a { position(3, 4); radius(6); }\n",
        {4, 8, "Shape name 'a' is already declared at line 2"});

    /* The name is unique across all shape kinds. */
    EXPECT_ERRORS(
        CANVAS
        "circle a { position(1, 2); radius(5); }\n"
        "rectangle a { position(1, 2); size(3, 4); }\n",
        {3, 11, "Shape name 'a' is already declared at line 2"});

    /* Names are case sensitive. */
    EXPECT_OK(
        CANVAS
        "circle a { position(1, 2); radius(5); }\n"
        "circle A { position(1, 2); radius(5); }\n");

    /* Every duplicate is reported. */
    EXPECT_ERRORS(
        CANVAS
        "circle a { position(1, 2); radius(5); }\n"
        "circle a { position(1, 2); radius(5); }\n"
        "circle a { position(1, 2); radius(5); }\n",
        {3, 8, "already declared at line 2"}, {4, 8, "already declared at line 2"});
}

/* ---------------------------------------------------------------------- */
/* 8. Animation properties                                                 */
/* ---------------------------------------------------------------------- */

static void test_unsupported_animation_properties(void)
{
    EXPECT_ERRORS(SRC_RECT_ANIM("        width: 1 -> 2;\n        duration: 1s;"),
                  {6, 9, "Property 'width' cannot be animated (animatable properties: x, y, rotate, scale, opacity)"});
    EXPECT_ERRORS(SRC_RECT_ANIM("        size: 1 -> 2;\n        duration: 1s;"),
                  {6, 9, "Property 'size' cannot be animated"});
    EXPECT_ERRORS(SRC_RECT_ANIM("        fill: 1 -> 2;\n        duration: 1s;"),
                  {6, 9, "Property 'fill' cannot be animated"});
    EXPECT_ERRORS(SRC_RECT_ANIM("        position: 1 -> 2;\n        duration: 1s;"),
                  {6, 9, "cannot be animated with a tween; use separate 'x' and 'y' tweens"});

    /* Lines have no position to animate. */
    EXPECT_ERRORS(
        CANVAS "line l {\n    start(0, 0);\n    end(1, 1);\n    animate {\n"
        "        x: 0 -> 1;\n        duration: 1s;\n    }\n}\n",
        {6, 9, "Property 'x' cannot be animated on line shapes because lines have no position"});
}

static void test_tween_rules(void)
{
    EXPECT_ERRORS(SRC_RECT_ANIM("        x: 0 -> 100;"),
                  {5, 5, "This animate block has tweens but no 'duration' setting"});
    EXPECT_ERRORS(SRC_RECT_ANIM("        x: 0 -> 1;\n        duration: 0s;"),
                  {7, 19, "Animation duration must be greater than 0s (found 0s)"});

    EXPECT_ERRORS(SRC_RECT_ANIM("        opacity: 0 -> 150;\n        duration: 1s;"),
                  {6, 23, "Tween end value of 'opacity' must be between 0 and 100 (found 150)"});
    EXPECT_ERRORS(SRC_RECT_ANIM("        opacity: -5 -> 50;\n        duration: 1s;"),
                  {6, 18, "Tween start value of 'opacity' must be between 0 and 100 (found -5)"});
    EXPECT_ERRORS(SRC_RECT_ANIM("        opacity: -5 -> 150;\n        duration: 1s;"),
                  {6, 18, "Tween start value of 'opacity'"},
                  {6, 24, "Tween end value of 'opacity'"});
    EXPECT_ERRORS(SRC_RECT_ANIM("        scale: 0 -> 2;\n        duration: 1s;"),
                  {6, 16, "Tween start value of 'scale' must be greater than 0 (found 0)"});

    /* A property driven twice. */
    EXPECT_ERRORS(SRC_RECT_ANIM("        x: 0 -> 1;\n        x: 1 -> 2;\n        duration: 1s;"),
                  {7, 9, "Property 'x' is animated more than once in shape 'r' (first animated at line 6)"});
    EXPECT_ERRORS(
        CANVAS "rectangle r {\n    position(1, 2);\n    size(3, 4);\n"
        "    animate {\n        x: 0 -> 1;\n        duration: 1s;\n    }\n"
        "    animate {\n        x: 1 -> 2;\n        duration: 1s;\n    }\n}\n",
        {10, 9, "Property 'x' is animated more than once in shape 'r' (first animated at line 6)"});

    /* A tween and a keyframe position both drive x. */
    EXPECT_ERRORS(SRC_RECT_ANIM(
        "        x: 0 -> 1;\n        duration: 1s;\n        keyframe 0s { position(1, 2); }"),
        {8, 23, "Property 'position' is animated more than once in shape 'r' (first animated at line 6)"});
}

/* ---------------------------------------------------------------------- */
/* 9. Keyframe timestamps, 10. keyframes past the canvas duration          */
/* ---------------------------------------------------------------------- */

static void test_keyframe_times(void)
{
    EXPECT_ERRORS(SRC_RECT_ANIM(
        "        keyframe 2s { rotate(0); }\n        keyframe 1s { rotate(10); }"),
        {7, 18, "Keyframe time 1s must be later than the previous keyframe time 2s (line 6)"});
    EXPECT_ERRORS(SRC_RECT_ANIM(
        "        keyframe 1s { rotate(0); }\n        keyframe 1s { rotate(10); }"),
        {7, 18, "must be later than the previous keyframe time 1s (line 6)"});

    EXPECT_ERRORS(SRC_RECT_ANIM("        keyframe 6s { rotate(0); }"),
                  {6, 18, "Keyframe time 6s exceeds the canvas duration of 5s"});
    EXPECT_ERRORS(SRC_RECT_ANIM("        keyframe 5.5s { rotate(0); }"),
                  {6, 18, "Keyframe time 5.5s exceeds the canvas duration of 5s"});
    EXPECT_OK(SRC_RECT_ANIM("        keyframe 5s { rotate(0); }"));

    /* Out of order AND past the end: both problems are reported. */
    EXPECT_ERRORS(SRC_RECT_ANIM(
        "        keyframe 9s { rotate(0); }\n        keyframe 7s { rotate(10); }"),
        {6, 18, "exceeds the canvas duration"},
        {7, 18, "must be later than the previous keyframe time 9s"},
        {7, 18, "exceeds the canvas duration"});

    /* Without a valid canvas duration there is nothing to compare with. */
    EXPECT_ERRORS(
        "canvas 100 100 {}\nrectangle r {\n    position(1, 2);\n    size(3, 4);\n"
        "    animate {\n        keyframe 99s { rotate(0); }\n    }\n}\n",
        {1, 1, "Canvas must specify a duration"});
}

/* Phase 8: a keyframe block must not carry a 'duration', and a keyframe must
 * set at least one property. */
static void test_keyframe_block_rules(void)
{
    /* 'duration' next to keyframes would be silently ignored, so it is an error. */
    EXPECT_ERRORS(SRC_RECT_ANIM("        duration: 2s;\n        keyframe 0s { rotate(0); }"),
                  {6, 19, "'duration' has no effect in a block with keyframes"});

    /* An empty keyframe is almost certainly a mistake. */
    EXPECT_ERRORS(SRC_RECT_ANIM("        keyframe 1s { }"),
                  {6, 18, "Keyframe at 1s sets no properties"});
    EXPECT_ERRORS(SRC_RECT_ANIM("        keyframe 0s { rotate(0); }\n        keyframe 2s { }"),
                  {7, 18, "Keyframe at 2s sets no properties"});

    /* Still fine: a tween block with a duration, and a keyframe block with ease/loop. */
    EXPECT_OK(SRC_RECT_ANIM("        x: 0 -> 1;\n        duration: 2s;"));
    EXPECT_OK(SRC_RECT_ANIM("        ease: easeOut;\n        loop: true;\n"
                            "        keyframe 0s { rotate(0); }\n        keyframe 2s { rotate(9); }"));
}

static void test_keyframe_properties(void)
{
    EXPECT_ERRORS(SRC_RECT_ANIM("        keyframe 1s { size(1, 2); }"),
                  {6, 23, "Property 'size' cannot be used in a keyframe (allowed: position, rotate, scale, opacity)"});
    EXPECT_ERRORS(SRC_RECT_ANIM("        keyframe 1s { opacity(200); }"),
                  {6, 31, "'opacity' must be between 0 and 100 (found 200)"});
    EXPECT_ERRORS(SRC_RECT_ANIM("        keyframe 1s { scale(0); }"),
                  {6, 29, "'scale' must be greater than 0 (found 0)"});
    EXPECT_ERRORS(SRC_RECT_ANIM("        keyframe 1s { rotate(1); rotate(2); }"),
                  {6, 34, "Duplicate property 'rotate' in this keyframe (first declared at line 6)"});
    EXPECT_ERRORS(
        CANVAS "line l {\n    start(0, 0);\n    end(1, 1);\n    animate {\n"
        "        keyframe 1s { position(1, 2); }\n    }\n}\n",
        {6, 23, "Property 'position' cannot be used on line shapes"});

    /* Two animate blocks both driving rotate with keyframes. */
    EXPECT_ERRORS(
        CANVAS "rectangle r {\n    position(1, 2);\n    size(3, 4);\n"
        "    animate {\n        keyframe 0s { rotate(0); }\n    }\n"
        "    animate {\n        keyframe 0s { rotate(5); }\n    }\n}\n",
        {9, 23, "Property 'rotate' is animated more than once in shape 'r' (first animated at line 6)"});
}

/* ---------------------------------------------------------------------- */
/* Error order and reporting                                               */
/* ---------------------------------------------------------------------- */

static void test_errors_are_sorted_by_position(void)
{
    /* The animation error is found AFTER the property error internally, but
     * it comes first in the file, so it must be listed first. */
    EXPECT_ERRORS(
        CANVAS
        "rectangle r {\n"
        "    position(1, 2);\n"
        "    animate {\n"
        "        x: 0 -> 1;\n"
        "    }\n"
        "    size(0, 5);\n"
        "}\n",
        {4, 5, "no 'duration' setting"},
        {7, 10, "'size' width must be greater than 0"});
}

static void test_printing(void)
{
    ParseError error;
    Program   *program = parse_program(CANVAS "circle c { position(1, 2); radius(0); }\n",
                                       "t.motion", &error);
    CHECK(program != NULL);
    if (program == NULL) {
        return;
    }
    SemanticResult result;
    CHECK(!semantic_analyze(program, &result));

    FILE *file = tmpfile();
    CHECK(file != NULL);
    if (file != NULL) {
        semantic_errors_print(&result, "t.motion", file);
        rewind(file);
        char   text[512];
        size_t n = fread(text, 1, sizeof text - 1, file);
        text[n]  = '\0';
        fclose(file);
        CHECK(strcmp(text, "t.motion:2:35\nSemantic Error: 'radius' must be greater than 0 (found 0)\n") == 0);
    }
    semantic_result_free(&result);
    semantic_result_free(&result);      /* a second call must be harmless */
    ast_program_destroy(program);
}

/* ---------------------------------------------------------------------- */
/* Symbol table                                                            */
/* ---------------------------------------------------------------------- */

static StringRef ref(const char *text)
{
    StringRef r = {text, strlen(text)};
    return r;
}

static void test_symbol_table_direct(void)
{
    SymbolTable *table = symtab_create();
    CHECK(table != NULL);
    if (table == NULL) {
        return;
    }
    CHECK(symtab_count(table) == 0);
    CHECK(symtab_lookup(table, ref("anything")) == NULL);
    CHECK(symtab_at(table, 0) == NULL);

    /* Enough names to force several rehashes and array growths. */
    enum { N = 500 };
    static char names[N][8];
    SourceLocation loc = {1, 1};

    for (int i = 0; i < N; i++) {
        snprintf(names[i], sizeof names[i], "s%d", i);
        SymtabStatus status = symtab_declare(table, ref(names[i]), SHAPE_CIRCLE, loc, NULL, NULL);
        CHECK(status == SYMTAB_INSERTED);
    }
    CHECK(symtab_count(table) == N);

    for (int i = 0; i < N; i++) {
        const Symbol *symbol = symtab_lookup(table, ref(names[i]));
        CHECK(symbol != NULL);
        if (symbol != NULL) {
            CHECK(symbol->index == (size_t)i);
            CHECK(symbol->name.start == names[i]);
        }
    }

    /* Redeclaring reports the earlier symbol and adds nothing. */
    const Symbol *existing = NULL;
    CHECK(symtab_declare(table, ref("s42"), SHAPE_LINE, loc, NULL, &existing) == SYMTAB_DUPLICATE);
    CHECK(existing != NULL && existing->index == 42 && existing->kind == SHAPE_CIRCLE);
    CHECK(symtab_declare(table, ref("s42"), SHAPE_LINE, loc, NULL, NULL) == SYMTAB_DUPLICATE);
    CHECK(symtab_count(table) == N);

    /* Misses, including names that are prefixes of existing ones. */
    CHECK(symtab_lookup(table, ref("nope")) == NULL);
    CHECK(symtab_lookup(table, ref("s")) == NULL);
    CHECK(symtab_lookup(table, ref("s500")) == NULL);

    /* Declaration order is kept. */
    CHECK(symtab_at(table, 0)->index == 0);
    CHECK(symtab_at(table, N - 1)->index == N - 1);
    CHECK(symtab_at(table, N) == NULL);

    symtab_destroy(table);
    symtab_destroy(NULL);               /* harmless */
}

static void test_symbol_table_names_are_not_nul_terminated(void)
{
    SymbolTable   *table  = symtab_create();
    const char    *text   = "abcdef";
    StringRef      abc    = {text, 3};
    StringRef      abcd   = {text, 4};
    SourceLocation loc    = {2, 5};

    CHECK(table != NULL);
    if (table == NULL) {
        return;
    }
    CHECK(symtab_declare(table, abc, SHAPE_RECTANGLE, loc, NULL, NULL) == SYMTAB_INSERTED);
    CHECK(symtab_declare(table, abcd, SHAPE_ELLIPSE, loc, NULL, NULL) == SYMTAB_INSERTED);
    CHECK(symtab_lookup(table, abc)->kind == SHAPE_RECTANGLE);
    CHECK(symtab_lookup(table, abcd)->kind == SHAPE_ELLIPSE);
    CHECK(symtab_lookup(table, ref("ab")) == NULL);
    symtab_destroy(table);
}

static void test_symbol_table_from_program(void)
{
    const char *source =
        CANVAS
        "rectangle box { position(1, 2); size(3, 4); animate { x: 0 -> 1; duration: 1s; } }\n"
        "circle ball { position(1, 2); radius(5); }\n"
        "polygon star { position(1, 2); radius(5); corners(5); }\n";

    ParseError error;
    Program   *program = parse_program(source, "t.motion", &error);
    CHECK(program != NULL);
    if (program == NULL) {
        return;
    }

    SemanticResult result;
    CHECK(semantic_analyze(program, &result));
    CHECK(symtab_count(result.symbols) == 3);

    const Symbol *box = symtab_lookup(result.symbols, ref("box"));
    CHECK(box != NULL);
    if (box != NULL) {
        CHECK(box->kind == SHAPE_RECTANGLE);
        CHECK(box->index == 0);
        CHECK(box->loc.line == 2 && box->loc.column == 1);
        CHECK(box->shape == &program->shapes[0]);
        CHECK(box->shape->property_count == 2 && box->shape->animation_count == 1);
    }
    const Symbol *star = symtab_lookup(result.symbols, ref("star"));
    CHECK(star != NULL && star->kind == SHAPE_POLYGON && star->index == 2);
    CHECK(symtab_lookup(result.symbols, ref("missing")) == NULL);

    FILE *file = tmpfile();
    CHECK(file != NULL);
    if (file != NULL) {
        symtab_print(result.symbols, file);
        rewind(file);
        char   text[512];
        size_t n = fread(text, 1, sizeof text - 1, file);
        text[n]  = '\0';
        fclose(file);
        CHECK(strstr(text, "Symbol table (3 shapes)\n") == text);
        CHECK(strstr(text, "box   rectangle  2:1") != NULL);
    }

    semantic_result_free(&result);
    ast_program_destroy(program);
}

/* ---------------------------------------------------------------------- */

int main(void)
{
    test_valid_programs();
    test_valid_animations();

    test_canvas_errors();
    test_canvas_errors_2();
    test_colors();
    test_dimensions_and_radii();
    test_opacity();
    test_corners();
    test_argument_count_and_type();
    test_incompatible_properties();
    test_duplicate_and_required_properties();
    test_duplicate_shape_names();
    test_unsupported_animation_properties();
    test_tween_rules();
    test_keyframe_times();
    test_keyframe_block_rules();
    test_keyframe_properties();
    test_errors_are_sorted_by_position();
    test_printing();

    test_symbol_table_direct();
    test_symbol_table_names_are_not_nul_terminated();
    test_symbol_table_from_program();

    printf("semantic_tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
