/* SPDX-License-Identifier: MIT */
/* What the game-side test files share: the calls into main.c. */
#ifndef LIBCXX5_TEST_H
#define LIBCXX5_TEST_H

extern "C" {
void* __cdecl t_alloc(unsigned int bytes);
void __cdecl t_free(void* p);
int __cdecl t_live(void);
unsigned int __cdecl t_last_bytes(void);
void __cdecl t_fail(const char* file, int line, const char* what);
void __cdecl t_note(const char* text, int value);
int __cdecl t_catches(void (__cdecl* fn)(void));
}

extern int g_checks;

#define CHECK(x) \
    do { \
        ++g_checks; \
        if (!(x)) \
            t_fail(__FILE__, __LINE__, #x); \
    } while (0)

#endif
