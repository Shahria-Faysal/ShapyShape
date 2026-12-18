/*
 * tests/parser_tests.c
 *
 * Unit tests for the MotionC parser and AST: valid programs, invalid
 * programs (with exact error locations), and AST memory handling.
 */
#include <stdio.h>
#include <string.h>

#include "ast.h"
#include "parser.h"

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

/* A tiny valid canvas used as a prefix: the next line is line 2. */
#define CANVAS "canvas 100 100 {}\n"

static int str_is(StringRef ref, const char *text)
{
    return ref.length == strlen(text) && memcmp(ref.start, text, ref.length) == 0;
}

/* Parse a program that must be valid. Returns NULL (after a FAIL) if not. */
static Program *parse_ok(const char *source)
{
    ParseError error;
    Program   *program = parse_program(source, "test.motion", &error);
    if (program == NULL) {
        fprintf(stderr, "    unexpected error at %d:%d: %s\n", error.line,
                error.column, error.message);
    }
    CHECK(program != NULL);
    return program;
}

/* Parse a program that must fail with this location and message fragment. */
static void expect_error(const char *source, int line, int column,
                         const char *fragment, bool lexical)
{
    ParseError error;
    Program   *program = parse_program(source, "test.motion", &error);

    CHECK(program == NULL);
    if (program != NULL) {
        ast_program_destroy(program);
        return;
    }

    bool ok = error.line == line && error.column == column &&
              strstr(error.message, fragment) != NULL &&
              error.lexical == lexical;
    CHECK(ok);
    if (!ok) {
        fprintf(stderr, "    source: %s\n    expected %d:%d containing \"%s\" "
                        "(lexical=%d)\n    got      %d:%d \"%s\" (lexical=%d)\n",
                source, line, column, fragment, lexical, error.line,
                error.column, error.message, error.lexical);
    }
}

/* ---------------------------------------------------------------------- */
/* Valid programs                                                          */
/* ---------------------------------------------------------------------- */

static void test_example_from_assignment(void)
{
    const char *source =
        "canvas 1280 720 {\n"
        "    background \"#151515\";\n"
        "    fps 60;\n"
        "    duration: 5s;\n"
        "}\n"
        "rectangle box {\n"
        "    position(200, 300);\n"
        "    size(150, 100);\n"
        "    fill(\"#FF5733\");\n"
        "\n"
        "    animate {\n"
        "        x: 200 -> 900;\n"
        "        duration: 3s;\n"
        "    }\n"
        "}\n";

    Program *program = parse_ok(source);
    if (program == NULL) {
        return;
    }

    /* Canvas */
    const Canvas *canvas = &program->canvas;
    CHECK(canvas->loc.line == 1 && canvas->loc.column == 1);
    CHECK(canvas->width.number == 1280.0 && canvas->width.is_integer);
    CHECK(canvas->height.number == 720.0);
    CHECK(canvas->background.present);
    CHECK(canvas->background.value.kind == VALUE_STRING);
    CHECK(str_is(canvas->background.value.string, "#151515"));
    CHECK(canvas->background.name_loc.line == 2 && canvas->background.name_loc.column == 5);
    CHECK(canvas->background.value.loc.line == 2 && canvas->background.value.loc.column == 16);
    CHECK(canvas->fps.present && canvas->fps.value.number == 60.0);
    CHECK(canvas->fps.name_loc.line == 3 && canvas->fps.value.loc.column == 9);
    CHECK(canvas->duration.present);
    CHECK(canvas->duration.value.kind == VALUE_TIME && canvas->duration.value.number == 5.0);
    CHECK(canvas->duration.name_loc.line == 4 && canvas->duration.name_loc.column == 5);
    CHECK(canvas->duration.value.loc.column == 15);

    /* Shape */
    CHECK(program->shape_count == 1);
    const Shape *shape = &program->shapes[0];
    CHECK(shape->kind == SHAPE_RECTANGLE);
    CHECK(str_is(shape->name, "box"));
    CHECK(shape->loc.line == 6 && shape->loc.column == 1);
    CHECK(shape->name_loc.line == 6 && shape->name_loc.column == 11);

    CHECK(shape->property_count == 3);
    CHECK(shape->properties[0].kind == PROP_POSITION);
    CHECK(shape->properties[0].loc.line == 7 && shape->properties[0].loc.column == 5);
    CHECK(shape->properties[0].arg_count == 2);
    CHECK(shape->properties[0].args[0].number == 200.0);
    CHECK(shape->properties[0].args[0].loc.column == 14);
    CHECK(shape->properties[0].args[1].number == 300.0);
    CHECK(shape->properties[0].args[1].loc.column == 19);
    CHECK(shape->properties[1].kind == PROP_SIZE);
    CHECK(shape->properties[1].args[0].number == 150.0);
    CHECK(shape->properties[1].args[1].number == 100.0);
    CHECK(shape->properties[2].kind == PROP_FILL);
    CHECK(shape->properties[2].arg_count == 1);
    CHECK(shape->properties[2].args[0].kind == VALUE_STRING);
    CHECK(str_is(shape->properties[2].args[0].string, "#FF5733"));

    /* Animation with one tween */
    CHECK(shape->animation_count == 1);
    const Animation *animation = &shape->animations[0];
    CHECK(animation->loc.line == 11 && animation->loc.column == 5);
    CHECK(animation->tween_count == 1);
    CHECK(animation->keyframe_count == 0);
    CHECK(str_is(animation->tweens[0].property, "x"));
    CHECK(animation->tweens[0].loc.line == 12 && animation->tweens[0].loc.column == 9);
    CHECK(animation->tweens[0].from.number == 200.0);
    CHECK(animation->tweens[0].from.loc.column == 12);
    CHECK(animation->tweens[0].to.number == 900.0);
    CHECK(animation->tweens[0].to.loc.column == 19);
    CHECK(animation->duration.present);
    CHECK(animation->duration.value.kind == VALUE_TIME && animation->duration.value.number == 3.0);
    CHECK(animation->duration.name_loc.line == 13);
    CHECK(!animation->ease.present);
    CHECK(!animation->loop.present);

    ast_program_destroy(program);
}

