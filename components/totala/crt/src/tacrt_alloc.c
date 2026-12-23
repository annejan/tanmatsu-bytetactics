/* SPDX-License-Identifier: MIT */
/*
 * The heap of the game: malloc, calloc, realloc, free, _msize, _expand.
 *
 * Each block has a header of 4 bytes in front of it: the size that the game
 * asked for (so _msize returns exactly that, as the 1997 runtime does), and
 * in the highest bit how far the platform's block starts before the game's
 * block. The game's block is aligned to 8 bytes. The platform aligns to 4 at
 * least, so the distance is 4 or 8, and a block costs 8 bytes more than the
 * game asked for.
 *
 * On the badge every block is in PSRAM, small ones too: internal RAM is for
 * the drivers.
 *
 * The game's operator new and its own allocator sit on top of these.
 */
#include <stdlib.h>
#include <string.h>

#include "tacrt_int.h"

#ifdef __GLIBC__
#include <malloc.h>
#endif

#ifndef ESP_PLATFORM
#include <dlfcn.h>
#endif

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#define PLATFORM_CAPS (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#define platform_malloc(size) heap_caps_malloc(size, PLATFORM_CAPS)
#define platform_realloc(block, size) heap_caps_realloc(block, size, PLATFORM_CAPS)
#else
#define platform_malloc(size) malloc(size)
#define platform_realloc(block, size) realloc(block, size)
#endif

#define OVERHEAD 8u
#define FAR_BIT 0x80000000u     /* the platform's block starts 8 bytes before the game's, not 4 */
#define LARGEST (FAR_BIT - 1 - OVERHEAD)

static uint32_t *header_of(void *block)
{
    return (uint32_t *)block - 1;
}

static size_t size_of(void *block)
{
    return *header_of(block) & ~FAR_BIT;
}

/* From the platform's block to the game's. */
static size_t offset_of(void *block)
{
    return (*header_of(block) & FAR_BIT) ? 8 : 4;
}

static size_t offset_in(const char *raw)
{
    return ((uintptr_t)raw & 7) == 0 ? 8 : 4;
}

/* The game's block inside a platform block, and its header filled in. */
static void *place(char *raw, size_t size)
{
    size_t offset = offset_in(raw);
    char *block = raw + offset;

    *header_of(block) = (uint32_t)size | (offset == 8 ? FAR_BIT : 0);
    return block;
}

void *tacrt_malloc(size_t size)
{
    char *raw;

    if (size > LARGEST) {
        *tacrt_errno() = TACRT_ENOMEM;
        return NULL;
    }
    raw = platform_malloc(size + OVERHEAD);
    if (raw == NULL) {
        *tacrt_errno() = TACRT_ENOMEM;
        return NULL;
    }
    return place(raw, size);
}

void *tacrt_calloc(size_t count, size_t size)
{
    void *block;

    if (size != 0 && count > LARGEST / size) {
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
        free((char *)block - offset_of(block));
}

/* realloc(block, 0) frees the block and returns NULL. */
void *tacrt_realloc(void *block, size_t size)
{
    size_t old_size, old_offset;
    char *raw, *moved;

    if (block == NULL)
        return tacrt_malloc(size);
    if (size == 0) {
        tacrt_free(block);
        return NULL;
    }
    if (size > LARGEST) {
        *tacrt_errno() = TACRT_ENOMEM;
        return NULL;
    }
    old_size = size_of(block);
    old_offset = offset_of(block);
    raw = platform_realloc((char *)block - old_offset, size + OVERHEAD);
    if (raw == NULL) {
        *tacrt_errno() = TACRT_ENOMEM;
        return NULL;
    }
    /* The data sits at the old offset; the new block may want another. */
    moved = raw + offset_in(raw);
    if (moved != raw + old_offset)
        memmove(moved, raw + old_offset, old_size < size ? old_size : size);
    return place(raw, size);
}

size_t tacrt_msize(void *block)
{
    return size_of(block);
}

/* A block never grows in place here. */
void *tacrt_expand(void *block, size_t size)
{
    uint32_t *h;

    if (block == NULL)
        return NULL;
    h = header_of(block);
    if (size > size_of(block)) {
        *tacrt_errno() = TACRT_ENOMEM;
        return NULL;
    }
    *h = (uint32_t)size | (*h & FAR_BIT);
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
 * How much is left. The game stops making units and sounds before the heap is
 * empty (port/rt/game/ta_room.cpp). The PC has no limit, unless a test puts
 * its own heap under the program (tools/host/army/badgeheap.c).
 */
unsigned int tacrt_heap_free(void)
{
#ifdef ESP_PLATFORM
    return heap_caps_get_free_size(PLATFORM_CAPS);
#else
    static size_t (*test_heap)(void);
    static int looked;

    if (!looked) {
        looked = 1;
        test_heap = (size_t(*)(void))dlsym(RTLD_DEFAULT, "ta_test_heap_free");
    }
    return test_heap != NULL ? test_heap() : 0x40000000u;
#endif
}

/* 1 when a block of this size can be had now. Taking one is the quick way to
 * know: the allocator finds it in constant time, and a walk over the heap for
 * its largest part takes milliseconds. */
int tacrt_heap_has(unsigned int size)
{
    void *block = platform_malloc(size);

    free(block);
    return block != NULL;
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
