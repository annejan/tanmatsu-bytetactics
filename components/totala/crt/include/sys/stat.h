/* SPDX-License-Identifier: MIT */
/* File status, in the 36-byte layout of the 1997 runtime. */
#ifndef _INC_STAT
#define _INC_STAT

#include <_tacrt.h>
#include <sys/types.h>

#pragma pack(push, 8)
#ifdef __cplusplus
extern "C" {
#endif

#ifndef _STAT_DEFINED
#define _STAT_DEFINED
struct _stat {
    _dev_t st_dev;          /* drive number, C: is 2 */
    _ino_t st_ino;
    unsigned short st_mode;
    short st_nlink;
    short st_uid;
    short st_gid;
    _dev_t st_rdev;
    _off_t st_size;
    time_t st_atime;
    time_t st_mtime;
    time_t st_ctime;
};
struct stat {
    _dev_t st_dev;
    _ino_t st_ino;
    unsigned short st_mode;
    short st_nlink;
    short st_uid;
    short st_gid;
    _dev_t st_rdev;
    _off_t st_size;
    time_t st_atime;
    time_t st_mtime;
    time_t st_ctime;
};
typedef char _tacrt_stat_check[(sizeof(struct _stat) == 36 && sizeof(struct stat) == 36) ? 1 : -1];
#endif

#define _S_IFMT 0170000
#define _S_IFDIR 0040000
#define _S_IFCHR 0020000
#define _S_IFIFO 0010000
#define _S_IFREG 0100000
#define _S_IREAD 0000400
#define _S_IWRITE 0000200
#define _S_IEXEC 0000100
#define S_IFMT _S_IFMT
#define S_IFDIR _S_IFDIR
#define S_IFCHR _S_IFCHR
#define S_IFREG _S_IFREG
#define S_IREAD _S_IREAD
#define S_IWRITE _S_IWRITE
#define S_IEXEC _S_IEXEC

int __cdecl _stat(const char *path, struct _stat *out) _TACRT(stat);
int __cdecl _fstat(int fd, struct _stat *out) _TACRT(fstat);
/* The two structs have one layout. */
int __cdecl stat(const char *path, struct stat *out) _TACRT(stat);
int __cdecl fstat(int fd, struct stat *out) _TACRT(fstat);

#ifdef __cplusplus
}
#endif
#pragma pack(pop)

#endif
