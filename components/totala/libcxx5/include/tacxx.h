/* SPDX-License-Identifier: MIT */
/*
 * Internal to this library: the one way out of a failure that the 1997
 * library reported with an exception (length error, index out of range).
 * The port's native side defines the function. It does not return.
 */
#ifndef TACXX_H
#define TACXX_H

#pragma pack(push, 8)

extern "C" __attribute__((noreturn)) void __cdecl tacxx_fail(const char* what);

#pragma pack(pop)

#endif
