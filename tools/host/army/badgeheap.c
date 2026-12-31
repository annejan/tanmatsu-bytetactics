/* SPDX-License-Identifier: MIT */
/*
 * Gives the PC build of the game a heap like the badge's. LD_PRELOAD.
 *
 * Every allocation that the program itself makes (not those of SDL or the C
 * library) comes from one block of BH_KB KiB, managed by ESP-IDF's own
 * allocator, so the size, the overhead and the fragmentation are the badge's.
 * When that block is full, malloc returns NULL, as it does there.
 *
 *   BH_KB       size of the heap in KiB (17728 is what build 1 had after the
 *               simulation block; take off what only the badge needs)
 *   BH_OUT      a file for one line a second: seconds, free, least free,
 *               largest free block, blocks, failed allocations
 *   BH_LATER_S  seconds after the start, and
 *   BH_LATER_KB the bytes free that are left at that moment: the rest is
 *               taken in pieces of 4 KiB. It makes a match run out.
 *
 *   BH_POKE     hex address=number: a word of the program that is written at
 *               the second BH_LATER_S. For a limit of the game, for example the
 *               capacity of its pool of effects.
 *
 *   BH_SAVE_KB  the bytes free that are left when the game makes the file of a
 *               saved game: after its check whether there is room. BH_SAVE_N:
 *               at which one, 1 is the first. What was taken comes back when
 *               the game removes or renames that file, or after 10 s.
 *
 * build.sh builds it from the allocator's source in the ESP-IDF tree.
 */
#define _GNU_SOURCE
#include <link.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include "tlsf.h"

extern void *__libc_malloc(size_t);
extern void __libc_free(void *);
extern void *__libc_realloc(void *, size_t);
extern void *__libc_calloc(size_t, size_t);

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static tlsf_t heap;
static char *base, *end;
static uintptr_t exe_first, exe_last;
static size_t total, freed, least, failed, blocks, last_failed;
static size_t largest_seen;

/* Says which request found no room. */
static void tell(size_t n)
{
    failed++;
    last_failed = n;
    fprintf(stderr, "heap: no room for %zu bytes, %zu free\n", n, freed);
}

static int mine(const void *p) { return (const char *)p >= base && (const char *)p < end; }
static int from_exe(void *ra) { return heap != NULL && (uintptr_t)ra >= exe_first && (uintptr_t)ra < exe_last; }

static void *take(size_t n)
{
    void *p;

    pthread_mutex_lock(&lock);
    p = tlsf_malloc(heap, n);
    if (p != NULL) {
        freed -= tlsf_block_size(p) + tlsf_alloc_overhead();
        blocks++;
        if (freed < least)
            least = freed;
    } else {
        tell(n);
    }
    pthread_mutex_unlock(&lock);
    return p;
}

static void give(void *p)
{
    pthread_mutex_lock(&lock);
    freed += tlsf_block_size(p) + tlsf_alloc_overhead();
    blocks--;
    tlsf_free(heap, p);
    pthread_mutex_unlock(&lock);
}

void *malloc(size_t n)
{
    return from_exe(__builtin_return_address(0)) ? take(n) : __libc_malloc(n);
}

void *calloc(size_t a, size_t b)
{
    void *p;

    if (!from_exe(__builtin_return_address(0)))
        return __libc_calloc(a, b);
    p = take(a * b);
    return p != NULL ? memset(p, 0, a * b) : NULL;
}

void free(void *p)
{
    if (mine(p))
        give(p);
    else
        __libc_free(p);
}

void *realloc(void *old, size_t n)
{
    void *p;
    size_t before;

    if (old == NULL)
        return from_exe(__builtin_return_address(0)) ? take(n) : __libc_malloc(n);
    if (!mine(old))
        return __libc_realloc(old, n);
    if (n == 0) {
        give(old);
        return NULL;
    }
    pthread_mutex_lock(&lock);
    before = tlsf_block_size(old);
    p = tlsf_realloc(heap, old, n);
    if (p != NULL) {
        freed += before;
        freed -= tlsf_block_size(p);
        if (freed < least)
            least = freed;
    } else {
        tell(n);
    }
    pthread_mutex_unlock(&lock);
    return p;
}

/* BH_SAVE_KB: a chain of the pieces that were taken. */
static void *held;
static unsigned held_at, now_s;
static int save_least_shown;

static void give_back(void)
{
    while (held != NULL) {
        void *next = *(void **)held;
        give(held);
        held = next;
    }
}

static void saving(const char *path)
{
    static int seen;
    const char *left = getenv("BH_SAVE_KB"), *which = getenv("BH_SAVE_N");
    const char *name = path != NULL ? strrchr(path, '/') : NULL;

    if (heap == NULL || left == NULL || name == NULL || strcasecmp(name, "/saving.tmp") != 0)
        return;
    if (++seen != (which != NULL ? atoi(which) : 1))
        return;
    fprintf(stderr, "heap: a save begins with %zu bytes free\n", freed);
    while (freed > (size_t)atoi(left) * 1024) {
        void *p = take(4096);
        if (p == NULL)
            break;
        *(void **)p = held;
        held = p;
    }
    held_at = now_s;
    least = freed;
    save_least_shown = 1;
    fprintf(stderr, "heap: now %zu bytes free\n", freed);
}

