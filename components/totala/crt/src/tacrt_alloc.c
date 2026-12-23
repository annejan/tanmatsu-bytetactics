/* SPDX-License-Identifier: MIT */
/*
 * The heap of the game: malloc, calloc, realloc, free, _msize, _expand.
 *
 * Each block has a header of 8 bytes in front of it: the size that the
 * game asked for (so _msize returns exactly that, as the 1997 runtime
 * does) and the distance back to the start of the platform's block. The
 * game's block is aligned to 8 bytes also when the platform's allocator
 * aligns to 4 only.
 *
 * The game's operator new and its own allocator sit on top of these.
 */
#include <stdlib.h>
#include <string.h>

#include "tacrt_int.h"

#ifdef __GLIBC__
#include <malloc.h>
#endif

typedef struct {
    uint32_t size;      /* bytes the game asked for */
    uint32_t offset;    /* from the platform's block to the game's block */
} block_header;

_Static_assert(sizeof(block_header) == 8, "the header is 8 bytes");

/* 8 for the header, and room to move up to the next multiple of 8. */
#define OVERHEAD (sizeof(block_header) + 7)

static block_header *header_of(void *block)
{
    return (block_header *)((char *)block - sizeof(block_header));
}

/* The game's block inside a platform block, and its header filled in. */
static void *place(char *raw, size_t size)
{
    uintptr_t user = ((uintptr_t)raw + sizeof(block_header) + 7) & ~(uintptr_t)7;
    block_header *h = header_of((void *)user);

    h->size = (uint32_t)size;
    h->offset = (uint32_t)(user - (uintptr_t)raw);
    return (void *)user;
}

void *tacrt_malloc(size_t size)
{
    char *raw;

    if (size > SIZE_MAX - OVERHEAD) {
        *tacrt_errno() = TACRT_ENOMEM;
        return NULL;
    }
    raw = malloc(size + OVERHEAD);
    if (raw == NULL) {
        *tacrt_errno() = TACRT_ENOMEM;
        return NULL;
    }
    return place(raw, size);
}

void *tacrt_calloc(size_t count, size_t size)
{
    void *block;

    if (size != 0 && count > (SIZE_MAX - OVERHEAD) / size) {
        *tacrt_errno() = TACRT_ENOMEM;
        return NULL;
    }
    block = tacrt_malloc(count * size);
    if (block != NULL)
        memset(block, 0, count * size);
    return block;
}

void tacrt_free(void *block)
{
    if (block != NULL)
        free((char *)block - header_of(block)->offset);
}

/* realloc(block, 0) frees the block and returns NULL. */
void *tacrt_realloc(void *block, size_t size)
{
    block_header old;
    char *raw;
    void *moved;

    if (block == NULL)
        return tacrt_malloc(size);
    if (size == 0) {
        tacrt_free(block);
        return NULL;
    }
    if (size > SIZE_MAX - OVERHEAD) {
        *tacrt_errno() = TACRT_ENOMEM;
        return NULL;
    }
    old = *header_of(block);
    raw = realloc((char *)block - old.offset, size + OVERHEAD);
    if (raw == NULL) {
        *tacrt_errno() = TACRT_ENOMEM;
        return NULL;
    }
    /* The data sits at the old offset; the new block may want another. */
    moved = (void *)(((uintptr_t)raw + sizeof(block_header) + 7) & ~(uintptr_t)7);
    if ((char *)moved != raw + old.offset)
        memmove(moved, raw + old.offset, old.size < size ? old.size : size);
    return place(raw, size);
}

size_t tacrt_msize(void *block)
{
    return header_of(block)->size;
}

/* A block never grows in place here. */
void *tacrt_expand(void *block, size_t size)
{
    block_header *h;

    if (block == NULL)
        return NULL;
    h = header_of(block);
    if (size > h->size) {
        *tacrt_errno() = TACRT_ENOMEM;
        return NULL;
    }
    h->size = (uint32_t)size;
    return block;
}

/* _HEAPOK */
int tacrt_heapchk(void)
{
    return -2;
}

int tacrt_heapmin(void)
{
    return 0;
}

/*
 * Called by tacrt_init. On glibc: keep every block in the one growing
 * heap at the low end of the address space. Large blocks and the heaps of
 * other threads would otherwise come from mmap, above 0x80000000 in a
 * 32-bit process, and 1997 code may read a pointer as a signed number.
 */
void tacrt_heap_init(void)
{
#ifdef __GLIBC__
    mallopt(M_MMAP_MAX, 0);
    mallopt(M_ARENA_MAX, 1);
#endif
}
