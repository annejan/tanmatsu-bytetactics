/* SPDX-License-Identifier: MIT */
/*
 * The end of the program, and calls that game code makes into libraries
 * the port replaces.
 */
#include <stdarg.h>
#include <stdio.h>
#include <unistd.h>
#include <zlib.h>

#include "ta_port.h"
#include "ta_sys.h"
#include "tacrt.h"
#ifdef ESP_PLATFORM
#include "tan_main.h"
#endif

void ta_rt_exit(int code)
{
    static int exiting;

    if (!exiting) {
        exiting = 1;
        ta_pres_shutdown();
        tacrt_run_exit_handlers();
        ta_sys_shutdown();
    }
    ta_log("exit %d", code);
#ifdef ESP_PLATFORM
    tan_exit(code);
#else
    fflush(NULL);
    /* Not exit(): other threads of the game may still run. */
    _exit(code);
#endif
}

/* The port's C++ library calls this where the original would throw. */
void tacxx_fail(const char *what)
{
    ta_log("C++ library failure: %s", what);
    ta_rt_exit(3);
}

/* The fork's handler for a call through a pure virtual function ends here. */
void PurecallAmsgExit(int code)
{
    ta_log("pure virtual function call (runtime error %d)", code);
    ta_rt_exit(3);
}

/*
 * The game's zlib calls (rt/game/ta_library.cpp). The two sides disagree
 * about nothing here: long is 32 bits on both.
 */
int ta_zlib_compress(unsigned char *out, unsigned long *out_size, const unsigned char *in, unsigned long size)
{
    return compress(out, out_size, in, size);
}

int ta_zlib_uncompress(unsigned char *out, unsigned long *out_size, const unsigned char *in, unsigned long size)
{
    return uncompress(out, out_size, in, size);
}

/* user32's sprintf. The game calls it once, with "%d". */
int wsprintfA(char *out, const char *format, ...)
{
    va_list args;

    va_start(args, format);
    int n = vsprintf(out, format, args);
    va_end(args);
    return n;
}
