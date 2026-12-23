/* SPDX-License-Identifier: MIT */
/*
 * Character classes of the C locale: ASCII alone. A value from 128 to 255
 * is in no class and has no other letter case. The functions that test a
 * class return the class bits, not 1.
 */
#ifndef _INC_CTYPE
#define _INC_CTYPE

#include <_tacrt.h>

#pragma pack(push, 8)
#ifdef __cplusplus
extern "C" {
#endif

#define _UPPER 0x1
#define _LOWER 0x2
#define _DIGIT 0x4
#define _SPACE 0x8
#define _PUNCT 0x10
#define _CONTROL 0x20
#define _BLANK 0x40
#define _HEX 0x80
#define _ALPHA (0x0100 | _UPPER | _LOWER)

int __cdecl isalpha(int c) _TACRT(isalpha);
int __cdecl isupper(int c) _TACRT(isupper);
int __cdecl islower(int c) _TACRT(islower);
int __cdecl isdigit(int c) _TACRT(isdigit);
int __cdecl isxdigit(int c) _TACRT(isxdigit);
int __cdecl isspace(int c) _TACRT(isspace);
int __cdecl ispunct(int c) _TACRT(ispunct);
int __cdecl isalnum(int c) _TACRT(isalnum);
int __cdecl isprint(int c) _TACRT(isprint);
int __cdecl isgraph(int c) _TACRT(isgraph);
int __cdecl iscntrl(int c) _TACRT(iscntrl);
int __cdecl toupper(int c) _TACRT(toupper);
int __cdecl tolower(int c) _TACRT(tolower);
int __cdecl _toupper(int c) _TACRT(toupper);
int __cdecl _tolower(int c) _TACRT(tolower);
int __cdecl __isascii(int c) _TACRT(isascii);
int __cdecl __toascii(int c) _TACRT(toascii);
int __cdecl __iscsym(int c) _TACRT(iscsym);
int __cdecl __iscsymf(int c) _TACRT(iscsymf);
int __cdecl isascii(int c) _TACRT(isascii);
int __cdecl toascii(int c) _TACRT(toascii);

#ifndef _WCTYPE_DEFINED
#define _WCTYPE_DEFINED
int __cdecl iswalpha(wint_t c) _TACRT(iswalpha);
int __cdecl iswupper(wint_t c) _TACRT(iswupper);
int __cdecl iswlower(wint_t c) _TACRT(iswlower);
int __cdecl iswdigit(wint_t c) _TACRT(iswdigit);
int __cdecl iswxdigit(wint_t c) _TACRT(iswxdigit);
int __cdecl iswspace(wint_t c) _TACRT(iswspace);
int __cdecl iswpunct(wint_t c) _TACRT(iswpunct);
int __cdecl iswalnum(wint_t c) _TACRT(iswalnum);
int __cdecl iswprint(wint_t c) _TACRT(iswprint);
int __cdecl iswgraph(wint_t c) _TACRT(iswgraph);
int __cdecl iswcntrl(wint_t c) _TACRT(iswcntrl);
int __cdecl iswascii(wint_t c) _TACRT(iswascii);
wchar_t __cdecl towupper(wchar_t c) _TACRT(towupper);
wchar_t __cdecl towlower(wchar_t c) _TACRT(towlower);
#endif

#ifdef __cplusplus
}
#endif
#pragma pack(pop)

#endif
