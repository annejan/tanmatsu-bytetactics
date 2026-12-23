/* SPDX-License-Identifier: MIT */
/*
 * Shared by every header of the game's C runtime: the basic types, and
 * the macro that names the native function behind a declaration.
 *
 * These headers are read by the game side only (clang, Microsoft C++ ABI).
 * The default calling convention there is __stdcall, so every declaration
 * says __cdecl. The native side implements NAME as tacrt_NAME, in
 * components/totala/crt/src.
 */
#ifndef _INC_TACRT
#define _INC_TACRT

#define _TACRT(name) __asm__("tacrt_" #name)

#ifndef _CRTIMP
#define _CRTIMP
#endif
#ifndef _CRTAPI1
#define _CRTAPI1 __cdecl
#endif
#ifndef _CRTAPI2
#define _CRTAPI2 __cdecl
#endif

#pragma pack(push, 8)

#ifndef _SIZE_T_DEFINED
#define _SIZE_T_DEFINED
typedef __SIZE_TYPE__ size_t;
#endif

#ifndef _PTRDIFF_T_DEFINED
#define _PTRDIFF_T_DEFINED
typedef __PTRDIFF_TYPE__ ptrdiff_t;
#endif

#ifndef _WCHAR_T_DEFINED
#define _WCHAR_T_DEFINED
#ifndef __cplusplus
typedef unsigned short wchar_t;
#endif
#endif

#ifndef _WCTYPE_T_DEFINED
#define _WCTYPE_T_DEFINED
typedef wchar_t wint_t;
typedef wchar_t wctype_t;
#endif

#ifndef _TIME_T_DEFINED
#define _TIME_T_DEFINED
typedef long time_t;
#endif

#ifndef _CLOCK_T_DEFINED
#define _CLOCK_T_DEFINED
typedef long clock_t;
#endif

#ifndef _VA_LIST_DEFINED
#define _VA_LIST_DEFINED
typedef __builtin_va_list va_list;
#endif

#ifndef NULL
#ifdef __cplusplus
#define NULL 0
#else
#define NULL ((void *)0)
#endif
#endif

/* The two sides of the port agree on these sizes. */
typedef char _tacrt_size_check[(sizeof(size_t) == 4 && sizeof(long) == 4 &&
                                sizeof(void *) == 4 && sizeof(wchar_t) == 2 &&
                                sizeof(va_list) == 4) ? 1 : -1];

#pragma pack(pop)

#endif
