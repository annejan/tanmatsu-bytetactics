/* SPDX-License-Identifier: MIT */
/* Types of the file functions. */
#ifndef _INC_TYPES
#define _INC_TYPES

#include <_tacrt.h>

#pragma pack(push, 8)
#ifdef __cplusplus
extern "C" {
#endif

#ifndef _INO_T_DEFINED
#define _INO_T_DEFINED
typedef unsigned short _ino_t;
typedef unsigned short ino_t;
#endif

#ifndef _DEV_T_DEFINED
#define _DEV_T_DEFINED
typedef unsigned int _dev_t;
typedef unsigned int dev_t;
#endif

#ifndef _OFF_T_DEFINED
#define _OFF_T_DEFINED
typedef long _off_t;
typedef long off_t;
#endif

#ifdef __cplusplus
}
#endif
#pragma pack(pop)

#endif
