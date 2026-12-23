/* SPDX-License-Identifier: MIT */
/*
 * Calls between the parts of the port's native side.
 *
 * The port has two sides.
 *
 * The game side is the fork's source and the port's C++ library, compiled
 * by clang for a Microsoft C++ ABI target (i686-pc-windows-msvc-elf on the
 * PC, riscv32-unknown-windows-msvc-elf on the badge). It sees only the
 * port's own headers (components/totala/crt/include, libcxx5/include).
 *
 * The native side is everything that includes a system header: the C
 * runtime behind the game's C headers (components/totala/crt/src), the
 * implementation of interfaces/host.h (port/host_common, port/host_audio,
 * port/host_sdl) and the start-up code (port/rt). It is compiled by the
 * platform's own C compiler.
 *
 * Rules for every call that crosses from one side to the other:
 * - C linkage and the C calling convention. On the game side the default
 *   convention is __stdcall, so every such declaration there says __cdecl
 *   (HOST_CALL in host.h does).
 * - Arguments and results are integers, pointers and double. No struct is
 *   passed or returned by value.
 * - A struct that both sides read has only members of 32 bits or less. On
 *   the game side a 64-bit member is aligned to 8, on a 32-bit x86 native
 *   side to 4.
 * - The game side keeps the stack aligned to 4 bytes only. The x86 native
 *   side is compiled with -mstackrealign for that reason.
 */
#ifndef TA_PORT_H
#define TA_PORT_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Owner: port/host_common. Called once by main() before any game code.
 * Reads the environment (TA_DATA_DIR, TA_HOME), creates TA_HOME, opens the
 * log, and builds the game's command line from argv[1..argc-1]. When argv
 * holds no -modules= option, "-modules=native" is added.
 */
void ta_sys_init(int argc, char **argv);

/*
 * Owner: port/host_common. One line, printf style, to stderr and to
 * <TA_HOME>/ta.log, with the time in milliseconds since ta_sys_init().
 * Callable from any thread, and before ta_sys_init() (then stderr only).
 */
void ta_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/*
 * Owner: port/host_common. The two roots as host paths without a trailing
 * slash. The data root holds the game's files and may be read-only. The
 * home root takes everything the game writes.
 *   PC:    TA_DATA_DIR, default $HOME/.local/share/Steam/steamapps/common/Total Annihilation
 *          TA_HOME, default $XDG_DATA_HOME/tanmatsu-ta or $HOME/.local/share/tanmatsu-ta
 *   badge: both /sd/totala
 */
const char *ta_data_dir(void);
const char *ta_home_dir(void);

/*
 * Owner: port/host_sdl (later port/host_tanmatsu). Called once by main()
 * after ta_sys_init() and before any game code. Must not open a window:
 * host_window_open() does that.
 */
void ta_pres_init(void);

/*
 * Owner: port/host_sdl. Stops sound and closes the window. Called by
 * ta_rt_exit(). Safe to call twice, and from the game's main thread only.
 */
void ta_pres_shutdown(void);

/*
 * Owner: port/rt. Ends the program: ta_pres_shutdown(), the game's exit
 * handlers, then the process. host_exit() and host_fatal() end with it.
 */
void ta_rt_exit(int code) __attribute__((noreturn));

/*
 * Owner: components/totala/crt/src. Called once by main() after
 * ta_sys_init() and before any game code.
 */
void tacrt_init(void);

#ifdef __cplusplus
}
#endif

#endif
