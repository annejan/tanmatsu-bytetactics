/* SPDX-License-Identifier: MIT */
/*
 * Text to a floating-point number for the game: atof, strtod and the %f
 * of sscanf, with the results of the 1997 Microsoft runtime. They are not
 * always the correctly rounded value.
 *
 * Written from the rules in the fork's tests/runtime/vectors/README.md
 * ("Text to a number"):
 * 1. Up to 25 significant digits are read; a 25th digit is dropped after
 *    it may have raised the 24th.
 * 2. The digits make a whole number D with a mantissa of 80 bits.
 * 3. D is multiplied by one power of ten for each base-8 digit of the
 *    decimal exponent. A power is rounded to 80 bits. The multiplication
 *    drops the low partial products.
 * 4. The 80-bit result is rounded to 53 or 24 bits by a rule that does
 *    not look at the second dropped bit.
 *
 * All of it is whole-number arithmetic, so the result is the same on
 * every CPU.
 */
#include <stdlib.h>
#include <string.h>

#include "tacrt_int.h"

/* An 80-bit mantissa, lowest word first, and a biased exponent: the top
 * bit of the mantissa is worth 2^(exponent - 16383). */
typedef struct {
    uint16_t m[5];
    int exponent;
} ext80;

#define BIAS 16383
#define EXP_INF 32767

/* ---- powers of ten, rounded to nearest at 80 bits ---- */

/* 10^4096 has 13607 bits. */
#define POW_WORDS 428

static int big_bits(const uint32_t *w, int n)
{
    int bits = n * 32;
    uint32_t top = w[n - 1];

    while (!(top & 0x80000000u)) {
        top <<= 1;
        bits--;
    }
    return bits;
}

static int big_bit(const uint32_t *w, int index)
{
    return index < 0 ? 0 : (int)((w[index / 32] >> (index % 32)) & 1);
}

/* 10^power, or 10^-power, as an ext80. Returns 0 when memory ran out. */
static int power_of_ten(int power, int negative, ext80 *out)
{
    uint32_t *b = calloc(2 * (POW_WORDS + 1), sizeof *b);
    uint32_t *r = b + POW_WORDS + 1;
    uint32_t q[3] = {0, 0, 0};
    int n = 1, length, carry_out = 0;

    if (b == NULL)
        return 0;
    b[0] = 1;
    for (int left = power; left > 0;) {
        uint32_t factor = 1;
        uint64_t carry = 0;

        for (int i = 0; i < 9 && left > 0; i++, left--)
            factor *= 10;
        for (int i = 0; i < n; i++) {
            uint64_t v = (uint64_t)b[i] * factor + carry;
            b[i] = (uint32_t)v;
            carry = v >> 32;
        }
        if (carry != 0)
            b[n++] = (uint32_t)carry;
    }
    length = big_bits(b, n);

    if (!negative) {
        /* The top 80 bits, then the bit after them and the rest. */
        int round = big_bit(b, length - 81), sticky = 0;

        for (int i = 0; i < 80; i++)
            if (big_bit(b, length - 80 + i))
                q[i / 32] |= 1u << (i % 32);
        for (int i = 0; i < length - 81 && !sticky; i++)
            sticky = big_bit(b, i);
        if (round && (sticky || (q[0] & 1)))
            carry_out = 1;
        out->exponent = BIAS + length - 1;
    } else {
        /* 81 bits of 2^(length + 80) / b: the last one is the round bit. */
        r[(length - 1) / 32] = 1u << ((length - 1) % 32);
        for (int step = 0; step < 81; step++) {
            int ge = 1;
            uint32_t carry = 0;

            for (int i = 0; i <= n; i++) {
                uint32_t v = r[i];
                r[i] = (v << 1) | carry;
                carry = v >> 31;
            }
            for (int i = n; i >= 0; i--) {
                uint32_t bi = i < n ? b[i] : 0;
                if (r[i] != bi) {
                    ge = r[i] > bi;
                    break;
                }
            }
            q[2] = (q[2] << 1) | (q[1] >> 31);
            q[1] = (q[1] << 1) | (q[0] >> 31);
            q[0] <<= 1;
            if (ge) {
                uint32_t borrow = 0;
                for (int i = 0; i <= n; i++) {
                    uint32_t bi = i < n ? b[i] : 0;
                    uint64_t v = (uint64_t)r[i] - bi - borrow;
                    r[i] = (uint32_t)v;
                    borrow = (uint32_t)(v >> 63);
                }
                q[0] |= 1;
            }
        }
        /* The division is never exact, so a set round bit is above half. */
        carry_out = (int)(q[0] & 1);
        q[0] = (q[0] >> 1) | (q[1] << 31);
        q[1] = (q[1] >> 1) | (q[2] << 31);
        q[2] >>= 1;
        out->exponent = BIAS - length;
    }
    if (carry_out) {
        if (++q[0] == 0 && ++q[1] == 0)
            ++q[2];
        if (q[2] & 0x10000u) {
            /* All ones went to a power of two. */
            q[2] = 0x8000u;
            out->exponent++;
        }
    }
    out->m[0] = (uint16_t)q[0];
    out->m[1] = (uint16_t)(q[0] >> 16);
    out->m[2] = (uint16_t)q[1];
    out->m[3] = (uint16_t)(q[1] >> 16);
    out->m[4] = (uint16_t)q[2];
    free(b);
    return 1;
}

