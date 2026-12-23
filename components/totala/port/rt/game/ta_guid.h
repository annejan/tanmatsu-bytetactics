// SPDX-License-Identifier: MIT
//
// Force-included before the fork's guids.cpp only (tools/host/gen_build.py):
// the one Windows type that file needs beyond the port's windows.h.
#ifndef GUID_DEFINED
#define GUID_DEFINED
typedef struct _GUID {
    unsigned long Data1;
    unsigned short Data2;
    unsigned short Data3;
    unsigned char Data4[8];
} GUID;
#endif
