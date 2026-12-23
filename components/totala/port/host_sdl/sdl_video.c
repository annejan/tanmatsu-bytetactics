/* SPDX-License-Identifier: MIT */
/*
 * The game window on SDL2: the window itself, the scan-out, the message
 * pump and the message box.
 *
 * SDL's window, renderer and texture are made and used on one thread only:
 * the thread that called ta_pres_init(), which is the game's main thread.
 *
 * The scan-out works like a monitor. The game's frame calls change a
 * picture in memory (ta_frames.c) from whatever thread. The main thread
 * turns that picture into the window's content at most 60 times a second:
 * inside host_pump_events(), and inside a frame or palette call when that
 * call came from the main thread (the loading screen draws without a pump).
 * Nothing here waits for the display.
 *
 * Options, read once in ta_pres_init():
 *   TA_SCALE=<n>       window pixels for one frame pixel, 1 to 8, default 2
 *   TA_FULLSCREEN=1    a full-screen desktop window, the frame scaled by a whole number
 *   TA_GRAB=1          keeps the pointer inside the window
 *   TA_KEEP_FOCUS=1    the game never hears that the window lost the focus (it stops drawing
 *                      without the focus). On by default when TA_SCRIPT or TA_EXIT_AFTER_MS
 *                      is set: nobody is there to click the window. TA_KEEP_FOCUS=0 turns it off.
 *   TA_NO_DIALOG=1     host_message() writes the log only
 */
#include "../../btm/interfaces/host.h"

#include "../host_audio/ta_mixer.h"
#include "../ta_port.h"
#include "sdl_local.h"
#include "ta_pres.h"

#include <pthread.h>
#include <stdlib.h>
#include <string.h>

/* One scan-out for each 1/60 second at most. */
#define SCAN_PERIOD_US 16667u
/* Outside the pump, SDL's own event collection runs this often, to keep the window alive. */
#define COLLECT_PERIOD_US 50000u

static int g_inited;
static int g_down;
static pthread_t g_main;

static int g_scale = 2;
static int g_fullscreen;
static int g_grab;
static int g_keep_focus;
static int g_no_dialog;
static int g_headless;          /* SDL's video driver has no screen */

static SDL_Window *g_window;
static SDL_Renderer *g_renderer;
static SDL_Texture *g_texture;
static int g_texture_width;
static int g_texture_height;
static int g_texture_filled;
static uint64_t g_last_scan_us;
static uint64_t g_last_collect_us;

static int on_main(void)
{
    return g_inited && !g_down && pthread_equal(pthread_self(), g_main);
}

SDL_Window *ta_sdl_window(void)
{
    return g_window;
}

int ta_sdl_keep_focus(void)
{
    return g_keep_focus;
}

/* ---- Where the frame sits in the window ---------------------------------- */

/* The largest whole-number scale that fits, or a fraction when even 1 does not fit. */
static void fit(int outer_width, int outer_height, int width, int height, SDL_Rect *where, int *num, int *den)
{
    if (outer_width >= width && outer_height >= height) {
        int sx = outer_width / width;
        int sy = outer_height / height;

        *num = sx < sy ? sx : sy;
        *den = 1;
    } else if (outer_width * height < outer_height * width) {
        *num = outer_width > 0 ? outer_width : 1;
        *den = width;
    } else {
        *num = outer_height > 0 ? outer_height : 1;
        *den = height;
    }
    where->w = width * *num / *den;
    where->h = height * *num / *den;
    where->x = (outer_width - where->w) / 2;
    where->y = (outer_height - where->h) / 2;
}

static int frame_size(int *width, int *height)
{
    *width = g_texture_width;
    *height = g_texture_height;
    return g_window != NULL && *width > 0 && *height > 0;
}

void ta_sdl_window_to_frame(int window_x, int window_y, int *frame_x, int *frame_y)
{
    SDL_Rect where;
    int width, height, outer_width, outer_height, num, den;

    *frame_x = 0;
    *frame_y = 0;
    if (!frame_size(&width, &height)) {
        return;
    }
    SDL_GetWindowSize(g_window, &outer_width, &outer_height);
    fit(outer_width, outer_height, width, height, &where, &num, &den);
    window_x -= where.x;
    window_y -= where.y;
    *frame_x = window_x <= 0 ? 0 : window_x * den / num;
    *frame_y = window_y <= 0 ? 0 : window_y * den / num;
    if (*frame_x > width - 1) {
        *frame_x = width - 1;
    }
    if (*frame_y > height - 1) {
        *frame_y = height - 1;
    }
}

