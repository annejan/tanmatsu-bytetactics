/* SPDX-License-Identifier: MIT */
/* alignas and alignof for C. C++ has them built in. */
#ifndef _INC_STDALIGN
#define _INC_STDALIGN

#pragma pack(push, 8)
#ifdef __cplusplus
extern "C" {
#endif

#ifndef __cplusplus
#define alignas _Alignas
#define alignof _Alignof
#endif
#define __alignas_is_defined 1
#define __alignof_is_defined 1

#ifdef __cplusplus
}
#endif
#pragma pack(pop)

#endif
