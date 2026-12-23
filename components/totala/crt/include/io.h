/* SPDX-License-Identifier: MIT */
/*
 * Folder search and file handles. Names are game paths (see stdio.h).
 * A folder search returns its entries sorted by name without regard to
 * letter case.
 */
#ifndef _INC_IO
#define _INC_IO

#include <_tacrt.h>

#pragma pack(push, 8)
#ifdef __cplusplus
extern "C" {
#endif

#ifndef _FSIZE_T_DEFINED
#define _FSIZE_T_DEFINED
typedef unsigned long _fsize_t;
#endif

#ifndef _FINDDATA_T_DEFINED
#define _FINDDATA_T_DEFINED
struct _finddata_t {
    unsigned attrib;
    time_t time_create;
    time_t time_access;
    time_t time_write;
    _fsize_t size;
    char name[260];
};
typedef char _tacrt_finddata_check[sizeof(struct _finddata_t) == 0x118 ? 1 : -1];
#endif

#define _A_NORMAL 0x00
#define _A_RDONLY 0x01
#define _A_HIDDEN 0x02
#define _A_SYSTEM 0x04
#define _A_SUBDIR 0x10
#define _A_ARCH 0x20

/* The handle is a small positive number, or -1. */
long __cdecl _findfirst(const char *pattern, struct _finddata_t *out) _TACRT(findfirst);
int __cdecl _findnext(long handle, struct _finddata_t *out) _TACRT(findnext);
int __cdecl _findclose(long handle) _TACRT(findclose);

int __cdecl _access(const char *path, int mode) _TACRT(access);
int __cdecl _chmod(const char *path, int mode) _TACRT(chmod);
int __cdecl _chsize(int fd, long size) _TACRT(chsize);
long __cdecl _filelength(int fd) _TACRT(filelength);
int __cdecl _open(const char *path, int flags, ...) _TACRT(open);
int __cdecl _creat(const char *path, int mode) _TACRT(creat);
int __cdecl _close(int fd) _TACRT(close);
int __cdecl _read(int fd, void *buf, unsigned count) _TACRT(read);
int __cdecl _write(int fd, const void *buf, unsigned count) _TACRT(write);
long __cdecl _lseek(int fd, long offset, int origin) _TACRT(lseek);
long __cdecl _tell(int fd) _TACRT(tell);
int __cdecl _eof(int fd) _TACRT(eof);
int __cdecl _commit(int fd) _TACRT(commit);
int __cdecl _isatty(int fd) _TACRT(isatty);
int __cdecl _setmode(int fd, int mode) _TACRT(setmode);
int __cdecl _unlink(const char *name) _TACRT(remove);
int __cdecl remove(const char *name) _TACRT(remove);
int __cdecl rename(const char *old_name, const char *new_name) _TACRT(rename);

int __cdecl access(const char *path, int mode) _TACRT(access);
int __cdecl chsize(int fd, long size) _TACRT(chsize);
long __cdecl filelength(int fd) _TACRT(filelength);
int __cdecl open(const char *path, int flags, ...) _TACRT(open);
int __cdecl close(int fd) _TACRT(close);
int __cdecl read(int fd, void *buf, unsigned count) _TACRT(read);
int __cdecl write(int fd, const void *buf, unsigned count) _TACRT(write);
long __cdecl lseek(int fd, long offset, int origin) _TACRT(lseek);
long __cdecl tell(int fd) _TACRT(tell);
int __cdecl eof(int fd) _TACRT(eof);
int __cdecl isatty(int fd) _TACRT(isatty);
int __cdecl unlink(const char *name) _TACRT(remove);

#ifdef __cplusplus
}
#endif
#pragma pack(pop)

#endif
