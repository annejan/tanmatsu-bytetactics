/* SPDX-License-Identifier: MIT */
/*
 * Formatted output for the game: printf, fprintf, sprintf, _snprintf and
 * their va_list forms, with the behaviour of the 1997 Microsoft runtime.
 *
 * What differs from the C library of the platform:
 * - sizes h, l, L, w and I64; "ll" is "l" (32 bits);
 * - %e and %g write an exponent of three digits;
 * - %p writes eight upper case hex digits;
 * - a double is first rounded to 17 significant digits and then to the
 *   precision, both times with a tie going away from zero;
 * - an infinity is "1.#INF", a NaN "1.#QNAN" or "1.#IND", cut and rounded
 *   as if the letters were digits ("1.$" at precision 1);
 * - %s of a null pointer writes "(null)";
 * - a letter that is no conversion is written as it is.
 *
 * No floating-point arithmetic is used: the digits of a double come from
 * whole-number arithmetic on its bits.
 */
#include <stdlib.h>
#include <string.h>

#include "tacrt_int.h"

/* ---- the digits of a double ---- */

/* Enough 32-bit words for 2^52 * 5^1074 and for 2^1024. */
#define BIG_WORDS 84

typedef struct {
    uint32_t w[BIG_WORDS];  /* least significant first */
    int n;                  /* words in use */
} bignum;

static void big_mul_small(bignum *b, uint32_t factor)
{
    uint64_t carry = 0;

    for (int i = 0; i < b->n; i++) {
        uint64_t v = (uint64_t)b->w[i] * factor + carry;
        b->w[i] = (uint32_t)v;
        carry = v >> 32;
    }
    if (carry != 0 && b->n < BIG_WORDS)
        b->w[b->n++] = (uint32_t)carry;
}

static void big_shift_left(bignum *b, int bits)
{
    int words = bits / 32, rest = bits % 32;

    if (rest != 0) {
        uint32_t carry = 0;
        for (int i = 0; i < b->n; i++) {
            uint32_t v = b->w[i];
            b->w[i] = (v << rest) | carry;
            carry = v >> (32 - rest);
        }
        if (carry != 0 && b->n < BIG_WORDS)
            b->w[b->n++] = carry;
    }
    if (words != 0) {
        for (int i = b->n - 1; i >= 0; i--)
            b->w[i + words] = b->w[i];
        for (int i = 0; i < words; i++)
            b->w[i] = 0;
        b->n += words;
    }
}

/* Divides by 10^9 and returns the remainder. */
static uint32_t big_div_billion(bignum *b)
{
    uint64_t rem = 0;

    for (int i = b->n - 1; i >= 0; i--) {
        uint64_t v = (rem << 32) | b->w[i];
        b->w[i] = (uint32_t)(v / 1000000000u);
        rem = v % 1000000000u;
    }
    while (b->n > 0 && b->w[b->n - 1] == 0)
        b->n--;
    return (uint32_t)rem;
}

