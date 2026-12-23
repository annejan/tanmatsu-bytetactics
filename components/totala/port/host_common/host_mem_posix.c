/* SPDX-License-Identifier: MIT */
/*
 * Address space and pages for the game, on mmap and mprotect (Linux).
 * The badge has no such calls and gets its own file in place of this one.
 *
 * A reserved range is a mapping with no access. Committing pages gives them
 * read and write access; the kernel hands out a zeroed page at the first
 * touch. Decommitting maps fresh no-access pages over the old ones, so a
 * later commit reads as zero again, as on Windows.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <fcntl.h>
#include <link.h>
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "host.h"
#include "ta_port.h"
#include "ta_sys.h"

#ifndef MAP_NORESERVE
#define MAP_NORESERVE 0
#endif

/* Windows hands out address space in steps of 64 KiB. */
#define GRAN ((uintptr_t)0x10000)
#define REGIONS 64

/*
 * Where a 32-bit program's ranges go when the place is free: below 2 GiB,
 * because game code compares some pointers as signed numbers.
 */
#ifndef TA_MEM_HINT_BASE
#define TA_MEM_HINT_BASE 0x40000000u
#endif
#define TA_MEM_HINT_END 0x80000000u

struct region {
    uintptr_t base;
    size_t size;            /* bytes; 0 for a free slot */
    unsigned char *bits;    /* one bit for each committed page */
    size_t committed;       /* bytes */
};

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static struct region g_region[REGIONS];
static size_t g_page;
static size_t g_committed_now, g_committed_peak, g_touched_peak;

static size_t page_size(void)
{
    if (g_page == 0)
        g_page = (size_t)sysconf(_SC_PAGESIZE);
    return g_page;
}

static uintptr_t round_up(uintptr_t v, uintptr_t step)
{
    return (v + step - 1) & ~(step - 1);
}

static struct region *free_slot(void)
{
    for (int i = 0; i < REGIONS; i++)
        if (g_region[i].size == 0)
            return &g_region[i];
    ta_log("mem: more than %d reserved ranges", REGIONS);
    return NULL;
}

/* The range that holds all of start..end, or NULL. */
static struct region *region_of(uintptr_t start, uintptr_t end)
{
    for (int i = 0; i < REGIONS; i++) {
        struct region *r = &g_region[i];
        if (r->size != 0 && start >= r->base && end <= r->base + r->size)
            return r;
    }
    return NULL;
}

/* A range that holds any of start..end, or NULL. */
static struct region *region_touching(uintptr_t start, uintptr_t end)
{
    for (int i = 0; i < REGIONS; i++) {
        struct region *r = &g_region[i];
        if (r->size != 0 && start < r->base + r->size && end > r->base)
            return r;
    }
    return NULL;
}

static int bit_get(const struct region *r, size_t page)
{
    return (r->bits[page >> 3] >> (page & 7)) & 1;
}

static void bit_put(struct region *r, size_t page, int on)
{
    if (on)
        r->bits[page >> 3] |= (unsigned char)(1u << (page & 7));
    else
        r->bits[page >> 3] &= (unsigned char)~(1u << (page & 7));
}

static int region_record(struct region *r, uintptr_t base, size_t size)
{
    r->bits = calloc(1, size / page_size() / 8 + 1);
    if (r->bits == NULL)
        return -1;
    r->base = base;
    r->size = size;
    r->committed = 0;
    return 0;
}

/* The lowest free place for len bytes below 2 GiB, or NULL. */
static void *low_hint(size_t len)
{
    uintptr_t at = TA_MEM_HINT_BASE;
    struct region *r;

    if (sizeof(void *) != 4)
        return NULL;
    while (at + len > at && at + len <= TA_MEM_HINT_END) {
        r = region_touching(at, at + len);
        if (r == NULL)
            return (void *)at;
        at = round_up(r->base + r->size, GRAN);
    }
    return NULL;
}

/* The bytes of a range that were read or written, and the end of the last such page. */
static size_t region_touched(const struct region *r, size_t *highest)
{
    unsigned char vec[4096];
    size_t page = page_size();
    size_t pages = r->size / page;
    size_t touched = 0;

    *highest = 0;
    for (size_t first = 0; first < pages; first += sizeof vec) {
        size_t n = pages - first < sizeof vec ? pages - first : sizeof vec;

        if (mincore((void *)(r->base + first * page), n * page, vec) != 0)
            continue;
        for (size_t i = 0; i < n; i++) {
            if (vec[i] & 1) {
                touched += page;
                *highest = (first + i + 1) * page;
            }
        }
    }
    return touched;
}

