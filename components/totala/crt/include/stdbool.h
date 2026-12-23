/* SPDX-License-Identifier: MIT */
/* bool for C. C++ has it built in. */
#ifndef _INC_STDBOOL
#define _INC_STDBOOL

#pragma pack(push, 8)
#ifdef __cplusplus
extern "C" {
#endif

#ifndef __cplusplus
#define bool _Bool
#define true 1
#define false 0
#endif
#define __bool_true_false_are_defined 1

#ifdef __cplusplus
}
#endif
#pragma pack(pop)

#endif