void tacrt_digits17(double value, char digits[18], int *point, int *negative, int *kind)
{
    /* 2^1023 has 308 digits, the smallest number 767 after its zeros. */
    static const int max_digits = 800;
    uint64_t bits, mantissa;
    int exponent, count = 0, shift10 = 0;
    bignum big;
    char *all;

    memcpy(&bits, &value, sizeof bits);
    *negative = (int)(bits >> 63);
    exponent = (int)((bits >> 52) & 0x7ff);
    mantissa = bits & 0xfffffffffffffULL;
    *kind = 0;
    if (exponent == 0x7ff) {
        if (mantissa == 0)
            *kind = 1;
        else if (!(mantissa & 0x8000000000000ULL))
            *kind = 4;
        else if (*negative && mantissa == 0x8000000000000ULL)
            *kind = 3;
        else
            *kind = 2;
        return;
    }
    if (exponent == 0 && mantissa == 0) {
        memset(digits, '0', 17);
        digits[17] = 0;
        *point = 1;
        return;
    }
    if (exponent == 0)
        exponent = 1;
    else
        mantissa |= 0x10000000000000ULL;
    exponent -= 1075;   /* the value is mantissa * 2^exponent */

    big.w[0] = (uint32_t)mantissa;
    big.w[1] = (uint32_t)(mantissa >> 32);
    big.n = big.w[1] != 0 ? 2 : 1;
    if (exponent >= 0) {
        big_shift_left(&big, exponent);
    } else {
        /* mantissa / 2^k is mantissa * 5^k / 10^k. */
        int k = -exponent;
        for (; k >= 13; k -= 13)
            big_mul_small(&big, 1220703125u);   /* 5^13 */
        for (; k > 0; k--)
            big_mul_small(&big, 5);
        shift10 = exponent;
    }

    /* All decimal digits of the whole number, the last one first. */
    all = malloc((size_t)max_digits);
    if (all == NULL) {
        memset(digits, '0', 17);
        digits[17] = 0;
        *point = 1;
        return;
    }
    while (big.n > 0 && count + 9 <= max_digits) {
        uint32_t chunk = big_div_billion(&big);
        for (int i = 0; i < 9; i++) {
            all[count++] = (char)('0' + chunk % 10);
            chunk /= 10;
        }
    }
    while (count > 1 && all[count - 1] == '0')
        count--;

    /* The first 17, then round on the 18th: 5 or more goes up. */
    for (int i = 0; i < 17; i++)
        digits[i] = i < count ? all[count - 1 - i] : '0';
    digits[17] = 0;
    *point = count + shift10;
    if (count > 17 && all[count - 18] >= '5') {
        int i = 16;
        while (i >= 0 && digits[i] == '9')
            digits[i--] = '0';
        if (i >= 0) {
            digits[i]++;
        } else {
            digits[0] = '1';
            (*point)++;
        }
    }
    free(all);
}

/* ---- sinks ---- */

static void sink_put(tacrt_sink *sink, const char *text, size_t length)
{
    if (length > 0)
        sink->write(sink, text, length);
}

static void sink_fill(tacrt_sink *sink, char c, int count)
{
    char block[32];

    memset(block, c, sizeof block);
    while (count > 0) {
        int n = count < (int)sizeof block ? count : (int)sizeof block;
        sink->write(sink, block, (size_t)n);
        count -= n;
    }
}

/* ---- one conversion ---- */

#define F_LEFT 0x01
#define F_PLUS 0x02
#define F_SPACE 0x04
#define F_ALT 0x08
#define F_ZERO 0x10
#define F_SHORT 0x20
#define F_LONG 0x40
#define F_I64 0x80
#define F_WIDE 0x100

/* Writes prefix and body with the padding that width and flags ask for. */
static int emit_field(tacrt_sink *sink, int flags, int width, const char *prefix, int prefix_len,
                      int zeros, const char *body, int body_len)
{
    int total = prefix_len + zeros + body_len;
    int pad = width > total ? width - total : 0;

    if (!(flags & (F_LEFT | F_ZERO)))
        sink_fill(sink, ' ', pad);
    sink_put(sink, prefix, (size_t)prefix_len);
    if ((flags & F_ZERO) && !(flags & F_LEFT))
        sink_fill(sink, '0', pad);
    sink_fill(sink, '0', zeros);
    sink_put(sink, body, (size_t)body_len);
    if (flags & F_LEFT)
        sink_fill(sink, ' ', pad);
    return total + pad;
}

static int emit_integer(tacrt_sink *sink, int flags, int width, int precision, uint64_t value,
                        int negative, int radix, int upper, int is_signed)
{
    const char *set = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    char text[24], prefix[3];
    int len = 0, prefix_len = 0, zeros;

    if (precision >= 0)
        flags &= ~F_ZERO;
    else
        precision = 1;
    while (value != 0) {
        text[sizeof text - 1 - len++] = set[value % (unsigned)radix];
        value /= (unsigned)radix;
    }
    zeros = precision > len ? precision - len : 0;
    if (is_signed) {
        if (negative)
            prefix[prefix_len++] = '-';
        else if (flags & F_PLUS)
            prefix[prefix_len++] = '+';
        else if (flags & F_SPACE)
            prefix[prefix_len++] = ' ';
    } else if (flags & F_ALT) {
        if (radix == 16 && len > 0) {
            prefix[prefix_len++] = '0';
            prefix[prefix_len++] = upper ? 'X' : 'x';
        } else if (radix == 8 && zeros == 0) {
            /* An octal number gets one leading 0. */
            zeros = 1;
        }
    }
    return emit_field(sink, flags, width, prefix, prefix_len, zeros,
                      text + sizeof text - len, len);
}

