/* SPDX-License-Identifier: MIT */
/* Console keys. The port has no console: no key is ever waiting. */
#ifndef _INC_CONIO
#define _INC_CONIO

#include <_tacrt.h>

#pragma pack(push, 8)
#ifdef __cplusplus
extern "C" {
#endif

/* Always 0. */
int __cdecl _kbhit(void) _TACRT(kbhit);
int __cdecl kbhit(void) _TACRT(kbhit);
/* Always -1. */
int __cdecl _getch(void) _TACRT(getch);
int __cdecl getch(void) _TACRT(getch);
/* Writes to the platform's standard output. */
int __cdecl _putch(int c) _TACRT(putch);
int __cdecl putch(int c) _TACRT(putch);
int __cdecl _cputs(const char *s) _TACRT(cputs);

#ifdef __cplusplus
}
#endif
#pragma pack(pop)

#endif