static void saved(void)
{
    if (!save_least_shown)
        return;
    save_least_shown = 0;
    fprintf(stderr, "heap: the least while saving was %zu bytes, %zu failed so far\n", least, failed);
    give_back();
}

int open(const char *path, int flags, ...)
{
    static int (*real)(const char *, int, ...);
    va_list more;
    int mode = 0;

    va_start(more, flags);
    if (flags & O_CREAT) {
        mode = va_arg(more, int);
        saving(path);
    }
    va_end(more);
    if (real == NULL)
        real = (int (*)(const char *, int, ...))dlsym(RTLD_NEXT, "open");
    return real(path, flags, mode);
}

FILE *fopen(const char *path, const char *how)
{
    static FILE *(*real)(const char *, const char *);

    if (how[0] == 'w')
        saving(path);
    if (real == NULL)
        real = (FILE *(*)(const char *, const char *))dlsym(RTLD_NEXT, "fopen");
    return real(path, how);
}

int rename(const char *from, const char *to)
{
    static int (*real)(const char *, const char *);

    saved();
    if (real == NULL)
        real = (int (*)(const char *, const char *))dlsym(RTLD_NEXT, "rename");
    return real(from, to);
}

/* What the port asks for on the badge (tacrt_heap_free), found with dlsym. */
size_t ta_test_heap_free(void)
{
    return freed;
}

static bool walk(void *p, size_t size, int used, void *user)
{
    (void)p;
    (void)user;
    if (!used && size > largest_seen)
        largest_seen = size;
    return true;
}

static size_t largest(void)
{
    size_t n;

    pthread_mutex_lock(&lock);
    largest_seen = 0;
    tlsf_walk_pool(tlsf_get_pool(heap), walk, NULL);
    n = largest_seen;
    pthread_mutex_unlock(&lock);
    return n;
}

static void *report(void *arg)
{
    const char *path = getenv("BH_OUT"), *later = getenv("BH_LATER_S"), *left = getenv("BH_LATER_KB");
    unsigned at = later != NULL ? (unsigned)atoi(later) : 0;
    FILE *f = path != NULL ? fopen(path, "w") : NULL;

    (void)arg;
    if (f != NULL)
        setvbuf(f, NULL, _IOLBF, 0);
    for (unsigned s = 1;; s++) {
        struct timespec second = { 1, 0 };

        nanosleep(&second, NULL);
        now_s = s;
        if (save_least_shown && s > held_at + 10)
            saved();
        if (at != 0 && s == at && getenv("BH_POKE") != NULL) {
            char *value;
            unsigned long where = strtoul(getenv("BH_POKE"), &value, 16);

            if (*value == '=')
                *(volatile int *)where = atoi(value + 1);
        }
        if (at != 0 && s == at && left != NULL) {
            while (freed > (size_t)atoi(left) * 1024 && take(4096) != NULL) {
            }
        }
        if (f != NULL)
            fprintf(f, "%u free %zu least %zu largest %zu blocks %zu failed %zu last %zu\n", s, freed >> 10, least >> 10,
                    largest() >> 10, blocks, failed, last_failed);
    }
    return NULL;
}

static int range(struct dl_phdr_info *info, size_t size, void *data)
{
    (void)size;
    (void)data;
    exe_first = UINTPTR_MAX;
    for (int i = 0; i < info->dlpi_phnum; i++) {
        const ElfW(Phdr) *h = &info->dlpi_phdr[i];
        uintptr_t from = info->dlpi_addr + h->p_vaddr;

        if (h->p_type != PT_LOAD)
            continue;
        if (from < exe_first)
            exe_first = from;
        if (from + h->p_memsz > exe_last)
            exe_last = from + h->p_memsz;
    }
    return 1; /* the program is the first */
}

__attribute__((constructor)) static void start(void)
{
    const char *kb = getenv("BH_KB");
    extern char *program_invocation_short_name;
    pthread_t thread;
    size_t size = kb != NULL ? (size_t)atoi(kb) * 1024 : 0;

    if (size == 0 || strcmp(program_invocation_short_name, "totala") != 0)
        return;
    /* Low: 1997 code compares some pointers as signed numbers. */
    base = mmap((void *)0x30000000, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (base == MAP_FAILED)
        abort();
    end = base + size;
    dl_iterate_phdr(range, NULL);
    heap = tlsf_create_with_pool(base, size, size);
    total = freed = least = size - tlsf_size(heap) - tlsf_pool_overhead();
    pthread_create(&thread, NULL, report, NULL);
}