/*
 * The digit at position i of a digit string of length n: positions past
 * the end are '0'.
 */
static char digit_at(const char *digits, int n, int i)
{
    return (i >= 0 && i < n) ? digits[i] : '0';
}

/*
 * Rounds a digit string to its first keep characters: up when the next
 * character is '5' or above. The letters of "1#INF" count as digits
 * above '5', and a letter goes up to the next character. Returns 1 when
 * the rounding carried out of the first digit: the string is then "1"
 * followed by zeros and the caller moves the point.
 */
static int round_digits(char *digits, int n, int keep)
{
    int i;

    if (keep < 0 || keep >= n)
        return 0;
    if (digits[keep] < '5') {
        memset(digits + keep, '0', (size_t)(n - keep));
        return 0;
    }
    memset(digits + keep, '0', (size_t)(n - keep));
    i = keep - 1;
    while (i >= 0 && digits[i] == '9')
        digits[i--] = '0';
    if (i >= 0) {
        digits[i]++;
        return 0;
    }
    digits[0] = '1';
    return 1;
}

static int emit_double(tacrt_sink *sink, int flags, int width, int precision, char conv, double value)
{
    char digits[20], prefix[1], small[400], *body = small;
    int n = 17, point, negative, kind, prefix_len = 0, len = 0, result;
    int upper = (conv == 'E' || conv == 'G');
    int style = (conv == 'f') ? 'f' : (conv == 'e' || conv == 'E') ? 'e' : 'g';
    int strip = 0, all_zero;

    if (precision < 0)
        precision = 6;
    if (style == 'g' && precision == 0)
        precision = 1;

    tacrt_digits17(value, digits, &point, &negative, &kind);
    if (kind != 0) {
        static const char *const names[] = {"", "1#INF", "1#QNAN", "1#IND", "1#SNAN"};
        strcpy(digits, names[kind]);
        n = (int)strlen(digits);
        point = 1;
    }
    all_zero = (kind == 0 && strspn(digits, "0") == 17);
    /* Zero has no sign of its own; a small negative number keeps its '-'. */
    if (negative && !all_zero)
        prefix[prefix_len++] = '-';
    else if (flags & F_PLUS)
        prefix[prefix_len++] = '+';
    else if (flags & F_SPACE)
        prefix[prefix_len++] = ' ';

    if (style == 'g') {
        /* The exponent that %e would write at this precision decides. */
        char probe[20];
        int probe_point = point;

        memcpy(probe, digits, sizeof probe);
        if (round_digits(probe, n, precision))
            probe_point++;
        if (all_zero)
            probe_point = 1;
        if (probe_point - 1 < -4 || probe_point - 1 >= precision) {
            style = 'e';
            precision -= 1;
        } else {
            style = 'f';
            precision -= probe_point;
        }
        strip = !(flags & F_ALT);
    }

    if (style == 'f') {
        int whole = point > 0 ? point : 1;
        size_t need = (size_t)whole + (size_t)precision + 3;

        if (round_digits(digits, n, point + precision)) {
            point++;
            whole = point > 0 ? point : 1;
            need++;
        } else if (point + precision < 0) {
            memset(digits, '0', (size_t)n);
        }
        if (need > sizeof small) {
            body = malloc(need);
            if (body == NULL)
                return 0;
        }
        if (point <= 0) {
            body[len++] = '0';
        } else {
            for (int i = 0; i < point; i++)
                body[len++] = digit_at(digits, n, i);
        }
        if (precision > 0 || (flags & F_ALT))
            body[len++] = '.';
        for (int i = 0; i < precision; i++)
            body[len++] = digit_at(digits, n, point + i);
    } else {
        int exponent;

        if (round_digits(digits, n, precision + 1))
            point++;
        exponent = all_zero ? 0 : point - 1;
        if ((size_t)precision + 12 > sizeof small) {
            body = malloc((size_t)precision + 12);
            if (body == NULL)
                return 0;
        }
        body[len++] = digits[0];
        if (precision > 0 || (flags & F_ALT))
            body[len++] = '.';
        for (int i = 1; i <= precision; i++)
            body[len++] = digit_at(digits, n, i);
        if (strip) {
            while (len > 0 && body[len - 1] == '0')
                len--;
            if (len > 0 && body[len - 1] == '.')
                len--;
            strip = 0;
        }
        body[len++] = upper ? 'E' : 'e';
        body[len++] = exponent < 0 ? '-' : '+';
        if (exponent < 0)
            exponent = -exponent;
        body[len++] = (char)('0' + exponent / 100);
        body[len++] = (char)('0' + exponent / 10 % 10);
        body[len++] = (char)('0' + exponent % 10);
    }
    if (strip && memchr(body, '.', (size_t)len) != NULL) {
        while (len > 0 && body[len - 1] == '0')
            len--;
        if (len > 0 && body[len - 1] == '.')
            len--;
    }
    result = emit_field(sink, flags, width, prefix, prefix_len, 0, body, len);
    if (body != small)
        free(body);
    return result;
}