/* The scale for a frame of this size: TA_SCALE, or less when the desktop is too small for it. */
static int window_scale(int width, int height)
{
    SDL_Rect usable;
    int scale = g_scale;

    if (!g_headless && SDL_GetDisplayUsableBounds(0, &usable) == 0 && usable.w > 0 && usable.h > 0) {
        while (scale > 1 && (width * scale > usable.w || height * scale > usable.h)) {
            scale--;
        }
    }
    return scale;
}

static void window_size_for(int width, int height)
{
    int scale, now_width, now_height;

    if (g_window == NULL || g_fullscreen || width <= 0 || height <= 0) {
        return;
    }
    scale = window_scale(width, height);
    SDL_GetWindowSize(g_window, &now_width, &now_height);
    if (now_width != width * scale || now_height != height * scale) {
        SDL_SetWindowSize(g_window, width * scale, height * scale);
    }
}

/* ---- Scan-out ------------------------------------------------------------ */

static void texture_for(int width, int height)
{
    if (g_texture != NULL && width == g_texture_width && height == g_texture_height) {
        return;
    }
    if (g_texture != NULL) {
        SDL_DestroyTexture(g_texture);
    }
    g_texture = SDL_CreateTexture(g_renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, width, height);
    g_texture_width = width;
    g_texture_height = height;
    g_texture_filled = 0;
    if (g_texture == NULL) {
        ta_log("pres: texture %dx%d: %s", width, height, SDL_GetError());
    }
    /* A new display mode: the window follows it. */
    window_size_for(width, height);
}

static void scan_out(void)
{
    const unsigned char *pixels;
    const uint32_t *colours;
    SDL_Rect where;
    int width, height, outer_width, outer_height, num, den;

    ta_frames_screen_size(&width, &height);
    if (width > 0 && height > 0) {
        texture_for(width, height);
    }
    ta_frames_screen_lock(&pixels, &width, &height, &colours, 1);
    if (pixels != NULL && g_texture != NULL && width == g_texture_width && height == g_texture_height) {
        void *out;
        int pitch;

        if (SDL_LockTexture(g_texture, NULL, &out, &pitch) == 0) {
            int x, y;

            for (y = 0; y < height; y++) {
                const unsigned char *src = pixels + (size_t)y * (size_t)width;
                uint32_t *dst = (uint32_t *)(void *)((unsigned char *)out + (size_t)y * (size_t)pitch);

                for (x = 0; x < width; x++) {
                    dst[x] = colours[src[x]];
                }
            }
            SDL_UnlockTexture(g_texture);
            g_texture_filled = 1;
        }
    }
    ta_frames_screen_unlock();

    SDL_SetRenderDrawColor(g_renderer, 0, 0, 0, 255);
    SDL_RenderClear(g_renderer);
    if (g_texture != NULL && g_texture_filled
        && SDL_GetRendererOutputSize(g_renderer, &outer_width, &outer_height) == 0) {
        fit(outer_width, outer_height, g_texture_width, g_texture_height, &where, &num, &den);
        SDL_RenderCopy(g_renderer, g_texture, NULL, &where);
    }
    SDL_RenderPresent(g_renderer);
    ta_frames_count_present();
}

/* What the main thread does whenever a host call gives it the chance. */
static void main_tick(int in_pump)
{
    uint64_t now;

    if (ta_service_exit_due() && ta_service_claim_exit()) {
        ta_log("pres: TA_EXIT_AFTER_MS: the game did not end, exit now");
        ta_rt_exit(0);
    }
    if (g_window == NULL) {
        return;
    }
    now = ta_pres_us();
    if (ta_frames_changed() && now - g_last_scan_us >= SCAN_PERIOD_US) {
        g_last_scan_us = now;
        scan_out();
    }
    if (!in_pump && now - g_last_collect_us >= COLLECT_PERIOD_US) {
        /* The events stay in SDL's queue for the next pump. */
        g_last_collect_us = now;
        SDL_PumpEvents();
    }
}

void ta_video_poke(void)
{
    if (on_main()) {
        main_tick(0);
    }
}

void ta_pres_poll(void)
{
    if (on_main()) {
        main_tick(0);
    }
}

/* ---- The pump ------------------------------------------------------------ */

static void collect(void)
{
    SDL_Event event;

    while (SDL_PollEvent(&event)) {
        ta_sdl_handle_event(&event);
    }
    g_last_collect_us = ta_pres_us();
}

int host_pump_events(int wait)
{
    if (!on_main()) {
        /* Another thread has no messages. It must not spin either. */
        if (wait) {
            SDL_Delay(1);
        }
        return !ta_ev_take_quit();
    }
    for (;;) {
        collect();
        /* Posted events arrive after the platform's own. */
        ta_ev_flush_posted();
        main_tick(1);
        if (ta_ev_take_quit()) {
            return 0;
        }
        if (!wait || ta_ev_pending()) {
            return 1;
        }
        /* wait: return only when there is an event for the game. The script and other threads can add one. */
        SDL_WaitEventTimeout(NULL, 5);
    }
}

