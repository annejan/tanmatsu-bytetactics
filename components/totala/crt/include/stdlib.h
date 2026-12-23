/* SPDX-License-Identifier: MIT */
/*
 * General utilities: the heap, text to numbers and back, the 15-bit
 * random generator, sorting, leaving the program, path parts.
 */
#ifndef _INC_STDLIB
#define _INC_STDLIB

#include <_tacrt.h>

#pragma pack(push, 8)
#ifdef __cplusplus
extern "C" {
#endif

#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#define RAND_MAX 0x7fff
#define MB_CUR_MAX 1

#define _MAX_PATH 260
#define _MAX_DRIVE 3
#define _MAX_DIR 256
#define _MAX_FNAME 256
#define _MAX_EXT 256

#define __max(a, b) (((a) > (b)) ? (a) : (b))
#define __min(a, b) (((a) < (b)) ? (a) : (b))
#ifndef __cplusplus
#ifndef max
#define max(a, b) (((a) > (b)) ? (a) : (b))
#endif
#ifndef min
#define min(a, b) (((a) < (b)) ? (a) : (b))
#endif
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

/* These two link to the platform's: the same in every C library. */
int __cdecl abs(int n);
long __cdecl labs(long n);

typedef struct _div_t {
    int quot;
    int rem;
} div_t;
typedef struct _ldiv_t {
    long quot;
    long rem;
} ldiv_t;

/* Defined here: a struct result does not cross to the native side. */
static __inline div_t __cdecl div(int numer, int denom)
{
    div_t r;
    r.quot = numer / denom;
    r.rem = numer % denom;
    return r;
}
static __inline ldiv_t __cdecl ldiv(long numer, long denom)
{
    ldiv_t r;
    r.quot = numer / denom;
    r.rem = numer % denom;
    return r;
}

/* The compiler expands these four in place. */
unsigned int __cdecl _rotl(unsigned int value, int shift);
unsigned int __cdecl _rotr(unsigned int value, int shift);
unsigned long __cdecl _lrotl(unsigned long value, int shift);
unsigned long __cdecl _lrotr(unsigned long value, int shift);

int __cdecl atoi(const char *text) _TACRT(atoi);
long __cdecl atol(const char *text) _TACRT(atol);
__int64 __cdecl _atoi64(const char *text) _TACRT(atoi64);
long __cdecl strtol(const char *text, char **end, int radix) _TACRT(strtol);
unsigned long __cdecl strtoul(const char *text, char **end, int radix) _TACRT(strtoul);
double __cdecl strtod(const char *text, char **end) _TACRT(strtod);
/* See stdio.h on sscanf: the same holds for atof, rand and srand. */
#ifdef atof
double __cdecl atof(const char *text);
#else
double __cdecl atof(const char *text) _TACRT(atof);
#endif

char *__cdecl _itoa(int value, char *buf, int radix) _TACRT(itoa);
char *__cdecl itoa(int value, char *buf, int radix) _TACRT(itoa);
char *__cdecl _ltoa(long value, char *buf, int radix) _TACRT(ltoa);
char *__cdecl ltoa(long value, char *buf, int radix) _TACRT(ltoa);
char *__cdecl _ultoa(unsigned long value, char *buf, int radix) _TACRT(ultoa);
char *__cdecl ultoa(unsigned long value, char *buf, int radix) _TACRT(ultoa);
char *__cdecl _i64toa(__int64 value, char *buf, int radix) _TACRT(i64toa);
char *__cdecl _ui64toa(unsigned __int64 value, char *buf, int radix) _TACRT(ui64toa);

/* seed = seed * 214013 + 2531011; the result is bits 16 to 30. */
#ifdef rand
int __cdecl rand(void);
#else
int __cdecl rand(void) _TACRT(rand);
#endif
#ifdef srand
void __cdecl srand(unsigned int seed);
#else
void __cdecl srand(unsigned int seed) _TACRT(srand);
#endif

void __cdecl qsort(void *base, size_t count, size_t size,
                   int (__cdecl *compare)(const void *, const void *)) _TACRT(qsort);
void *__cdecl bsearch(const void *key, const void *base, size_t count, size_t size,
                      int (__cdecl *compare)(const void *, const void *)) _TACRT(bsearch);

typedef int (__cdecl *_onexit_t)(void);
#define onexit_t _onexit_t

int __cdecl atexit(void (__cdecl *handler)(void)) _TACRT(atexit);
_onexit_t __cdecl _onexit(_onexit_t handler) _TACRT(onexit);
_onexit_t __cdecl onexit(_onexit_t handler) _TACRT(onexit);
__declspec(noreturn) void __cdecl exit(int code) _TACRT(exit);
/* Leaves without running the atexit handlers. */
__declspec(noreturn) void __cdecl _exit(int code) _TACRT(_exit);
__declspec(noreturn) void __cdecl abort(void) _TACRT(abort);

char *__cdecl getenv(const char *name) _TACRT(getenv);
int __cdecl system(const char *command) _TACRT(system);

void __cdecl _splitpath(const char *path, char *drive, char *dir, char *fname, char *ext) _TACRT(splitpath);
void __cdecl _makepath(char *path, const char *drive, const char *dir, const char *fname, const char *ext) _TACRT(makepath);
char *__cdecl _fullpath(char *buf, const char *path, size_t size) _TACRT(fullpath);

/* One byte per character: the C locale. */
int __cdecl mblen(const char *s, size_t n) _TACRT(mblen);
int __cdecl mbtowc(wchar_t *dst, const char *s, size_t n) _TACRT(mbtowc);
int __cdecl wctomb(char *dst, wchar_t c) _TACRT(wctomb);
size_t __cdecl mbstowcs(wchar_t *dst, const char *src, size_t n) _TACRT(mbstowcs);
size_t __cdecl wcstombs(char *dst, const wchar_t *src, size_t n) _TACRT(wcstombs);

#ifndef errno
int *__cdecl _errno(void) _TACRT(errno);
#define errno (*_errno())
#endif

#ifdef __cplusplus
}
#endif
#pragma pack(pop)

#endif
