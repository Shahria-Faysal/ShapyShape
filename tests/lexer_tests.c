/*
 * tests/lexer_tests.c
 *
 * Unit tests for the MotionC lexer. No test framework: a tiny CHECK macro
 * counts failures, and the program exits with a non-zero code if any check
 * failed (CTest treats that as a failed test).
 */
#include <stdio.h>
#include <string.h>

#include "lexer.h"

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

#define MAX_TOKENS 512

/* Lex the whole source. Stores every token (including the final EOF) in
 * `out` and returns how many there are. */
static size_t lex_all(const char *source, Token *out)
{
    Lexer lexer;
    lexer_init(&lexer, source, "test.motion");

    size_t count = 0;
    while (count < MAX_TOKENS) {
        out[count] = lexer_next_token(&lexer);
        count++;
        if (out[count - 1].type == TOKEN_EOF) {
            break;
        }
    }
    return count;
}

static int lexeme_is(const Token *token, const char *text)
{
    return token->length == strlen(text) &&
           memcmp(token->lexeme, text, token->length) == 0;
}

/* Check that `source` produces exactly the given types followed by EOF. */
static void expect_types(const char *source, const TokenType *types, size_t n)
{
    Token  tokens[MAX_TOKENS];
    size_t count = lex_all(source, tokens);

    CHECK(count == n + 1);
    if (count != n + 1) {
        return;
    }
    for (size_t i = 0; i < n; i++) {
        CHECK(tokens[i].type == types[i]);
    }
    CHECK(tokens[n].type == TOKEN_EOF);
}

/* ---------------------------------------------------------------------- */

static void test_empty_input(void)
{
    Token tokens[MAX_TOKENS];

    CHECK(lex_all("", tokens) == 1);
    CHECK(tokens[0].type == TOKEN_EOF);
    CHECK(tokens[0].line == 1 && tokens[0].column == 1);
    CHECK(tokens[0].length == 0);

    CHECK(lex_all("  \n\t \n", tokens) == 1);
    CHECK(tokens[0].type == TOKEN_EOF);
    CHECK(tokens[0].line == 3 && tokens[0].column == 1);
}

static void test_eof_is_repeatable(void)
{
    Lexer lexer;
    lexer_init(&lexer, "a", "test.motion");
    CHECK(lexer_next_token(&lexer).type == TOKEN_IDENTIFIER);
    CHECK(lexer_next_token(&lexer).type == TOKEN_EOF);
    CHECK(lexer_next_token(&lexer).type == TOKEN_EOF);
    CHECK(lexer_next_token(&lexer).type == TOKEN_EOF);
}

static void test_keywords(void)
{
    static const struct {
        const char *text;
        TokenType   type;
    } cases[] = {
        {"canvas", TOKEN_KW_CANVAS},       {"background", TOKEN_KW_BACKGROUND},
        {"fps", TOKEN_KW_FPS},             {"duration", TOKEN_KW_DURATION},
        {"rectangle", TOKEN_KW_RECTANGLE}, {"circle", TOKEN_KW_CIRCLE},
        {"ellipse", TOKEN_KW_ELLIPSE},     {"line", TOKEN_KW_LINE},
        {"polygon", TOKEN_KW_POLYGON},     {"position", TOKEN_KW_POSITION},
        {"size", TOKEN_KW_SIZE},           {"radius", TOKEN_KW_RADIUS},
        {"radiusX", TOKEN_KW_RADIUS_X},    {"radiusY", TOKEN_KW_RADIUS_Y},
        {"corners", TOKEN_KW_CORNERS},     {"start", TOKEN_KW_START},
        {"end", TOKEN_KW_END},             {"fill", TOKEN_KW_FILL},
        {"stroke", TOKEN_KW_STROKE},       {"strokeWidth", TOKEN_KW_STROKE_WIDTH},
        {"rotate", TOKEN_KW_ROTATE},       {"scale", TOKEN_KW_SCALE},
        {"opacity", TOKEN_KW_OPACITY},     {"animate", TOKEN_KW_ANIMATE},
        {"keyframe", TOKEN_KW_KEYFRAME},   {"loop", TOKEN_KW_LOOP},
        {"ease", TOKEN_KW_EASE},           {"linear", TOKEN_KW_LINEAR},
        {"easeIn", TOKEN_KW_EASE_IN},      {"easeOut", TOKEN_KW_EASE_OUT},
        {"easeInOut", TOKEN_KW_EASE_IN_OUT},
        {"true", TOKEN_KW_TRUE},           {"false", TOKEN_KW_FALSE},
    };
    const size_t n = sizeof cases / sizeof cases[0];
    CHECK(n == 33);

    for (size_t i = 0; i < n; i++) {
        Token  tokens[MAX_TOKENS];
        size_t count = lex_all(cases[i].text, tokens);
        CHECK(count == 2);
        CHECK(tokens[0].type == cases[i].type);
        CHECK(lexeme_is(&tokens[0], cases[i].text));
    }
}