/* Touched pages only go away with their range: measure before that happens. */
static size_t touched_sample(void)
{
    size_t total = 0, highest;

    for (int i = 0; i < REGIONS; i++)
        if (g_region[i].size != 0)
            total += region_touched(&g_region[i], &highest);
    if (total > g_touched_peak)
        g_touched_peak = total;
    return total;
}

/*
 * With huge pages one touched byte would bring in 2 MiB, and the count of
 * touched bytes would say more than the game used.
 */
static void small_pages(uintptr_t base, size_t len)
{
#ifdef MADV_NOHUGEPAGE
    madvise((void *)base, len, MADV_NOHUGEPAGE);
#else
    (void)base;
    (void)len;
#endif
}

/* ---- reserve, commit, release ---- */

void *host_mem_reserve(unsigned int size)
{
    size_t len = round_up(size, page_size());
    size_t total = len + GRAN;
    struct region *r;
    uintptr_t at, base;
    void *p;

    if (size == 0 || len < size || total < len)
        return NULL;
    pthread_mutex_lock(&g_lock);
    r = free_slot();
    p = r != NULL ? mmap(low_hint(total), total, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0)
                  : MAP_FAILED;
    if (p == MAP_FAILED) {
        pthread_mutex_unlock(&g_lock);
        return NULL;
    }
    /* Keep the part that starts on a 64 KiB step. */
    at = (uintptr_t)p;
    base = round_up(at, GRAN);
    if (base > at)
        munmap(p, base - at);
    if (at + total > base + len)
        munmap((void *)(base + len), at + total - base - len);
    if (region_record(r, base, len) != 0) {
        munmap((void *)base, len);
        base = 0;
    }
    if (base != 0)
        small_pages(base, len);
    pthread_mutex_unlock(&g_lock);
    if (sizeof(void *) == 4 && base != 0 && base + len - 1 >= TA_MEM_HINT_END)
        ta_log("mem: %lu KiB reserved at %p, above 2 GiB (the place below was taken)", (unsigned long)(len >> 10),
               (void *)base);
    return (void *)base;
}

int host_mem_reserve_at(void *addr, unsigned int size)
{
    uintptr_t at = (uintptr_t)addr;
    size_t len = round_up(size, page_size());
    struct region *r;
    int flags = MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE;
    void *p = MAP_FAILED;
    int ok = 0;

    if (addr == NULL || size == 0 || at % GRAN != 0 || at + len < at)
        return 0;
#ifdef MAP_FIXED_NOREPLACE
    flags |= MAP_FIXED_NOREPLACE;
#endif
    pthread_mutex_lock(&g_lock);
    r = free_slot();
    if (r != NULL && region_touching(at, at + len) == NULL)
        p = mmap(addr, len, PROT_NONE, flags, -1, 0);
    if (p != MAP_FAILED) {
        /* A kernel that does not know the flag may answer another place. */
        if (p == addr && region_record(r, at, len) == 0) {
            small_pages(at, len);
            ok = 1;
        } else {
            munmap(p, len);
        }
    }
    pthread_mutex_unlock(&g_lock);
    return ok;
}

void *host_mem_commit(void *addr, unsigned int size)
{
    size_t page = page_size();
    uintptr_t start = (uintptr_t)addr & ~(uintptr_t)(page - 1);
    uintptr_t end = round_up((uintptr_t)addr + size, page);
    struct region *r;
    void *result = NULL;

    if (addr == NULL || size == 0 || end <= start)
        return NULL;
    pthread_mutex_lock(&g_lock);
    r = region_of(start, end);
    if (r != NULL && mprotect((void *)start, end - start, PROT_READ | PROT_WRITE) == 0) {
        for (size_t i = (start - r->base) / page; i < (end - r->base) / page; i++) {
            if (!bit_get(r, i)) {
                bit_put(r, i, 1);
                r->committed += page;
                g_committed_now += page;
            }
        }
        if (g_committed_now > g_committed_peak)
            g_committed_peak = g_committed_now;
        result = (void *)start;
    }
    pthread_mutex_unlock(&g_lock);
    return result;
}