static int emit_wide_string(tacrt_sink *sink, int flags, int width, int precision, const tacrt_wchar *s)
{
    char small[128], *body = small;
    int len = 0, result;

    if (s == NULL)
        return emit_field(sink, flags & ~F_ZERO, width, "", 0, 0, "(null)",
                          precision >= 0 && precision < 6 ? precision : 6);
    while (s[len] != 0 && (precision < 0 || len < precision))
        len++;
    if ((size_t)len > sizeof small) {
        body = malloc((size_t)len);
        if (body == NULL)
            return 0;
    }
    for (int i = 0; i < len; i++)
        body[i] = s[i] < 256 ? (char)s[i] : '?';
    result = emit_field(sink, flags, width, "", 0, 0, body, len);
    if (body != small)
        free(body);
    return result;
}

int tacrt_format(tacrt_sink *sink, const char *fmt, va_list args)
{
    int count = 0;

    while (*fmt) {
        const char *run = fmt;
        int flags = 0, width = 0, precision = -1;
        char conv;

        while (*fmt && *fmt != '%')
            fmt++;
        sink_put(sink, run, (size_t)(fmt - run));
        count += (int)(fmt - run);
        if (*fmt == 0)
            break;
        fmt++;

        for (;; fmt++) {
            if (*fmt == '-')
                flags |= F_LEFT;
            else if (*fmt == '+')
                flags |= F_PLUS;
            else if (*fmt == ' ')
                flags |= F_SPACE;
            else if (*fmt == '#')
                flags |= F_ALT;
            else if (*fmt == '0')
                flags |= F_ZERO;
            else
                break;
        }
        if (*fmt == '*') {
            width = va_arg(args, int);
            if (width < 0) {
                flags |= F_LEFT;
                width = -width;
            }
            fmt++;
        } else {
            while (*fmt >= '0' && *fmt <= '9')
                width = width * 10 + (*fmt++ - '0');
        }
        if (*fmt == '.') {
            fmt++;
            precision = 0;
            if (*fmt == '*') {
                precision = va_arg(args, int);
                if (precision < 0)
                    precision = -1;
                fmt++;
            } else {
                while (*fmt >= '0' && *fmt <= '9')
                    precision = precision * 10 + (*fmt++ - '0');
            }
        }
        for (;; fmt++) {
            if (*fmt == 'h')
                flags |= F_SHORT;
            else if (*fmt == 'l')
                flags |= F_LONG;
            else if (*fmt == 'w')
                flags |= F_WIDE;
            else if (*fmt == 'I' && fmt[1] == '6' && fmt[2] == '4') {
                flags |= F_I64;
                fmt += 2;
            } else if (*fmt != 'L' && *fmt != 'N' && *fmt != 'F')
                break;
        }
        conv = *fmt;
        if (conv == 0)
            break;
        fmt++;

        switch (conv) {
        case 'd':
        case 'i': {
            int64_t v;
            if (flags & F_I64)
                v = va_arg(args, int64_t);
            else if (flags & F_SHORT)
                v = (int16_t)va_arg(args, int);
            else
                v = va_arg(args, int32_t);
            count += emit_integer(sink, flags, width, precision,
                                  v < 0 ? (uint64_t)0 - (uint64_t)v : (uint64_t)v, v < 0, 10, 0, 1);
            break;
        }
        case 'u':
        case 'o':
        case 'x':
        case 'X': {
            uint64_t v;
            if (flags & F_I64)
                v = va_arg(args, uint64_t);
            else if (flags & F_SHORT)
                v = (uint16_t)va_arg(args, unsigned);
            else
                v = va_arg(args, uint32_t);
            count += emit_integer(sink, flags, width, precision, v, 0,
                                  conv == 'o' ? 8 : conv == 'u' ? 10 : 16, conv == 'X', 0);
            break;
        }
        case 'p': {
            uint32_t v = (uint32_t)(uintptr_t)va_arg(args, void *);
            count += emit_integer(sink, flags & ~F_ALT, width, 8, v, 0, 16, 1, 0);
            break;
        }
        case 'c':
        case 'C': {
            int wide = (conv == 'C') ? !(flags & F_SHORT) : (flags & (F_LONG | F_WIDE)) != 0;
            int v = va_arg(args, int);
            char c = (wide && (v & 0xffff) > 255) ? '?' : (char)v;
            count += emit_field(sink, flags, width, "", 0, 0, &c, 1);
            break;
        }
        case 's':
        case 'S': {
            int wide = (conv == 'S') ? !(flags & F_SHORT) : (flags & (F_LONG | F_WIDE)) != 0;
            if (wide) {
                count += emit_wide_string(sink, flags, width, precision,
                                          va_arg(args, const tacrt_wchar *));
            } else {
                const char *s = va_arg(args, const char *);
                size_t len = 0;
                if (s == NULL)
                    s = "(null)";
                while ((precision < 0 || len < (size_t)precision) && s[len] != 0)
                    len++;
                count += emit_field(sink, flags, width, "", 0, 0, s, (int)len);
            }
            break;
        }
        case 'e':
        case 'E':
        case 'f':
        case 'g':
        case 'G':
            count += emit_double(sink, flags, width, precision, conv, va_arg(args, double));
            break;
        case 'n':
            if (flags & F_SHORT)
                *va_arg(args, int16_t *) = (int16_t)count;
            else
                *va_arg(args, int32_t *) = count;
            break;
        default:
            /* Not a conversion: the letter itself, '%' among them. */
            sink_put(sink, &conv, 1);
            count++;
            break;
        }
    }
    return count;
}

