/* SPDX-License-Identifier: MIT */
/*
 * String functions of the game that are not the same in every C library:
 * the ones that compare without letter case, change letter case, keep
 * state, allocate, or work on 16-bit wide characters.
 *
 * Bytes are unsigned when compared, and only A to Z and a to z are
 * letters: a byte from 128 to 255 has no other case.
 */
#include <string.h>

#include "tacrt_int.h"

static int lower(unsigned char c)
{
    return (c >= 'A' && c <= 'Z') ? c - 'A' + 'a' : c;
}

/* Returns -1, 0 or 1. */
int tacrt_stricmp(const char *a, const char *b)
{
    const unsigned char *p = (const unsigned char *)a;
    const unsigned char *q = (const unsigned char *)b;

    for (;; p++, q++) {
        int x = lower(*p), y = lower(*q);
        if (x != y)
            return x < y ? -1 : 1;
        if (x == 0)
            return 0;
    }
}

int tacrt_strnicmp(const char *a, const char *b, size_t n)
{
    const unsigned char *p = (const unsigned char *)a;
    const unsigned char *q = (const unsigned char *)b;

    for (; n > 0; n--, p++, q++) {
        int x = lower(*p), y = lower(*q);
        if (x != y)
            return x < y ? -1 : 1;
        if (x == 0)
            return 0;
    }
    return 0;
}

int tacrt_memicmp(const void *a, const void *b, unsigned n)
{
    const unsigned char *p = a, *q = b;

    for (; n > 0; n--, p++, q++) {
        int x = lower(*p), y = lower(*q);
        if (x != y)
            return x < y ? -1 : 1;
    }
    return 0;
}

char *tacrt_strlwr(char *s)
{
    for (char *p = s; *p; p++)
        if (*p >= 'A' && *p <= 'Z')
            *p += 'a' - 'A';
    return s;
}

char *tacrt_strupr(char *s)
{
    for (char *p = s; *p; p++)
        if (*p >= 'a' && *p <= 'z')
            *p -= 'a' - 'A';
    return s;
}

char *tacrt_strdup(const char *s)
{
    size_t n;
    char *copy;

    if (s == NULL)
        return NULL;
    n = strlen(s) + 1;
    copy = tacrt_malloc(n);
    if (copy != NULL)
        memcpy(copy, s, n);
    return copy;
}

char *tacrt_strrev(char *s)
{
    size_t n = strlen(s);

    for (size_t i = 0; i < n / 2; i++) {
        char t = s[i];
        s[i] = s[n - 1 - i];
        s[n - 1 - i] = t;
    }
    return s;
}

char *tacrt_strset(char *s, int c)
{
    for (char *p = s; *p; p++)
        *p = (char)c;
    return s;
}

char *tacrt_strnset(char *s, int c, size_t n)
{
    for (char *p = s; *p && n > 0; p++, n--)
        *p = (char)c;
    return s;
}

/* Copies up to and with the first byte c. Returns the place after it. */
void *tacrt_memccpy(void *dst, const void *src, int c, unsigned n)
{
    unsigned char *d = dst;
    const unsigned char *s = src;

    for (; n > 0; n--) {
        *d++ = *s;
        if (*s++ == (unsigned char)c)
            return d;
    }
    return NULL;
}

/* One position for the whole program, as in a program with one thread. */
static char *tok_next;

char *tacrt_strtok(char *s, const char *delims)
{
    unsigned char set[32] = {0};
    unsigned char *p, *start;

    for (const unsigned char *d = (const unsigned char *)delims; *d; d++)
        set[*d >> 3] |= (unsigned char)(1 << (*d & 7));

    p = (unsigned char *)(s != NULL ? s : tok_next);
    if (p == NULL)
        return NULL;
    while (*p && (set[*p >> 3] & (1 << (*p & 7))))
        p++;
    start = p;
    for (; *p; p++) {
        if (set[*p >> 3] & (1 << (*p & 7))) {
            *p++ = 0;
            break;
        }
    }
    tok_next = (char *)p;
    return start == p ? NULL : (char *)start;
}

/* The C locale: the order of the byte values. */
int tacrt_strcoll(const char *a, const char *b)
{
    int r = strcmp(a, b);

    return r < 0 ? -1 : r > 0;
}

size_t tacrt_strxfrm(char *dst, const char *src, size_t n)
{
    size_t len = strlen(src);

    if (n > 0) {
        strncpy(dst, src, n);
    }
    return len;
}

