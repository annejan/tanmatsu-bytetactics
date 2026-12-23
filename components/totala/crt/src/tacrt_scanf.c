/* SPDX-License-Identifier: MIT */
/*
 * Formatted input for the game: sscanf, fscanf and scanf, with the
 * behaviour of the 1997 Microsoft runtime.
 *
 * What a program can see of that behaviour:
 * - white space is the bytes 9 to 13 and 32 only;
 * - an integer is accumulated modulo 2^32 and then negated;
 * - %i reads hex after 0x, octal after another leading 0;
 * - the result is -1 when the input ends before anything was stored or
 *   matched;
 * - after a conversion that stopped at the end of the input the scan
 *   ends, unless the next directive is %n;
 * - %f stores a float converted straight from the text.
 */
#include <string.h>

#include "tacrt_int.h"

#define END (-1)

typedef struct {
    tacrt_source *source;
    int count;      /* bytes taken from the input */
} scanner;

static int take(scanner *s)
{
    int c;

    if (s->source->file != NULL) {
        c = fgetc(s->source->file);
        if (c == EOF)
            c = END;
    } else {
        c = *s->source->text != 0 ? *s->source->text++ : END;
    }
    s->count++;
    return c;
}

static void put_back(scanner *s, int c)
{
    s->count--;
    if (c == END)
        return;
    if (s->source->file != NULL)
        ungetc(c, s->source->file);
    else
        s->source->text--;
}

static int is_white(int c)
{
    return (c >= 9 && c <= 13) || c == ' ';
}

/* Returns the first byte that is not white space, taken. */
static int skip_white(scanner *s)
{
    int c;

    do {
        c = take(s);
    } while (is_white(c));
    return c;
}