void ta_video_warp(int x, int y)
{
    SDL_Rect where;
    int width, height, outer_width, outer_height, num, den;

    if (!on_main() || !frame_size(&width, &height)) {
        return;
    }
    /* Moves that happened before the jump must not undo it. */
    collect();
    SDL_GetWindowSize(g_window, &outer_width, &outer_height);
    fit(outer_width, outer_height, width, height, &where, &num, &den);
    /* The middle of the frame pixel, so that the way back gives the same pixel. */
    SDL_WarpMouseInWindow(g_window, where.x + (x * num + num / 2) / den, where.y + (y * num + num / 2) / den);
}

/* ---- Window -------------------------------------------------------------- */

static void window_destroy(void)
{
    if (g_texture != NULL) {
        SDL_DestroyTexture(g_texture);
        g_texture = NULL;
    }
    if (g_renderer != NULL) {
        SDL_DestroyRenderer(g_renderer);
        g_renderer = NULL;
    }
    if (g_window != NULL) {
        SDL_DestroyWindow(g_window);
        g_window = NULL;
    }
    g_texture_width = 0;
    g_texture_height = 0;
    g_texture_filled = 0;
}

void *host_window_open(const char *title, int width, int height, int fullscreen)
{
    Uint32 flags = SDL_WINDOW_SHOWN;
    int scale;

    /* The game's full-screen flag selects how it draws, not the kind of window. */
    (void)fullscreen;
    if (!g_inited) {
        ta_pres_init();
    }
    if (!on_main() || width <= 0 || height <= 0) {
        ta_log("pres: host_window_open refused (not the main thread, or no size)");
        return NULL;
    }
    if (g_window != NULL) {
        SDL_SetWindowTitle(g_window, title != NULL ? title : "");
        return g_window;
    }
    scale = window_scale(width, height);
    if (g_fullscreen) {
        flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
    }
    g_window = SDL_CreateWindow(title != NULL ? title : "", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                width * scale, height * scale, flags);
    if (g_window == NULL) {
        ta_log("pres: window: %s", SDL_GetError());
        return NULL;
    }
    /* No wait for the display's refresh: the game's loop must not block in a host call. */
    g_renderer = SDL_CreateRenderer(g_window, -1, g_headless ? SDL_RENDERER_SOFTWARE : 0);
    if (g_renderer == NULL) {
        g_renderer = SDL_CreateRenderer(g_window, -1, SDL_RENDERER_SOFTWARE);
    }
    if (g_renderer == NULL) {
        ta_log("pres: renderer: %s", SDL_GetError());
        window_destroy();
        return NULL;
    }
    texture_for(width, height);
    /* The game draws its own cursor. */
    SDL_ShowCursor(SDL_DISABLE);
    SDL_StartTextInput();
    if (g_grab) {
        SDL_SetWindowGrab(g_window, SDL_TRUE);
    }
    ta_ev_window_opened(width, height);
    ta_frames_touch();
    ta_log("pres: window \"%s\" %dx%d, scale %d, SDL video driver %s", title != NULL ? title : "", width, height,
           scale, SDL_GetCurrentVideoDriver());
    return g_window;
}

void host_window_close(void)
{
    if (on_main()) {
        window_destroy();
    }
    ta_ev_window_closed();
}

int host_window_has_focus(void)
{
    return ta_ev_focused();
}

void host_window_place(int x, int y, int width, int height)
{
    /* The size only. The window stays where the desktop or the player put it. */
    (void)x;
    (void)y;
    host_window_resize(width, height);
}

void host_window_resize(int width, int height)
{
    if (on_main() && g_window != NULL) {
        window_size_for(width, height);
        ta_frames_touch();
    }
}

void host_window_raise(void)
{
    if (on_main() && g_window != NULL) {
        SDL_RaiseWindow(g_window);
    }
}

void host_window_set_topmost(int on)
{
    if (on_main() && g_window != NULL) {
        SDL_SetWindowAlwaysOnTop(g_window, on ? SDL_TRUE : SDL_FALSE);
    }
}

void host_window_client_origin(int *x, int *y)
{
    /* Screen positions are frame positions here: the cursor functions answer in them too. */
    if (x != NULL) {
        *x = 0;
    }
    if (y != NULL) {
        *y = 0;
    }
}

/* ---- Messages ------------------------------------------------------------ */

