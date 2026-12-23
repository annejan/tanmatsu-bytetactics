/* SPDX-License-Identifier: MIT */
/*
 * Mathematics on double. The float forms are macros over the double
 * functions, as in the 1997 runtime.
 */
#ifndef _INC_MATH
#define _INC_MATH

#include <_tacrt.h>

#pragma pack(push, 8)
#ifdef __cplusplus
extern "C" {
#endif

#define HUGE_VAL __builtin_huge_val()
#define _HUGE HUGE_VAL

#define EDOM 33
#define ERANGE 34

/*
 * A source file that the fork routes to its bit-exact library sees sqrt,
 * acos and _hypot as macros (cmake/bitexact/route.h). The declaration then
 * names that library's function, which the game side defines itself.
 */
#ifdef sqrt
double __cdecl sqrt(double x);
#else
double __cdecl sqrt(double x) _TACRT(sqrt);
#endif
#ifdef acos
double __cdecl acos(double x);
#else
double __cdecl acos(double x) _TACRT(acos);
#endif
#ifdef _hypot
double __cdecl _hypot(double x, double y);
#else
double __cdecl _hypot(double x, double y) _TACRT(hypot);
#endif
double __cdecl hypot(double x, double y) _TACRT(hypot);

double __cdecl sin(double x) _TACRT(sin);
double __cdecl cos(double x) _TACRT(cos);
double __cdecl tan(double x) _TACRT(tan);
double __cdecl asin(double x) _TACRT(asin);
double __cdecl atan(double x) _TACRT(atan);
double __cdecl atan2(double y, double x) _TACRT(atan2);
double __cdecl sinh(double x) _TACRT(sinh);
double __cdecl cosh(double x) _TACRT(cosh);
double __cdecl tanh(double x) _TACRT(tanh);
double __cdecl exp(double x) _TACRT(exp);
double __cdecl log(double x) _TACRT(log);
double __cdecl log10(double x) _TACRT(log10);
double __cdecl pow(double x, double y) _TACRT(pow);
double __cdecl floor(double x) _TACRT(floor);
double __cdecl ceil(double x) _TACRT(ceil);
double __cdecl fabs(double x) _TACRT(fabs);
double __cdecl fmod(double x, double y) _TACRT(fmod);
double __cdecl ldexp(double x, int exponent) _TACRT(ldexp);
double __cdecl frexp(double x, int *exponent) _TACRT(frexp);
double __cdecl modf(double x, double *whole) _TACRT(modf);

/* Also in stdlib.h. */
#ifdef atof
double __cdecl atof(const char *text);
#else
double __cdecl atof(const char *text) _TACRT(atof);
#endif

#define acosf(x) ((float)acos((double)(x)))
#define asinf(x) ((float)asin((double)(x)))
#define atanf(x) ((float)atan((double)(x)))
#define atan2f(y, x) ((float)atan2((double)(y), (double)(x)))
#define ceilf(x) ((float)ceil((double)(x)))
#define cosf(x) ((float)cos((double)(x)))
#define coshf(x) ((float)cosh((double)(x)))
#define expf(x) ((float)exp((double)(x)))
#define fabsf(x) ((float)fabs((double)(x)))
#define floorf(x) ((float)floor((double)(x)))
#define fmodf(x, y) ((float)fmod((double)(x), (double)(y)))
#define logf(x) ((float)log((double)(x)))
#define log10f(x) ((float)log10((double)(x)))
#define powf(x, y) ((float)pow((double)(x), (double)(y)))
#define sinf(x) ((float)sin((double)(x)))
#define sinhf(x) ((float)sinh((double)(x)))
#define sqrtf(x) ((float)sqrt((double)(x)))
#define tanf(x) ((float)tan((double)(x)))
#define tanhf(x) ((float)tanh((double)(x)))

#ifdef __cplusplus
}
#endif
#pragma pack(pop)

#endif
