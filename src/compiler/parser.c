/*
 * src/compiler/parser.c
 *
 * Handwritten recursive-descent parser. See include/parser.h for the grammar.
 *
 * Each grammar rule is one C function named parse_<rule>. A function looks at
 * the current token, consumes the tokens that belong to its rule, and returns
 * true on success. On failure it records ONE error message (the first one
 * wins) and returns false; every caller passes that false straight upward.
 */
#include "parser.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "common.h"
#include "lexer.h"

typedef struct {
    Lexer       lexer;
    Token       current;    /* the token we are looking at (not consumed yet) */
    Token       previous;   /* the token consumed last                        */
    bool        had_error;
    ParseError *error;      /* where the first error is stored                */
} Parser;

/* ------------------------------------------------------------------------
 * Error reporting
 * ---------------------------------------------------------------------- */

static void report(Parser *p, bool lexical, int line, int column,
                   const char *format, ...) MOTIONC_PRINTF(5, 6);

static void report(Parser *p, bool lexical, int line, int column,
                   const char *format, ...)
{
    if (p->had_error) {
        return;                       /* keep only the first error */
    }
    p->had_error      = true;
    p->error->lexical = lexical;
    p->error->line    = line;
    p->error->column  = column;

    va_list args;
    va_start(args, format);
    vsnprintf(p->error->message, sizeof p->error->message, format, args);
    va_end(args);
}

/* A short human description of a token, for "but found ..." messages. */
static void describe_token(const Token *token, char *buffer, size_t size)
{
    if (token->type == TOKEN_EOF) {
        snprintf(buffer, size, "end of file");
        return;
    }

    char text[80];
    token_format_lexeme(token, text, sizeof text);

    switch (token->type) {
    case TOKEN_STRING:
        snprintf(buffer, size, "string %s", text);          /* text has quotes */
        break;
    case TOKEN_INTEGER:
    case TOKEN_FLOAT:
        snprintf(buffer, size, "number '%s'", text);
        break;
    case TOKEN_TIME:
        snprintf(buffer, size, "time '%s'", text);
        break;
    case TOKEN_IDENTIFIER:
        snprintf(buffer, size, "identifier '%s'", text);
        break;
    default:
        if (token->type >= TOKEN_KW_CANVAS) {
            snprintf(buffer, size, "keyword '%s'", text);
        } else {
            snprintf(buffer, size, "'%s'", text);
        }
        break;
    }
}

/* The lexer found bad text. Report that, not a confusing grammar error. */
static void report_lexical(Parser *p)
{
    char text[80];
    token_format_lexeme(&p->current, text, sizeof text);
    report(p, true, p->current.line, p->current.column, "%s: '%s'",
           p->current.error, text);
}

/* "Expected <what>, but found <current token>." at the current token. */
static void error_expected(Parser *p, const char *what)
{
    if (p->current.type == TOKEN_ERROR) {
        report_lexical(p);
        return;
    }
    char found[128];
    describe_token(&p->current, found, sizeof found);

    /* A misspelled keyword is lexed as an identifier: suggest the keyword. */
    const char *hint = NULL;
    if (p->current.type == TOKEN_IDENTIFIER) {
        hint = lexer_closest_keyword(p->current.lexeme, p->current.length);
    }
    if (hint != NULL) {
        report(p, false, p->current.line, p->current.column,
               "Expected %s, but found %s. Did you mean '%s'?", what, found, hint);
    } else {
        report(p, false, p->current.line, p->current.column,
               "Expected %s, but found %s.", what, found);
    }
}

/* Number of columns a token occupies on its line. */
static int token_columns(const Token *token)
{
    int columns = 0;
    for (size_t i = 0; i < token->length; i++) {
        if (((unsigned char)token->lexeme[i] & 0xC0) != 0x80) {
            columns++;                /* count characters, not UTF-8 bytes */
        }
    }
    if (token->type == TOKEN_STRING) {
        columns += 2;                 /* the lexeme leaves out the quotes */
    }
    return columns;
}

