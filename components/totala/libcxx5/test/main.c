/* SPDX-License-Identifier: MIT */
/*
 * Native side of the library test: memory, messages and the failure hook
 * for the game-side test files. Build and run with run.sh.
 */
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int libcxx5_test(void);
int libcxx5_test_rename(void);
int libcxx5_test_xutil(void);

static int failures;
static long allocs, frees;
static unsigned last_bytes;
static jmp_buf *catcher;

/*
 * The game side's operator new and operator delete. A block is
 * { size, mark, the caller's bytes, 4 guard bytes }, so that a write past
 * either end and a second free of one block are seen. New bytes are 0xcd.
 */
#define MARK_LIVE 0x4c495645u
#define MARK_FREE 0x46524545u
#define GUARD 0xa5

void *t_alloc(unsigned bytes)
{
    unsigned *block = malloc(8 + bytes + 4);

    allocs++;
    last_bytes = bytes;
    block[0] = bytes;
    block[1] = MARK_LIVE;
    memset(block + 2, 0xcd, bytes);
    memset((char *)(block + 2) + bytes, GUARD, 4);
    return block + 2;
}

void t_free(void *p)
{
    unsigned *block = (unsigned *)p - 2;
    const unsigned char *end;
    int i;

    if (p == NULL)
        return;
    frees++;
    if (block[1] != MARK_LIVE) {
        failures++;
        printf("FAIL free of %p: %s\n", p, block[1] == MARK_FREE ? "freed twice" : "not a block, or its start is overwritten");
        return;
    }
    end = (const unsigned char *)p + block[0];
    for (i = 0; i < 4; i++) {
        if (end[i] != GUARD) {
            failures++;
            printf("FAIL free of %p: write past the end of %u bytes\n", p, block[0]);
            break;
        }
    }
    block[1] = MARK_FREE;
    memset(p, 0xdd, block[0]);
    free(block);
}

/* Blocks allocated and not yet freed. */
int t_live(void)
{
    return (int)(allocs - frees);
}

/* The size asked of the latest allocation. */
unsigned t_last_bytes(void)
{
    return last_bytes;
}

void t_fail(const char *file, int line, const char *what)
{
    failures++;
    printf("FAIL %s:%d: %s\n", file, line, what);
}

void t_note(const char *text, int value)
{
    printf("  %s %d\n", text, value);
}

/* The library's way out of a length or range error. */
void tacxx_fail(const char *what)
{
    if (catcher != NULL)
        longjmp(*catcher, 1);
    printf("tacxx_fail outside a test: %s\n", what);
    exit(2);
}

/* Runs fn and returns 1 when it ended in tacxx_fail. */
int t_catches(void (*fn)(void))
{
    jmp_buf here;
    int caught = 0;

    catcher = &here;
    if (setjmp(here) == 0)
        fn();
    else
        caught = 1;
    catcher = NULL;
    return caught;
}

int main(void)
{
    int n1 = libcxx5_test();
    int n2 = libcxx5_test_rename();
    int n3 = libcxx5_test_xutil();

    printf("libcxx5 test: %d checks, %d failures\n", n1 + n2 + n3, failures);
    return failures != 0;
}