void host_mem_decommit(void *addr, unsigned int size)
{
    size_t page = page_size();
    uintptr_t start = (uintptr_t)addr & ~(uintptr_t)(page - 1);
    uintptr_t end = round_up((uintptr_t)addr + size, page);
    struct region *r;

    if (addr == NULL)
        return;
    pthread_mutex_lock(&g_lock);
    r = region_of(start, end > start ? end : start + 1);
    if (r != NULL && size == 0) {
        /* Size 0 means the whole range, and only at its start. */
        end = r->base + r->size;
        if (start != r->base)
            r = NULL;
    }
    if (r != NULL) {
        touched_sample();
        if (mmap((void *)start, end - start, PROT_NONE, MAP_FIXED | MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1,
                 0) != MAP_FAILED) {
            for (size_t i = (start - r->base) / page; i < (end - r->base) / page; i++) {
                if (bit_get(r, i)) {
                    bit_put(r, i, 0);
                    r->committed -= page;
                    g_committed_now -= page;
                }
            }
        }
    }
    pthread_mutex_unlock(&g_lock);
}

void host_mem_release(void *addr)
{
    if (addr == NULL)
        return;
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < REGIONS; i++) {
        struct region *r = &g_region[i];

        if (r->size == 0 || r->base != (uintptr_t)addr)
            continue;
        touched_sample();
        munmap((void *)r->base, r->size);
        g_committed_now -= r->committed;
        free(r->bits);
        memset(r, 0, sizeof *r);
        break;
    }
    pthread_mutex_unlock(&g_lock);
}

int host_mem_protect(void *addr, unsigned int size, int access)
{
    size_t page = page_size();
    uintptr_t start = (uintptr_t)addr & ~(uintptr_t)(page - 1);
    uintptr_t end = round_up((uintptr_t)addr + size, page);
    struct region *r;
    int ok = 1;

    if (addr == NULL || size == 0 || end <= start)
        return 0;
    pthread_mutex_lock(&g_lock);
    /* In a reserved range only committed pages have an access to set. */
    r = region_touching(start, end);
    if (r != NULL) {
        ok = start >= r->base && end <= r->base + r->size;
        for (size_t i = (start - r->base) / page; ok && i < (end - r->base) / page; i++)
            ok = bit_get(r, i);
    }
    /* Other memory (the game protects blocks of its heap) goes straight to the kernel. */
    if (ok)
        ok = mprotect((void *)start, end - start, access == HOST_MEM_READONLY ? PROT_READ : PROT_READ | PROT_WRITE) ==
             0;
    pthread_mutex_unlock(&g_lock);
    return ok;
}

/* ---- questions about memory ---- */

/*
 * A write() from an address fails with EFAULT, and with no signal, when the
 * address cannot be read. One byte of each page goes into a pipe and out.
 */
int host_mem_readable(const void *addr, unsigned int size)
{
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    static int probe[2] = {-1, -1};
    size_t page = page_size();
    uintptr_t at = (uintptr_t)addr;
    uintptr_t last = at + size - 1;
    int ok = 1;

    if (size == 0)
        return 1;
    if (addr == NULL || last < at)
        return 0;
    pthread_mutex_lock(&lock);
    if (probe[0] < 0 && pipe(probe) != 0) {
        probe[0] = -1;
        pthread_mutex_unlock(&lock);
        return 1;
    }
    for (;;) {
        char c;
        ssize_t n;

        do
            n = write(probe[1], (const void *)at, 1);
        while (n < 0 && errno == EINTR);
        if (n != 1) {
            ok = 0;
            break;
        }
        while (read(probe[0], &c, 1) < 0 && errno == EINTR)
            ;
        if ((at | (page - 1)) >= last)
            break;
        at = (at | (page - 1)) + 1;
    }
    pthread_mutex_unlock(&lock);
    return ok;
}

static int image_of_program(struct dl_phdr_info *info, size_t size, void *data)
{
    uintptr_t *range = data;
    uintptr_t low = UINTPTR_MAX, high = 0;

    (void)size;
    for (int i = 0; i < info->dlpi_phnum; i++) {
        const ElfW(Phdr) *ph = &info->dlpi_phdr[i];
        uintptr_t start = info->dlpi_addr + ph->p_vaddr;

        if (ph->p_type != PT_LOAD)
            continue;
        if (start < low)
            low = start;
        if (start + ph->p_memsz > high)
            high = start + ph->p_memsz;
    }
    range[0] = low;
    range[1] = high;
    return 1;   /* the first object is the program itself */
}

int host_image_range(const void **base, unsigned int *size)
{
    uintptr_t range[2] = {0, 0};

    dl_iterate_phdr(image_of_program, range);
    if (range[1] <= range[0])
        return 0;
    *base = (const void *)range[0];
    *size = (unsigned int)(range[1] - range[0]);
    return 1;
}

/* ---- a heap apart from the C library's ---- */