static void test_canvas_variants(void)
{
    /* Colon is optional on every canvas setting. */
    Program *a = parse_ok("canvas 10 20 { background: \"#000\"; fps: 30; duration 2s; }");
    if (a != NULL) {
        CHECK(a->canvas.background.present && a->canvas.fps.present && a->canvas.duration.present);
        CHECK(a->canvas.fps.value.number == 30.0);
        CHECK(a->canvas.duration.value.number == 2.0);
        CHECK(a->shape_count == 0);
    }
    ast_program_destroy(a);

    /* No settings at all, settings in any order, fractional fps. */
    Program *b = parse_ok("canvas 10 20 {}");
    if (b != NULL) {
        CHECK(!b->canvas.background.present && !b->canvas.fps.present && !b->canvas.duration.present);
    }
    ast_program_destroy(b);

    Program *c = parse_ok("canvas 1 1 { duration 1s; fps 29.97; }");
    if (c != NULL) {
        CHECK(c->canvas.fps.value.number == 29.97 && !c->canvas.fps.value.is_integer);
    }
    ast_program_destroy(c);
}

static void test_all_shape_kinds_and_properties(void)
{
    Program *program = parse_ok(
        CANVAS
        "rectangle r { position(1, 2); size(3, 4); }\n"
        "circle c { radius(5); }\n"
        "ellipse e { radiusX(6); radiusY(7); }\n"
        "line l { start(0, 0); end(10, 10); stroke(\"#FFF\"); strokeWidth(2); }\n"
        "polygon p { corners(6); radius(30); rotate(45); scale(1.5); opacity(80); fill(\"#123456\"); }\n");
    if (program == NULL) {
        return;
    }

    CHECK(program->shape_count == 5);
    CHECK(program->shapes[0].kind == SHAPE_RECTANGLE);
    CHECK(program->shapes[1].kind == SHAPE_CIRCLE);
    CHECK(program->shapes[2].kind == SHAPE_ELLIPSE);
    CHECK(program->shapes[3].kind == SHAPE_LINE);
    CHECK(program->shapes[4].kind == SHAPE_POLYGON);
    CHECK(str_is(program->shapes[3].name, "l"));

    CHECK(program->shapes[2].property_count == 2);
    CHECK(program->shapes[2].properties[0].kind == PROP_RADIUS_X);
    CHECK(program->shapes[2].properties[1].kind == PROP_RADIUS_Y);

    CHECK(program->shapes[3].property_count == 4);
    CHECK(program->shapes[3].properties[0].kind == PROP_START);
    CHECK(program->shapes[3].properties[1].kind == PROP_END);
    CHECK(program->shapes[3].properties[2].kind == PROP_STROKE);
    CHECK(program->shapes[3].properties[3].kind == PROP_STROKE_WIDTH);

    const Shape *polygon = &program->shapes[4];
    CHECK(polygon->property_count == 6);
    CHECK(polygon->properties[0].kind == PROP_CORNERS);
    CHECK(polygon->properties[1].kind == PROP_RADIUS);
    CHECK(polygon->properties[2].kind == PROP_ROTATE);
    CHECK(polygon->properties[3].kind == PROP_SCALE);
    CHECK(polygon->properties[3].args[0].number == 1.5);
    CHECK(!polygon->properties[3].args[0].is_integer);
    CHECK(polygon->properties[4].kind == PROP_OPACITY);
    CHECK(polygon->properties[5].kind == PROP_FILL);

    ast_program_destroy(program);
}