/* A missing ';' is reported just AFTER the previous token, where the
 * programmer forgot it, not at the start of the next line. */
static bool expect_semicolon(Parser *p, const char *context);

static bool error_unclosed(Parser *p, const char *block, SourceLocation open)
{
    report(p, false, p->current.line, p->current.column,
           "Missing '}' to close the %s block that starts at line %d "
           "(reached end of file).", block, open.line);
    return false;
}

static bool out_of_memory(Parser *p)
{
    report(p, false, p->current.line, p->current.column, "Out of memory.");
    return false;
}

/* ------------------------------------------------------------------------
 * Token helpers
 * ---------------------------------------------------------------------- */

static void advance(Parser *p)
{
    p->previous = p->current;
    p->current  = lexer_next_token(&p->lexer);
}

static bool check(const Parser *p, TokenType type)
{
    return p->current.type == type;
}

/* Consume the current token if it has the given type. */
static bool match(Parser *p, TokenType type)
{
    if (!check(p, type)) {
        return false;
    }
    advance(p);
    return true;
}

static bool expect(Parser *p, TokenType type, const char *what)
{
    if (check(p, type)) {
        advance(p);
        return true;
    }
    error_expected(p, what);
    return false;
}

static SourceLocation here(const Parser *p)
{
    SourceLocation loc = {p->current.line, p->current.column};
    return loc;
}

static bool expect_semicolon(Parser *p, const char *context)
{
    if (check(p, TOKEN_SEMICOLON)) {
        advance(p);
        return true;
    }
    if (p->current.type == TOKEN_ERROR) {
        report_lexical(p);
        return false;
    }
    char found[128];
    describe_token(&p->current, found, sizeof found);
    report(p, false, p->previous.line,
           p->previous.column + token_columns(&p->previous),
           "Expected ';' after %s, but found %s.", context, found);
    return false;
}

/* ------------------------------------------------------------------------
 * Values
 * ---------------------------------------------------------------------- */

/* Number with an optional leading minus: 15, 3.5, -15 */
static bool parse_number(Parser *p, Value *out, const char *what)
{
    SourceLocation start    = here(p);
    bool           negative = false;

    if (match(p, TOKEN_MINUS)) {
        negative = true;
    }
    if (!check(p, TOKEN_INTEGER) && !check(p, TOKEN_FLOAT)) {
        error_expected(p, negative ? "a number after '-'" : what);
        return false;
    }

    out->kind       = VALUE_NUMBER;
    out->loc        = start;
    out->number     = negative ? -p->current.number : p->current.number;
    out->is_integer = check(p, TOKEN_INTEGER);
    advance(p);
    return true;
}

/* A plain integer such as the canvas width (no sign, no decimals). */
static bool parse_integer(Parser *p, Value *out, const char *what)
{
    if (!check(p, TOKEN_INTEGER)) {
        error_expected(p, what);
        return false;
    }
    out->kind       = VALUE_NUMBER;
    out->loc        = here(p);
    out->number     = p->current.number;
    out->is_integer = true;
    advance(p);
    return true;
}

static bool parse_string(Parser *p, Value *out, const char *what)
{
    if (!check(p, TOKEN_STRING)) {
        error_expected(p, what);
        return false;
    }
    out->kind          = VALUE_STRING;
    out->loc           = here(p);
    out->string.start  = p->current.lexeme;
    out->string.length = p->current.length;
    advance(p);
    return true;
}

static bool parse_time(Parser *p, Value *out, const char *what)
{
    if (!check(p, TOKEN_TIME)) {
        error_expected(p, what);
        return false;
    }
    out->kind   = VALUE_TIME;
    out->loc    = here(p);
    out->number = p->current.number;
    advance(p);
    return true;
}

