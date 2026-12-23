/* SPDX-License-Identifier: MIT */
/*
 * General utilities of the game's runtime: text to whole numbers and
 * back, the random generator, sorting, searching, the environment, the
 * exit handlers, signals, errno, and tacrt_init.
 */
#include <errno.h>
#include <setjmp.h>
#include <stdlib.h>
#include <string.h>

#include "tacrt_int.h"
#include "../../port/ta_port.h"

/* ---- errno ---- */

static int game_errno;

int *tacrt_errno(void)
{
    return &game_errno;
}

void tacrt_set_errno_from_host(int host_errno)
{
    int e;

    switch (host_errno) {
    case 0: e = 0; break;
    case ENOENT: case ENOTDIR: e = TACRT_ENOENT; break;
    case EBADF: e = TACRT_EBADF; break;
    case ENOMEM: e = TACRT_ENOMEM; break;
    case EACCES: case EPERM: case EROFS: e = TACRT_EACCES; break;
    case EEXIST: case ENOTEMPTY: e = TACRT_EEXIST; break;
    case EMFILE: case ENFILE: e = TACRT_EMFILE; break;
    case ENOSPC: e = TACRT_ENOSPC; break;
    case ERANGE: e = TACRT_ERANGE; break;
    default: e = TACRT_EINVAL; break;
    }
    game_errno = e;
}

/* ---- text to whole numbers ---- */

/* Digits are accumulated modulo 2^32, and the result is then negated. */
int tacrt_atoi(const char *text)
{
    const unsigned char *p = (const unsigned char *)text;
    uint32_t value = 0;
    int negative = 0;

    while (tacrt_isspace(*p))
        p++;
    if (*p == '-' || *p == '+')
        negative = (*p++ == '-');
    for (; *p >= '0' && *p <= '9'; p++)
        value = value * 10 + (uint32_t)(*p - '0');
    return (int)(negative ? 0u - value : value);
}

long tacrt_atol(const char *text)
{
    return tacrt_atoi(text);
}

int64_t tacrt_atoi64(const char *text)
{
    const unsigned char *p = (const unsigned char *)text;
    uint64_t value = 0;
    int negative = 0;

    while (tacrt_isspace(*p))
        p++;
    if (*p == '-' || *p == '+')
        negative = (*p++ == '-');
    for (; *p >= '0' && *p <= '9'; p++)
        value = value * 10 + (uint64_t)(*p - '0');
    return (int64_t)(negative ? (uint64_t)0 - value : value);
}

static int digit_value(int c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'z')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'Z')
        return c - 'A' + 10;
    return 99;
}

/*
 * The shared part of strtol and strtoul. A value out of range gives the
 * nearest limit and ERANGE. With no digits, end is the start of the text.
 */
static uint32_t to_integer(const char *text, char **end, int radix, int is_signed)
{
    const unsigned char *p = (const unsigned char *)text;
    uint32_t value = 0, limit;
    int negative = 0, any = 0, overflow = 0;

    if (end != NULL)
        *end = (char *)text;
    if (radix != 0 && (radix < 2 || radix > 36))
        return 0;
    while (tacrt_isspace(*p))
        p++;
    if (*p == '-' || *p == '+')
        negative = (*p++ == '-');
    if ((radix == 0 || radix == 16) && p[0] == '0' && (p[1] == 'x' || p[1] == 'X')
        && digit_value(p[2]) < 16) {
        p += 2;
        radix = 16;
    } else if (radix == 0) {
        radix = (p[0] == '0') ? 8 : 10;
    }
    for (; digit_value(*p) < radix; p++) {
        uint32_t digit = (uint32_t)digit_value(*p);

        any = 1;
        if (value > (0xffffffffu - digit) / (uint32_t)radix)
            overflow = 1;
        else
            value = value * (uint32_t)radix + digit;
    }
    if (!any)
        return 0;
    if (end != NULL)
        *end = (char *)p;
    if (is_signed) {
        limit = negative ? 0x80000000u : 0x7fffffffu;
        if (overflow || value > limit) {
            game_errno = TACRT_ERANGE;
            return limit;
        }
    } else if (overflow) {
        game_errno = TACRT_ERANGE;
        return 0xffffffffu;
    }
    return negative ? 0u - value : value;
}

long tacrt_strtol(const char *text, char **end, int radix)
{
    return (long)to_integer(text, end, radix, 1);
}

