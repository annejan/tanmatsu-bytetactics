/* SPDX-License-Identifier: MIT */
/*
 * Mathematics and the floating-point control word for the game.
 *
 * The 1997 program computes on the x87 at 53-bit precision. tacrt_init
 * sets that mode on x86, and _control87 reports it in the Microsoft bit
 * layout. _hypot and acos follow the steps of the 1997 runtime (the
 * fork's tests/runtime/vectors/README.md states them); on x86 they use
 * the x87 with a 64-bit mantissa where the original did. The other
 * functions are the platform's.
 */
#include <math.h>
#include <string.h>

#include "tacrt_int.h"

/* ---- the control word, Microsoft layout ---- */

#define MS_EM_ALL 0x0008001fu
#define MS_EM_DENORMAL 0x00080000u
#define MS_RC 0x00000300u
#define MS_PC 0x00030000u
#define MS_PC_53 0x00010000u
#define MS_PC_24 0x00020000u
#define MS_IC 0x00040000u
#define MS_DEFAULT 0x0009001fu

/* What the game asked for. The CPU gets the precision and rounding only. */
static unsigned fp_control = MS_DEFAULT;

#if defined(__i386__)

static unsigned short x87_get(void)
{
    unsigned short cw;

    __asm__ volatile("fnstcw %0" : "=m"(cw));
    return cw;
}

static void x87_set(unsigned short cw)
{
    __asm__ volatile("fldcw %0" : : "m"(cw));
}

/* Precision and rounding of the x87, as Microsoft bits. */
static unsigned x87_mode(void)
{
    unsigned short cw = x87_get();
    unsigned ms = ((unsigned)cw & 0x0c00u) >> 2;

    switch (cw & 0x0300) {
    case 0x0000: ms |= MS_PC_24; break;
    case 0x0200: ms |= MS_PC_53; break;
    default: break;
    }
    return ms;
}

/* Every exception stays masked on the CPU. */
static void x87_apply(unsigned ms)
{
    unsigned short cw = 0x003f | 0x0040;

    cw |= (unsigned short)((ms & MS_RC) << 2);
    if ((ms & MS_PC) == MS_PC_53)
        cw |= 0x0200;
    else if ((ms & MS_PC) != MS_PC_24)
        cw |= 0x0300;
    x87_set(cw);
}

#endif

unsigned tacrt_control87(unsigned value, unsigned mask)
{
#if defined(__i386__)
    /* Game code may have loaded the x87 control word itself. */
    fp_control = (fp_control & ~(MS_RC | MS_PC)) | x87_mode();
#endif
    if (mask != 0) {
        fp_control = (fp_control & ~mask) | (value & mask);
        fp_control &= MS_EM_ALL | MS_RC | MS_PC | MS_IC;
#if defined(__i386__)
        x87_apply(fp_control);
#endif
    }
    return fp_control;
}

unsigned tacrt_controlfp(unsigned value, unsigned mask)
{
    return tacrt_control87(value, mask & ~MS_EM_DENORMAL);
}

/* The status flags, read and cleared. */
unsigned tacrt_clearfp(void)
{
    unsigned ms = 0;
#if defined(__i386__)
    unsigned short sw;

    __asm__ volatile("fnstsw %0" : "=m"(sw));
    __asm__ volatile("fnclex");
    if (sw & 0x01) ms |= 0x10;      /* invalid */
    if (sw & 0x02) ms |= 0x80000;   /* denormal */
    if (sw & 0x04) ms |= 0x08;      /* zero divide */
    if (sw & 0x08) ms |= 0x04;      /* overflow */
    if (sw & 0x10) ms |= 0x02;      /* underflow */
    if (sw & 0x20) ms |= 0x01;      /* inexact */
#endif
    return ms;
}

unsigned tacrt_statusfp(void)
{
    unsigned ms = 0;
#if defined(__i386__)
    unsigned short sw;

    __asm__ volatile("fnstsw %0" : "=m"(sw));
    if (sw & 0x01) ms |= 0x10;
    if (sw & 0x02) ms |= 0x80000;
    if (sw & 0x04) ms |= 0x08;
    if (sw & 0x08) ms |= 0x04;
    if (sw & 0x10) ms |= 0x02;
    if (sw & 0x20) ms |= 0x01;
#endif
    return ms;
}

void tacrt_fpreset(void)
{
    fp_control = MS_DEFAULT;
#if defined(__i386__)
    __asm__ volatile("fninit");
    x87_apply(fp_control);
#endif
}

void tacrt_fp_init(void)
{
    fp_control = MS_DEFAULT;
#if defined(__i386__)
    x87_apply(fp_control);
#endif
}

