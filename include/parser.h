/*
 * include/parser.h
 *
 * Recursive-descent parser for MotionC. It reads tokens from the lexer and
 * builds an AST (see ast.h). It does not check meaning (that is semantic
 * analysis) and it does not draw anything.
 *
 * Grammar (informal EBNF; [x] optional, {x} repeated):
 *
 *   program        = canvas { shape } ;
 *   canvas         = "canvas" INTEGER INTEGER "{" { canvas_setting } "}" ;
 *   canvas_setting = "background" [":"] STRING ";"
 *                  | "fps"        [":"] NUMBER ";"
 *                  | "duration"   [":"] TIME   ";" ;
 *   shape          = shape_kind IDENTIFIER "{" { property | animation } "}" ;
 *   shape_kind     = "rectangle" | "circle" | "ellipse" | "line" | "polygon" ;
 *   property       = property_name "(" argument { "," argument } ")" ";" ;
 *   argument       = NUMBER | STRING ;
 *   NUMBER         = [ "-" ] ( INTEGER | FLOAT ) ;
 *   animation      = "animate" "{" { anim_item } "}" ;
 *   anim_item      = "duration" ":" TIME ";"
 *                  | "ease" ":" easing ";"
 *                  | "loop" ":" ( "true" | "false" ) ";"
 *                  | tween
 *                  | keyframe ;
 *   tween          = tween_target ":" NUMBER "->" NUMBER ";" ;
 *   tween_target   = IDENTIFIER | property_name ;
 *   keyframe       = "keyframe" TIME "{" { property } "}" ;
 *
 * The parser stops at the first error.
 */
#ifndef MOTIONC_PARSER_H
#define MOTIONC_PARSER_H

#include <stdbool.h>
#include <stdio.h>

#include "ast.h"

typedef struct {
    bool lexical;          /* true: bad characters; false: bad grammar */
    int  line;
    int  column;
    char message[256];
} ParseError;

/* Parse `source` (NUL-terminated). `filename` is only used in messages.
 *
 * On success: returns a Program; the caller must release it with
 * ast_program_destroy(). The Program points into `source`, so keep `source`
 * alive until the Program is destroyed.
 *
 * On failure: returns NULL and fills in *error. Nothing is leaked. */
Program *parse_program(const char *source, const char *filename, ParseError *error);

/* Print an error in the project's diagnostic format:
 *   file:line:col
 *   Syntax Error: message
 */
void parse_error_print(const ParseError *error, const char *filename, FILE *out);

#endif /* MOTIONC_PARSER_H */
