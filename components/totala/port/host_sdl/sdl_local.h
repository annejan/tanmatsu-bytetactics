/* SPDX-License-Identifier: MIT */
/* Calls between the SDL files of port/host_sdl. */
#ifndef TA_SDL_LOCAL_H
#define TA_SDL_LOCAL_H

#include <SDL.h>

/* sdl_input.c: one SDL event to the calls of ta_events.c. Main thread only. */
void ta_sdl_handle_event(const SDL_Event *event);

/* sdl_video.c: a position in the window to a position in the frame, kept inside the frame. */
void ta_sdl_window_to_frame(int window_x, int window_y, int *frame_x, int *frame_y);
/* sdl_video.c: the game window, or NULL. */
SDL_Window *ta_sdl_window(void);
/* sdl_video.c: 1 when the game must not hear that the window lost the focus (TA_KEEP_FOCUS). */
int ta_sdl_keep_focus(void);

#endif