static void test_keyword_lookalikes_are_identifiers(void)
{
    /* Keywords are case-sensitive and must match the whole word. */
    static const char *const words[] = {
        "Canvas", "canvas2", "canvas_", "strokewidth", "RADIUSX",
        "truex", "_end", "lines", "easein", "x", "y", "box",
    };
    for (size_t i = 0; i < sizeof words / sizeof words[0]; i++) {
        Token  tokens[MAX_TOKENS];
        size_t count = lex_all(words[i], tokens);
        CHECK(count == 2);
        CHECK(tokens[0].type == TOKEN_IDENTIFIER);
        CHECK(lexeme_is(&tokens[0], words[i]));
    }
}

static void test_numbers(void)
{
    Token tokens[MAX_TOKENS];

    CHECK(lex_all("0 42 3.5 0.25 007", tokens) == 6);
    CHECK(tokens[0].type == TOKEN_INTEGER && tokens[0].number == 0.0);
    CHECK(tokens[1].type == TOKEN_INTEGER && tokens[1].number == 42.0);
    CHECK(tokens[2].type == TOKEN_FLOAT   && tokens[2].number == 3.5);
    CHECK(tokens[3].type == TOKEN_FLOAT   && tokens[3].number == 0.25);
    CHECK(tokens[4].type == TOKEN_INTEGER && tokens[4].number == 7.0);
    CHECK(lexeme_is(&tokens[2], "3.5"));

    /* "3." : the dot needs a digit after it, so it is a separate (bad) char. */
    CHECK(lex_all("3.", tokens) == 3);
    CHECK(tokens[0].type == TOKEN_INTEGER);
    CHECK(tokens[1].type == TOKEN_ERROR);

    /* ".5" : numbers must start with a digit. */
    CHECK(lex_all(".5", tokens) == 3);
    CHECK(tokens[0].type == TOKEN_ERROR);
    CHECK(tokens[1].type == TOKEN_INTEGER && tokens[1].number == 5.0);

    /* A number with 64 digits is rejected instead of overflowing a buffer. */
    CHECK(lex_all("1234567890123456789012345678901234567890"
                  "12345678901234567890123456789012345678901234", tokens) == 2);
    CHECK(tokens[0].type == TOKEN_ERROR);
}

