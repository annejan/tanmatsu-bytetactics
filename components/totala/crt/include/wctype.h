/* SPDX-License-Identifier: MIT */
/* Wide character classes; they are declared in ctype.h. */
#ifndef _INC_WCTYPE
#define _INC_WCTYPE

#include <ctype.h>

#pragma pack(push, 8)
#ifdef __cplusplus
extern "C" {
#endif

#ifndef WEOF
#define WEOF ((wint_t)0xFFFF)
#endif

#ifdef __cplusplus
}
#endif
#pragma pack(pop)

#endif