/* A property argument is a number or a string. */
static bool parse_argument(Parser *p, Value *out)
{
    if (check(p, TOKEN_STRING)) {
        return parse_string(p, out, "a string");
    }
    return parse_number(p, out, "a number or string argument");
}

/* ------------------------------------------------------------------------
 * Token -> node kind
 * ---------------------------------------------------------------------- */

static bool shape_kind_from_token(TokenType type, ShapeKind *kind)
{
    switch (type) {
    case TOKEN_KW_RECTANGLE: *kind = SHAPE_RECTANGLE; return true;
    case TOKEN_KW_CIRCLE:    *kind = SHAPE_CIRCLE;    return true;
    case TOKEN_KW_ELLIPSE:   *kind = SHAPE_ELLIPSE;   return true;
    case TOKEN_KW_LINE:      *kind = SHAPE_LINE;      return true;
    case TOKEN_KW_POLYGON:   *kind = SHAPE_POLYGON;   return true;
    default:                 return false;
    }
}

static bool property_kind_from_token(TokenType type, PropertyKind *kind)
{
    switch (type) {
    case TOKEN_KW_POSITION:     *kind = PROP_POSITION;     return true;
    case TOKEN_KW_SIZE:         *kind = PROP_SIZE;         return true;
    case TOKEN_KW_RADIUS:       *kind = PROP_RADIUS;       return true;
    case TOKEN_KW_RADIUS_X:     *kind = PROP_RADIUS_X;     return true;
    case TOKEN_KW_RADIUS_Y:     *kind = PROP_RADIUS_Y;     return true;
    case TOKEN_KW_CORNERS:      *kind = PROP_CORNERS;      return true;
    case TOKEN_KW_START:        *kind = PROP_START;        return true;
    case TOKEN_KW_END:          *kind = PROP_END;          return true;
    case TOKEN_KW_FILL:         *kind = PROP_FILL;         return true;
    case TOKEN_KW_STROKE:       *kind = PROP_STROKE;       return true;
    case TOKEN_KW_STROKE_WIDTH: *kind = PROP_STROKE_WIDTH; return true;
    case TOKEN_KW_ROTATE:       *kind = PROP_ROTATE;       return true;
    case TOKEN_KW_SCALE:        *kind = PROP_SCALE;        return true;
    case TOKEN_KW_OPACITY:      *kind = PROP_OPACITY;      return true;
    default:                    return false;
    }
}

/* ------------------------------------------------------------------------
 * Grammar rules
 * ---------------------------------------------------------------------- */

/* property = property_name "(" argument { "," argument } ")" ";"
 * Shared by shape bodies and keyframe bodies. The caller has already
 * checked that the current token is a property name. */
static bool parse_property(Parser *p, Property *property, PropertyKind kind)
{
    property->kind = kind;
    property->loc  = here(p);
    advance(p);                                   /* the property name */

    if (!expect(p, TOKEN_LPAREN, "'(' after the property name")) {
        return false;
    }

    for (;;) {
        Value *arg = ast_property_add_arg(property);
        if (arg == NULL) {
            return out_of_memory(p);
        }
        if (!parse_argument(p, arg)) {
            return false;
        }
        if (!match(p, TOKEN_COMMA)) {
            break;
        }
    }

    if (!expect(p, TOKEN_RPAREN, "',' or ')' after the property argument")) {
        return false;
    }
    return expect_semicolon(p, "property declaration");
}

/* tween = tween_target ":" NUMBER "->" NUMBER ";" */
static bool parse_tween(Parser *p, Tween *tween)
{
    tween->loc             = here(p);
    tween->property.start  = p->current.lexeme;
    tween->property.length = p->current.length;
    advance(p);                                   /* the property name */

    if (!expect(p, TOKEN_COLON, "':' after the animated property name")) {
        return false;
    }
    if (!parse_number(p, &tween->from, "a number (the start value of the tween)")) {
        return false;
    }
    if (!expect(p, TOKEN_ARROW, "'->' after the start value of the tween")) {
        return false;
    }
    if (!parse_number(p, &tween->to, "a number (the end value of the tween)")) {
        return false;
    }
    return expect_semicolon(p, "tween");
}

