/*
 * include/common.h
 *
 * Definitions shared by every MotionC module.
 * Keep this file small: only things that truly belong everywhere.
 */
#ifndef MOTIONC_COMMON_H
#define MOTIONC_COMMON_H

#define MOTIONC_NAME           "MotionC"
#define MOTIONC_VERSION_STRING "1.0.0"
#define MOTIONC_FILE_EXTENSION ".motion"

/* Lets GCC check the printf-style arguments of our own error functions. */
#if defined(__GNUC__)
#define MOTIONC_PRINTF(fmt_index, first_arg) \
    __attribute__((format(printf, fmt_index, first_arg)))
#else
#define MOTIONC_PRINTF(fmt_index, first_arg)
#endif

/* Read a whole file into a newly allocated, NUL-terminated buffer.
 * Returns NULL if the file cannot be opened or read; errno then says why
 * (use strerror(errno) for a message).
 * The caller owns the buffer and must release it with free(). */
char *motionc_read_file(const char *path);

#endif /* MOTIONC_COMMON_H */
