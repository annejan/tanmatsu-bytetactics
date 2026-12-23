/* SPDX-License-Identifier: MIT */
/*
 * Strings and memory blocks.
 *
 * The functions without a tacrt_ name behave the same in every C library
 * and link straight to the platform's.
 */
#ifndef _INC_STRING
#define _INC_STRING

#include <_tacrt.h>

#pragma pack(push, 8)
#ifdef __cplusplus
extern "C" {
#endif

void *__cdecl memcpy(void *dst, const void *src, size_t n);
void *__cdecl memmove(void *dst, const void *src, size_t n);
void *__cdecl memset(void *dst, int c, size_t n);
int __cdecl memcmp(const void *a, const void *b, size_t n);
void *__cdecl memchr(const void *s, int c, size_t n);
size_t __cdecl strlen(const char *s);
char *__cdecl strcpy(char *dst, const char *src);
char *__cdecl strncpy(char *dst, const char *src, size_t n);
char *__cdecl strcat(char *dst, const char *src);
char *__cdecl strncat(char *dst, const char *src, size_t n);
int __cdecl strcmp(const char *a, const char *b);
int __cdecl strncmp(const char *a, const char *b, size_t n);
char *__cdecl strchr(const char *s, int c);
char *__cdecl strrchr(const char *s, int c);
char *__cdecl strstr(const char *s, const char *needle);
size_t __cdecl strcspn(const char *s, const char *reject);
size_t __cdecl strspn(const char *s, const char *accept);
char *__cdecl strpbrk(const char *s, const char *accept);

char *__cdecl strtok(char *s, const char *delims) _TACRT(strtok);
char *__cdecl strerror(int code) _TACRT(strerror);
int __cdecl strcoll(const char *a, const char *b) _TACRT(strcoll);
size_t __cdecl strxfrm(char *dst, const char *src, size_t n) _TACRT(strxfrm);

/* Letter case: only A to Z and a to z change or compare as equal. */
int __cdecl _stricmp(const char *a, const char *b) _TACRT(stricmp);
int __cdecl _strcmpi(const char *a, const char *b) _TACRT(stricmp);
int __cdecl stricmp(const char *a, const char *b) _TACRT(stricmp);
int __cdecl strcmpi(const char *a, const char *b) _TACRT(stricmp);
int __cdecl _stricoll(const char *a, const char *b) _TACRT(stricmp);
int __cdecl _strnicmp(const char *a, const char *b, size_t n) _TACRT(strnicmp);
int __cdecl strnicmp(const char *a, const char *b, size_t n) _TACRT(strnicmp);
int __cdecl _memicmp(const void *a, const void *b, unsigned n) _TACRT(memicmp);
int __cdecl memicmp(const void *a, const void *b, unsigned n) _TACRT(memicmp);
char *__cdecl _strlwr(char *s) _TACRT(strlwr);
char *__cdecl strlwr(char *s) _TACRT(strlwr);
char *__cdecl _strupr(char *s) _TACRT(strupr);
char *__cdecl strupr(char *s) _TACRT(strupr);

/* The copy comes from malloc. */
char *__cdecl _strdup(const char *s) _TACRT(strdup);
char *__cdecl strdup(const char *s) _TACRT(strdup);

char *__cdecl _strrev(char *s) _TACRT(strrev);
char *__cdecl strrev(char *s) _TACRT(strrev);
char *__cdecl _strset(char *s, int c) _TACRT(strset);
char *__cdecl strset(char *s, int c) _TACRT(strset);
char *__cdecl _strnset(char *s, int c, size_t n) _TACRT(strnset);
char *__cdecl strnset(char *s, int c, size_t n) _TACRT(strnset);
void *__cdecl _memccpy(void *dst, const void *src, int c, unsigned n) _TACRT(memccpy);
void *__cdecl memccpy(void *dst, const void *src, int c, unsigned n) _TACRT(memccpy);

#ifndef _WSTRING_DEFINED
#define _WSTRING_DEFINED
/* Wide strings: wchar_t is 16 bits. */
size_t __cdecl wcslen(const wchar_t *s) _TACRT(wcslen);
wchar_t *__cdecl wcscpy(wchar_t *dst, const wchar_t *src) _TACRT(wcscpy);
wchar_t *__cdecl wcsncpy(wchar_t *dst, const wchar_t *src, size_t n) _TACRT(wcsncpy);
wchar_t *__cdecl wcscat(wchar_t *dst, const wchar_t *src) _TACRT(wcscat);
int __cdecl wcscmp(const wchar_t *a, const wchar_t *b) _TACRT(wcscmp);
int __cdecl wcsncmp(const wchar_t *a, const wchar_t *b, size_t n) _TACRT(wcsncmp);
wchar_t *__cdecl wcschr(const wchar_t *s, wchar_t c) _TACRT(wcschr);
wchar_t *__cdecl wcsrchr(const wchar_t *s, wchar_t c) _TACRT(wcsrchr);
int __cdecl _wcsicmp(const wchar_t *a, const wchar_t *b) _TACRT(wcsicmp);
int __cdecl wcsicmp(const wchar_t *a, const wchar_t *b) _TACRT(wcsicmp);
#endif

#ifdef __cplusplus
}
#endif
#pragma pack(pop)

#endif