/* keyframe = "keyframe" TIME "{" { property } "}" */
static bool parse_keyframe(Parser *p, Keyframe *keyframe)
{
    keyframe->loc = here(p);
    advance(p);                                   /* 'keyframe' */

    if (!parse_time(p, &keyframe->time, "a time such as 2s after 'keyframe'")) {
        return false;
    }
    if (!expect(p, TOKEN_LBRACE, "'{' after the keyframe time")) {
        return false;
    }

    while (!check(p, TOKEN_RBRACE)) {
        if (check(p, TOKEN_EOF)) {
            return error_unclosed(p, "keyframe", keyframe->loc);
        }
        PropertyKind kind;
        if (!property_kind_from_token(p->current.type, &kind)) {
            error_expected(p, "a property name or '}'");
            return false;
        }
        Property *property = ast_keyframe_add_property(keyframe);
        if (property == NULL) {
            return out_of_memory(p);
        }
        if (!parse_property(p, property, kind)) {
            return false;
        }
    }
    advance(p);                                   /* '}' */
    return true;
}

/* "duration" ":" TIME ";" | "ease" ":" easing ";" | "loop" ":" bool ";" */
static bool parse_animation_setting(Parser *p, Animation *animation)
{
    TokenType      kind = p->current.type;
    SourceLocation loc  = here(p);
    Setting       *setting;
    const char    *name;

    switch (kind) {
    case TOKEN_KW_DURATION: setting = &animation->duration; name = "duration"; break;
    case TOKEN_KW_EASE:     setting = &animation->ease;     name = "ease";     break;
    default:                setting = &animation->loop;     name = "loop";     break;
    }

    if (setting->present) {
        report(p, false, loc.line, loc.column,
               "Duplicate '%s' setting in animate block.", name);
        return false;
    }
    setting->present  = true;
    setting->name_loc = loc;
    advance(p);                                   /* the setting name */

    char what[64];
    snprintf(what, sizeof what, "':' after '%s'", name);
    if (!expect(p, TOKEN_COLON, what)) {
        return false;
    }

    switch (kind) {
    case TOKEN_KW_DURATION:
        if (!parse_time(p, &setting->value, "a time value such as 3s after 'duration'")) {
            return false;
        }
        break;

    case TOKEN_KW_EASE:
        switch (p->current.type) {
        case TOKEN_KW_LINEAR:      setting->value.easing = EASING_LINEAR;      break;
        case TOKEN_KW_EASE_IN:     setting->value.easing = EASING_EASE_IN;     break;
        case TOKEN_KW_EASE_OUT:    setting->value.easing = EASING_EASE_OUT;    break;
        case TOKEN_KW_EASE_IN_OUT: setting->value.easing = EASING_EASE_IN_OUT; break;
        default:
            error_expected(p, "an easing (linear, easeIn, easeOut or easeInOut)");
            return false;
        }
        setting->value.kind = VALUE_EASING;
        setting->value.loc  = here(p);
        advance(p);
        break;

    default: /* loop */
        if (!check(p, TOKEN_KW_TRUE) && !check(p, TOKEN_KW_FALSE)) {
            error_expected(p, "'true' or 'false'");
            return false;
        }
        setting->value.kind    = VALUE_BOOL;
        setting->value.loc     = here(p);
        setting->value.boolean = check(p, TOKEN_KW_TRUE);
        advance(p);
        break;
    }

    return expect_semicolon(p, "animation setting");
}

