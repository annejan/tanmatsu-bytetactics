/* SPDX-License-Identifier: MIT */
/* Variable argument lists. */
#ifndef _INC_STDARG
#define _INC_STDARG

#include <_tacrt.h>

#pragma pack(push, 8)
#ifdef __cplusplus
extern "C" {
#endif

#define va_start(ap, last) __builtin_va_start(ap, last)
#define va_arg(ap, type) __builtin_va_arg(ap, type)
#define va_end(ap) __builtin_va_end(ap)
#define va_copy(dst, src) __builtin_va_copy(dst, src)

#ifdef __cplusplus
}
#endif
#pragma pack(pop)

#endif
