/* SPDX-License-Identifier: MIT */
/* assert. May be included more than once, as the C standard allows. */
#include <_tacrt.h>

#ifndef _INC_ASSERT
#define _INC_ASSERT

#pragma pack(push, 8)
#ifdef __cplusplus
extern "C" {
#endif

void __cdecl _assert(const char *expr, const char *file, unsigned line) _TACRT(assert);

#ifdef __cplusplus
}
#endif
#pragma pack(pop)

#endif

#undef assert
#ifdef NDEBUG
#define assert(e) ((void)0)
#else
#define assert(e) ((e) ? (void)0 : _assert(#e, __FILE__, __LINE__))
#endif
