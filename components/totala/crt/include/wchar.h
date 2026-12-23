/* SPDX-License-Identifier: MIT */
/*
 * Wide characters. The wide string functions are declared in string.h,
 * the classes in ctype.h, the conversions in stdlib.h.
 */
#ifndef _INC_WCHAR
#define _INC_WCHAR

#include <string.h>
#include <wctype.h>
#include <stdlib.h>

#pragma pack(push, 8)
#ifdef __cplusplus
extern "C" {
#endif

#ifndef WCHAR_MIN
#define WCHAR_MIN 0
#define WCHAR_MAX 0xffff
#endif

#ifdef __cplusplus
}
#endif
#pragma pack(pop)

#endif
