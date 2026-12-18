/*
 * src/compiler/lexer.c
 *
 * Hand-written lexer for MotionC. See include/lexer.h for the interface.
 */
#include "lexer.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <string.h>

/* ------------------------------------------------------------------------
 * Token type names
 * ---------------------------------------------------------------------- */

static const char *const TOKEN_NAMES[TOKEN_COUNT] = {
    [TOKEN_EOF]           = "EOF",
    [TOKEN_ERROR]         = "ERROR",
    [TOKEN_IDENTIFIER]    = "IDENTIFIER",
    [TOKEN_INTEGER]       = "INTEGER",
    [TOKEN_FLOAT]         = "FLOAT",
    [TOKEN_STRING]        = "STRING",
    [TOKEN_TIME]          = "TIME",
    [TOKEN_ARROW]         = "ARROW",
    [TOKEN_MINUS]         = "MINUS",
    [TOKEN_LBRACE]        = "LBRACE",
    [TOKEN_RBRACE]        = "RBRACE",
    [TOKEN_LPAREN]        = "LPAREN",
    [TOKEN_RPAREN]        = "RPAREN",
    [TOKEN_COMMA]         = "COMMA",
    [TOKEN_COLON]         = "COLON",
    [TOKEN_SEMICOLON]     = "SEMICOLON",
    [TOKEN_KW_CANVAS]     = "KW_CANVAS",
    [TOKEN_KW_BACKGROUND] = "KW_BACKGROUND",
    [TOKEN_KW_FPS]        = "KW_FPS",
    [TOKEN_KW_DURATION]   = "KW_DURATION",
    [TOKEN_KW_RECTANGLE]  = "KW_RECTANGLE",
    [TOKEN_KW_CIRCLE]     = "KW_CIRCLE",
    [TOKEN_KW_ELLIPSE]    = "KW_ELLIPSE",
    [TOKEN_KW_LINE]       = "KW_LINE",
    [TOKEN_KW_POLYGON]    = "KW_POLYGON",
    [TOKEN_KW_POSITION]   = "KW_POSITION",
    [TOKEN_KW_SIZE]       = "KW_SIZE",
    [TOKEN_KW_RADIUS]     = "KW_RADIUS",
    [TOKEN_KW_RADIUS_X]   = "KW_RADIUS_X",
    [TOKEN_KW_RADIUS_Y]   = "KW_RADIUS_Y",
    [TOKEN_KW_CORNERS]    = "KW_CORNERS",
    [TOKEN_KW_START]      = "KW_START",
    [TOKEN_KW_END]        = "KW_END",
    [TOKEN_KW_FILL]       = "KW_FILL",
    [TOKEN_KW_STROKE]     = "KW_STROKE",
    [TOKEN_KW_STROKE_WIDTH] = "KW_STROKE_WIDTH",
    [TOKEN_KW_ROTATE]     = "KW_ROTATE",
    [TOKEN_KW_SCALE]      = "KW_SCALE",
    [TOKEN_KW_OPACITY]    = "KW_OPACITY",
    [TOKEN_KW_ANIMATE]    = "KW_ANIMATE",
    [TOKEN_KW_KEYFRAME]   = "KW_KEYFRAME",
    [TOKEN_KW_LOOP]       = "KW_LOOP",
    [TOKEN_KW_EASE]       = "KW_EASE",
    [TOKEN_KW_LINEAR]     = "KW_LINEAR",
    [TOKEN_KW_EASE_IN]    = "KW_EASE_IN",
    [TOKEN_KW_EASE_OUT]   = "KW_EASE_OUT",
    [TOKEN_KW_EASE_IN_OUT] = "KW_EASE_IN_OUT",
    [TOKEN_KW_TRUE]       = "KW_TRUE",
    [TOKEN_KW_FALSE]      = "KW_FALSE",
};

const char *token_type_name(TokenType type)
{
    if ((int)type < 0 || (int)type >= TOKEN_COUNT || TOKEN_NAMES[type] == NULL) {
        return "UNKNOWN";
    }
    return TOKEN_NAMES[type];
}

void token_format_lexeme(const Token *token, char *buffer, size_t size)
{
    int           length = token->length > 60 ? 60 : (int)token->length;
    const char   *dots   = token->length > 60 ? "..." : "";
    unsigned char first  = (unsigned char)token->lexeme[0];

    if (token->type == TOKEN_STRING) {
        snprintf(buffer, size, "\"%.*s\"%s", length, token->lexeme, dots);
    } else if (token->type == TOKEN_ERROR && token->length == 1 &&
               (first < 0x20 || first == 0x7F)) {
        snprintf(buffer, size, "0x%02X", (unsigned)first);
    } else {
        snprintf(buffer, size, "%.*s%s", length, token->lexeme, dots);
    }
}

