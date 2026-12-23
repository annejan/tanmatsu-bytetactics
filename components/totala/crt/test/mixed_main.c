/* SPDX-License-Identifier: MIT */
/*
 * The boundary test, native side: sets up the stand-in path layer, calls
 * the entry of mixed_game.cpp (game side, other compiler, other default
 * calling convention), then runs the exit handlers that it registered.
 *
 * Usage: test_mixed <empty scratch folder>
 */
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "stub_port.h"
#include "../src/tacrt.h"

int mixed_entry(void);
int mixed_exit_order(int index);

int main(int argc, char **argv)
{
    char home[400], data[400];
    int failures;

    if (argc < 2) {
        fprintf(stderr, "usage: test_mixed <empty scratch folder>\n");
        return 2;
    }
    snprintf(home, sizeof home, "%s/home", argv[1]);
    snprintf(data, sizeof data, "%s/data", argv[1]);
    mkdir(home, 0777);
    mkdir(data, 0777);
    stub_port_set_roots(home, data);
    tacrt_init();

    failures = mixed_entry();
    tacrt_run_exit_handlers();
    if (mixed_exit_order(0) != 2 || mixed_exit_order(1) != 1 || mixed_exit_order(2) != 0) {
        printf("FAIL exit handlers: order %d %d %d\n", mixed_exit_order(0), mixed_exit_order(1),
               mixed_exit_order(2));
        failures++;
    }
    printf("mixed test: %d failing\n", failures);
    return failures != 0;
}
