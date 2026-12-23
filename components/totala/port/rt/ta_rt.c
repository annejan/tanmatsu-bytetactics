/* SPDX-License-Identifier: MIT */
/*
 * The end of the program, and the two failure calls that compiled game code
 * makes with no source line behind them.
 */
#include <stdio.h>
#include <unistd.h>

#include "ta_port.h"
#include "tacrt.h"

void ta_rt_exit(int code)
{
    static int exiting;

    if (!exiting) {
        exiting = 1;
        ta_pres_shutdown();
        tacrt_run_exit_handlers();
    }
    ta_log("exit %d", code);
    fflush(NULL);
    /* Not exit(): other threads of the game may still run. */
    _exit(code);
}

/* The port's C++ library calls this where the original would throw. */
void tacxx_fail(const char *what)
{
    ta_log("C++ library failure: %s", what);
    ta_rt_exit(3);
}

/* A call through a pure virtual function. */
void _purecall(void)
{
    ta_log("pure virtual function call");
    ta_rt_exit(3);
}