/* ------------------------------------------------------------------------
 * Keyword table
 * ---------------------------------------------------------------------- */

typedef struct {
    const char *text;
    TokenType   type;
} KeywordEntry;

static const KeywordEntry KEYWORDS[] = {
    {"canvas",      TOKEN_KW_CANVAS},
    {"background",  TOKEN_KW_BACKGROUND},
    {"fps",         TOKEN_KW_FPS},
    {"duration",    TOKEN_KW_DURATION},
    {"rectangle",   TOKEN_KW_RECTANGLE},
    {"circle",      TOKEN_KW_CIRCLE},
    {"ellipse",     TOKEN_KW_ELLIPSE},
    {"line",        TOKEN_KW_LINE},
    {"polygon",     TOKEN_KW_POLYGON},
    {"position",    TOKEN_KW_POSITION},
    {"size",        TOKEN_KW_SIZE},
    {"radius",      TOKEN_KW_RADIUS},
    {"radiusX",     TOKEN_KW_RADIUS_X},
    {"radiusY",     TOKEN_KW_RADIUS_Y},
    {"corners",     TOKEN_KW_CORNERS},
    {"start",       TOKEN_KW_START},
    {"end",         TOKEN_KW_END},
    {"fill",        TOKEN_KW_FILL},
    {"stroke",      TOKEN_KW_STROKE},
    {"strokeWidth", TOKEN_KW_STROKE_WIDTH},
    {"rotate",      TOKEN_KW_ROTATE},
    {"scale",       TOKEN_KW_SCALE},
    {"opacity",     TOKEN_KW_OPACITY},
    {"animate",     TOKEN_KW_ANIMATE},
    {"keyframe",    TOKEN_KW_KEYFRAME},
    {"loop",        TOKEN_KW_LOOP},
    {"ease",        TOKEN_KW_EASE},
    {"linear",      TOKEN_KW_LINEAR},
    {"easeIn",      TOKEN_KW_EASE_IN},
    {"easeOut",     TOKEN_KW_EASE_OUT},
    {"easeInOut",   TOKEN_KW_EASE_IN_OUT},
    {"true",        TOKEN_KW_TRUE},
    {"false",       TOKEN_KW_FALSE},
};

#define KEYWORD_COUNT (sizeof KEYWORDS / sizeof KEYWORDS[0])

/* The identifier text is not NUL-terminated, so compare length + bytes. */
static TokenType lookup_keyword(const char *text, size_t length)
{
    for (size_t i = 0; i < KEYWORD_COUNT; i++) {
        if (strlen(KEYWORDS[i].text) == length &&
            memcmp(KEYWORDS[i].text, text, length) == 0) {
            return KEYWORDS[i].type;
        }
    }
    return TOKEN_IDENTIFIER;
}

/* Spelling suggestions for error messages ("did you mean 'fill'?").
 *
 * Edit distance (Levenshtein): the smallest number of single-letter
 * insertions, deletions or replacements that turn one word into the other.
 * "fil" -> "fill" is 1, "rectngle" -> "rectangle" is 1. Letter case is
 * ignored, so "Circle" -> "circle" counts as 0. Computed with one row of the
 * classic dynamic-programming table, so it needs no allocation. */
#define SUGGEST_MAX_LENGTH 32

static size_t edit_distance(const char *a, size_t a_len, const char *b)
{
    size_t b_len = strlen(b);
    size_t row[SUGGEST_MAX_LENGTH + 1];
    for (size_t j = 0; j <= b_len; j++) {
        row[j] = j;
    }
    for (size_t i = 1; i <= a_len; i++) {
        size_t diagonal = row[0];
        row[0] = i;
        for (size_t j = 1; j <= b_len; j++) {
            size_t above = row[j];
            int    same  = tolower((unsigned char)a[i - 1]) == tolower((unsigned char)b[j - 1]);
            size_t best  = diagonal + (same ? 0 : 1);          /* replace (or keep)  */
            if (row[j - 1] + 1 < best) best = row[j - 1] + 1;  /* insert             */
            if (above + 1 < best)      best = above + 1;       /* delete             */
            row[j]   = best;
            diagonal = above;
        }
    }
    return row[b_len];
}