char *tacrt_strerror(int code)
{
    switch (code) {
    case 0: return "No error";
    case TACRT_ENOENT: return "No such file or directory";
    case TACRT_EBADF: return "Bad file descriptor";
    case TACRT_ENOMEM: return "Not enough space";
    case TACRT_EACCES: return "Permission denied";
    case TACRT_EEXIST: return "File exists";
    case TACRT_EINVAL: return "Invalid argument";
    case TACRT_EMFILE: return "Too many open files";
    case TACRT_ENOSPC: return "No space left on device";
    case TACRT_EDOM: return "Domain error";
    case TACRT_ERANGE: return "Result too large";
    default: return "Unknown error";
    }
}

/* Wide strings: 16-bit units. */

size_t tacrt_wcslen(const tacrt_wchar *s)
{
    size_t n = 0;

    while (s[n])
        n++;
    return n;
}

tacrt_wchar *tacrt_wcscpy(tacrt_wchar *dst, const tacrt_wchar *src)
{
    tacrt_wchar *d = dst;

    while ((*d++ = *src++) != 0)
        ;
    return dst;
}

tacrt_wchar *tacrt_wcsncpy(tacrt_wchar *dst, const tacrt_wchar *src, size_t n)
{
    size_t i = 0;

    for (; i < n && src[i]; i++)
        dst[i] = src[i];
    for (; i < n; i++)
        dst[i] = 0;
    return dst;
}

tacrt_wchar *tacrt_wcscat(tacrt_wchar *dst, const tacrt_wchar *src)
{
    tacrt_wcscpy(dst + tacrt_wcslen(dst), src);
    return dst;
}

int tacrt_wcscmp(const tacrt_wchar *a, const tacrt_wchar *b)
{
    for (;; a++, b++) {
        if (*a != *b)
            return *a < *b ? -1 : 1;
        if (*a == 0)
            return 0;
    }
}

int tacrt_wcsncmp(const tacrt_wchar *a, const tacrt_wchar *b, size_t n)
{
    for (; n > 0; n--, a++, b++) {
        if (*a != *b)
            return *a < *b ? -1 : 1;
        if (*a == 0)
            return 0;
    }
    return 0;
}

int tacrt_wcsicmp(const tacrt_wchar *a, const tacrt_wchar *b)
{
    for (;; a++, b++) {
        int x = *a < 128 ? lower((unsigned char)*a) : *a;
        int y = *b < 128 ? lower((unsigned char)*b) : *b;
        if (x != y)
            return x < y ? -1 : 1;
        if (x == 0)
            return 0;
    }
}

tacrt_wchar *tacrt_wcschr(const tacrt_wchar *s, int c)
{
    for (;; s++) {
        if (*s == (tacrt_wchar)c)
            return (tacrt_wchar *)s;
        if (*s == 0)
            return NULL;
    }
}

tacrt_wchar *tacrt_wcsrchr(const tacrt_wchar *s, int c)
{
    const tacrt_wchar *found = NULL;

    for (;; s++) {
        if (*s == (tacrt_wchar)c)
            found = s;
        if (*s == 0)
            return (tacrt_wchar *)found;
    }
}

/* Bytes and wide characters: one byte is one character (the C locale). */

int tacrt_mblen(const char *s, size_t n)
{
    if (s == NULL || *s == 0)
        return 0;
    return n > 0 ? 1 : -1;
}

int tacrt_mbtowc(tacrt_wchar *dst, const char *s, size_t n)
{
    if (s == NULL || n == 0)
        return 0;
    if (dst != NULL)
        *dst = (unsigned char)*s;
    return *s != 0;
}

int tacrt_wctomb(char *dst, int c)
{
    if (dst == NULL)
        return 0;
    if ((c & 0xffff) > 255) {
        *tacrt_errno() = 42; /* EILSEQ */
        return -1;
    }
    *dst = (char)c;
    return 1;
}

size_t tacrt_mbstowcs(tacrt_wchar *dst, const char *src, size_t n)
{
    size_t i = 0;

    if (dst == NULL)
        return strlen(src);
    for (; i < n; i++) {
        dst[i] = (unsigned char)src[i];
        if (src[i] == 0)
            break;
    }
    return i;
}

size_t tacrt_wcstombs(char *dst, const tacrt_wchar *src, size_t n)
{
    size_t i = 0;

    if (dst == NULL)
        return tacrt_wcslen(src);
    for (; i < n; i++) {
        if (src[i] > 255) {
            *tacrt_errno() = 42; /* EILSEQ */
            return (size_t)-1;
        }
        dst[i] = (char)src[i];
        if (src[i] == 0)
            break;
    }
    return i;
}