unsigned long tacrt_strtoul(const char *text, char **end, int radix)
{
    return to_integer(text, end, radix, 0);
}

/* ---- whole numbers to text ---- */

static char *to_text(uint64_t value, char *buf, int radix, int negative)
{
    char tmp[65];
    int n = 0;
    char *p = buf;

    do {
        unsigned digit = (unsigned)(value % (unsigned)radix);
        tmp[n++] = (char)(digit < 10 ? '0' + digit : 'a' + digit - 10);
        value /= (unsigned)radix;
    } while (value != 0);
    if (negative)
        *p++ = '-';
    while (n > 0)
        *p++ = tmp[--n];
    *p = 0;
    return buf;
}

/* Only radix 10 writes a sign: any other radix shows the 32 bits. */
char *tacrt_itoa(int value, char *buf, int radix)
{
    if (radix == 10 && value < 0)
        return to_text((uint64_t)0 - (uint64_t)(int64_t)value, buf, 10, 1);
    return to_text((uint32_t)value, buf, radix, 0);
}

char *tacrt_ltoa(long value, char *buf, int radix)
{
    return tacrt_itoa((int)value, buf, radix);
}

char *tacrt_ultoa(unsigned long value, char *buf, int radix)
{
    return to_text((uint32_t)value, buf, radix, 0);
}

char *tacrt_i64toa(int64_t value, char *buf, int radix)
{
    if (radix == 10 && value < 0)
        return to_text((uint64_t)0 - (uint64_t)value, buf, 10, 1);
    return to_text((uint64_t)value, buf, radix, 0);
}

char *tacrt_ui64toa(uint64_t value, char *buf, int radix)
{
    return to_text(value, buf, radix, 0);
}

/* ---- the random generator: 15 bits a call, one state ---- */

static uint32_t rand_state = 1;

void tacrt_srand(unsigned seed)
{
    rand_state = seed;
}

int tacrt_rand(void)
{
    rand_state = rand_state * 214013u + 2531011u;
    return (int)((rand_state >> 16) & 0x7fff);
}

/* ---- sorting and searching ---- */

typedef int (*compare_fn)(const void *, const void *);

static void swap_bytes(char *a, char *b, size_t size)
{
    while (size-- > 0) {
        char t = *a;
        *a++ = *b;
        *b++ = t;
    }
}

/*
 * Quicksort with the middle element as pivot, insertion sort for short
 * ranges, the longer part done by the loop. The same code runs on the PC
 * and on the badge, so equal elements end in the same order on both. That
 * order is not the 1997 runtime's.
 */
void tacrt_qsort(void *base, size_t count, size_t size, compare_fn compare)
{
    char *lo = base, *hi;

    if (count < 2 || size == 0)
        return;
    hi = lo + (count - 1) * size;
    while (lo < hi) {
        size_t n = (size_t)(hi - lo) / size + 1;
        char *i, *j;

        if (n <= 8) {
            for (i = lo + size; i <= hi; i += size)
                for (j = i; j > lo && compare(j - size, j) > 0; j -= size)
                    swap_bytes(j - size, j, size);
            return;
        }
        /* The pivot goes to the front; i and j close in on each other. */
        swap_bytes(lo, lo + (n / 2) * size, size);
        i = lo;
        j = hi + size;
        for (;;) {
            do {
                i += size;
            } while (i <= hi && compare(i, lo) < 0);
            do {
                j -= size;
            } while (j > lo && compare(j, lo) > 0);
            if (i >= j)
                break;
            swap_bytes(i, j, size);
        }
        swap_bytes(lo, j, size);
        /* Recurse into the shorter part. */
        if (j - lo < hi - j) {
            if (j > lo)
                tacrt_qsort(lo, (size_t)(j - lo) / size, size, compare);
            lo = j + size;
        } else {
            if (j < hi)
                tacrt_qsort(j + size, (size_t)(hi - j) / size, size, compare);
            hi = j - size;
        }
    }
}

void *tacrt_bsearch(const void *key, const void *base, size_t count, size_t size, compare_fn compare)
{
    size_t lo = 0, hi = count;

    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        const char *at = (const char *)base + mid * size;
        int r = compare(key, at);

        if (r == 0)
            return (void *)at;
        if (r < 0)
            hi = mid;
        else
            lo = mid + 1;
    }
    return NULL;
}

/* ---- the environment ---- */

char *tacrt_getenv(const char *name)
{
    return getenv(name);
}

