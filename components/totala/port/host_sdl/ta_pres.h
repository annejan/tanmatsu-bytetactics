/* SPDX-License-Identifier: MIT */
/*
 * Calls between the files of the presentation layer. Nothing outside
 * port/host_sdl includes this file, except a later port/host_tanmatsu that
 * reuses the files without SDL.
 *
 * Files without SDL (a badge variant can compile them as they are):
 *   ta_events.c   the event queue, key and button state, the cursor position
 *   ta_frames.c   the 8-bit frames, the palette, the picture on the monitor
 *   ta_service.c  the clock, the script, screenshots, the timed exit, the log line
 * Files with SDL:
 *   sdl_video.c   window, scan-out, the message pump, the message box
 *   sdl_input.c   SDL events to the calls of ta_events.c
 *   sdl_audio.c   the output device of port/host_audio
 */
#ifndef TA_PRES_H
#define TA_PRES_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- ta_service.c ------------------------------------------------------ */

/* Starts the clock, reads the TA_ options and starts the service thread. */
void ta_service_start(void);
/* Stops the service thread. Safe to call twice, and from the service thread. */
void ta_service_stop(void);
/* Milliseconds and microseconds since ta_service_start(). */
unsigned ta_pres_ms(void);
uint64_t ta_pres_us(void);
/* 1 when the timed exit is due and the main thread must call ta_rt_exit(0). */
int ta_service_exit_due(void);
/* 1 for the first caller only: the one that may end the program. */
int ta_service_claim_exit(void);

/* ---- ta_events.c ------------------------------------------------------- */

/* The calling thread becomes the window thread. Queues the first focus event. */
void ta_ev_window_opened(int frame_width, int frame_height);
/* Queues HOST_EVENT_DESTROY when a window was open. */
void ta_ev_window_closed(void);

/*
 * Input as the platform reports it. Each call updates the key, button and
 * cursor state and queues the events that Windows would send.
 */
/* vk is a virtual-key code; side is 0xA0 to 0xA5 for a left or right Shift, Ctrl or Alt, else 0. */
void ta_ev_key(unsigned vk, unsigned side, int down);
/* One typed character, a Windows-1252 code. */
void ta_ev_char(unsigned ch);
/* Frame coordinates. Several moves in a row are kept as one event. */
void ta_ev_mouse_move(int x, int y);
/* button: 0 left, 1 right, 2 middle. The second quick press of the left or right button is a double click. */
void ta_ev_mouse_button(int button, int down, int x, int y);
/* 120 for one notch away from the player. */
void ta_ev_wheel(int distance);
void ta_ev_focus(int gained);
/* Queues an event at once, from any thread. */
void ta_ev_push(unsigned type, unsigned a, unsigned b);

/* The character Windows types for a key with the current Shift, Ctrl and Alt state on a US keyboard, or 0. */
unsigned ta_ev_char_for_vk(unsigned vk);
int ta_ev_key_is_down(unsigned vk);
int ta_ev_focused(void);

/* For the pump: moves the posted events to the queue. */
void ta_ev_flush_posted(void);
/* For the pump: 1 once when the calling thread asked to quit. */
int ta_ev_take_quit(void);
/* 1 when host_event_next() has something to return. */
int ta_ev_pending(void);
/* Events that host_event_next() returned since the start. */
unsigned ta_ev_delivered(void);

/* ---- ta_frames.c ------------------------------------------------------- */

/*
 * The picture on the monitor: 8-bit pixels (rows `width` bytes apart) and
 * 256 colours as 0xAARRGGBB. Valid and unchanged between lock and unlock,
 * which are calls of the same thread. *pixels is NULL while no display is set
 * up. With `scan` set the caller is the scan-out and the lock clears the
 * "changed" flag. There is one reader at a time. The game can present new
 * pictures meanwhile: it waits only to change this one.
 */
void ta_frames_screen_lock(const unsigned char **pixels, int *width, int *height, const uint32_t **colours, int scan);
void ta_frames_screen_unlock(void);
#ifdef ESP_PLATFORM
/*
 * The part of the picture that changed since the lock with `scan` before this
 * one: columns x0 to x1 - 1, rows y0 to y1 - 1. For the scan-out, between
 * lock and unlock.
 */
void ta_frames_changed_part(int *x0, int *y0, int *x1, int *y1);
/*
 * Between lock and unlock: 1 when the game does not wait for the unlock to
 * draw. Its next whole picture goes to another frame, or no display is set up.
 */
int ta_frames_screen_spare(void);
#endif
/*
 * The game calls this before it loads a match of this size: the frames get
 * their memory now and keep it, whatever size they have until then.
 */
void ta_frames_reserve(int width, int height);
/* Size of that picture, or 0 by 0. */
void ta_frames_screen_size(int *width, int *height);
/* 1 when the picture or its colours changed since the last lock. */
int ta_frames_changed(void);
/* Asks for a new scan-out though nothing changed (the window was uncovered). */
void ta_frames_touch(void);
/* The size that host_display_screen_size() reports. */
void ta_frames_set_desktop(int width, int height);
/* The platform calls this after each picture it has put on the real screen. */
void ta_frames_count_present(void);
/* Totals since the start: pictures on the real screen, and calls that changed the monitor picture. */
unsigned ta_frames_presents(void);
unsigned ta_frames_calls(void);
/* One line in the log about the calls below since the last time, `seconds` ago. */
void ta_frames_log(double seconds);

/*
 * Calls of the game's code, beside interfaces/host.h: tools/host/overlay.py
 * puts them in FlipScreen() and in the cursor thread. The caller holds the
 * game's own lock (g_gfxBlitLockHeld), except for ta_frame_front_wait().
 */
struct host_frame;
/*
 * The frame for the next whole picture, with old pixels in it. The caller
 * writes every pixel and calls ta_frame_show(). It is the back frame: what
 * host_frame_lock(HOST_FRAME_BACK) gave before is lost.
 */
int ta_frame_next(struct host_frame *frame);
void ta_frame_show(void);
/*
 * Copies a rectangle into the locked front frame and notes what it changed.
 * When all writes between lock and unlock are made like this, the scan-out
 * takes only that part.
 */
void ta_frame_front_put(const unsigned char *pixels, int pitch, int width, int height, int x, int y);
/* Waits while the picture on the monitor is being read: before the game's lock, so that the game goes on. */
void ta_frame_front_wait(void);
/* 1 when nobody reads the picture on the monitor, so that its lock does not wait. */
int ta_frame_front_free(void);

/* ---- Provided by the platform files (sdl_video.c) ----------------------- */

/*
 * Called after a frame or palette function changed the monitor picture, on
 * the thread of that call and outside every lock. On the main thread the
 * platform may scan out; on any other thread it must return at once.
 */
void ta_video_poke(void);
/* Moves the real pointer to a frame position. Called by host_cursor_set(). */
void ta_video_warp(int x, int y);

/*
 * Optional, for the main thread while it has nothing to do (for example in
 * slices of host_sleep_ms): scans out when due and keeps the window alive.
 */
void ta_pres_poll(void);

#ifdef __cplusplus
}
#endif

#endif