static void test_time_values(void)
{
    Token tokens[MAX_TOKENS];

    CHECK(lex_all("5s 0.5s 12s", tokens) == 4);
    CHECK(tokens[0].type == TOKEN_TIME && tokens[0].number == 5.0);
    CHECK(tokens[1].type == TOKEN_TIME && tokens[1].number == 0.5);
    CHECK(tokens[2].type == TOKEN_TIME && tokens[2].number == 12.0);
    CHECK(lexeme_is(&tokens[0], "5s"));

    const TokenType before_semicolon[] = {TOKEN_TIME, TOKEN_SEMICOLON};
    expect_types("5s;", before_semicolon, 2);

    /* A space makes 's' a separate identifier. */
    const TokenType spaced[] = {TOKEN_INTEGER, TOKEN_IDENTIFIER};
    expect_types("5 s", spaced, 2);

    /* Other suffixes are errors, and the whole suffix is one error token. */
    CHECK(lex_all("5ms", tokens) == 2);
    CHECK(tokens[0].type == TOKEN_ERROR && lexeme_is(&tokens[0], "5ms"));
    CHECK(tokens[0].error != NULL && strstr(tokens[0].error, "suffix") != NULL);

    CHECK(lex_all("5sec", tokens) == 2);
    CHECK(tokens[0].type == TOKEN_ERROR && lexeme_is(&tokens[0], "5sec"));

    CHECK(lex_all("5s5", tokens) == 2);
    CHECK(tokens[0].type == TOKEN_ERROR);

    CHECK(lex_all("5size", tokens) == 2);
    CHECK(tokens[0].type == TOKEN_ERROR);
}

static void test_strings(void)
{
    Token tokens[MAX_TOKENS];

    CHECK(lex_all("\"#FF5733\"", tokens) == 2);
    CHECK(tokens[0].type == TOKEN_STRING);
    CHECK(lexeme_is(&tokens[0], "#FF5733"));         /* quotes not included */
    CHECK(tokens[0].line == 1 && tokens[0].column == 1);

    CHECK(lex_all("\"\"", tokens) == 2);
    CHECK(tokens[0].type == TOKEN_STRING && tokens[0].length == 0);

    /* '//' inside a string is text, not a comment. */
    CHECK(lex_all("\"a // b\" x", tokens) == 3);
    CHECK(tokens[0].type == TOKEN_STRING && lexeme_is(&tokens[0], "a // b"));
    CHECK(tokens[1].type == TOKEN_IDENTIFIER);

    /* Non-ASCII text inside a string is fine; columns count characters. */
    CHECK(lex_all("\"h\xC3\xA9llo\" x", tokens) == 3);
    CHECK(tokens[0].type == TOKEN_STRING);
    CHECK(tokens[1].line == 1 && tokens[1].column == 9);
}

static void test_unterminated_strings(void)
{
    Token tokens[MAX_TOKENS];

    /* Ends at end of file. */
    CHECK(lex_all("\"abc", tokens) == 2);
    CHECK(tokens[0].type == TOKEN_ERROR);
    CHECK(strstr(tokens[0].error, "Unterminated") != NULL);
    CHECK(tokens[0].line == 1 && tokens[0].column == 1);
    CHECK(lexeme_is(&tokens[0], "\"abc"));
    CHECK(tokens[1].type == TOKEN_EOF);

    /* Ends at end of line: lexing continues on the next line. */
    CHECK(lex_all("fill(\"#FF\n foo", tokens) == 5);
    CHECK(tokens[0].type == TOKEN_KW_FILL);
    CHECK(tokens[1].type == TOKEN_LPAREN);
    CHECK(tokens[2].type == TOKEN_ERROR);
    CHECK(tokens[2].line == 1 && tokens[2].column == 6);
    CHECK(tokens[3].type == TOKEN_IDENTIFIER && lexeme_is(&tokens[3], "foo"));
    CHECK(tokens[3].line == 2 && tokens[3].column == 2);

    /* Windows line ending also ends the string. */
    CHECK(lex_all("\"abc\r\nx", tokens) == 3);
    CHECK(tokens[0].type == TOKEN_ERROR);
    CHECK(tokens[1].type == TOKEN_IDENTIFIER && tokens[1].line == 2);
}

