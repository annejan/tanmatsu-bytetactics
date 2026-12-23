/* SPDX-License-Identifier: MIT */
/*
 * port/host_common: calls between its own files, and a few extras for the
 * other parts of the port. The contracts with the other parts are in
 * ../ta_port.h and ta_path.h; nothing here replaces them.
 */
#ifndef TA_SYS_H
#define TA_SYS_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Extras that port/rt and the other writers may call ---- */

/*
 * The command line without the program name, as WinMain's lpCmdLine. It
 * points into the buffer of host_command_line(), as it does on Windows: what
 * the game blanks out in one view is gone from the other too.
 */
char *ta_sys_cmdline_tail(void);

/*
 * Writes the memory report to the log. host_exit() and host_fatal() call
 * it. ta_rt_exit() should call it too, for the run that ends with a return
 * from the game. Safe to call twice: the second call does nothing.
 */
void ta_sys_shutdown(void);

/*
 * Logs the reserved, committed and touched bytes of the host_mem_ ranges,
 * with their high-water marks. "when" names the moment in the log line.
 */
void ta_mem_report(const char *when);

/* The high-water marks alone, in bytes. Either pointer may be NULL. */
void ta_mem_peaks(unsigned *committed, unsigned *touched);

/*
 * Optional hooks. host_common calls each one only when some other part of
 * the port defines it.
 *   ta_hook_thread_enter/leave: first and last thing on a thread that
 *     host_thread_start() made (for per-thread set-up of the game side).
 *   ta_hook_clipboard_text: the answer of host_clipboard_text_get().
 */
void ta_hook_thread_enter(void);
void ta_hook_thread_leave(void);
unsigned ta_hook_clipboard_text(char *buf, unsigned size);

/*
 * For the game side: 1 when the heap has so little left that the game
 * should go on without a sound that is not loaded yet. Always 0 on the PC.
 */
int ta_memory_low(void);

/* ---- Between the files of port/host_common ---- */

/* host_time.c: the clock that host_time_ms() and the log share. */
void ta_time_init(void);
unsigned ta_time_since_init_ms(void);
/*
 * The same time as host_time_ms(), and nothing else: on the badge
 * host_time_ms() can end the program, so code that holds a lock calls this.
 */
unsigned ta_time_ms(void);

/*
 * host_settings.c, on the badge: writes the changed settings to the card.
 * With now == 0 only when the last change is 2 s old. The PC writes them at
 * each change.
 */
void ta_settings_flush(int now);

/* ta_sys.c */
int ta_log_fd(void);            /* ta.log, or -1; for the crash handler */
int ta_roots_same(void);        /* 1 when the data root is the home root */
int ta_data_read_only(void);    /* 1 when the data root cannot be written */
int ta_movies_enabled(void);    /* 1 when TA_MOVIES=1 */
void ta_crash_run_cleanup(void);/* runs what host_crash_set_cleanup() got */

/* host_crash_posix.c (the badge has its own file) */
void *ta_crash_thread_enter(void);      /* gives the thread a signal stack */
void ta_crash_thread_leave(void *cookie);
void ta_sys_debug_break(void);

#ifdef __cplusplus
}
#endif

#endif