static void test_negative_numbers(void)
{
    Program *program = parse_ok(
        CANVAS
        "circle c {\n"
        "    position(-50, 100);\n"
        "    rotate(-15.5);\n"
        "    animate { rotate: -90 -> 90; x: 0 -> -300; }\n"
        "}\n");
    if (program == NULL) {
        return;
    }
    const Shape *shape = &program->shapes[0];
    CHECK(shape->properties[0].args[0].number == -50.0);
    CHECK(shape->properties[0].args[0].loc.line == 3 && shape->properties[0].args[0].loc.column == 14);
    CHECK(shape->properties[0].args[1].number == 100.0);
    CHECK(shape->properties[1].args[0].number == -15.5);

    const Animation *animation = &shape->animations[0];
    CHECK(animation->tween_count == 2);
    CHECK(str_is(animation->tweens[0].property, "rotate"));   /* keyword as target */
    CHECK(animation->tweens[0].from.number == -90.0);
    CHECK(animation->tweens[0].to.number == 90.0);
    CHECK(str_is(animation->tweens[1].property, "x"));
    CHECK(animation->tweens[1].to.number == -300.0);

    ast_program_destroy(program);
}

static void test_animation_settings(void)
{
    Program *program = parse_ok(
        CANVAS
        "rectangle r {\n"
        "    animate { duration: 1.5s; ease: linear; loop: false; y: 0 -> 10; }\n"
        "    animate { ease: easeIn; loop: true; scale: 1 -> 2; opacity: 0 -> 100; }\n"
        "    animate { ease: easeOut; }\n"
        "    animate { ease: easeInOut; }\n"
        "    animate { }\n"
        "}\n");
    if (program == NULL) {
        return;
    }
    const Shape *shape = &program->shapes[0];
    CHECK(shape->animation_count == 5);

    const Animation *a0 = &shape->animations[0];
    CHECK(a0->duration.present && a0->duration.value.number == 1.5);
    CHECK(a0->ease.present && a0->ease.value.kind == VALUE_EASING);
    CHECK(a0->ease.value.easing == EASING_LINEAR);
    CHECK(a0->loop.present && a0->loop.value.kind == VALUE_BOOL && !a0->loop.value.boolean);
    CHECK(a0->tween_count == 1);

    const Animation *a1 = &shape->animations[1];
    CHECK(!a1->duration.present);
    CHECK(a1->ease.value.easing == EASING_EASE_IN);
    CHECK(a1->loop.value.boolean);
    CHECK(a1->tween_count == 2);
    CHECK(str_is(a1->tweens[0].property, "scale"));
    CHECK(str_is(a1->tweens[1].property, "opacity"));

    CHECK(shape->animations[2].ease.value.easing == EASING_EASE_OUT);
    CHECK(shape->animations[3].ease.value.easing == EASING_EASE_IN_OUT);
    CHECK(shape->animations[4].tween_count == 0 && !shape->animations[4].ease.present);

    ast_program_destroy(program);
}

static void test_tween_targets_are_any_property_name(void)
{
    /* The parser accepts any property name or identifier as a tween target;
     * semantic analysis decides what can really be animated. */
    Program *program = parse_ok(
        CANVAS
        "rectangle r { animate { radius: 1 -> 2; fill: 1 -> 2; position: 1 -> 2;"
        " width: 1 -> 2; opacity: 1 -> 2; duration: 1s; } }\n");
    if (program == NULL) {
        return;
    }
    const Animation *animation = &program->shapes[0].animations[0];
    CHECK(animation->tween_count == 5);
    CHECK(str_is(animation->tweens[0].property, "radius"));
    CHECK(str_is(animation->tweens[1].property, "fill"));
    CHECK(str_is(animation->tweens[2].property, "position"));
    CHECK(str_is(animation->tweens[3].property, "width"));
    CHECK(str_is(animation->tweens[4].property, "opacity"));
    CHECK(animation->duration.present);
    ast_program_destroy(program);

    /* Other keywords are still not tween targets. */
    expect_error(CANVAS "rectangle r { animate { fps: 1 -> 2; } }", 2, 25,
                 "an animation setting", false);
}