static int hex_value(int c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

#define SIZE_SHORT 1
#define SIZE_LONG 2
#define SIZE_I64 3

static void store_integer(va_list *args, int size, uint64_t value)
{
    if (size == SIZE_I64)
        *va_arg(*args, uint64_t *) = value;
    else if (size == SIZE_SHORT)
        *va_arg(*args, uint16_t *) = (uint16_t)value;
    else
        *va_arg(*args, uint32_t *) = (uint32_t)value;
}

/* The longest number text that %f collects. */
#define FLOAT_TEXT_MAX 348

int tacrt_scan(tacrt_source *source, const char *fmt, va_list args_in)
{
    scanner s = {source, 0};
    const unsigned char *f = (const unsigned char *)fmt;
    int stored = 0, matched = 0, c = 0;
    va_list args;

    va_copy(args, args_in);
    while (*f != 0) {
        int suppress = 0, width = 0, have_width = 0, size = 0, conv;

        if (is_white(*f)) {
            c = skip_white(&s);
            put_back(&s, c);
            /* The end of the input is not looked at here. */
            c = 0;
            while (is_white(*f))
                f++;
            continue;
        }
        if (*f != '%') {
            c = take(&s);
            if (c != *f) {
                put_back(&s, c);
                break;
            }
            f++;
            goto after_directive;
        }

        f++;
        if (*f == '*') {
            suppress = 1;
            f++;
        }
        while (*f >= '0' && *f <= '9') {
            width = width * 10 + (*f++ - '0');
            have_width = 1;
        }
        for (;; f++) {
            if (*f == 'h')
                size = SIZE_SHORT;
            else if (*f == 'l' || *f == 'L')
                size = SIZE_LONG;
            else if (*f == 'I' && f[1] == '6' && f[2] == '4') {
                size = SIZE_I64;
                f += 2;
            } else if (*f != 'N' && *f != 'F')
                break;
        }
        conv = *f;
        if (conv == 0)
            break;
        f++;

        if (conv == 'n') {
            if (!suppress)
                store_integer(&args, size, (uint64_t)(int64_t)s.count);
            matched = 1;
            goto after_directive;
        }

        if (conv == 'c' || conv == '[')
            c = take(&s);
        else
            c = skip_white(&s);

        switch (conv) {
        case 'c':
        case 's':
        case '[': {
            unsigned char set[32];
            char *out = suppress ? NULL : va_arg(args, char *);
            int any = 0;

            if (conv == 'c' && !have_width) {
                width = 1;
                have_width = 1;
            }
            if (conv == '[') {
                int invert = 0, prev = 0;

                memset(set, 0, sizeof set);
                if (*f == '^') {
                    invert = 1;
                    f++;
                }
                if (*f == ']') {
                    prev = ']';
                    set[']' >> 3] |= 1 << (']' & 7);
                    f++;
                }
                while (*f != 0 && *f != ']') {
                    int ch = *f++;

                    if (ch == '-' && prev != 0 && *f != ']' && *f != 0) {
                        /* A range, in the order of the byte values. */
                        int lo = prev, hi = *f++;

                        if (lo > hi) {
                            int t = lo;
                            lo = hi;
                            hi = t;
                        }
                        for (int v = lo; v <= hi; v++)
                            set[v >> 3] |= (unsigned char)(1 << (v & 7));
                        prev = 0;
                    } else {
                        set[ch >> 3] |= (unsigned char)(1 << (ch & 7));
                        prev = ch;
                    }
                }
                if (*f == ']')
                    f++;
                if (invert)
                    for (size_t i = 0; i < sizeof set; i++)
                        set[i] = (unsigned char)~set[i];
            }
            for (;;) {
                int ok;

                if (have_width && width-- == 0) {
                    /* The width is used up: the byte belongs to what follows. */
                    put_back(&s, c);
                    c = 0;
                    break;
                }
                if (c == END)
                    ok = 0;
                else if (conv == 'c')
                    ok = 1;
                else if (conv == 's')
                    ok = !is_white(c);
                else
                    ok = (set[c >> 3] >> (c & 7)) & 1;
                if (!ok) {
                    put_back(&s, c);
                    break;
                }
                if (out != NULL)
                    *out++ = (char)c;
                any = 1;
                c = take(&s);
            }
            if (!any)
                goto done;
            if (!suppress) {
                stored++;
                if (conv != 'c')
                    *out = 0;
            }
            break;
        }

        case 'd':
        case 'i':
        case 'u':
        case 'o':
        case 'x':
        case 'X':
        case 'p': {
            uint64_t value = 0;
            int negative = 0, started = 0, stop = 0;
            int base = (conv == 'o') ? 8 : (conv == 'x' || conv == 'X' || conv == 'p') ? 16 : 10;

            if (c == '-' || c == '+') {
                negative = (c == '-');
                if (have_width && --width == 0)
                    stop = 1;
                else
                    c = take(&s);
            }
            if (!stop && c == '0' && (conv == 'i' || base == 16)) {
                c = take(&s);
                if (c == 'x' || c == 'X') {
                    c = take(&s);
                    if (have_width) {
                        width -= 2;
                        if (width < 1)
                            stop = 1;
                    }
                    base = 16;
                } else {
                    started = 1;
                    if (base != 16) {
                        if (have_width && --width == 0)
                            stop = 1;
                        base = 8;
                    } else {
                        /* A hex number that starts with 0: the 0 is a digit. */
                        put_back(&s, c);
                        c = '0';
                    }
                }
            }
            while (!stop) {
                int digit = hex_value(c);

                if (digit < 0 || digit >= base) {
                    put_back(&s, c);
                    break;
                }
                value = value * (unsigned)base + (unsigned)digit;
                started = 1;
                if (have_width && --width == 0) {
                    c = 0;
                    break;
                }
                c = take(&s);
            }
            if (!started)
                goto done;
            if (negative)
                value = (uint64_t)0 - value;
            if (!suppress) {
                store_integer(&args, size, value);
                stored++;
            }
            break;
        }

        case 'e':
        case 'E':
        case 'f':
        case 'g':
        case 'G': {
            char text[FLOAT_TEXT_MAX + 2];
            int len = 0, started = 0, room;

            if (c == '-' || c == '+') {
                if (c == '-')
                    text[len++] = '-';
                width--;
                c = take(&s);
            }
            room = (!have_width || width > FLOAT_TEXT_MAX) ? FLOAT_TEXT_MAX : width;
            while (c >= '0' && c <= '9' && room-- > 0) {
                started = 1;
                text[len++] = (char)c;
                c = take(&s);
            }
            if (c == '.' && room-- > 0) {
                c = take(&s);
                text[len++] = '.';
                while (c >= '0' && c <= '9' && room-- > 0) {
                    started = 1;
                    text[len++] = (char)c;
                    c = take(&s);
                }
            }
            if (started && (c == 'e' || c == 'E') && room-- > 0) {
                text[len++] = 'e';
                c = take(&s);
                if (c == '-' || c == '+') {
                    if (c == '-')
                        text[len++] = '-';
                    if (room-- > 0)
                        c = take(&s);
                    else
                        room++;
                }
                while (c >= '0' && c <= '9' && room-- > 0) {
                    text[len++] = (char)c;
                    c = take(&s);
                }
            }
            put_back(&s, c);
            if (!started)
                goto done;
            text[len] = 0;
            if (!suppress) {
                if (size == SIZE_LONG)
                    *va_arg(args, double *) = tacrt_strtod(text, NULL);
                else
                    *va_arg(args, float *) = tacrt_text_to_float(text);
                stored++;
            }
            break;
        }

        default:
            /* Not a conversion ("%%" among them): the byte itself. */
            if (c != conv) {
                put_back(&s, c);
                goto done;
            }
            matched--;
            break;
        }
        matched++;

    after_directive:
        if (c == END && !(f[0] == '%' && f[1] == 'n'))
            break;
    }
done:
    va_end(args);
    if (c == END && stored == 0 && matched <= 0)
        return -1;
    return stored;
}

int tacrt_sscanf(const char *text, const char *fmt, ...)
{
    tacrt_source source = {(const unsigned char *)text, NULL};
    va_list args;
    int result;

    va_start(args, fmt);
    result = tacrt_scan(&source, fmt, args);
    va_end(args);
    return result;
}
