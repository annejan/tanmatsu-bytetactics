/* SPDX-License-Identifier: MIT */
/* size_t, ptrdiff_t, wchar_t, NULL, offsetof. */
#ifndef _INC_STDDEF
#define _INC_STDDEF

#include <_tacrt.h>

#pragma pack(push, 8)
#ifdef __cplusplus
extern "C" {
#endif

#ifndef offsetof
#define offsetof(type, member) __builtin_offsetof(type, member)
#endif

#ifdef __cplusplus
}
#endif
#pragma pack(pop)

#endif