static void test_keyframes(void)
{
    /* Section 5.3 of the project brief. */
    Program *program = parse_ok(
        CANVAS
        "rectangle box {\n"
        "    position(100, 100);\n"
        "    size(100, 100);\n"
        "    fill(\"#FF5733\");\n"
        "    animate {\n"
        "        keyframe 0s { position(100, 100); rotate(0); }\n"
        "        keyframe 2s { position(500, 100); rotate(90); }\n"
        "        keyframe 4s { position(500, 500); rotate(180); }\n"
        "    }\n"
        "}\n");
    if (program == NULL) {
        return;
    }
    const Animation *animation = &program->shapes[0].animations[0];
    CHECK(animation->keyframe_count == 3);
    CHECK(animation->tween_count == 0);

    CHECK(animation->keyframes[0].time.kind == VALUE_TIME);
    CHECK(animation->keyframes[0].time.number == 0.0);
    CHECK(animation->keyframes[1].time.number == 2.0);
    CHECK(animation->keyframes[2].time.number == 4.0);
    CHECK(animation->keyframes[1].loc.line == 8 && animation->keyframes[1].loc.column == 9);
    CHECK(animation->keyframes[1].time.loc.column == 18);

    CHECK(animation->keyframes[2].property_count == 2);
    CHECK(animation->keyframes[2].properties[0].kind == PROP_POSITION);
    CHECK(animation->keyframes[2].properties[0].args[0].number == 500.0);
    CHECK(animation->keyframes[2].properties[0].args[1].number == 500.0);
    CHECK(animation->keyframes[2].properties[1].kind == PROP_ROTATE);
    CHECK(animation->keyframes[2].properties[1].args[0].number == 180.0);

    /* An empty keyframe is grammatically fine. */
    Program *empty = parse_ok(CANVAS "circle c { animate { keyframe 1s { } } }");
    if (empty != NULL) {
        CHECK(empty->shapes[0].animations[0].keyframes[0].property_count == 0);
    }
    ast_program_destroy(empty);

    ast_program_destroy(program);
}

static void test_comments_and_layout(void)
{
    Program *program = parse_ok(
        "// header comment\n"
        "canvas 10 10 { // trailing\n"
        "}\n"
        "// between\n"
        "circle   c{radius(1);}circle d{}\n");
    if (program == NULL) {
        return;
    }
    CHECK(program->shape_count == 2);
    CHECK(str_is(program->shapes[0].name, "c"));
    CHECK(str_is(program->shapes[1].name, "d"));
    CHECK(program->canvas.loc.line == 2);
    ast_program_destroy(program);
}

/* ---------------------------------------------------------------------- */
/* Invalid programs                                                        */
/* ---------------------------------------------------------------------- */

static void test_errors_program_level(void)
{
    expect_error("", 1, 1, "a 'canvas' declaration", false);
    expect_error("// only a comment\n", 2, 1, "found end of file", false);
    expect_error("rectangle box {}", 1, 1, "found keyword 'rectangle'", false);
    expect_error(CANVAS "canvas 2 2 {}", 2, 1, "Only one canvas", false);
    expect_error(CANVAS "}", 2, 1, "a shape declaration", false);
    expect_error(CANVAS "box {}", 2, 1, "found identifier 'box'", false);
    expect_error("canvas 1 1 {} }", 1, 15, "found '}'", false);
}

static void test_errors_canvas(void)
{
    expect_error("canvas 12.5 100 {}", 1, 8, "a canvas width (an integer)", false);
    expect_error("canvas 12.5 100 {}", 1, 8, "found number '12.5'", false);
    expect_error("canvas 100 {}", 1, 12, "a canvas height", false);
    expect_error("canvas 100 100\nfps 60;", 2, 1, "'{' after the canvas size", false);
    expect_error("canvas 1 1 {\n fps 30;\n fps 60;\n}", 3, 2, "Duplicate 'fps' setting", false);
    expect_error("canvas 1 1 {\n fps 60\n duration: 5s;\n}", 2, 8, "Expected ';' after canvas setting", false);
    expect_error("canvas 1 1 {\n fps \"x\";\n}", 2, 6, "a number after 'fps'", false);
    expect_error("canvas 1 1 {\n duration: 5;\n}", 2, 12, "a time value such as 5s", false);
    expect_error("canvas 1 1 {\n background 12;\n}", 2, 13, "a color string", false);
    expect_error("canvas 1 1 {\n size(1, 2);\n}", 2, 2, "a canvas setting", false);
    expect_error("canvas 1 1 {\n fps 60;\n", 3, 1, "Missing '}' to close the canvas block", false);
    expect_error("canvas 1 1 {\n fps 60;\n", 3, 1, "starts at line 1", false);
}