/* ---- bits of a double ---- */

static uint64_t bits_of(double x)
{
    uint64_t b;

    memcpy(&b, &x, sizeof b);
    return b;
}

static double double_of(uint64_t b)
{
    double x;

    memcpy(&x, &b, sizeof x);
    return x;
}

int tacrt_isnan(double x)
{
    return (bits_of(x) & 0x7fffffffffffffffULL) > 0x7ff0000000000000ULL;
}

int tacrt_finite(double x)
{
    return (bits_of(x) & 0x7ff0000000000000ULL) != 0x7ff0000000000000ULL;
}

double tacrt_copysign(double x, double sign)
{
    return double_of((bits_of(x) & 0x7fffffffffffffffULL) | (bits_of(sign) & 0x8000000000000000ULL));
}

double tacrt_chgsign(double x)
{
    return double_of(bits_of(x) ^ 0x8000000000000000ULL);
}

/* ---- _hypot and acos, step by step ---- */

double tacrt_hypot(double x, double y)
{
    double ax = double_of(bits_of(x) & 0x7fffffffffffffffULL);
    double ay = double_of(bits_of(y) & 0x7fffffffffffffffULL);
    double big;
    volatile double ra, rb, sum, root, result;

    if (!tacrt_finite(x) && !tacrt_isnan(x))
        return double_of(0x7ff0000000000000ULL);
    if (!tacrt_finite(y) && !tacrt_isnan(y))
        return double_of(0x7ff0000000000000ULL);
    if (tacrt_isnan(x))
        return x;
    if (tacrt_isnan(y))
        return y;
    if (ax == 0.0 && ay == 0.0)
        return 0.0;
    big = ax > ay ? ax : ay;
#if defined(__i386__)
    {
        /* A 64-bit mantissa for each step, then the store rounds to double. */
        unsigned short saved = x87_get();
        volatile long double square_a, square_b;

        x87_set((unsigned short)(saved | 0x0300));
        ra = (double)((long double)ax / (long double)big);
        rb = (double)((long double)ay / (long double)big);
        square_a = (long double)ra * (long double)ra;
        square_b = (long double)rb * (long double)rb;
        sum = (double)(square_a + square_b);
        root = (double)__builtin_sqrtl((long double)sum);
        result = (double)((long double)root * (long double)big);
        x87_set(saved);
    }
#else
    ra = ax / big;
    rb = ay / big;
    sum = ra * ra + rb * rb;
    root = sqrt(sum);
    result = root * big;
#endif
    return result;
}

double tacrt_acos(double x)
{
    volatile double sum, difference, product, s, result;

    if (tacrt_isnan(x))
        return x;
    if (x < -1.0 || x > 1.0) {
        *tacrt_errno() = TACRT_EDOM;
        return double_of(0xfff8000000000000ULL);
    }
    sum = 1.0 + x;
    difference = 1.0 - x;
    product = sum * difference;
    s = sqrt(product);
#if defined(__i386__)
    {
        /* The x87 arctangent of s over x: a 64-bit mantissa, then double. */
        long double angle;
        long double lx = x, ls = s;

        __asm__("fpatan" : "=t"(angle) : "0"(lx), "u"(ls) : "st(1)");
        result = (double)angle;
    }
#else
    result = atan2(s, x);
#endif
    return result;
}

/* ---- the platform's functions ---- */

double tacrt_sqrt(double x) { return sqrt(x); }
double tacrt_sin(double x) { return sin(x); }
double tacrt_cos(double x) { return cos(x); }
double tacrt_tan(double x) { return tan(x); }
double tacrt_asin(double x) { return asin(x); }
double tacrt_atan(double x) { return atan(x); }
double tacrt_atan2(double y, double x) { return atan2(y, x); }
double tacrt_sinh(double x) { return sinh(x); }
double tacrt_cosh(double x) { return cosh(x); }
double tacrt_tanh(double x) { return tanh(x); }
double tacrt_exp(double x) { return exp(x); }
double tacrt_log(double x) { return log(x); }
double tacrt_log10(double x) { return log10(x); }
double tacrt_pow(double x, double y) { return pow(x, y); }
double tacrt_floor(double x) { return floor(x); }
double tacrt_ceil(double x) { return ceil(x); }
double tacrt_fabs(double x) { return fabs(x); }
double tacrt_fmod(double x, double y) { return fmod(x, y); }
double tacrt_ldexp(double x, int exponent) { return ldexp(x, exponent); }
double tacrt_frexp(double x, int *exponent) { return frexp(x, exponent); }
double tacrt_modf(double x, double *whole) { return modf(x, whole); }