/* There is no command interpreter. */
int tacrt_system(const char *command)
{
    (void)command;
    return command == NULL ? 0 : -1;
}

/* ---- leaving the program ---- */

typedef void (*exit_fn)(void);

static exit_fn *exit_handlers;
static int exit_count, exit_room, exit_done;

int tacrt_atexit(exit_fn handler)
{
    if (exit_count == exit_room) {
        int room = exit_room ? exit_room * 2 : 32;
        exit_fn *grown = realloc(exit_handlers, (size_t)room * sizeof *grown);

        if (grown == NULL)
            return -1;
        exit_handlers = grown;
        exit_room = room;
    }
    exit_handlers[exit_count++] = handler;
    return 0;
}

/* _onexit handlers return int; the result is not used. */
void *tacrt_onexit(void *handler)
{
    return tacrt_atexit((exit_fn)handler) == 0 ? handler : NULL;
}

void tacrt_run_exit_handlers(void)
{
    if (exit_done)
        return;
    exit_done = 1;
    /* A handler may register another one: that one runs too. */
    while (exit_count > 0)
        exit_handlers[--exit_count]();
}

void tacrt_exit(int code)
{
    ta_rt_exit(code);
}

void tacrt__exit(int code)
{
    exit_done = 1;
    ta_rt_exit(code);
}

void tacrt_abort(void)
{
    ta_log("abort() called by the game: abnormal program termination");
    tacrt_deliver_signal(22);
    exit_done = 1;
    ta_rt_exit(3);
}

void tacrt_assert(const char *expr, const char *file, unsigned line)
{
    ta_log("Assertion failed: %s, file %s, line %u", expr, file, line);
    tacrt_abort();
}

/*
 * The game's setjmp is a direct call to the platform's (see the game's
 * setjmp.h), so its jmp_buf holds what the platform's longjmp expects.
 */
void tacrt_longjmp(void *env, int value)
{
    longjmp(*(jmp_buf *)env, value);
}

/* ---- signals: only raise delivers one ---- */

#define SIG_COUNT 23
#define SIG_IGNORE ((signal_fn)1)
#define SIG_ERROR ((signal_fn)-1)

typedef void (*signal_fn)(int);

static signal_fn signal_handlers[SIG_COUNT];

static int valid_signal(int sig)
{
    return sig == 2 || sig == 4 || sig == 8 || sig == 11 || sig == 15 || sig == 21 || sig == 22;
}

signal_fn tacrt_signal(int sig, signal_fn handler)
{
    signal_fn old;

    if (!valid_signal(sig)) {
        game_errno = TACRT_EINVAL;
        return SIG_ERROR;
    }
    old = signal_handlers[sig];
    signal_handlers[sig] = handler;
    return old;
}

int tacrt_deliver_signal(int sig)
{
    signal_fn handler;

    if (!valid_signal(sig))
        return 0;
    handler = signal_handlers[sig];
    if (handler == NULL || handler == SIG_IGNORE)
        return 0;
    /* The handler is reset before it runs. */
    signal_handlers[sig] = NULL;
    handler(sig);
    return 1;
}

/* The default action ends the program with code 3. */
int tacrt_raise(int sig)
{
    if (!valid_signal(sig))
        return -1;
    if (signal_handlers[sig] == SIG_IGNORE)
        return 0;
    if (tacrt_deliver_signal(sig))
        return 0;
    ta_log("signal %d raised by the game with no handler", sig);
    exit_done = 1;
    ta_rt_exit(3);
}

/* ---- the locale: "C" and nothing else ---- */

char *tacrt_setlocale(int category, const char *name)
{
    static char c_name[] = "C";

    (void)category;
    if (name == NULL || name[0] == 0 || strcmp(name, "C") == 0)
        return c_name;
    return NULL;
}

/* The mirror of the game's struct lconv: ten pointers and eight chars. */
struct tacrt_lconv {
    char *text[10];
    char number[8];
};

void *tacrt_localeconv(void)
{
    static char point[] = ".", empty[] = "";
    static struct tacrt_lconv conv;

    conv.text[0] = point;
    for (int i = 1; i < 10; i++)
        conv.text[i] = empty;
    memset(conv.number, 127, sizeof conv.number);
    return &conv;
}

/* ---- start ---- */

void tacrt_init(void)
{
    static int done;

    if (done)
        return;
    done = 1;
    tacrt_heap_init();
    tacrt_fp_init();
    tacrt_clock_init();
}