static void test_errors_shapes_and_properties(void)
{
    expect_error(CANVAS "rectangle {}", 2, 11, "a name for the shape", false);
    expect_error(CANVAS "circle size {}", 2, 8, "found keyword 'size'", false);
    expect_error(CANVAS "circle c", 2, 9, "'{' after the shape name", false);
    expect_error(CANVAS "circle c {\n 42;\n}", 3, 2, "a property name, 'animate' or '}'", false);
    expect_error(CANVAS "circle c {\n fps 60;\n}", 3, 2, "found keyword 'fps'", false);
    expect_error(CANVAS "circle c {\n radius 5;\n}", 3, 9, "'(' after the property name", false);
    expect_error(CANVAS "circle c {\n size(1, 2;\n}", 3, 11, "',' or ')'", false);
    expect_error(CANVAS "circle c {\n size();\n}", 3, 7, "a number or string argument", false);
    expect_error(CANVAS "circle c {\n size(1,);\n}", 3, 9, "a number or string argument", false);
    expect_error(CANVAS "circle c {\n radius(-);\n}", 3, 10, "a number after '-'", false);
    expect_error(CANVAS "circle c {\n radius(5)\n}", 3, 11, "Expected ';' after property declaration", false);
    expect_error(CANVAS "circle c {\n radius(5)\n}", 3, 11, "found '}'", false);
    expect_error(CANVAS "circle c {\n position(1, 2);\n", 4, 1, "Missing '}' to close the shape block", false);
}

static void test_errors_animation(void)
{
    const char *head = CANVAS "rectangle r {\n animate {\n";   /* body starts on line 4 */
    char source[256];

    snprintf(source, sizeof source, "%s x: 1;\n }\n}", head);
    expect_error(source, 4, 6, "'->' after the start value", false);

    snprintf(source, sizeof source, "%s x: 1 -> ;\n }\n}", head);
    expect_error(source, 4, 10, "the end value of the tween", false);

    snprintf(source, sizeof source, "%s x 1 -> 2;\n }\n}", head);
    expect_error(source, 4, 4, "':' after the animated property name", false);

    snprintf(source, sizeof source, "%s ease: fast;\n }\n}", head);
    expect_error(source, 4, 8, "an easing", false);
    expect_error(source, 4, 8, "found identifier 'fast'", false);

    snprintf(source, sizeof source, "%s loop: 1;\n }\n}", head);
    expect_error(source, 4, 8, "'true' or 'false'", false);

    snprintf(source, sizeof source, "%s duration: 5;\n }\n}", head);
    expect_error(source, 4, 12, "a time value such as 3s", false);

    snprintf(source, sizeof source, "%s duration 5s;\n }\n}", head);
    expect_error(source, 4, 11, "':' after 'duration'", false);

    snprintf(source, sizeof source, "%s duration: 1s;\n duration: 2s;\n }\n}", head);
    expect_error(source, 5, 2, "Duplicate 'duration' setting in animate block", false);

    snprintf(source, sizeof source, "%s 42;\n }\n}", head);
    expect_error(source, 4, 2, "an animation setting", false);

    snprintf(source, sizeof source, "%s keyframe {\n }\n }\n}", head);
    expect_error(source, 4, 11, "a time such as 2s after 'keyframe'", false);

    snprintf(source, sizeof source, "%s keyframe 1s {\n x: 5;\n }\n }\n}", head);
    expect_error(source, 5, 2, "a property name or '}'", false);

    snprintf(source, sizeof source, "%s keyframe 1s {\n position(1, 2)\n }\n }\n}", head);
    expect_error(source, 5, 16, "Expected ';' after property declaration", false);

    snprintf(source, sizeof source, "%s keyframe 1s {\n position(1, 2);\n", head);
    expect_error(source, 6, 1, "Missing '}' to close the keyframe block", false);

    snprintf(source, sizeof source, "%s x: 1 -> 2;\n", head);
    expect_error(source, 5, 1, "Missing '}' to close the animate block", false);

    expect_error(CANVAS "rectangle r { animate x: 1 -> 2; }", 2, 23, "'{' after 'animate'", false);
}

