/* SPDX-License-Identifier: MIT */
/*
 * Shared by the source files of the native C runtime. Not for other parts
 * of the port.
 *
 * Every function that the game calls is named tacrt_<name>, has the C
 * calling convention, and takes and returns only integers, pointers and
 * double. A struct that the game reads or writes is declared here again
 * with members of fixed width (the "mirror"), never with the platform's
 * own type.
 */
#ifndef TACRT_INT_H
#define TACRT_INT_H

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "tacrt.h"

_Static_assert(sizeof(void *) == 4 && sizeof(long) == 4 && sizeof(size_t) == 4,
               "the game side is a 32-bit program");

/* The game's wchar_t. */
typedef uint16_t tacrt_wchar;

/* Error numbers of the game's errno.h. */
#define TACRT_ENOENT 2
#define TACRT_EBADF 9
#define TACRT_ENOMEM 12
#define TACRT_EACCES 13
#define TACRT_EEXIST 17
#define TACRT_EINVAL 22
#define TACRT_EMFILE 24
#define TACRT_ENOSPC 28
#define TACRT_EDOM 33
#define TACRT_ERANGE 34

/* The game's errno. */
int *tacrt_errno(void);
/* Stores the game's number for the platform's errno value. */
void tacrt_set_errno_from_host(int host_errno);

/* The heap of the game (tacrt_alloc.c). */
void *tacrt_malloc(size_t size);
void *tacrt_calloc(size_t count, size_t size);
void *tacrt_realloc(void *block, size_t size);
void tacrt_free(void *block);
void tacrt_heap_init(void);

/* tacrt_string.c */
char *tacrt_strerror(int code);

/* Character classes (tacrt_ctype.c). */
int tacrt_isspace(int c);
int tacrt_tolower(int c);
int tacrt_toupper(int c);

/*
 * Formatted output (tacrt_printf.c). The sink receives the text in pieces.
 * Returns the number of bytes produced.
 */
typedef struct tacrt_sink {
    void (*write)(struct tacrt_sink *sink, const char *text, size_t length);
    char *buf;          /* buffer sinks: where the next byte goes */
    size_t room;        /* buffer sinks: bytes left */
    int overflow;       /* buffer sinks: set when text was dropped */
    FILE *file;         /* file sinks */
    int failed;         /* file sinks: a write failed */
} tacrt_sink;

int tacrt_format(tacrt_sink *sink, const char *fmt, va_list args);
int tacrt_vsprintf(char *buf, const char *fmt, va_list args);

/*
 * The decimal digits of a double (tacrt_printf.c): 17 significant digits,
 * rounded from the exact value with a tie going away from zero.
 * digits gets 17 characters and a 0; the value is 0.d1d2...d17 * 10^point.
 * Zero gives seventeen '0' and point 1. kind is 0 for a finite value,
 * 1 for an infinity, 2 for a quiet NaN, 3 for the indefinite NaN, 4 for a
 * signalling NaN; for those digits and point are not set.
 */
void tacrt_digits17(double value, char digits[18], int *point, int *negative, int *kind);

/* Formatted input (tacrt_scanf.c). */
typedef struct tacrt_source {
    const unsigned char *text;  /* string sources */
    FILE *file;                 /* file sources */
} tacrt_source;

int tacrt_scan(tacrt_source *source, const char *fmt, va_list args);

/* Text to a number as the game's runtime does it (tacrt_strtod.c). */
double tacrt_strtod(const char *text, char **end);
float tacrt_text_to_float(const char *text);

/* Signals of the game (tacrt_stdlib.c). Returns 1 when a handler ran. */
int tacrt_deliver_signal(int sig);

/* tacrt_math.c and tacrt_time.c: the parts of tacrt_init. */
void tacrt_fp_init(void);
void tacrt_clock_init(void);

#endif
