/* SPDX-License-Identifier: MIT */
/*
 * The few Windows type names that game sources use next to <windows.h>.
 *
 * The fork's include/win_types.h defines the full set (structs, virtual
 * key codes) for files that include no Windows header, and decides by the
 * guard macros of the real headers. This file defines none of those
 * guards and no struct but GUID, so win_types.h may come before or after
 * it: a typedef may be repeated, and the macros here are the ones
 * win_types.h tests before it defines its own. GUID has its own guard,
 * GUID_DEFINED, which win_types.h tests too.
 */
#ifndef _INC_TACRT_WINDEF
#define _INC_TACRT_WINDEF

#pragma pack(push, 8)
#ifdef __cplusplus
extern "C" {
#endif

typedef unsigned long DWORD;
typedef int BOOL;
typedef unsigned char BYTE;
typedef unsigned short WORD;
typedef long LONG;
typedef unsigned int UINT;
typedef const char *LPCSTR;
typedef char *LPSTR;
typedef void *HANDLE;
typedef void *PVOID;
typedef void *LPVOID;
typedef const void *LPCVOID;
typedef unsigned char *LPBYTE;
typedef unsigned int WPARAM;
typedef long LPARAM;
typedef HANDLE HWND;
typedef HANDLE HINSTANCE;
typedef HANDLE HDC;
typedef HANDLE HPALETTE;
typedef HANDLE HICON;
typedef HANDLE HBRUSH;
typedef HINSTANCE HMODULE;
typedef HICON HCURSOR;

/* 16 bytes with any packing. src/host/win32/guids.cpp defines constants of it. */
#ifndef GUID_DEFINED
#define GUID_DEFINED
typedef struct _GUID {
    unsigned long Data1;
    unsigned short Data2;
    unsigned short Data3;
    unsigned char Data4[8];
} GUID;
#endif

#ifndef FALSE
#define FALSE 0
#endif
#ifndef TRUE
#define TRUE 1
#endif
#ifndef MAX_PATH
#define MAX_PATH 260
#endif

#ifndef NOMINMAX
#ifndef max
#define max(a, b) (((a) > (b)) ? (a) : (b))
#endif
#ifndef min
#define min(a, b) (((a) < (b)) ? (a) : (b))
#endif
#endif

#ifdef __cplusplus
}
#endif
#pragma pack(pop)

#endif