static void test_operators_and_punctuation(void)
{
    const TokenType punctuation[] = {
        TOKEN_ARROW, TOKEN_MINUS, TOKEN_LBRACE, TOKEN_RBRACE, TOKEN_LPAREN,
        TOKEN_RPAREN, TOKEN_COMMA, TOKEN_COLON, TOKEN_SEMICOLON,
    };
    expect_types("-> - { } ( ) , : ;", punctuation, 9);

    const TokenType tight[] = {TOKEN_INTEGER, TOKEN_ARROW, TOKEN_INTEGER};
    expect_types("100->900", tight, 3);

    const TokenType negative[] = {TOKEN_MINUS, TOKEN_INTEGER};
    expect_types("-50", negative, 2);

    const TokenType negative_float[] = {TOKEN_MINUS, TOKEN_FLOAT, TOKEN_ARROW,
                                        TOKEN_INTEGER};
    expect_types("-0.5 -> 3", negative_float, 4);

    /* '-' and '>' separated by a space is MINUS then a bad character. */
    const TokenType split[] = {TOKEN_MINUS, TOKEN_ERROR};
    expect_types("- >", split, 2);

    /* A lone '>' is not valid. */
    const TokenType lone[] = {TOKEN_ERROR};
    expect_types(">", lone, 1);
}

static void test_comments(void)
{
    Token tokens[MAX_TOKENS];

    CHECK(lex_all("// c\nfoo", tokens) == 2);
    CHECK(tokens[0].type == TOKEN_IDENTIFIER);
    CHECK(tokens[0].line == 2 && tokens[0].column == 1);

    CHECK(lex_all("foo // trailing", tokens) == 2);
    CHECK(tokens[0].type == TOKEN_IDENTIFIER);
    CHECK(tokens[1].type == TOKEN_EOF);

    CHECK(lex_all("// only a comment", tokens) == 1);
    CHECK(lex_all("//", tokens) == 1);
    CHECK(lex_all("// caf\xC3\xA9\nx", tokens) == 2);    /* UTF-8 in comment */
    CHECK(tokens[0].line == 2);

    /* A single '/' is not a comment and not a valid token. */
    CHECK(lex_all("a/b", tokens) == 4);
    CHECK(tokens[0].type == TOKEN_IDENTIFIER);
    CHECK(tokens[1].type == TOKEN_ERROR && lexeme_is(&tokens[1], "/"));
    CHECK(tokens[2].type == TOKEN_IDENTIFIER);
}

static void test_positions(void)
{
    const char *source =
        "canvas 1280 720 {\n"
        "    fps 60;\n"
        "\tduration: 5s;\n"
        "}\n";

    Token  tokens[MAX_TOKENS];
    size_t count = lex_all(source, tokens);
    CHECK(count == 13);
    if (count != 13) {
        return;
    }

    CHECK(tokens[0].line == 1 && tokens[0].column == 1);     /* canvas   */
    CHECK(tokens[1].line == 1 && tokens[1].column == 8);     /* 1280     */
    CHECK(tokens[2].line == 1 && tokens[2].column == 13);    /* 720      */
    CHECK(tokens[3].line == 1 && tokens[3].column == 17);    /* {        */
    CHECK(tokens[4].line == 2 && tokens[4].column == 5);     /* fps      */
    CHECK(tokens[5].line == 2 && tokens[5].column == 9);     /* 60       */
    CHECK(tokens[6].line == 2 && tokens[6].column == 11);    /* ;        */
    CHECK(tokens[7].line == 3 && tokens[7].column == 2);     /* duration (tab = 1 column) */
    CHECK(tokens[8].line == 3 && tokens[8].column == 10);    /* :        */
    CHECK(tokens[9].line == 3 && tokens[9].column == 12);    /* 5s       */
    CHECK(tokens[10].line == 3 && tokens[10].column == 14);  /* ;        */
    CHECK(tokens[11].line == 4 && tokens[11].column == 1);   /* }        */
    CHECK(tokens[12].type == TOKEN_EOF);
    CHECK(tokens[12].line == 5 && tokens[12].column == 1);

    /* Windows line endings count as one line break. */
    CHECK(lex_all("a\r\nb\r\n c", tokens) == 4);
    CHECK(tokens[1].line == 2 && tokens[1].column == 1);
    CHECK(tokens[2].line == 3 && tokens[2].column == 2);
}

