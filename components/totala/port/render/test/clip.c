/* SPDX-License-Identifier: LicenseRef-TotalAnnihilation-Derived */
/* IsLineVisible on its own: return value and the four changed coordinates,
   assembly against the static C helper. Prints one line; exit 1 on a difference. */
#include <signal.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>

#include "../ta_blit_line.c"

extern char asm_IsLineVisible[];

static sigjmp_buf escape;
static void on_fault(int sig) { siglongjmp(escape, sig); }

/* cdecl, but the routine leaves its results in the argument slots. */
static int reference(const ta_surface *s, int32_t v[4])
{
    int ret;
    __asm__ volatile("pushl 12(%[v])\n\tpushl 8(%[v])\n\tpushl 4(%[v])\n\tpushl (%[v])\n\tpushl %[s]\n\t"
                     "call asm_IsLineVisible\n\taddl $4, %%esp\n\t"
                     "popl (%[v])\n\tpopl 4(%[v])\n\tpopl 8(%[v])\n\tpopl 12(%[v])"
                     : "=a"(ret) : [v] "S"(v), [s] "D"(s) : "ecx", "edx", "memory", "cc");
    return ret;
}

static uint64_t state;
static uint32_t rnd(void)
{
    uint64_t z = (state += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    return (uint32_t)((z ^ (z >> 27)) >> 32);
}

int main(int argc, char **argv)
{
    static const int size[] = {1, 2, 3, 5, 24, 64, 127, 480, 640, 800};
    static const int reach[] = {2, 40, 1000, 32768, 1 << 20, 1 << 28};
    /* volatile: kept across siglongjmp */
    volatile long visible = 0, faults = 0, bad = 0, i;
    const long volatile cases = argc > 1 ? atol(argv[1]) : 4000000;
    state = getenv("BLIT_SEED") ? strtoul(getenv("BLIT_SEED"), 0, 0) * 77777ULL : 1;
    signal(SIGFPE, on_fault);
    for (i = 0; i < cases; i++) {
        ta_surface s = {.width = size[rnd() % 10], .height = size[rnd() % 10]};
        int32_t v[4], a[4], b[4];
        int r = reach[rnd() % 6];
        for (int k = 0; k < 4; k++) {
            int n = k & 1 ? s.height : s.width;
            v[k] = (int32_t)(rnd() % (uint32_t)(2 * r + n)) - r;
        }
        if (rnd() % 8 == 0) v[2] = v[0];
        if (rnd() % 8 == 0) v[3] = v[1];
        memcpy(a, v, sizeof a);
        memcpy(b, v, sizeof b);
        /* idiv faults when a quotient needs more than 32 bits: no result. */
        if (sigsetjmp(escape, 1)) { faults++; continue; }
        int x = reference(&s, a);
        int y = IsLineVisible(&s, &b[0], &b[1], &b[2], &b[3]);
        visible += x != 0;
        /* After a 0 the callers do not use the coordinates; they are equal too. */
        if (x != y || memcmp(a, b, sizeof a)) {
            bad++;
            if (bad <= 5)
                printf("  %dx%d (%d,%d)-(%d,%d): assembly %d (%d,%d)-(%d,%d), C %d (%d,%d)-(%d,%d)\n", s.width,
                       s.height, v[0], v[1], v[2], v[3], x, a[0], a[1], a[2], a[3], y, b[0], b[1], b[2], b[3]);
        }
    }
    printf("IsLineVisible: %ld cases, %ld visible, %ld undefined, %ld DIFFERENT\n", cases, visible, faults, bad);
    return bad != 0;
}