/* animation = "animate" "{" { setting | tween | keyframe } "}" */
static bool parse_animation(Parser *p, Animation *animation)
{
    animation->loc = here(p);
    advance(p);                                   /* 'animate' */

    if (!expect(p, TOKEN_LBRACE, "'{' after 'animate'")) {
        return false;
    }

    while (!check(p, TOKEN_RBRACE)) {
        switch (p->current.type) {
        case TOKEN_EOF:
            return error_unclosed(p, "animate", animation->loc);

        case TOKEN_KW_DURATION:
        case TOKEN_KW_EASE:
        case TOKEN_KW_LOOP:
            if (!parse_animation_setting(p, animation)) {
                return false;
            }
            break;

        case TOKEN_KW_KEYFRAME: {
            Keyframe *keyframe = ast_animation_add_keyframe(animation);
            if (keyframe == NULL) {
                return out_of_memory(p);
            }
            if (!parse_keyframe(p, keyframe)) {
                return false;
            }
            break;
        }

        default: {
            /* A tween starts with a property name: an identifier such as
             * x, or any property keyword. Whether that property can really
             * be animated is decided later, by semantic analysis. */
            PropertyKind ignored;
            if (p->current.type == TOKEN_IDENTIFIER ||
                property_kind_from_token(p->current.type, &ignored)) {
                Tween *tween = ast_animation_add_tween(animation);
                if (tween == NULL) {
                    return out_of_memory(p);
                }
                if (!parse_tween(p, tween)) {
                    return false;
                }
                break;
            }
            error_expected(p, "an animation setting (duration, ease or loop), "
                              "a tween such as 'x: 0 -> 100;', a keyframe, or '}'");
            return false;
        }
        }
    }
    advance(p);                                   /* '}' */
    return true;
}

/* shape = shape_kind IDENTIFIER "{" { property | animation } "}" */
static bool parse_shape(Parser *p, Shape *shape, ShapeKind kind)
{
    shape->kind = kind;
    shape->loc  = here(p);
    advance(p);                                   /* the shape keyword */

    shape->name_loc = here(p);
    if (!check(p, TOKEN_IDENTIFIER)) {
        error_expected(p, "a name for the shape");
        return false;
    }
    shape->name.start  = p->current.lexeme;
    shape->name.length = p->current.length;
    advance(p);

    if (!expect(p, TOKEN_LBRACE, "'{' after the shape name")) {
        return false;
    }

    while (!check(p, TOKEN_RBRACE)) {
        PropertyKind property_kind;

        if (check(p, TOKEN_EOF)) {
            return error_unclosed(p, "shape", shape->loc);
        } else if (check(p, TOKEN_KW_ANIMATE)) {
            Animation *animation = ast_shape_add_animation(shape);
            if (animation == NULL) {
                return out_of_memory(p);
            }
            if (!parse_animation(p, animation)) {
                return false;
            }
        } else if (property_kind_from_token(p->current.type, &property_kind)) {
            Property *property = ast_shape_add_property(shape);
            if (property == NULL) {
                return out_of_memory(p);
            }
            if (!parse_property(p, property, property_kind)) {
                return false;
            }
        } else {
            error_expected(p, "a property name, 'animate' or '}'");
            return false;
        }
    }
    advance(p);                                   /* '}' */
    return true;
}

/* canvas_setting = ("background" | "fps" | "duration") [":"] value ";"
 * The colon is optional so both styles in the project brief are accepted. */
static bool parse_canvas_setting(Parser *p, Canvas *canvas)
{
    TokenType      kind = p->current.type;
    SourceLocation loc  = here(p);
    Setting       *setting;
    const char    *name;

    switch (kind) {
    case TOKEN_KW_BACKGROUND: setting = &canvas->background; name = "background"; break;
    case TOKEN_KW_FPS:        setting = &canvas->fps;        name = "fps";        break;
    default:                  setting = &canvas->duration;   name = "duration";   break;
    }

    if (setting->present) {
        report(p, false, loc.line, loc.column,
               "Duplicate '%s' setting in canvas block.", name);
        return false;
    }
    setting->present  = true;
    setting->name_loc = loc;
    advance(p);                                   /* the setting name */

    match(p, TOKEN_COLON);                        /* optional ':' */

    bool ok;
    switch (kind) {
    case TOKEN_KW_BACKGROUND:
        ok = parse_string(p, &setting->value,
                          "a color string such as \"#151515\" after 'background'");
        break;
    case TOKEN_KW_FPS:
        ok = parse_number(p, &setting->value, "a number after 'fps'");
        break;
    default:
        ok = parse_time(p, &setting->value,
                        "a time value such as 5s after 'duration'");
        break;
    }
    if (!ok) {
        return false;
    }
    return expect_semicolon(p, "canvas setting");
}

