/*
 * include/lexer.h
 *
 * Lexical analysis for MotionC: turns source text into a stream of tokens.
 *
 * Memory rules (important):
 *   - The lexer never allocates memory.
 *   - A Token does not own any text. Its `lexeme` pointer points INTO the
 *     source buffer that was given to lexer_init(), so tokens are only valid
 *     while that source buffer is still alive.
 *   - The lexeme is NOT NUL-terminated; always use `length`.
 */
#ifndef MOTIONC_LEXER_H
#define MOTIONC_LEXER_H

#include <stddef.h>

typedef enum {
    /* Special tokens */
    TOKEN_EOF,          /* end of the source text                      */
    TOKEN_ERROR,        /* lexical error; see Token.error              */

    /* Literals and names */
    TOKEN_IDENTIFIER,   /* box, ball, customShape, x                   */
    TOKEN_INTEGER,      /* 1280                                        */
    TOKEN_FLOAT,        /* 3.5                                         */
    TOKEN_STRING,       /* "#FF5733" (lexeme excludes the quotes)      */
    TOKEN_TIME,         /* 5s, 0.5s (number = value in seconds)        */

    /* Operators */
    TOKEN_ARROW,        /* ->                                          */
    TOKEN_MINUS,        /* - (for negative numbers such as -50)        */

    /* Punctuation */
    TOKEN_LBRACE,       /* {  */
    TOKEN_RBRACE,       /* }  */
    TOKEN_LPAREN,       /* (  */
    TOKEN_RPAREN,       /* )  */
    TOKEN_COMMA,        /* ,  */
    TOKEN_COLON,        /* :  */
    TOKEN_SEMICOLON,    /* ;  */

    /* Keywords */
    TOKEN_KW_CANVAS,
    TOKEN_KW_BACKGROUND,
    TOKEN_KW_FPS,
    TOKEN_KW_DURATION,
    TOKEN_KW_RECTANGLE,
    TOKEN_KW_CIRCLE,
    TOKEN_KW_ELLIPSE,
    TOKEN_KW_LINE,
    TOKEN_KW_POLYGON,
    TOKEN_KW_POSITION,
    TOKEN_KW_SIZE,
    TOKEN_KW_RADIUS,
    TOKEN_KW_RADIUS_X,
    TOKEN_KW_RADIUS_Y,
    TOKEN_KW_CORNERS,
    TOKEN_KW_START,
    TOKEN_KW_END,
    TOKEN_KW_FILL,
    TOKEN_KW_STROKE,
    TOKEN_KW_STROKE_WIDTH,
    TOKEN_KW_ROTATE,
    TOKEN_KW_SCALE,
    TOKEN_KW_OPACITY,
    TOKEN_KW_ANIMATE,
    TOKEN_KW_KEYFRAME,
    TOKEN_KW_LOOP,
    TOKEN_KW_EASE,
    TOKEN_KW_LINEAR,
    TOKEN_KW_EASE_IN,
    TOKEN_KW_EASE_OUT,
    TOKEN_KW_EASE_IN_OUT,
    TOKEN_KW_TRUE,
    TOKEN_KW_FALSE,

    TOKEN_COUNT         /* number of token types; keep this last       */
} TokenType;

typedef struct {
    TokenType   type;
    const char *lexeme;  /* points into the source buffer, NOT NUL-terminated */
    size_t      length;  /* number of bytes in lexeme                          */
    int         line;    /* 1-based line of the first character                */
    int         column;  /* 1-based column of the first character              */
    double      number;  /* value of INTEGER, FLOAT, TIME (seconds); else 0    */
    const char *error;   /* static message for TOKEN_ERROR; otherwise NULL     */
} Token;

typedef struct {
    const char *source;   /* start of the source text (NUL-terminated)    */
    const char *filename; /* used by later stages for error messages      */
    const char *current;  /* next character to be read                    */
    int         line;     /* 1-based line of *current                     */
    int         column;   /* 1-based column of *current                   */
} Lexer;

/* Prepare a lexer to read `source`. Neither string is copied; both must
 * stay alive while the lexer (and any token taken from it) is in use. */
void lexer_init(Lexer *lexer, const char *source, const char *filename);

/* Return the next token. At the end of the input it returns TOKEN_EOF, and
 * keeps returning TOKEN_EOF if called again. Lexical errors are returned as
 * TOKEN_ERROR tokens; the lexer skips the bad text and can keep going. */
Token lexer_next_token(Lexer *lexer);

/* Readable name of a token type, e.g. "KW_CANVAS". Never returns NULL. */
const char *token_type_name(TokenType type);

/* Write a printable version of the token's text into `buffer`. Strings are
 * shown with their quotes, a single control character is shown as 0xNN, and
 * text longer than 60 bytes is shortened with "...". Used by the 'tokens'
 * command and by parser error messages. */
void token_format_lexeme(const Token *token, char *buffer, size_t size);

/* The keyword closest in spelling to `text` (`length` bytes, not
 * NUL-terminated), for "Did you mean ...?" hints in error messages. Letter
 * case is ignored. Returns NULL when no keyword is close enough. */
const char *lexer_closest_keyword(const char *text, size_t length);

#endif /* MOTIONC_LEXER_H */