static void test_errors_lexical(void)
{
    expect_error("canvas 1 1 {\n fps 6@;\n}", 2, 7, "Unexpected character: '@'", true);
    expect_error("canvas 1 1 {\n background \"#15;\n}", 2, 13, "Unterminated string literal", true);
    expect_error("canvas 1 1 {\n fps 5ms;\n}", 2, 6, "Invalid number suffix", true);
    expect_error("@ canvas 1 1 {}", 1, 1, "Unexpected character", true);
    expect_error(CANVAS "circle c { radius(3.5.2); }", 2, 22, "Unexpected character: '.'", true);
}

/* ---------------------------------------------------------------------- */
/* AST memory handling                                                     */
/* ---------------------------------------------------------------------- */

static void test_ast_growth_and_destroy(void)
{
    /* Add far more elements than the initial capacity so every array grows
     * several times. Run under AddressSanitizer this proves nothing leaks
     * and nothing is freed twice. */
    Program *program = ast_program_create();
    CHECK(program != NULL);
    if (program == NULL) {
        return;
    }

    for (int s = 0; s < 40; s++) {
        Shape *shape = ast_program_add_shape(program);
        CHECK(shape != NULL);
        if (shape == NULL) {
            break;
        }
        for (int p = 0; p < 25; p++) {
            Property *property = ast_shape_add_property(shape);
            CHECK(property != NULL);
            for (int a = 0; a < 9; a++) {
                Value *arg = ast_property_add_arg(property);
                CHECK(arg != NULL);
            }
        }
        Animation *animation = ast_shape_add_animation(shape);
        CHECK(animation != NULL);
        for (int t = 0; t < 12; t++) {
            CHECK(ast_animation_add_tween(animation) != NULL);
        }
        for (int k = 0; k < 12; k++) {
            Keyframe *keyframe = ast_animation_add_keyframe(animation);
            CHECK(keyframe != NULL);
            for (int p = 0; p < 7; p++) {
                Property *property = ast_keyframe_add_property(keyframe);
                CHECK(property != NULL);
                CHECK(ast_property_add_arg(property) != NULL);
            }
        }
    }

    CHECK(program->shape_count == 40);
    CHECK(program->shapes[39].property_count == 25);
    CHECK(program->shapes[39].properties[24].arg_count == 9);
    CHECK(program->shapes[0].animations[0].keyframe_count == 12);

    ast_program_destroy(program);
    ast_program_destroy(NULL);          /* must be harmless */
}

static void test_ast_names(void)
{
    CHECK(strcmp(ast_shape_kind_name(SHAPE_POLYGON), "polygon") == 0);
    CHECK(strcmp(ast_property_kind_name(PROP_STROKE_WIDTH), "strokeWidth") == 0);
    CHECK(strcmp(ast_property_kind_name(PROP_RADIUS_X), "radiusX") == 0);
    CHECK(strcmp(ast_easing_name(EASING_EASE_IN_OUT), "easeInOut") == 0);
}

static void test_ast_print_shape_of_output(void)
{
    Program *program = parse_ok(CANVAS "circle c { radius(5); }");
    if (program == NULL) {
        return;
    }

    FILE *file = tmpfile();
    CHECK(file != NULL);
    if (file != NULL) {
        ast_print(program, file);
        rewind(file);
        char text[512];
        size_t n = fread(text, 1, sizeof text - 1, file);
        text[n] = '\0';
        fclose(file);

        CHECK(strstr(text, "Program\n") == text);
        CHECK(strstr(text, "|-- Canvas 100 x 100  [1:1]\n") != NULL);
        CHECK(strstr(text, "`-- Shape circle 'c'  [2:1]\n") != NULL);
        CHECK(strstr(text, "    `-- Property radius(5)  [2:12]\n") != NULL);
    }
    ast_program_destroy(program);
}

/* ---------------------------------------------------------------------- */

int main(void)
{
    test_example_from_assignment();
    test_canvas_variants();
    test_all_shape_kinds_and_properties();
    test_negative_numbers();
    test_animation_settings();
    test_tween_targets_are_any_property_name();
    test_keyframes();
    test_comments_and_layout();

    test_errors_program_level();
    test_errors_canvas();
    test_errors_shapes_and_properties();
    test_errors_animation();
    test_errors_lexical();

    test_ast_growth_and_destroy();
    test_ast_names();
    test_ast_print_shape_of_output();

    printf("parser_tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
