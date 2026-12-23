/* SPDX-License-Identifier: MIT */
/*
 * Character classes and letter case for the game: the C locale of the
 * 1997 Microsoft runtime. Only ASCII has a class. The test functions
 * return the class bits (isdigit gives 4, isspace gives 8).
 */
#include "tacrt_int.h"

#define C_UPPER 0x01
#define C_LOWER 0x02
#define C_DIGIT 0x04
#define C_SPACE 0x08
#define C_PUNCT 0x10
#define C_CONTROL 0x20
#define C_BLANK 0x40
#define C_HEX 0x80

/* Class bits of a value. Outside 0 to 127 there are none. */
static int class_of(int c)
{
    int bits = 0;

    if (c < 0 || c > 127)
        return 0;
    if (c >= 'A' && c <= 'Z')
        bits |= C_UPPER;
    if (c >= 'a' && c <= 'z')
        bits |= C_LOWER;
    if (c >= '0' && c <= '9')
        bits |= C_DIGIT | C_HEX;
    if ((c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f'))
        bits |= C_HEX;
    if ((c >= 9 && c <= 13) || c == ' ')
        bits |= C_SPACE;
    if (c < 32 || c == 127)
        bits |= C_CONTROL;
    if (c == ' ')
        bits |= C_BLANK;
    if (c > 32 && c < 127 && !(bits & (C_UPPER | C_LOWER | C_DIGIT)))
        bits |= C_PUNCT;
    return bits;
}

int tacrt_isalpha(int c) { return class_of(c) & (C_UPPER | C_LOWER); }
int tacrt_isupper(int c) { return class_of(c) & C_UPPER; }
int tacrt_islower(int c) { return class_of(c) & C_LOWER; }
int tacrt_isdigit(int c) { return class_of(c) & C_DIGIT; }
int tacrt_isxdigit(int c) { return class_of(c) & C_HEX; }
int tacrt_isspace(int c) { return class_of(c) & C_SPACE; }
int tacrt_ispunct(int c) { return class_of(c) & C_PUNCT; }
int tacrt_isalnum(int c) { return class_of(c) & (C_UPPER | C_LOWER | C_DIGIT); }
int tacrt_isprint(int c) { return class_of(c) & (C_BLANK | C_PUNCT | C_UPPER | C_LOWER | C_DIGIT); }
int tacrt_isgraph(int c) { return class_of(c) & (C_PUNCT | C_UPPER | C_LOWER | C_DIGIT); }
int tacrt_iscntrl(int c) { return class_of(c) & C_CONTROL; }
int tacrt_isascii(int c) { return (unsigned)c < 128; }
int tacrt_toascii(int c) { return c & 0x7f; }
int tacrt_iscsym(int c) { return tacrt_isalnum(c) || c == '_'; }
int tacrt_iscsymf(int c) { return tacrt_isalpha(c) || c == '_'; }

int tacrt_toupper(int c)
{
    return (c >= 'a' && c <= 'z') ? c - 'a' + 'A' : c;
}

int tacrt_tolower(int c)
{
    return (c >= 'A' && c <= 'Z') ? c - 'A' + 'a' : c;
}

/* The game passes a wchar_t as an int of 16 significant bits. */
int tacrt_iswalpha(int c) { return tacrt_isalpha(c & 0xffff); }
int tacrt_iswupper(int c) { return tacrt_isupper(c & 0xffff); }
int tacrt_iswlower(int c) { return tacrt_islower(c & 0xffff); }
int tacrt_iswdigit(int c) { return tacrt_isdigit(c & 0xffff); }
int tacrt_iswxdigit(int c) { return tacrt_isxdigit(c & 0xffff); }
int tacrt_iswspace(int c) { return tacrt_isspace(c & 0xffff); }
int tacrt_iswpunct(int c) { return tacrt_ispunct(c & 0xffff); }
int tacrt_iswalnum(int c) { return tacrt_isalnum(c & 0xffff); }
int tacrt_iswprint(int c) { return tacrt_isprint(c & 0xffff); }
int tacrt_iswgraph(int c) { return tacrt_isgraph(c & 0xffff); }
int tacrt_iswcntrl(int c) { return tacrt_iscntrl(c & 0xffff); }
int tacrt_iswascii(int c) { return (c & 0xffff) < 128; }
int tacrt_towupper(int c) { return tacrt_toupper(c & 0xffff); }
int tacrt_towlower(int c) { return tacrt_tolower(c & 0xffff); }
