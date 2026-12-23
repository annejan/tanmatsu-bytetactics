/* SPDX-License-Identifier: MIT */
/*
 * Non-local jumps. setjmp is a direct call to the platform's own function
 * (it cannot go through a wrapper), so jmp_buf is only storage, large
 * enough and aligned enough for the platforms of the port: 156 bytes on
 * 32-bit x86 Linux, 304 bytes on RISC-V with newlib.
 */
#ifndef _INC_SETJMP
#define _INC_SETJMP

#include <_tacrt.h>

#pragma pack(push, 8)
#ifdef __cplusplus
extern "C" {
#endif

#ifndef _JMP_BUF_DEFINED
#define _JMP_BUF_DEFINED
#define _JBLEN 48
typedef __int64 jmp_buf[_JBLEN];
#endif

/* The form that does not save the signal mask. */
#if defined(__i386__) || defined(_M_IX86)
int __cdecl __tacrt_setjmp(jmp_buf env) __asm__("_setjmp") __attribute__((returns_twice));
#else
int __cdecl __tacrt_setjmp(jmp_buf env) __asm__("setjmp") __attribute__((returns_twice));
#endif
#define setjmp(env) __tacrt_setjmp(env)
#define _setjmp(env) __tacrt_setjmp(env)

__declspec(noreturn) void __cdecl longjmp(jmp_buf env, int value) _TACRT(longjmp);

#ifdef __cplusplus
}
#endif
#pragma pack(pop)

#endif