static void test_invalid_characters(void)
{
    Token tokens[MAX_TOKENS];

    /* The lexer reports the bad character and keeps going. */
    CHECK(lex_all("a @ b", tokens) == 4);
    CHECK(tokens[0].type == TOKEN_IDENTIFIER);
    CHECK(tokens[1].type == TOKEN_ERROR && lexeme_is(&tokens[1], "@"));
    CHECK(tokens[1].line == 1 && tokens[1].column == 3);
    CHECK(strstr(tokens[1].error, "Unexpected character") != NULL);
    CHECK(tokens[2].type == TOKEN_IDENTIFIER && tokens[2].column == 5);

    const TokenType several[] = {TOKEN_ERROR, TOKEN_ERROR, TOKEN_ERROR, TOKEN_ERROR};
    expect_types("# $ . +", several, 4);

    /* A multi-byte UTF-8 character outside a string is ONE error. */
    CHECK(lex_all("\xC3\xA9", tokens) == 2);
    CHECK(tokens[0].type == TOKEN_ERROR && tokens[0].length == 2);

    /* Control characters are errors too. */
    CHECK(lex_all("\x01", tokens) == 2);
    CHECK(tokens[0].type == TOKEN_ERROR);
}

static void test_utf8_bom(void)
{
    Token tokens[MAX_TOKENS];

    CHECK(lex_all("\xEF\xBB\xBF" "canvas", tokens) == 2);
    CHECK(tokens[0].type == TOKEN_KW_CANVAS);
    CHECK(tokens[0].line == 1 && tokens[0].column == 1);
}

static void test_token_names(void)
{
    for (int i = 0; i < TOKEN_COUNT; i++) {
        const char *name = token_type_name((TokenType)i);
        CHECK(name != NULL);
        CHECK(strlen(name) > 0);
        CHECK(strcmp(name, "UNKNOWN") != 0);    /* every type has a name */
    }
    CHECK(strcmp(token_type_name(TOKEN_KW_CANVAS), "KW_CANVAS") == 0);
    CHECK(strcmp(token_type_name(TOKEN_COUNT), "UNKNOWN") == 0);
}

static void test_program_from_brief(void)
{
    /* Section 5.3 of the project brief (keyframe animation). */
    const char *source =
        "rectangle box {\n"
        "    position(100, 100);\n"
        "    size(100, 100);\n"
        "    fill(\"#FF5733\");\n"
        "\n"
        "    animate {\n"
        "        keyframe 0s { position(100, 100); rotate(0); }\n"
        "        keyframe 2s { position(500, 100); rotate(90); }\n"
        "        keyframe 4s { position(500, 500); rotate(180); }\n"
        "    }\n"
        "}\n";

    Token  tokens[MAX_TOKENS];
    size_t count = lex_all(source, tokens);

    int errors = 0, keyframes = 0, times = 0, positions = 0;
    for (size_t i = 0; i < count; i++) {
        if (tokens[i].type == TOKEN_ERROR)       errors++;
        if (tokens[i].type == TOKEN_KW_KEYFRAME) keyframes++;
        if (tokens[i].type == TOKEN_TIME)        times++;
        if (tokens[i].type == TOKEN_KW_POSITION) positions++;
    }
    CHECK(errors == 0);
    CHECK(keyframes == 3);
    CHECK(times == 3);
    CHECK(positions == 4);
    CHECK(tokens[count - 1].type == TOKEN_EOF);
}

/* ---------------------------------------------------------------------- */

int main(void)
{
    test_empty_input();
    test_eof_is_repeatable();
    test_keywords();
    test_keyword_lookalikes_are_identifiers();
    test_numbers();
    test_time_values();
    test_strings();
    test_unterminated_strings();
    test_operators_and_punctuation();
    test_comments();
    test_positions();
    test_invalid_characters();
    test_utf8_bom();
    test_token_names();
    test_program_from_brief();

    printf("lexer_tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