/* canvas = "canvas" INTEGER INTEGER "{" { canvas_setting } "}" */
static bool parse_canvas(Parser *p, Canvas *canvas)
{
    canvas->loc = here(p);
    advance(p);                                   /* 'canvas' */

    if (!parse_integer(p, &canvas->width, "a canvas width (an integer)")) {
        return false;
    }
    if (!parse_integer(p, &canvas->height, "a canvas height (an integer)")) {
        return false;
    }
    if (!expect(p, TOKEN_LBRACE, "'{' after the canvas size")) {
        return false;
    }

    while (!check(p, TOKEN_RBRACE)) {
        if (check(p, TOKEN_EOF)) {
            return error_unclosed(p, "canvas", canvas->loc);
        }
        if (check(p, TOKEN_KW_BACKGROUND) || check(p, TOKEN_KW_FPS) ||
            check(p, TOKEN_KW_DURATION)) {
            if (!parse_canvas_setting(p, canvas)) {
                return false;
            }
        } else {
            error_expected(p, "a canvas setting (background, fps or duration) or '}'");
            return false;
        }
    }
    advance(p);                                   /* '}' */
    return true;
}

/* program = canvas { shape } EOF */
static bool parse_program_rule(Parser *p, Program *program)
{
    if (!check(p, TOKEN_KW_CANVAS)) {
        error_expected(p, "a 'canvas' declaration at the start of the program");
        return false;
    }
    if (!parse_canvas(p, &program->canvas)) {
        return false;
    }

    while (!check(p, TOKEN_EOF)) {
        ShapeKind kind;

        if (check(p, TOKEN_KW_CANVAS)) {
            report(p, false, p->current.line, p->current.column,
                   "Only one canvas declaration is allowed per program.");
            return false;
        }
        if (!shape_kind_from_token(p->current.type, &kind)) {
            error_expected(p, "a shape declaration "
                              "(rectangle, circle, ellipse, line or polygon)");
            return false;
        }

        Shape *shape = ast_program_add_shape(program);
        if (shape == NULL) {
            return out_of_memory(p);
        }
        if (!parse_shape(p, shape, kind)) {
            return false;
        }
    }
    return true;
}

/* ------------------------------------------------------------------------
 * Public functions
 * ---------------------------------------------------------------------- */

Program *parse_program(const char *source, const char *filename, ParseError *error)
{
    memset(error, 0, sizeof *error);

    Program *program = ast_program_create();
    if (program == NULL) {
        error->line   = 1;
        error->column = 1;
        snprintf(error->message, sizeof error->message, "Out of memory.");
        return NULL;
    }

    Parser parser;
    memset(&parser, 0, sizeof parser);
    parser.error = error;
    lexer_init(&parser.lexer, source, filename);
    parser.current  = lexer_next_token(&parser.lexer);   /* prime the parser */
    parser.previous = parser.current;

    if (!parse_program_rule(&parser, program)) {
        if (!parser.had_error) {                          /* should not happen */
            report(&parser, false, 1, 1, "Unknown parse error.");
        }
        ast_program_destroy(program);                     /* frees partial tree */
        return NULL;
    }
    return program;
}

void parse_error_print(const ParseError *error, const char *filename, FILE *out)
{
    fprintf(out, "%s:%d:%d\n%s: %s\n", filename, error->line, error->column,
            error->lexical ? "Lexical Error" : "Syntax Error", error->message);
}
