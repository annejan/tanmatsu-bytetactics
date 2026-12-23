/* SPDX-License-Identifier: MIT */
/*
 * Ranges of float and double, and the floating-point control word in the
 * 1997 Microsoft bit layout. At start _control87(0, 0) is 0x9001F: 53-bit
 * precision, round to nearest, every exception masked.
 */
#ifndef _INC_FLOAT
#define _INC_FLOAT

#include <_tacrt.h>

#pragma pack(push, 8)
#ifdef __cplusplus
extern "C" {
#endif

#define FLT_RADIX 2
#define FLT_ROUNDS 1
#define FLT_DIG 6
#define FLT_EPSILON 1.192092896e-07F
#define FLT_MANT_DIG 24
#define FLT_MAX 3.402823466e+38F
#define FLT_MAX_10_EXP 38
#define FLT_MAX_EXP 128
#define FLT_MIN 1.175494351e-38F
#define FLT_MIN_10_EXP (-37)
#define FLT_MIN_EXP (-125)

#define DBL_DIG 15
#define DBL_EPSILON 2.2204460492503131e-016
#define DBL_MANT_DIG 53
#define DBL_MAX 1.7976931348623158e+308
#define DBL_MAX_10_EXP 308
#define DBL_MAX_EXP 1024
#define DBL_MIN 2.2250738585072014e-308
#define DBL_MIN_10_EXP (-307)
#define DBL_MIN_EXP (-1021)

/* long double is double. */
#define LDBL_DIG DBL_DIG
#define LDBL_EPSILON DBL_EPSILON
#define LDBL_MANT_DIG DBL_MANT_DIG
#define LDBL_MAX DBL_MAX
#define LDBL_MAX_10_EXP DBL_MAX_10_EXP
#define LDBL_MAX_EXP DBL_MAX_EXP
#define LDBL_MIN DBL_MIN
#define LDBL_MIN_10_EXP DBL_MIN_10_EXP
#define LDBL_MIN_EXP DBL_MIN_EXP

/* Exception masks: a set bit masks the exception. */
#define _MCW_EM 0x0008001f
#define _EM_INEXACT 0x00000001
#define _EM_UNDERFLOW 0x00000002
#define _EM_OVERFLOW 0x00000004
#define _EM_ZERODIVIDE 0x00000008
#define _EM_INVALID 0x00000010
#define _EM_DENORMAL 0x00080000

#define _MCW_RC 0x00000300
#define _RC_NEAR 0x00000000
#define _RC_DOWN 0x00000100
#define _RC_UP 0x00000200
#define _RC_CHOP 0x00000300

#define _MCW_PC 0x00030000
#define _PC_64 0x00000000
#define _PC_53 0x00010000
#define _PC_24 0x00020000

#define _MCW_IC 0x00040000
#define _IC_AFFINE 0x00040000
#define _IC_PROJECTIVE 0x00000000

#define _CW_DEFAULT (_RC_NEAR + _PC_53 + _EM_INVALID + _EM_ZERODIVIDE + \
                     _EM_OVERFLOW + _EM_UNDERFLOW + _EM_INEXACT + _EM_DENORMAL)

/* Status bits, as _statusfp and _clearfp return them. */
#define _SW_INEXACT 0x00000001
#define _SW_UNDERFLOW 0x00000002
#define _SW_OVERFLOW 0x00000004
#define _SW_ZERODIVIDE 0x00000008
#define _SW_INVALID 0x00000010
#define _SW_DENORMAL 0x00080000

/*
 * Precision and rounding reach the CPU. Exception masks are stored and
 * returned, and the CPU keeps every exception masked.
 */
unsigned int __cdecl _control87(unsigned int value, unsigned int mask) _TACRT(control87);
/* As _control87, but never changes _EM_DENORMAL. */
unsigned int __cdecl _controlfp(unsigned int value, unsigned int mask) _TACRT(controlfp);
unsigned int __cdecl _clearfp(void) _TACRT(clearfp);
unsigned int __cdecl _statusfp(void) _TACRT(statusfp);
void __cdecl _fpreset(void) _TACRT(fpreset);
#define _clear87 _clearfp
#define _status87 _statusfp

int __cdecl _isnan(double x) _TACRT(isnan);
int __cdecl _finite(double x) _TACRT(finite);
double __cdecl _copysign(double x, double sign) _TACRT(copysign);
double __cdecl _chgsign(double x) _TACRT(chgsign);

#ifdef __cplusplus
}
#endif
#pragma pack(pop)

#endif
