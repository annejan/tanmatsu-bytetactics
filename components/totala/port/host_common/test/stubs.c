/* SPDX-License-Identifier: MIT */
/*
 * Stand-ins for what the other parts of the port own, for the tests of
 * port/host_common only.
 */
#include <stdio.h>
#include <unistd.h>

#include "host.h"
#include "ta_port.h"
#include "stubs.h"

int stub_message_count;
int stub_shutdown_count;
char stub_message_title[128];
char stub_message_text[512];
unsigned int stub_message_style;

/* The presentation layer's message box. */
void host_message(void *owner, const char *title, const char *text, unsigned int style)
{
    (void)owner;
    stub_message_count++;
    stub_message_style = style;
    snprintf(stub_message_title, sizeof stub_message_title, "%s", title != NULL ? title : "(null)");
    snprintf(stub_message_text, sizeof stub_message_text, "%s", text != NULL ? text : "(null)");
    ta_log("stub host_message: [%s] %s (style %u)", stub_message_title, stub_message_text, style);
}

void ta_pres_shutdown(void)
{
    stub_shutdown_count++;
}

/* The runtime's exit: like the real one it does not run atexit handlers. */
void ta_rt_exit(int code)
{
    ta_pres_shutdown();
    ta_log("stub ta_rt_exit %d", code);
    fflush(NULL);
    _exit(code);
}
