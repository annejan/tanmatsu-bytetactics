/* SPDX-License-Identifier: MIT */
/*
 * Folders and drives. The game's folder is C:\TA and drive C: (number 3)
 * is the only drive.
 */
#ifndef _INC_DIRECT
#define _INC_DIRECT

#include <_tacrt.h>

#pragma pack(push, 8)
#ifdef __cplusplus
extern "C" {
#endif

int __cdecl _chdir(const char *path) _TACRT(chdir);
int __cdecl _mkdir(const char *path) _TACRT(mkdir);
int __cdecl _rmdir(const char *path) _TACRT(rmdir);
/* With buf NULL the result comes from malloc. */
char *__cdecl _getcwd(char *buf, int size) _TACRT(getcwd);
char *__cdecl _getdcwd(int drive, char *buf, int size) _TACRT(getdcwd);
int __cdecl _getdrive(void) _TACRT(getdrive);
int __cdecl _chdrive(int drive) _TACRT(chdrive);

int __cdecl chdir(const char *path) _TACRT(chdir);
int __cdecl mkdir(const char *path) _TACRT(mkdir);
int __cdecl rmdir(const char *path) _TACRT(rmdir);
char *__cdecl getcwd(char *buf, int size) _TACRT(getcwd);

#ifdef __cplusplus
}
#endif
#pragma pack(pop)

#endif