/* The factor for base-8 digit d (1 to 7) at place g (0 to 4). */
static int factor_for(int g, int d, int negative, ext80 *out)
{
    static ext80 cache[2][5][8];
    static unsigned char have[2][5][8];
    int power = d;

    if (!have[negative][g][d]) {
        ext80 value;

        for (int i = 0; i < g; i++)
            power *= 8;
        if (!power_of_ten(power, negative, &value))
            return 0;
        cache[negative][g][d] = value;
        have[negative][g][d] = 1;
    }
    *out = cache[negative][g][d];
    return 1;
}

/* ---- the multiplication ---- */

static void set_infinite(ext80 *x)
{
    memset(x->m, 0, sizeof x->m);
    x->m[4] = 0x8000;
    x->exponent = EXP_INF;
}

static void set_zero(ext80 *x)
{
    memset(x->m, 0, sizeof x->m);
    x->exponent = 0;
}

static int mantissa_is_zero(const ext80 *x)
{
    return (x->m[0] | x->m[1] | x->m[2] | x->m[3] | x->m[4]) == 0;
}

/* x = x * y. */
static void multiply(ext80 *x, const ext80 *y)
{
    uint16_t a[7] = {0};
    int sum = x->exponent + y->exponent, exponent, lost = 0;

    if (x->exponent == EXP_INF || y->exponent == EXP_INF || sum > 49149) {
        set_infinite(x);
        return;
    }
    if (sum <= 16319) {
        set_zero(x);
        return;
    }
    if (x->exponent == 0) {
        sum++;
        if (mantissa_is_zero(x)) {
            set_zero(x);
            return;
        }
    }
    if (y->exponent == 0) {
        sum++;
        if (mantissa_is_zero(y)) {
            set_zero(x);
            return;
        }
    }

    /* Only the partial products that reach the top six words. */
    for (int i = 0; i <= 4; i++) {
        for (int j = 0; j <= 4 - i; j++) {
            uint32_t product = (uint32_t)x->m[i + j] * y->m[4 - j];
            uint32_t at = ((uint32_t)a[i + 1] << 16) | a[i];
            uint32_t total = at + product;

            a[i] = (uint16_t)total;
            a[i + 1] = (uint16_t)(total >> 16);
            if (total < at)
                a[i + 2]++;     /* wraps, and carries no further */
        }
    }

    exponent = sum - 16382;
    while (exponent > 0 && !(a[5] & 0x8000)) {
        for (int i = 5; i > 0; i--)
            a[i] = (uint16_t)((a[i] << 1) | (a[i - 1] >> 15));
        a[0] = (uint16_t)(a[0] << 1);
        exponent--;
    }
    if (exponent <= 0) {
        exponent--;
        while (exponent < 0) {
            lost |= a[0] & 1;
            for (int i = 0; i < 5; i++)
                a[i] = (uint16_t)((a[i] >> 1) | (a[i + 1] << 15));
            a[5] >>= 1;
            exponent++;
        }
        if (lost)
            a[0] |= 1;
    }

    if (a[0] > 0x8000 || (a[0] == 0x8000 && (a[1] & 1))) {
        int i = 1;

        while (i <= 5 && ++a[i] == 0)
            i++;
        if (i > 5) {
            a[5] = 0x8000;
            exponent++;
        }
    }
    if (exponent >= EXP_INF) {
        set_infinite(x);
        return;
    }
    memcpy(x->m, a + 1, sizeof x->m);
    x->exponent = exponent;
}

