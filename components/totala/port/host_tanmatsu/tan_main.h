/* SPDX-License-Identifier: MIT */
/*
 * Calls between main/main.c, the files of port/host_tanmatsu and the
 * ESP-IDF parts of the other native files.
 */
#ifndef TAN_MAIN_H
#define TAN_MAIN_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The game's folder: data, settings, saved games, logs. */
#define TAN_SD_MOUNT "/sd"
#define TAN_FOLDER "/totala"
#define TAN_DIR TAN_SD_MOUNT TAN_FOLDER

/* Cores and priorities. The game has core 0; the picture, the sound and the game's helper threads have core 1. */
#define TAN_GAME_CORE 0
#define TAN_HELPER_CORE 1
#define TAN_GAME_PRIORITY 5
/* The game keeps large buffers on the stack in places. It lies in PSRAM. */
#define TAN_GAME_STACK_SIZE (256 * 1024)

/* Shows a message, waits for a key and goes to the launcher. */
typedef void (*tan_fatal_fn)(const char *message);

/*
 * Starts the game on its own thread and returns. The card is mounted and
 * the display is up. `fatal` is called when the game ends with an error.
 */
void tan_start(tan_fatal_fn fatal);

/*
 * Ends the app: logs, waits for the log to reach the card, and restarts into
 * the launcher. The presentation layer is down already (ta_rt_exit()).
 */
void tan_exit(int code) __attribute__((noreturn));

/*
 * For the input code: the power button was pressed. Returns at once, from any
 * task. The game's thread ends the game at its next clock call or sleep.
 * When it does not do that in 3 s, or at a second press, the app leaves
 * without it.
 */
void tan_leave(void);

/*
 * The game made progress: feeds the stall detector, and ends the game here
 * after tan_leave(). Only calls from the game's thread count. Not to be
 * called with a lock held.
 */
void tan_progress(void);

/* tan_mem.c: takes the simulation block from PSRAM. Called before the game starts. */
void tan_mem_init(void);

/*
 * tan_video.c: stops the sound and the writes to the panel from another
 * thread than the game's, when that one does not answer. Takes at most 1 s.
 */
void tan_video_quiet(void);

/*
 * tan_bench.c, in builds with a log: times the ways to bring a picture to the
 * panel and logs a line for each. Called with TA_BENCH=1 before the game
 * starts. Returns after at most 20 s.
 */
void tan_bench(void);

/*
 * tan_float.c: float loads and stores at addresses that are not a multiple
 * of 4. The test does some and logs whether the processor does them itself.
 * The count is of those that the trap handler did.
 */
void tan_float_test(void);
unsigned tan_float_fixed(void);

/*
 * tan_profile.c, in builds with a log: samples where the calling thread is,
 * from a task on `core`, which must be the thread's own core, and which task
 * runs on TAN_HELPER_CORE, and where. The second call stops that and writes
 * TAN_DIR/profile.bin. It does nothing when there
 * is no profile.
 */
void tan_profile_start(int core);
void tan_profile_write(void);

/* tan_file.c: bytes read from the card, microseconds spent on it, reads that the window answered. */
void tan_file_stats(uint64_t *bytes, uint64_t *us, unsigned *from_card, unsigned *from_window);

#ifdef __cplusplus
}
#endif

#endif