/* Windows-1252 text as UTF-8, near enough: the bytes above 0x7f as Latin-1. */
static void to_utf8(const char *in, char *out, size_t size)
{
    size_t n = 0;

    for (; in != NULL && *in != 0 && n + 3 < size; in++) {
        unsigned char c = (unsigned char)*in;

        if (c < 0x80) {
            out[n++] = (char)c;
        } else {
            out[n++] = (char)(0xC0 | (c >> 6));
            out[n++] = (char)(0x80 | (c & 0x3F));
        }
    }
    out[n] = 0;
}

void host_message(void *owner, const char *title, const char *text, unsigned int style)
{
    char title8[256];
    char text8[2048];
    char line[2048];
    size_t i;

    (void)owner;
    to_utf8(title, title8, sizeof(title8));
    to_utf8(text, text8, sizeof(text8));
    /* The log takes one line. */
    strcpy(line, text8);
    for (i = 0; line[i] != 0; i++) {
        if (line[i] == '\n' || line[i] == '\r') {
            line[i] = ' ';
        }
    }
    ta_log("message box \"%s\": %s", title8, line);
    if (g_no_dialog || g_headless || !on_main()) {
        /* Answered as a click on OK. */
        return;
    }
    SDL_ShowCursor(SDL_ENABLE);
    if (g_grab && g_window != NULL) {
        SDL_SetWindowGrab(g_window, SDL_FALSE);
    }
    SDL_ShowSimpleMessageBox((style & HOST_MESSAGE_ERROR) ? SDL_MESSAGEBOX_ERROR : SDL_MESSAGEBOX_INFORMATION,
                             title8, text8, g_window);
    if (g_grab && g_window != NULL) {
        SDL_SetWindowGrab(g_window, SDL_TRUE);
    }
    SDL_ShowCursor(SDL_DISABLE);
    ta_frames_touch();
}

void host_alert(void)
{
    ta_log("alert: the game asked for the error sound");
}

/* ---- Start and end ------------------------------------------------------- */

static int env_flag(const char *name)
{
    const char *value = getenv(name);

    return value != NULL && *value != 0 && strcmp(value, "0") != 0;
}

static int env_set(const char *name)
{
    const char *value = getenv(name);

    return value != NULL && *value != 0;
}

void ta_pres_init(void)
{
    SDL_DisplayMode desktop;
    const char *value;
    const char *driver;

    if (g_inited) {
        return;
    }
    g_main = pthread_self();
    /* The clock of the script and the screenshots starts here, before SDL takes its time. */
    (void)ta_pres_us();
    value = getenv("TA_SCALE");
    if (value != NULL && atoi(value) >= 1 && atoi(value) <= 8) {
        g_scale = atoi(value);
    }
    g_fullscreen = env_flag("TA_FULLSCREEN");
    g_grab = env_flag("TA_GRAB");
    if (getenv("TA_KEEP_FOCUS") != NULL) {
        g_keep_focus = env_flag("TA_KEEP_FOCUS");
    } else {
        g_keep_focus = env_set("TA_SCRIPT") || env_set("TA_EXIT_AFTER_MS");
    }
    g_no_dialog = env_flag("TA_NO_DIALOG");

    /* Ctrl+C and a kill end the program at once: the game's loop may be stuck where it never reads a quit event. */
    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
    /* Whole frame pixels, no smoothing. */
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
    SDL_SetHint(SDL_HINT_RENDER_VSYNC, "0");
    /* The click that gives the window the focus also reaches the game, as on Windows. */
    SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");
    SDL_SetHint(SDL_HINT_VIDEO_X11_NET_WM_BYPASS_COMPOSITOR, "0");

    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        ta_log("pres: SDL video: %s; going on without a screen", SDL_GetError());
        setenv("SDL_VIDEODRIVER", "dummy", 1);
        if (SDL_Init(SDL_INIT_VIDEO) != 0) {
            ta_log("pres: SDL video (dummy): %s", SDL_GetError());
        }
    }
    driver = SDL_GetCurrentVideoDriver();
    g_headless = driver == NULL || strcmp(driver, "dummy") == 0 || strcmp(driver, "offscreen") == 0;
    /* What host_display_screen_size() answers: the game offers its two largest modes by it. */
    if (SDL_GetDesktopDisplayMode(0, &desktop) == 0) {
        ta_frames_set_desktop(desktop.w, desktop.h);
    }
    g_inited = 1;
    ta_service_start();
}

void ta_pres_shutdown(void)
{
    int main_thread;

    if (!g_inited || g_down) {
        return;
    }
    main_thread = pthread_equal(pthread_self(), g_main);
    g_down = 1;
    ta_service_stop();
    ta_audio_device_close();
    if (main_thread) {
        window_destroy();
        SDL_Quit();
    }
    /* On another thread (the timed exit of a stuck game) the window is left to the end of the process. */
}