/* ---- reading the text ---- */

#define KEEP 25

typedef struct {
    int negative;
    int found;          /* a number was there */
    int zero;           /* its digits are all zero */
    ext80 value;        /* else: its value before the last rounding */
    const char *end;    /* the first byte after the number */
} parsed;

static void parse(const char *text, parsed *out)
{
    const char *p = text, *mark;
    unsigned char digits[KEEP];
    int kept = 0, power = 0, any = 0, exponent = 0;
    uint32_t d[3] = {0, 0, 0};
    int length;

    memset(out, 0, sizeof *out);
    out->end = text;
    out->zero = 1;
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')
        p++;
    if (*p == '+' || *p == '-')
        out->negative = (*p++ == '-');

    for (; *p >= '0' && *p <= '9'; p++) {
        any = 1;
        if (kept == 0 && *p == '0')
            continue;
        if (kept < KEEP)
            digits[kept++] = (unsigned char)(*p - '0');
        else
            power++;
    }
    if (*p == '.') {
        const char *q = p + 1;

        for (; *q >= '0' && *q <= '9'; q++) {
            any = 1;
            if (kept == 0 && *q == '0') {
                power--;
                continue;
            }
            if (kept < KEEP) {
                digits[kept++] = (unsigned char)(*q - '0');
                power--;
            }
        }
        /* A point with no digit on either side is not part of a number. */
        if (any)
            p = q;
    }
    if (!any) {
        out->negative = 0;
        return;
    }
    out->found = 1;
    mark = p;
    if (*p == 'e' || *p == 'E' || *p == 'd' || *p == 'D') {
        const char *q = p + 1;
        int minus = 0;

        if (*q == '+' || *q == '-')
            minus = (*q++ == '-');
        if (*q >= '0' && *q <= '9') {
            for (; *q >= '0' && *q <= '9'; q++)
                if (exponent <= 5200)
                    exponent = exponent * 10 + (*q - '0');
            if (exponent > 5200)
                exponent = 5201;
            if (minus)
                exponent = -exponent;
            mark = q;
        }
    }
    out->end = mark;

    if (kept == KEEP) {
        if (digits[KEEP - 2] >= 5)
            digits[KEEP - 2]++;     /* may become 10 */
        kept--;
        power++;
    }
    while (kept > 0 && digits[kept - 1] == 0) {
        kept--;
        power++;
    }
    if (kept == 0)
        return;
    out->zero = 0;
    power += exponent;
    if (power > 5200) {
        set_infinite(&out->value);
        return;
    }
    if (power < -5200) {
        set_zero(&out->value);
        return;
    }

    /* D in 96 bits, then with its top bit at bit 79. */
    for (int i = 0; i < kept; i++) {
        uint64_t carry = digits[i];
        for (int k = 0; k < 3; k++) {
            uint64_t v = (uint64_t)d[k] * 10 + carry;
            d[k] = (uint32_t)v;
            carry = v >> 32;
        }
    }
    length = d[2] ? big_bits(d, 3) : d[1] ? big_bits(d, 2) : big_bits(d, 1);
    for (int shift = 80 - length; shift > 0; shift--) {
        d[2] = (d[2] << 1) | (d[1] >> 31);
        d[1] = (d[1] << 1) | (d[0] >> 31);
        d[0] <<= 1;
    }
    out->value.m[0] = (uint16_t)d[0];
    out->value.m[1] = (uint16_t)(d[0] >> 16);
    out->value.m[2] = (uint16_t)d[1];
    out->value.m[3] = (uint16_t)(d[1] >> 16);
    out->value.m[4] = (uint16_t)d[2];
    out->value.exponent = BIAS + length - 1;

    {
        int negative = power < 0;
        unsigned rest = (unsigned)(negative ? -power : power);

        for (int g = 0; rest != 0; g++, rest >>= 3) {
            ext80 factor;

            if ((rest & 7) == 0)
                continue;
            if (!factor_for(g, (int)(rest & 7), negative, &factor)) {
                set_zero(&out->value);
                return;
            }
            multiply(&out->value, &factor);
        }
    }
}

