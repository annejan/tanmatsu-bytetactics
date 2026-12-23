/* SPDX-License-Identifier: MIT */
/*
 * The native C runtime behind the game's C headers
 * (components/totala/crt/include). Native side only.
 *
 * The game side calls these functions by their tacrt_ names through the
 * assembler labels in its headers; nothing here is called by name from
 * game code. The functions below are for the port's own native code.
 */
#ifndef TACRT_H
#define TACRT_H

#ifdef __cplusplus
extern "C" {
#endif

/* Also declared in ta_port.h. Safe to call more than once. */
void tacrt_init(void);

/*
 * Runs the handlers that the game registered with atexit and _onexit, the
 * last one first. Only the first call does anything. After _exit or abort
 * it does nothing: those leave without the handlers.
 */
void tacrt_run_exit_handlers(void);

#ifdef __cplusplus
}
#endif

#endif
