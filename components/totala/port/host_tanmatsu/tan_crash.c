/* SPDX-License-Identifier: MIT */
/*
 * What happens at a fault on the badge, in place of host_crash_posix.c.
 *
 * tpk_crashlog wraps ESP-IDF's panic handler from the first instruction of
 * the app: it keeps the registers and the stack, and the next start writes
 * them to the log. So there is nothing to install here. The cleanup that the
 * game registers gives a display back, which a restart does too.
 */
#include <stddef.h>

#include "host.h"
#include "ta_port.h"
#include "ta_sys.h"

void host_crash_install(void)
{
}

void *ta_crash_thread_enter(void)
{
    return NULL;
}

void ta_crash_thread_leave(void *cookie)
{
    (void)cookie;
}

void ta_sys_debug_break(void)
{
    ta_log("debug break (no debugger attached: ignored)");
}
