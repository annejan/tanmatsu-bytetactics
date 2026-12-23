/* SPDX-License-Identifier: MIT */
/* Controls of the test stand-ins in stub_port.c. */
#ifndef STUB_PORT_H
#define STUB_PORT_H

#include <setjmp.h>

/* Host folders that stand for the home root and the data root. */
void stub_port_set_roots(const char *home, const char *data);

/* The code of the last ta_rt_exit, or -1. */
extern int stub_exit_code;
/* Lines written with ta_log. */
extern int stub_log_lines;
/* When stub_exit_jump_set is 1, ta_rt_exit jumps here and does not exit. */
extern jmp_buf stub_exit_jump;
extern int stub_exit_jump_set;

#endif
