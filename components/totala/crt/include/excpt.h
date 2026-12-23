/* SPDX-License-Identifier: MIT */
/*
 * Structured exception handling. The port has none: its prefix header
 * turns __try into a plain block and drops the handler. Only the names
 * that the game's filter expressions mention are here.
 */
#ifndef _INC_EXCPT
#define _INC_EXCPT

#pragma pack(push, 8)
#ifdef __cplusplus
extern "C" {
#endif

#define EXCEPTION_EXECUTE_HANDLER 1
#define EXCEPTION_CONTINUE_SEARCH 0
#define EXCEPTION_CONTINUE_EXECUTION (-1)

struct _EXCEPTION_POINTERS;

#ifdef __cplusplus
}
#endif
#pragma pack(pop)

#endif