const char *lexer_closest_keyword(const char *text, size_t length)
{
    if (length == 0 || length > SUGGEST_MAX_LENGTH) {
        return NULL;
    }
    /* Short words may differ by 1 letter, longer ones by 2; otherwise almost
     * any word would "match" something. */
    size_t      allowed = length <= 4 ? 1 : 2;
    const char *best    = NULL;
    size_t      best_d  = allowed + 1;
    for (size_t i = 0; i < KEYWORD_COUNT; i++) {
        size_t d = edit_distance(text, length, KEYWORDS[i].text);
        if (d < best_d) {
            best_d = d;
            best   = KEYWORDS[i].text;
        }
    }
    return best;
}


/* ------------------------------------------------------------------------
 * Character classes
 *
 * We write these ourselves instead of using <ctype.h> so the result never
 * depends on the locale and we avoid the "negative char" pitfall.
 * ---------------------------------------------------------------------- */

static bool is_digit(char c) { return c >= '0' && c <= '9'; }

static bool is_alpha(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static bool is_alnum(char c) { return is_alpha(c) || is_digit(c); }

/* ------------------------------------------------------------------------
 * Low-level cursor helpers
 * ---------------------------------------------------------------------- */

/* Where a token started. Saved before scanning, used when building it. */
typedef struct {
    const char *start;
    int         line;
    int         column;
} Mark;

static char peek(const Lexer *lexer) { return *lexer->current; }

static char peek_next(const Lexer *lexer)
{
    if (lexer->current[0] == '\0') {
        return '\0';   /* never read past the terminating NUL */
    }
    return lexer->current[1];
}

/* Consume one byte and keep line/column up to date.
 * Columns count characters, not bytes: UTF-8 continuation bytes
 * (10xxxxxx) do not advance the column. A tab counts as one column. */
static char advance(Lexer *lexer)
{
    char c = *lexer->current++;
    if (c == '\n') {
        lexer->line++;
        lexer->column = 1;
    } else if (((unsigned char)c & 0xC0) != 0x80) {
        lexer->column++;
    }
    return c;
}

static void skip_whitespace_and_comments(Lexer *lexer)
{
    for (;;) {
        char c = peek(lexer);
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            advance(lexer);
        } else if (c == '/' && peek_next(lexer) == '/') {
            /* A comment runs to the end of the line (the newline itself is
             * consumed by the whitespace branch on the next loop turn). */
            while (peek(lexer) != '\n' && peek(lexer) != '\0') {
                advance(lexer);
            }
        } else {
            return;
        }
    }
}

/* ------------------------------------------------------------------------
 * Token construction
 * ---------------------------------------------------------------------- */

static Token make_token(const Lexer *lexer, TokenType type, Mark mark)
{
    Token token;
    token.type   = type;
    token.lexeme = mark.start;
    token.length = (size_t)(lexer->current - mark.start);
    token.line   = mark.line;
    token.column = mark.column;
    token.number = 0.0;
    token.error  = NULL;
    return token;
}

/* `message` must be a string literal (it is stored, not copied). */
static Token error_token(const Lexer *lexer, Mark mark, const char *message)
{
    Token token = make_token(lexer, TOKEN_ERROR, mark);
    token.error = message;
    return token;
}

/* ------------------------------------------------------------------------
 * Scanners for the multi-character tokens
 * ---------------------------------------------------------------------- */

static Token scan_identifier(Lexer *lexer, Mark mark)
{
    while (is_alnum(peek(lexer))) {
        advance(lexer);
    }
    size_t length = (size_t)(lexer->current - mark.start);
    return make_token(lexer, lookup_keyword(mark.start, length), mark);
}

/* Handles INTEGER, FLOAT and TIME. The first digit is already consumed. */
static Token scan_number(Lexer *lexer, Mark mark)
{
    while (is_digit(peek(lexer))) {
        advance(lexer);
    }

    TokenType type = TOKEN_INTEGER;
    if (peek(lexer) == '.' && is_digit(peek_next(lexer))) {
        type = TOKEN_FLOAT;
        advance(lexer);                       /* the '.' */
        while (is_digit(peek(lexer))) {
            advance(lexer);
        }
    }

    size_t number_length = (size_t)(lexer->current - mark.start);

    /* A letter right after the digits is a suffix. Only a lone 's'
     * (seconds) is valid, and it must not be the start of a longer word. */
    if (is_alpha(peek(lexer))) {
        if (peek(lexer) == 's' && !is_alnum(peek_next(lexer))) {
            advance(lexer);
            type = TOKEN_TIME;
        } else {
            while (is_alnum(peek(lexer))) {
                advance(lexer);
            }
            return error_token(lexer, mark,
                               "Invalid number suffix (only 's' for seconds is supported)");
        }
    }

    /* Convert the digits to a double. strtod needs a NUL-terminated string,
     * so copy the digits into a small buffer first. 63 digits can never
     * overflow a double, so no range check is needed. */
    char buffer[64];
    if (number_length >= sizeof buffer) {
        return error_token(lexer, mark, "Number literal is too long");
    }
    memcpy(buffer, mark.start, number_length);
    buffer[number_length] = '\0';

    Token token = make_token(lexer, type, mark);
    token.number = strtod(buffer, NULL);
    return token;
}

