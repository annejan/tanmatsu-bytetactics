/* SPDX-License-Identifier: LicenseRef-TotalAnnihilation-Derived */
/* Time of typical calls on this PC, assembly and C. A ratio far above 1 marks a
   C version to look at; it says little about the badge itself. */
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "harness.h"

typedef void Nine(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1e9 + (double)t.tv_nsec;
}

/* Best of several short runs. cdecl: arguments that are not used do no harm. */
static double measure(void *fn, const Case *c)
{
    Nine *f = (Nine *)fn;
    const uint32_t *a = c->a;
    double best = 1e30;
    int loops = 1;
    for (int round = 0; round < 20; round++) {
        double t = now();
        for (int i = 0; i < loops; i++) f(a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7], a[8]);
        t = now() - t;
        if (t < 2e5) {
            loops *= 2;
            round = -1;
            continue;
        }
        if (t / loops < best) best = t / loops;
    }
    return best;
}

void speed(void)
{
    const char *who, *label;
    static Case c;
    printf("%-22s %-14s %12s %12s %7s\n", "ns per call", "", "assembly", "C", "C/asm");
    for (int i = 0; speed_case(i, &c, &who, &label); i++) {
        Routine *r = routine;
        while (strcmp(r->name, who)) r++;
        double ref = measure(r->ref, &c);
        printf("%-22s %-14s %12.1f", who, label, ref);
        if (r->c) {
            double mine = measure(r->c, &c);
            printf(" %12.1f %7.2f\n", mine, mine / ref);
        } else {
            printf(" %12s\n", "-");
        }
    }
}
