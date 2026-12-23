/* SPDX-License-Identifier: MIT */
/*
 * Signals, with the numbers of the 1997 runtime. Only raise delivers a
 * signal: the platform's own signals are not connected to these handlers.
 */
#ifndef _INC_SIGNAL
#define _INC_SIGNAL

#include <_tacrt.h>

#pragma pack(push, 8)
#ifdef __cplusplus
extern "C" {
#endif

typedef int sig_atomic_t;

#define NSIG 23
#define SIGINT 2
#define SIGILL 4
#define SIGFPE 8
#define SIGSEGV 11
#define SIGTERM 15
#define SIGBREAK 21
#define SIGABRT 22

typedef void (__cdecl *_tacrt_sighandler_t)(int);

#define SIG_DFL ((_tacrt_sighandler_t)0)
#define SIG_IGN ((_tacrt_sighandler_t)1)
#define SIG_ERR ((_tacrt_sighandler_t)-1)

_tacrt_sighandler_t __cdecl signal(int sig, _tacrt_sighandler_t handler) _TACRT(signal);
int __cdecl raise(int sig) _TACRT(raise);

#ifdef __cplusplus
}
#endif
#pragma pack(pop)

#endif