/* The opening quote is already consumed. There are no escape sequences:
 * a string simply ends at the next '"'. It may not contain a line break. */
static Token scan_string(Lexer *lexer, Mark mark)
{
    const char *content = lexer->current;

    while (peek(lexer) != '"' && peek(lexer) != '\n' &&
           peek(lexer) != '\r' && peek(lexer) != '\0') {
        advance(lexer);
    }

    if (peek(lexer) != '"') {
        return error_token(lexer, mark, "Unterminated string literal");
    }

    size_t content_length = (size_t)(lexer->current - content);
    advance(lexer);                           /* the closing quote */

    Token token  = make_token(lexer, TOKEN_STRING, mark);
    token.lexeme = content;                   /* text without the quotes */
    token.length = content_length;
    return token;
}

/* ------------------------------------------------------------------------
 * Public functions
 * ---------------------------------------------------------------------- */

void lexer_init(Lexer *lexer, const char *source, const char *filename)
{
    lexer->source   = source;
    lexer->filename = filename;
    lexer->current  = source;
    lexer->line     = 1;
    lexer->column   = 1;

    /* Skip a UTF-8 byte-order mark (Windows Notepad adds one). The `&&`
     * chain stops at the first mismatch, so we never read past the NUL. */
    if ((unsigned char)source[0] == 0xEF &&
        (unsigned char)source[1] == 0xBB &&
        (unsigned char)source[2] == 0xBF) {
        lexer->current += 3;
    }
}

Token lexer_next_token(Lexer *lexer)
{
    skip_whitespace_and_comments(lexer);

    Mark mark;
    mark.start  = lexer->current;
    mark.line   = lexer->line;
    mark.column = lexer->column;

    if (peek(lexer) == '\0') {
        return make_token(lexer, TOKEN_EOF, mark);
    }

    char c = advance(lexer);

    if (is_alpha(c)) {
        return scan_identifier(lexer, mark);
    }
    if (is_digit(c)) {
        return scan_number(lexer, mark);
    }

    switch (c) {
    case '{': return make_token(lexer, TOKEN_LBRACE, mark);
    case '}': return make_token(lexer, TOKEN_RBRACE, mark);
    case '(': return make_token(lexer, TOKEN_LPAREN, mark);
    case ')': return make_token(lexer, TOKEN_RPAREN, mark);
    case ',': return make_token(lexer, TOKEN_COMMA, mark);
    case ':': return make_token(lexer, TOKEN_COLON, mark);
    case ';': return make_token(lexer, TOKEN_SEMICOLON, mark);
    case '"': return scan_string(lexer, mark);
    case '-':
        if (peek(lexer) == '>') {
            advance(lexer);
            return make_token(lexer, TOKEN_ARROW, mark);
        }
        return make_token(lexer, TOKEN_MINUS, mark);
    default:
        break;
    }

    /* Anything else is an error. If it was the first byte of a multi-byte
     * UTF-8 character, swallow the rest so we report one error, not several. */
    if ((unsigned char)c >= 0xC0) {
        while (((unsigned char)peek(lexer) & 0xC0) == 0x80) {
            advance(lexer);
        }
    }
    if (c == '/' && peek(lexer) == '*') {
        /* Skip the whole block, so its contents do not cause more errors. */
        advance(lexer);
        while (peek(lexer) != '\0' && !(peek(lexer) == '*' && peek_next(lexer) == '/')) {
            advance(lexer);
        }
        if (peek(lexer) != '\0') {
            advance(lexer);              /* the closing star and slash */
            advance(lexer);
        }
        Token token = error_token(lexer, mark,
                                  "Block comments '/* */' are not supported; use '//' comments");
        token.length = 2;                /* show just the opening slash-star */
        return token;
    }
    return error_token(lexer, mark, "Unexpected character");
}
