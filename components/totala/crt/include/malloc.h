/* SPDX-License-Identifier: MIT */
/*
 * The heap. A block is aligned to 8 bytes, and _msize returns the size
 * that was asked for.
 */
#ifndef _INC_MALLOC
#define _INC_MALLOC

#include <_tacrt.h>

#pragma pack(push, 8)
#ifdef __cplusplus
extern "C" {
#endif

#ifndef _TACRT_HEAP_DECLARED
#define _TACRT_HEAP_DECLARED
void *__cdecl malloc(size_t size) _TACRT(malloc);
void *__cdecl calloc(size_t count, size_t size) _TACRT(calloc);
void *__cdecl realloc(void *block, size_t size) _TACRT(realloc);
void __cdecl free(void *block) _TACRT(free);
size_t __cdecl _msize(void *block) _TACRT(msize);
/* Changes the size in place; NULL when the block would have to grow. */
void *__cdecl _expand(void *block, size_t size) _TACRT(expand);
#endif

#define _HEAPEMPTY (-1)
#define _HEAPOK (-2)
#define _HEAPBADBEGIN (-3)
#define _HEAPBADNODE (-4)
#define _HEAPEND (-5)
#define _HEAPBADPTR (-6)
#define _HEAP_MAXREQ 0xFFFFFFE0

int __cdecl _heapchk(void) _TACRT(heapchk);
int __cdecl _heapmin(void) _TACRT(heapmin);

#ifndef _alloca
#define _alloca(size) __builtin_alloca(size)
#endif
#ifndef alloca
#define alloca(size) __builtin_alloca(size)
#endif

#ifdef __cplusplus
}
#endif
#pragma pack(pop)

#endif
