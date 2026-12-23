/* SPDX-License-Identifier: MIT */
/*
 * Memory for the game on the badge, in place of host_mem_posix.c.
 *
 * There is no virtual memory. One caller reserves address space in a build
 * for the badge: the simulation block (src/state/block.cpp), a multiple of
 * 64 KiB. It is one block of PSRAM, taken before the heap is cut into
 * pieces, and it stays taken: a release only marks it free, and the next
 * reservation gets the same block, zeroed. To reserve it is to have it, so
 * a commit inside it always works.
 *
 * The game's debug allocator reserves too, with sizes that are 8 KiB over a
 * multiple of 64 KiB. It is off unless its command-line switch is given, and
 * gets nothing here.
 */
#include <pthread.h>
#include <stdint.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_memory_utils.h"
#include "host.h"
#include "ta_port.h"
#include "ta_sys.h"
#include "tan_main.h"

/*
 * The size to take at the start: kSimBlockBytes of tools/host/overlay.py.
 * When the two differ, the first reservation gives this block back and takes
 * one of the game's size; that is still before the game loads anything.
 */
#ifndef TA_SIM_BLOCK_BYTES
#define TA_SIM_BLOCK_BYTES (13u << 20)
#endif

#define GRAN 0x10000u
#define PSRAM_CAPS (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned char *g_block;
static size_t g_block_size;     /* bytes that the block has */
static size_t g_reserved;       /* bytes that the game reserved, 0 when the block is free */
static size_t g_touched_peak;

static int block_take(size_t size)
{
    g_block = heap_caps_aligned_alloc(128, size, PSRAM_CAPS);
    g_block_size = g_block != NULL ? size : 0;
    return g_block != NULL;
}

void tan_mem_init(void)
{
    pthread_mutex_lock(&g_lock);
    if (g_block == NULL && !block_take(TA_SIM_BLOCK_BYTES))
        ta_log("mem: no %u KiB of PSRAM for the simulation block", (unsigned)(TA_SIM_BLOCK_BYTES >> 10));
    pthread_mutex_unlock(&g_lock);
}

/* The end of the last word that is not zero. */
static size_t touched_end(void)
{
    const uint32_t *words = (const uint32_t *)g_block;
    size_t n = g_reserved / 4;

    while (n > 0 && words[n - 1] == 0)
        n--;
    return n * 4;
}

static size_t touched_sample(void)
{
    size_t now = touched_end();

    if (now > g_touched_peak)
        g_touched_peak = now;
    return now;
}

static int in_block(const void *addr, size_t size)
{
    size_t at = (size_t)((const unsigned char *)addr - g_block);

    return g_reserved != 0 && (const unsigned char *)addr >= g_block && at <= g_reserved && size <= g_reserved - at;
}

void *host_mem_reserve(unsigned int size)
{
    void *result = NULL;

    if (size == 0 || size % GRAN != 0)
        return NULL;
    pthread_mutex_lock(&g_lock);
    if (g_reserved == 0) {
        if (size != g_block_size) {
            size_t had = g_block_size;

            ta_log("mem: the simulation block is %u KiB, not the %u KiB taken at the start", size >> 10,
                   (unsigned)(had >> 10));
            heap_caps_free(g_block);
            if (!block_take(size) && had != 0 && !block_take(had))
                ta_log("mem: the simulation block is lost");
        }
        if (size <= g_block_size) {
            memset(g_block, 0, size);
            g_reserved = size;
            result = g_block;
        }
    }
    if (result == NULL)
        ta_log("mem: cannot reserve %u KiB (PSRAM: largest free block %u KiB)", size >> 10,
               (unsigned)(heap_caps_get_largest_free_block(PSRAM_CAPS) >> 10));
    pthread_mutex_unlock(&g_lock);
    return result;
}

/* There is no choosing of addresses here. */
int host_mem_reserve_at(void *addr, unsigned int size)
{
    (void)addr;
    (void)size;
    return 0;
}

void *host_mem_commit(void *addr, unsigned int size)
{
    int ok;

    pthread_mutex_lock(&g_lock);
    ok = size != 0 && in_block(addr, size);
    pthread_mutex_unlock(&g_lock);
    return ok ? addr : NULL;
}

/* A later commit must read as zero. Size 0 is the whole block. */
void host_mem_decommit(void *addr, unsigned int size)
{
    pthread_mutex_lock(&g_lock);
    if (in_block(addr, size)) {
        touched_sample();
        if (size != 0)
            memset(addr, 0, size);
        else if (addr == (void *)g_block)
            memset(g_block, 0, g_reserved);
    }
    pthread_mutex_unlock(&g_lock);
}

void host_mem_release(void *addr)
{
    pthread_mutex_lock(&g_lock);
    if (g_reserved != 0 && addr == (void *)g_block) {
        touched_sample();
        g_reserved = 0;
    }
    pthread_mutex_unlock(&g_lock);
}

/* Read-only pages do not exist here: the call succeeds and changes nothing. */
int host_mem_protect(void *addr, unsigned int size, int access)
{
    (void)access;
    return addr != NULL && size != 0;
}

/* ---- questions about memory ---- */

static int readable(const void *p)
{
    return esp_ptr_external_ram(p) || esp_ptr_in_dram(p) || esp_ptr_in_drom(p);
}

/* Code and constants in flash share one range. PSRAM, internal RAM and that range are each one run of addresses: the two ends tell enough. */
int host_mem_readable(const void *addr, unsigned int size)
{
    const char *first = addr;
    const char *last = first + size - 1;

    if (size == 0)
        return 1;
    return addr != NULL && last >= first && readable(first) && readable(last) &&
           esp_ptr_external_ram(first) == esp_ptr_external_ram(last) && esp_ptr_in_dram(first) == esp_ptr_in_dram(last);
}

/*
 * The app is not one image in memory: its code and constants are in flash,
 * its data in internal RAM and PSRAM. host.h allows the answer "not found".
 * Only the fork's test harness asks.
 */
int host_image_range(const void **base, unsigned int *size)
{
    (void)base;
    (void)size;
    return 0;
}

/* ---- a heap apart from the C library's ---- */

void *host_mem_alloc(unsigned int size)
{
    return heap_caps_malloc(size, PSRAM_CAPS);
}

void host_mem_free(void *block)
{
    heap_caps_free(block);
}

/* ---- the report ---- */

void ta_mem_peaks(unsigned *committed, unsigned *touched)
{
    pthread_mutex_lock(&g_lock);
    touched_sample();
    if (committed != NULL)
        *committed = (unsigned)g_block_size;
    if (touched != NULL)
        *touched = (unsigned)g_touched_peak;
    pthread_mutex_unlock(&g_lock);
}

void ta_mem_report(const char *when)
{
    size_t now;

    pthread_mutex_lock(&g_lock);
    now = touched_sample();
    pthread_mutex_unlock(&g_lock);
    ta_log("mem (%s): simulation block %u KiB, written up to %u KiB, most %u KiB", when, (unsigned)(g_block_size >> 10),
           (unsigned)(now >> 10), (unsigned)(g_touched_peak >> 10));
    ta_log("mem (%s): PSRAM free %u KiB, least %u KiB, largest block %u KiB; internal free %u, least %u", when,
           (unsigned)(heap_caps_get_free_size(PSRAM_CAPS) >> 10),
           (unsigned)(heap_caps_get_minimum_free_size(PSRAM_CAPS) >> 10),
           (unsigned)(heap_caps_get_largest_free_block(PSRAM_CAPS) >> 10),
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
           (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
}