/* ---- rounding to float or double ---- */

/* A bit of a 96-bit word, counted from the top. */
static int word_bit(const uint16_t w[6], int index)
{
    return (w[5 - index / 16] >> (15 - index % 16)) & 1;
}

/*
 * The top n bits of a 96-bit word, plus one when the first dropped bit is
 * set and any dropped bit from the third on is set.
 */
static uint64_t round_top(const uint16_t w[6], int n)
{
    uint64_t top = 0;
    int up = 0;

    for (int i = 0; i < n; i++)
        top = (top << 1) | (unsigned)word_bit(w, i);
    if (word_bit(w, n)) {
        for (int i = n + 2; i < 96 && !up; i++)
            up = word_bit(w, i);
    }
    return top + (unsigned)up;
}

/*
 * The bits of the target: n is 53 or 24, emax 1023 or 127. Returns the
 * fraction and exponent fields, without the sign.
 */
static uint64_t to_target(const ext80 *x, int n, int emax, int *range_error)
{
    uint16_t w[6];
    uint64_t top;
    int e = x->exponent - BIAS;
    uint64_t one = (uint64_t)1 << (n - 1);

    *range_error = 0;
    if (x->exponent == 0) {
        *range_error = 1;
        return 0;
    }
    if (x->exponent == EXP_INF) {
        *range_error = 1;
        return (uint64_t)(2 * emax + 1) << (n - 1);
    }
    w[0] = 0;
    memcpy(w + 1, x->m, sizeof x->m);
    top = round_top(w, n);
    if (top == one << 1) {
        top = one;
        e++;
    }
    if (e > emax) {
        *range_error = 1;
        return (uint64_t)(2 * emax + 1) << (n - 1);
    }
    if (e >= 1 - emax)
        return ((uint64_t)(e + emax) << (n - 1)) | (top & (one - 1));
    if (e < 1 - emax - n - 1) {
        *range_error = 1;
        return 0;
    }
    /* A denormal: shift, round again, and drop the last bit. */
    for (int shift = -emax - e; shift > 0; shift--) {
        for (int i = 0; i < 5; i++)
            w[i] = (uint16_t)((w[i] >> 1) | (w[i + 1] << 15));
        w[5] >>= 1;
    }
    top = round_top(w, n) & ((one << 1) - 1);
    return top >> 1;
}

static double finish_double(const parsed *p, int *range_error)
{
    uint64_t bits = 0;
    double result;

    *range_error = 0;
    if (!p->zero)
        bits = to_target(&p->value, 53, 1023, range_error);
    if (p->negative)
        bits |= (uint64_t)1 << 63;
    memcpy(&result, &bits, sizeof result);
    return result;
}

double tacrt_strtod(const char *text, char **end)
{
    const char *p = text;
    parsed number;
    int range_error;
    double result;

    while (tacrt_isspace((unsigned char)*p))
        p++;
    parse(p, &number);
    if (end != NULL)
        *end = (char *)(number.found ? number.end : text);
    result = finish_double(&number, &range_error);
    if (range_error)
        *tacrt_errno() = TACRT_ERANGE;
    return result;
}

double tacrt_atof(const char *text)
{
    const char *p = text;
    parsed number;
    int range_error;

    while (tacrt_isspace((unsigned char)*p))
        p++;
    parse(p, &number);
    return finish_double(&number, &range_error);
}

/* The float of a number text, rounded once, from the 80-bit value. */
float tacrt_text_to_float(const char *text)
{
    parsed number;
    uint32_t bits = 0;
    int range_error;
    float result;

    parse(text, &number);
    if (!number.zero)
        bits = (uint32_t)to_target(&number.value, 24, 127, &range_error);
    if (number.negative)
        bits |= 0x80000000u;
    memcpy(&result, &bits, sizeof result);
    return result;
}