/*
 * Blocks come in sizes of 16 bytes to 32 KiB, each a power of two, cut from
 * mappings of 256 KiB that are never given back. A larger block is a mapping
 * of its own. Eight bytes before each block hold its size class.
 */
#define HEAP_CLASSES 12
#define HEAP_CHUNK ((size_t)0x40000)
#define HEAP_LARGE 0xffffffffu

struct heap_head {
    uint32_t cls;
    uint32_t bytes;     /* of the block with its head, or of a large block's mapping */
};

static pthread_mutex_t g_heap_lock = PTHREAD_MUTEX_INITIALIZER;
static void *g_heap_free[HEAP_CLASSES];
static size_t g_heap_now, g_heap_peak;

void *host_mem_alloc(unsigned int size)
{
    size_t need = (size_t)size + sizeof(struct heap_head);
    size_t bytes = 16;
    unsigned cls = 0;
    struct heap_head *head = NULL;

    if (need < size)
        return NULL;
    while (cls < HEAP_CLASSES && bytes < need) {
        bytes <<= 1;
        cls++;
    }
    pthread_mutex_lock(&g_heap_lock);
    if (cls == HEAP_CLASSES) {
        bytes = round_up(need, page_size());
        head = mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (head == MAP_FAILED)
            head = NULL;
        cls = HEAP_LARGE;
    } else {
        if (g_heap_free[cls] == NULL) {
            char *chunk = mmap(NULL, HEAP_CHUNK, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);

            for (size_t at = 0; chunk != MAP_FAILED && at + bytes <= HEAP_CHUNK; at += bytes) {
                *(void **)(chunk + at + sizeof(struct heap_head)) = g_heap_free[cls];
                g_heap_free[cls] = chunk + at;
            }
        }
        head = g_heap_free[cls];
        if (head != NULL)
            g_heap_free[cls] = *(void **)(head + 1);
    }
    if (head != NULL) {
        head->cls = cls;
        head->bytes = (uint32_t)bytes;
        g_heap_now += bytes;
        if (g_heap_now > g_heap_peak)
            g_heap_peak = g_heap_now;
    }
    pthread_mutex_unlock(&g_heap_lock);
    return head != NULL ? head + 1 : NULL;
}

void host_mem_free(void *block)
{
    struct heap_head *head;

    if (block == NULL)
        return;
    head = (struct heap_head *)block - 1;
    pthread_mutex_lock(&g_heap_lock);
    if (head->cls == HEAP_LARGE) {
        g_heap_now -= head->bytes;
        munmap(head, head->bytes);
    } else if (head->cls < HEAP_CLASSES && head->bytes == (16u << head->cls)) {
        unsigned cls = head->cls;

        g_heap_now -= head->bytes;
        head->cls = HEAP_CLASSES;   /* marks a free block: a second free is refused */
        *(void **)(head + 1) = g_heap_free[cls];
        g_heap_free[cls] = head;
    } else {
        ta_log("mem: host_mem_free of %p, which is not a live block", block);
    }
    pthread_mutex_unlock(&g_heap_lock);
}

/* ---- the report ---- */

void ta_mem_peaks(unsigned *committed, unsigned *touched)
{
    pthread_mutex_lock(&g_lock);
    touched_sample();
    if (committed != NULL)
        *committed = (unsigned)g_committed_peak;
    if (touched != NULL)
        *touched = (unsigned)g_touched_peak;
    pthread_mutex_unlock(&g_lock);
}

void ta_mem_report(const char *when)
{
    size_t now;

    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < REGIONS; i++) {
        const struct region *r = &g_region[i];
        size_t highest, touched;

        if (r->size == 0)
            continue;
        touched = region_touched(r, &highest);
        ta_log("mem (%s): range %p: reserved %lu KiB, committed %lu KiB, touched %lu KiB, last touched page ends at %lu KiB",
               when, (void *)r->base, (unsigned long)(r->size >> 10), (unsigned long)(r->committed >> 10),
               (unsigned long)(touched >> 10), (unsigned long)(highest >> 10));
    }
    now = touched_sample();
    ta_log("mem (%s): committed now %lu KiB, most %lu KiB; touched now %lu KiB, most %lu KiB; host_mem_alloc now %lu KiB, most %lu KiB",
           when, (unsigned long)(g_committed_now >> 10), (unsigned long)(g_committed_peak >> 10),
           (unsigned long)(now >> 10), (unsigned long)(g_touched_peak >> 10), (unsigned long)(g_heap_now >> 10),
           (unsigned long)(g_heap_peak >> 10));
    pthread_mutex_unlock(&g_lock);
}
