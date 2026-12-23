/* SPDX-License-Identifier: MIT */
/* The min and max macros. */
#ifndef _INC_MINMAX
#define _INC_MINMAX

#pragma pack(push, 8)
#ifdef __cplusplus
extern "C" {
#endif

#ifndef max
#define max(a, b) (((a) > (b)) ? (a) : (b))
#endif
#ifndef min
#define min(a, b) (((a) < (b)) ? (a) : (b))
#endif

#ifdef __cplusplus
}
#endif
#pragma pack(pop)

#endif
