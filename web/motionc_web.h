/*
 * web/motionc_web.h
 *
 * Functions the web page calls (through Emscripten's ccall/cwrap).
 * See motionc_web.c.
 */
#ifndef MOTIONC_WEB_H
#define MOTIONC_WEB_H

#include <stdint.h>

/* Kinds of text for mc_text(). */
enum {
    MC_TEXT_REPORT,    /* "Compiling ..." and one line per stage       */
    MC_TEXT_ERRORS,    /* every Lexical/Syntax/Semantic Error, or ""   */
    MC_TEXT_TOKENS,    /* like `motionc tokens`                        */
    MC_TEXT_AST,       /* like `motionc ast`                           */
    MC_TEXT_SYMBOLS,   /* like `motionc check`                         */
    MC_TEXT_IR,        /* like `motionc ir`                            */
    MC_TEXT_COUNT
};

/* Compile `source`. Returns 1 on success (the new program is used from now
 * on) or 0 on errors (the last working program is kept). */
int         mc_compile(const char *source);
const char *mc_text(int kind);

/* The current program's canvas. 0 when nothing has compiled yet. */
int    mc_width(void);
int    mc_height(void);
double mc_fps(void);
double mc_duration(void);
int    mc_background(void);       /* 0xRRGGBB */

/* Draw the frame at `time` seconds; returns width*height*4 RGBA bytes. */
uint8_t *mc_render(double time);

/* GIF export: begin -> add (repeat) -> finish -> free. */
long           mc_gif_begin(void);      /* number of frames, or -1 */
long           mc_gif_add(int count);   /* frames done, or -1      */
const uint8_t *mc_gif_finish(void);
long           mc_gif_size(void);
double         mc_gif_fps(void);
void           mc_gif_free(void);

void mc_shutdown(void);

#endif /* MOTIONC_WEB_H */
