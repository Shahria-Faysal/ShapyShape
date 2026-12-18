/*
 * src/common.c
 *
 * Helpers shared by every MotionC module.
 */
#include "common.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>

char *motionc_read_file(const char *path)
{
    /* "rb" = binary mode: on Windows, text mode would translate line
     * endings and treat byte 0x1A as end-of-file. */
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        return NULL;
    }

    size_t capacity = 4096;
    size_t length   = 0;
    char  *buffer   = malloc(capacity);
    if (buffer == NULL) {
        fclose(file);
        return NULL;
    }

    for (;;) {
        /* Always keep one spare byte for the terminating NUL. */
        if (length + 1 >= capacity) {
            capacity *= 2;
            char *bigger = realloc(buffer, capacity);
            if (bigger == NULL) {          /* old buffer is still valid */
                free(buffer);
                fclose(file);
                return NULL;
            }
            buffer = bigger;
        }

        size_t got = fread(buffer + length, 1, capacity - length - 1, file);
        length += got;
        if (got == 0) {
            break;                         /* end of file, or a read error */
        }
    }

    if (ferror(file)) {
        /* Keep the reason (for example "Is a directory") for the caller:
         * free() and fclose() are allowed to change errno. */
        int reason = errno != 0 ? errno : EIO;
        free(buffer);
        fclose(file);
        errno = reason;
        return NULL;
    }

    fclose(file);
    buffer[length] = '\0';
    return buffer;
}