/* ---- the buffer forms ---- */

static void write_unbounded(tacrt_sink *sink, const char *text, size_t length)
{
    memcpy(sink->buf, text, length);
    sink->buf += length;
}

static void write_bounded(tacrt_sink *sink, const char *text, size_t length)
{
    if (length > sink->room) {
        length = sink->room;
        sink->overflow = 1;
    }
    memcpy(sink->buf, text, length);
    sink->buf += length;
    sink->room -= length;
}

int tacrt_vsprintf(char *buf, const char *fmt, va_list args)
{
    tacrt_sink sink = {.write = write_unbounded, .buf = buf};
    int count = tacrt_format(&sink, fmt, args);

    *sink.buf = 0;
    return count;
}

int tacrt_sprintf(char *buf, const char *fmt, ...)
{
    va_list args;
    int count;

    va_start(args, fmt);
    count = tacrt_vsprintf(buf, fmt, args);
    va_end(args);
    return count;
}

/*
 * The terminator is written only when there is room after the text. When
 * the text does not fit, the buffer is full and the result is -1.
 */
int tacrt_vsnprintf(char *buf, size_t size, const char *fmt, va_list args)
{
    tacrt_sink sink = {.write = write_bounded, .buf = buf, .room = size};
    int count = tacrt_format(&sink, fmt, args);

    if (sink.overflow)
        return -1;
    if (sink.room > 0)
        *sink.buf = 0;
    return count;
}

int tacrt_snprintf(char *buf, size_t size, const char *fmt, ...)
{
    va_list args;
    int count;

    va_start(args, fmt);
    count = tacrt_vsnprintf(buf, size, fmt, args);
    va_end(args);
    return count;
}
