/*
 * include/semantic.h
 *
 * Semantic analysis for MotionC: checks that a syntactically correct program
 * also MAKES SENSE (valid values, valid property/shape combinations, valid
 * animation times, unique shape names). It works on the AST built by the
 * parser and fills a symbol table. It does not render anything.
 *
 * Syntax errors (parser.h) and semantic errors (this file) are separate:
 * different types, different modules, different message prefixes
 * ("Syntax Error:" vs "Semantic Error:"). The analyzer keeps going after an
 * error and reports every problem it finds, sorted by source position.
 */
#ifndef MOTIONC_SEMANTIC_H
#define MOTIONC_SEMANTIC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#include "ast.h"
#include "symbol_table.h"

/* Limits enforced by the analyzer. */
#define SEMANTIC_MIN_CORNERS          3
#define SEMANTIC_MAX_CORNERS          64
#define SEMANTIC_MAX_FPS              120
#define SEMANTIC_MAX_CANVAS_SIZE      8192   /* pixels per side; 8K video is 7680x4320.
                                              * Also keeps the size safely inside int. */
#define SEMANTIC_MAX_CANVAS_DURATION  3600   /* seconds */

typedef struct {
    SourceLocation loc;
    char           message[256];
} SemanticError;

typedef struct {
    SymbolTable   *symbols;         /* owned; every declared shape          */
    SemanticError *errors;          /* owned array, sorted by line/column   */
    size_t         error_count;
    size_t         error_capacity;
    bool           out_of_memory;   /* analysis was cut short               */
} SemanticResult;

/* Analyse `program`. Always initialises *result (even when errors are found)
 * and returns true only if there were no errors at all.
 *
 * The symbol table points into `program`, so free the result BEFORE the
 * program (and the program before the source text). */
bool semantic_analyze(const Program *program, SemanticResult *result);

/* Free everything the result owns. Safe to call on a result that was
 * initialised by semantic_analyze(). */
void semantic_result_free(SemanticResult *result);

/* Print each error in the project's diagnostic format:
 *   file:line:col
 *   Semantic Error: message
 */
void semantic_errors_print(const SemanticResult *result, const char *filename,
                           FILE *out);

#endif /* MOTIONC_SEMANTIC_H */
