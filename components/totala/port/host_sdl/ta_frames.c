/* SPDX-License-Identifier: MIT */
/*
 * The display of interfaces/host.h as plain memory. No SDL in this file.
 *
 * Three 8-bit frames can exist: the front and the back frame of the
 * full-screen display, and the windowed frame. Rows are (width + 3) & ~3
 * bytes apart, which is the pitch the game assumes for the windowed frame.
 *
 * The "screen" is a fourth block: the picture a monitor would show now.
 * A present call, or the unlock of the front frame, copies into it. The
 * game writes into its frames at any time and from two threads; the screen
 * changes only inside these functions and under g_lock, so the scan-out and
 * the screenshots never see a frame that is half drawn.
 */
#include "../../btm/interfaces/host.h"

#include "ta_pres.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#define MAX_SIDE 4096

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

/* The full-screen display. On Windows this is DirectDraw. */
static int g_dd_open;
static int g_dd_width;
static int g_dd_height;
static unsigned char *g_front;
static unsigned char *g_back;
static unsigned char g_dd_palette[1024];
static int g_dd_palette_set;

/* The windowed frame. On Windows this is a bitmap with a GDI palette. */
static unsigned char *g_windowed;
static int g_windowed_width;
static int g_windowed_height;
static unsigned char g_windowed_palette[1024];
static int g_windowed_palette_set;

/* The monitor. */
static unsigned char *g_screen;
static int g_screen_width;
static int g_screen_height;
static uint32_t g_colours[256];
static int g_changed;
#ifdef ESP_PLATFORM
/* The changed part of the picture: the game's cursor thread presents its small rectangle 30 times a second. */
static int g_part_x0, g_part_y0, g_part_x1, g_part_y1;
#endif

static int g_desktop_width = 1024;
static int g_desktop_height = 768;
static atomic_uint g_presents;
static atomic_uint g_calls;

static int pitch_of(int width)
{
    return (width + 3) & ~3;
}

/* ---- With g_lock held --------------------------------------------------- */

/* Notes that a part of the picture changed. */
static void part_changed(int x0, int y0, int x1, int y1)
{
#ifdef ESP_PLATFORM
    if (!g_changed) {
        g_part_x0 = x0;
        g_part_y0 = y0;
        g_part_x1 = x1;
        g_part_y1 = y1;
    } else {
        g_part_x0 = x0 < g_part_x0 ? x0 : g_part_x0;
        g_part_y0 = y0 < g_part_y0 ? y0 : g_part_y0;
        g_part_x1 = x1 > g_part_x1 ? x1 : g_part_x1;
        g_part_y1 = y1 > g_part_y1 ? y1 : g_part_y1;
    }
#else
    (void)x0;
    (void)y0;
    (void)x1;
    (void)y1;
#endif
    g_changed = 1;
}

static void all_changed(void)
{
    part_changed(0, 0, MAX_SIDE, MAX_SIDE);
}

/* Copies one row of a frame to the monitor. */
static void row_show(int row, int x, const unsigned char *from, int count)
{
    unsigned char *to = g_screen + (size_t)row * (size_t)g_screen_width + x;

#ifdef ESP_PLATFORM
    /* The menus and the cursor thread present the same bytes again and again: those rows need no scan-out. */
    if (memcmp(to, from, (size_t)count) == 0) {
        return;
    }
    part_changed(x, row, x + count, row + 1);
#endif
    memcpy(to, from, (size_t)count);
}

static void screen_resize(int width, int height)
{
    if (width != g_screen_width || height != g_screen_height || g_screen == NULL) {
        free(g_screen);
        g_screen = malloc((size_t)width * (size_t)height);
        g_screen_width = g_screen != NULL ? width : 0;
        g_screen_height = g_screen != NULL ? height : 0;
    }
    if (g_screen != NULL) {
        memset(g_screen, 0, (size_t)width * (size_t)height);
    }
    all_changed();
}

/* Puts a whole frame on the monitor. */
static void screen_show(const unsigned char *frame, int width, int height)
{
    int pitch = pitch_of(width);
    int row;

    if (frame == NULL) {
        return;
    }
    if (width != g_screen_width || height != g_screen_height || g_screen == NULL) {
        screen_resize(width, height);
        if (g_screen == NULL) {
            return;
        }
    }
    for (row = 0; row < height; row++) {
        row_show(row, 0, frame + (size_t)row * (size_t)pitch, width);
    }
#ifndef ESP_PLATFORM
    g_changed = 1;
#endif
}

/* The palette of the frame on the monitor: the full-screen display's while it is set up. */
static const unsigned char *active_palette(void)
{
    if (g_dd_open) {
        return g_dd_palette_set ? g_dd_palette : NULL;
    }
    return g_windowed != NULL && g_windowed_palette_set ? g_windowed_palette : NULL;
}

static void colours_rebuild(void)
{
    const unsigned char *p = active_palette();
    int i;

    for (i = 0; i < 256; i++) {
        /* Without a palette the monitor is black. */
        g_colours[i] = p == NULL ? 0xff000000u
            : 0xff000000u | ((uint32_t)p[i * 4] << 16) | ((uint32_t)p[i * 4 + 1] << 8) | p[i * 4 + 2];
    }
    all_changed();
}

static void dd_free(void)
{
    free(g_front);
    free(g_back);
    g_front = NULL;
    g_back = NULL;
    g_dd_open = 0;
    g_dd_palette_set = 0;
}

static void windowed_free(void)
{
    free(g_windowed);
    g_windowed = NULL;
    /* The entries stay, as the Windows host keeps them: a later palette_set merges into them. */
    g_windowed_palette_set = 0;
}

/* The windowed frame stands in for the back frame while the display has none. */
static int windowed_back_active(void)
{
    return g_windowed != NULL && g_back == NULL;
}

static int windowed_palette_active(void)
{
    return g_windowed != NULL && !g_dd_open;
}

static unsigned char *dd_frame(int which)
{
    return which == HOST_FRAME_FRONT ? g_front : g_back;
}

static unsigned char *frame_alloc(int width, int height)
{
    return calloc((size_t)pitch_of(width) * (size_t)height, 1);
}

/* ---- For the scan-out and the screenshots -------------------------------- */

void ta_frames_screen_lock(const unsigned char **pixels, int *width, int *height, const uint32_t **colours, int scan)
{
    pthread_mutex_lock(&g_lock);
    *pixels = g_screen;
    *width = g_screen_width;
    *height = g_screen_height;
    *colours = g_colours;
    if (scan) {
        g_changed = 0;
    }
}

void ta_frames_screen_unlock(void)
{
    pthread_mutex_unlock(&g_lock);
}

void ta_frames_screen_size(int *width, int *height)
{
    pthread_mutex_lock(&g_lock);
    *width = g_screen_width;
    *height = g_screen_height;
    pthread_mutex_unlock(&g_lock);
}

int ta_frames_changed(void)
{
    int changed;

    pthread_mutex_lock(&g_lock);
    changed = g_changed;
    pthread_mutex_unlock(&g_lock);
    return changed;
}

void ta_frames_touch(void)
{
    pthread_mutex_lock(&g_lock);
    all_changed();
    pthread_mutex_unlock(&g_lock);
}

#ifdef ESP_PLATFORM
void ta_frames_changed_part(int *x0, int *y0, int *x1, int *y1)
{
    /* The lock with `scan` clears g_changed only. */
    *x0 = g_part_x0;
    *y0 = g_part_y0;
    *x1 = g_part_x1 < g_screen_width ? g_part_x1 : g_screen_width;
    *y1 = g_part_y1 < g_screen_height ? g_part_y1 : g_screen_height;
}
#endif

void ta_frames_set_desktop(int width, int height)
{
    pthread_mutex_lock(&g_lock);
    if (width > 0 && height > 0) {
        g_desktop_width = width;
        g_desktop_height = height;
    }
    pthread_mutex_unlock(&g_lock);
}

void ta_frames_count_present(void)
{
    atomic_fetch_add(&g_presents, 1);
}

unsigned ta_frames_presents(void)
{
    return atomic_load(&g_presents);
}

unsigned ta_frames_calls(void)
{
    return atomic_load(&g_calls);
}

/* ---- Display ------------------------------------------------------------- */

int host_display_mode_set(int width, int height, int flags, const unsigned char *palette)
{
    int result = HOST_DISPLAY_OK;

    if (width > MAX_SIDE || height > MAX_SIDE) {
        return HOST_DISPLAY_FAILED;
    }
    pthread_mutex_lock(&g_lock);
    if (!(flags & HOST_DISPLAY_PRIMARY_ONLY)) {
        windowed_free();
    }
    dd_free();
    if (flags & HOST_DISPLAY_WINDOWED) {
        if (width <= 0 || height <= 0 || (g_windowed = frame_alloc(width, height)) == NULL) {
            result = HOST_DISPLAY_FAILED;
        } else {
            g_windowed_width = width;
            g_windowed_height = height;
            if (palette != NULL) {
                memcpy(g_windowed_palette, palette, sizeof(g_windowed_palette));
                g_windowed_palette_set = 1;
            }
            screen_resize(width, height);
        }
    } else {
        int primary_only = (flags & HOST_DISPLAY_PRIMARY_ONLY) != 0;

        if (primary_only && (width <= 0 || height <= 0)) {
            /* Only the frame on the screen, in the screen's own mode (the video player passes 0 by 0). */
            width = g_screen_width > 0 ? g_screen_width : 640;
            height = g_screen_height > 0 ? g_screen_height : 480;
        }
        if (width <= 0 || height <= 0 || (g_front = frame_alloc(width, height)) == NULL) {
            result = HOST_DISPLAY_FAILED;
        } else {
            g_dd_open = 1;
            g_dd_width = width;
            g_dd_height = height;
            if (!primary_only) {
                g_back = frame_alloc(width, height);
                if (g_back == NULL) {
                    dd_free();
                    result = HOST_DISPLAY_FAILED;
                } else if (palette != NULL) {
                    memcpy(g_dd_palette, palette, sizeof(g_dd_palette));
                    g_dd_palette_set = 1;
                }
            }
            if (result != HOST_DISPLAY_OK) {
                /* Nothing to show. */
            } else if (primary_only && g_screen != NULL && g_screen_width == width && g_screen_height == height) {
                /* The frame on the screen starts as what the screen shows. */
                int row;

                for (row = 0; row < height; row++) {
                    memcpy(g_front + (size_t)row * (size_t)pitch_of(width),
                           g_screen + (size_t)row * (size_t)width, (size_t)width);
                }
            } else {
                screen_resize(width, height);
            }
        }
    }
    colours_rebuild();
    pthread_mutex_unlock(&g_lock);
    ta_video_poke();
    return result;
}

void host_display_close(void)
{
    pthread_mutex_lock(&g_lock);
    if (g_dd_open) {
        dd_free();
        if (g_windowed != NULL) {
            /* The windowed frame was beside it and is on the monitor again. */
            screen_show(g_windowed, g_windowed_width, g_windowed_height);
            colours_rebuild();
            pthread_mutex_unlock(&g_lock);
            ta_video_poke();
            return;
        }
    }
    windowed_free();
    colours_rebuild();
    pthread_mutex_unlock(&g_lock);
}

int host_display_is_open(void)
{
    return g_dd_open;
}

int host_display_has_back_buffer(void)
{
    return g_back != NULL;
}

int host_display_mode_list(struct host_display_mode *modes, int max, int *count)
{
#ifdef ESP_PLATFORM
    /* What the badge's panel holds: the size of the menus, and the whole panel. */
    static const short sizes[][2] = { { 640, 480 }, { 800, 480 } };
#else
    /* The sizes the game itself offers. The two large ones only on a desktop that holds them. */
    static const short sizes[][2] = { { 640, 480 }, { 800, 600 }, { 1024, 768 }, { 1280, 1024 }, { 1600, 1200 } };
#endif
    int n = 0;
    int i;

    if (count != NULL) {
        *count = 0;
    }
#ifdef ESP_PLATFORM
    /* The panel's sizes also hold for the windowed frame. */
    if (g_windowed == NULL && !g_dd_open) {
        return 0;
    }
#else
    if (!g_dd_open) {
        return 0;
    }
#endif
    if (modes == NULL || count == NULL) {
        return 0;
    }
    for (i = 0; i < (int)(sizeof(sizes) / sizeof(sizes[0])) && n < max; i++) {
        if (i >= 3 && (sizes[i][0] > g_desktop_width || sizes[i][1] > g_desktop_height)) {
            continue;
        }
        modes[n].width = sizes[i][0];
        modes[n].height = sizes[i][1];
        modes[n].bits = 8;
        modes[n].refresh = 0;
        n++;
    }
    *count = n;
    return 1;
}

void host_display_screen_size(int *width, int *height)
{
    if (width != NULL) {
        *width = g_desktop_width;
    }
    if (height != NULL) {
        *height = g_desktop_height;
    }
}

int host_media_version_get(host_media_version *version)
{
    /* DirectX 9.0c, 4.09.00.0904. The game wants 4.05.00.0155 or later and warns in the menu otherwise. */
    version->major_hi = 4;
    version->major_lo = 9;
    version->minor_hi = 0;
    version->minor_lo = 904;
    version->major_only = 0;
    return 1;
}

/* ---- Frames -------------------------------------------------------------- */

int host_frame_lock(int which, struct host_frame *frame)
{
    unsigned char *pixels;

    if (which == HOST_FRAME_BACK && windowed_back_active()) {
        frame->pixels = g_windowed;
        frame->pitch = pitch_of(g_windowed_width);
        frame->width = g_windowed_width;
        frame->height = g_windowed_height;
        return HOST_FRAME_OK;
    }
    pixels = dd_frame(which);
    if (pixels == NULL) {
        return HOST_FRAME_FAILED;
    }
    frame->pixels = pixels;
    frame->pitch = pitch_of(g_dd_width);
    frame->width = g_dd_width;
    frame->height = g_dd_height;
    return HOST_FRAME_OK;
}

int host_frame_unlock(int which)
{
    if (which == HOST_FRAME_BACK && windowed_back_active()) {
        return 1;
    }
    if (dd_frame(which) == NULL) {
        return 0;
    }
    if (which == HOST_FRAME_FRONT) {
        /* The front frame is the screen: what the game wrote is visible from here on. */
        pthread_mutex_lock(&g_lock);
        screen_show(g_front, g_dd_width, g_dd_height);
        pthread_mutex_unlock(&g_lock);
        atomic_fetch_add(&g_calls, 1);
        ta_video_poke();
    }
    return 1;
}

int host_frame_present(int flip)
{
    int result = HOST_FRAME_OK;

    pthread_mutex_lock(&g_lock);
    if (windowed_back_active()) {
        if (!g_dd_open) {
            screen_show(g_windowed, g_windowed_width, g_windowed_height);
        }
    } else if (g_front == NULL || g_back == NULL) {
        result = HOST_FRAME_FAILED;
    } else {
        if (flip) {
            unsigned char *t = g_front;

            g_front = g_back;
            g_back = t;
        } else {
            memcpy(g_front, g_back, (size_t)pitch_of(g_dd_width) * (size_t)g_dd_height);
        }
        screen_show(g_front, g_dd_width, g_dd_height);
    }
    pthread_mutex_unlock(&g_lock);
    if (result == HOST_FRAME_OK) {
        atomic_fetch_add(&g_calls, 1);
        ta_video_poke();
    }
    return result;
}

int host_frame_present_rect(int x, int y, int width, int height)
{
    int x1 = x + width;
    int y1 = y + height;
    int row;

    pthread_mutex_lock(&g_lock);
    if (g_windowed == NULL) {
        pthread_mutex_unlock(&g_lock);
        return HOST_FRAME_FAILED;
    }
    /* The rectangle of the cursor can reach past the frame. */
    if (x < 0) {
        x = 0;
    }
    if (y < 0) {
        y = 0;
    }
    if (x1 > g_windowed_width) {
        x1 = g_windowed_width;
    }
    if (y1 > g_windowed_height) {
        y1 = g_windowed_height;
    }
    if (!g_dd_open && g_screen != NULL && g_screen_width == g_windowed_width
        && g_screen_height == g_windowed_height && x < x1 && y < y1) {
        int pitch = pitch_of(g_windowed_width);

        for (row = y; row < y1; row++) {
            row_show(row, x, g_windowed + (size_t)row * (size_t)pitch + x, x1 - x);
        }
#ifndef ESP_PLATFORM
        g_changed = 1;
#endif
    }
    pthread_mutex_unlock(&g_lock);
    atomic_fetch_add(&g_calls, 1);
    ta_video_poke();
    return HOST_FRAME_OK;
}

int host_frame_is_lost(void)
{
    /* Memory is never lost. */
    return 0;
}

int host_frame_restore(void)
{
    return g_front != NULL && g_back != NULL;
}

int host_frame_fill(int which, unsigned int colour)
{
    unsigned char *pixels;

    pthread_mutex_lock(&g_lock);
    pixels = dd_frame(which);
    if (pixels == NULL) {
        pthread_mutex_unlock(&g_lock);
        return 0;
    }
    memset(pixels, (int)(colour & 0xff), (size_t)pitch_of(g_dd_width) * (size_t)g_dd_height);
    if (which == HOST_FRAME_FRONT) {
        screen_show(g_front, g_dd_width, g_dd_height);
    }
    pthread_mutex_unlock(&g_lock);
    if (which == HOST_FRAME_FRONT) {
        atomic_fetch_add(&g_calls, 1);
        ta_video_poke();
    }
    return 1;
}

int host_frame_pixel_format(struct host_pixel_format *format)
{
    if (g_front == NULL) {
        return 0;
    }
    /* A palette frame has no colour masks. */
    format->bits = 8;
    format->red = 0;
    format->green = 0;
    format->blue = 0;
    return 1;
}

/* 5 by 7 dots for the characters 0x20 to 0x5f, one byte a row, bit 4 at the left. */
static const unsigned char g_font[64][7] = {
    { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 }, { 0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x04 },
    { 0x0a, 0x0a, 0x0a, 0x00, 0x00, 0x00, 0x00 }, { 0x0a, 0x0a, 0x1f, 0x0a, 0x1f, 0x0a, 0x0a },
    { 0x04, 0x0f, 0x14, 0x0e, 0x05, 0x1e, 0x04 }, { 0x18, 0x19, 0x02, 0x04, 0x08, 0x13, 0x03 },
    { 0x0c, 0x12, 0x14, 0x08, 0x15, 0x12, 0x0d }, { 0x0c, 0x04, 0x08, 0x00, 0x00, 0x00, 0x00 },
    { 0x02, 0x04, 0x08, 0x08, 0x08, 0x04, 0x02 }, { 0x08, 0x04, 0x02, 0x02, 0x02, 0x04, 0x08 },
    { 0x00, 0x04, 0x15, 0x0e, 0x15, 0x04, 0x00 }, { 0x00, 0x04, 0x04, 0x1f, 0x04, 0x04, 0x00 },
    { 0x00, 0x00, 0x00, 0x00, 0x0c, 0x04, 0x08 }, { 0x00, 0x00, 0x00, 0x1f, 0x00, 0x00, 0x00 },
    { 0x00, 0x00, 0x00, 0x00, 0x00, 0x0c, 0x0c }, { 0x00, 0x01, 0x02, 0x04, 0x08, 0x10, 0x00 },
    { 0x0e, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0e }, { 0x04, 0x0c, 0x04, 0x04, 0x04, 0x04, 0x0e },
    { 0x0e, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1f }, { 0x1f, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0e },
    { 0x02, 0x06, 0x0a, 0x12, 0x1f, 0x02, 0x02 }, { 0x1f, 0x10, 0x1e, 0x01, 0x01, 0x11, 0x0e },
    { 0x06, 0x08, 0x10, 0x1e, 0x11, 0x11, 0x0e }, { 0x1f, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08 },
    { 0x0e, 0x11, 0x11, 0x0e, 0x11, 0x11, 0x0e }, { 0x0e, 0x11, 0x11, 0x0f, 0x01, 0x02, 0x0c },
    { 0x00, 0x0c, 0x0c, 0x00, 0x0c, 0x0c, 0x00 }, { 0x00, 0x0c, 0x0c, 0x00, 0x0c, 0x04, 0x08 },
    { 0x02, 0x04, 0x08, 0x10, 0x08, 0x04, 0x02 }, { 0x00, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x00 },
    { 0x08, 0x04, 0x02, 0x01, 0x02, 0x04, 0x08 }, { 0x0e, 0x11, 0x01, 0x02, 0x04, 0x00, 0x04 },
    { 0x0e, 0x11, 0x01, 0x0d, 0x15, 0x15, 0x0e }, { 0x0e, 0x11, 0x11, 0x11, 0x1f, 0x11, 0x11 },
    { 0x1e, 0x11, 0x11, 0x1e, 0x11, 0x11, 0x1e }, { 0x0e, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0e },
    { 0x1c, 0x12, 0x11, 0x11, 0x11, 0x12, 0x1c }, { 0x1f, 0x10, 0x10, 0x1e, 0x10, 0x10, 0x1f },
    { 0x1f, 0x10, 0x10, 0x1e, 0x10, 0x10, 0x10 }, { 0x0e, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0f },
    { 0x11, 0x11, 0x11, 0x1f, 0x11, 0x11, 0x11 }, { 0x0e, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0e },
    { 0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0c }, { 0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11 },
    { 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1f }, { 0x11, 0x1b, 0x15, 0x15, 0x11, 0x11, 0x11 },
    { 0x11, 0x11, 0x19, 0x15, 0x13, 0x11, 0x11 }, { 0x0e, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0e },
    { 0x1e, 0x11, 0x11, 0x1e, 0x10, 0x10, 0x10 }, { 0x0e, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0d },
    { 0x1e, 0x11, 0x11, 0x1e, 0x14, 0x12, 0x11 }, { 0x0f, 0x10, 0x10, 0x0e, 0x01, 0x01, 0x1e },
    { 0x1f, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04 }, { 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0e },
    { 0x11, 0x11, 0x11, 0x11, 0x11, 0x0a, 0x04 }, { 0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0a },
    { 0x11, 0x11, 0x0a, 0x04, 0x0a, 0x11, 0x11 }, { 0x11, 0x11, 0x11, 0x0a, 0x04, 0x04, 0x04 },
    { 0x1f, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1f }, { 0x0e, 0x08, 0x08, 0x08, 0x08, 0x08, 0x0e },
    { 0x00, 0x10, 0x08, 0x04, 0x02, 0x01, 0x00 }, { 0x0e, 0x02, 0x02, 0x02, 0x02, 0x02, 0x0e },
    { 0x04, 0x0a, 0x11, 0x00, 0x00, 0x00, 0x00 }, { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1f },
};

/* The palette index nearest to a colour. */
static int nearest_index(unsigned int rgb)
{
    const unsigned char *p = active_palette();
    int r = (int)((rgb >> 16) & 0xff);
    int g = (int)((rgb >> 8) & 0xff);
    int b = (int)(rgb & 0xff);
    int best = 255;
    int best_distance = 0x7fffffff;
    int i;

    if (p == NULL) {
        return 255;
    }
    for (i = 0; i < 256; i++) {
        int dr = p[i * 4] - r;
        int dg = p[i * 4 + 1] - g;
        int db = p[i * 4 + 2] - b;
        int distance = dr * dr + dg * dg + db * db;

        if (distance < best_distance) {
            best_distance = distance;
            best = i;
        }
    }
    return best;
}

int host_frame_text(int which, void *font, int x, int y, const char *text, int length, unsigned int rgb)
{
    unsigned char *pixels;
    int pitch;
    int index;
    int i, row, col;

    /* There is one font, 5 by 7 dots with capitals only: the game uses this for a debug counter. */
    (void)font;
    pthread_mutex_lock(&g_lock);
    pixels = dd_frame(which);
    if (pixels == NULL || text == NULL) {
        pthread_mutex_unlock(&g_lock);
        return 0;
    }
    pitch = pitch_of(g_dd_width);
    index = nearest_index(rgb);
    for (i = 0; i < length; i++) {
        unsigned c = (unsigned char)text[i];
        const unsigned char *glyph;

        if (c >= 'a' && c <= 'z') {
            c -= 0x20;
        }
        glyph = g_font[c >= 0x20 && c < 0x60 ? c - 0x20 : '?' - 0x20];
        for (row = 0; row < 7; row++) {
            for (col = 0; col < 5; col++) {
                int px = x + i * 6 + col;
                int py = y + row;

                if ((glyph[row] & (0x10 >> col)) && px >= 0 && py >= 0 && px < g_dd_width && py < g_dd_height) {
                    pixels[(size_t)py * (size_t)pitch + px] = (unsigned char)index;
                }
            }
        }
    }
    if (which == HOST_FRAME_FRONT) {
        screen_show(g_front, g_dd_width, g_dd_height);
    }
    pthread_mutex_unlock(&g_lock);
    if (which == HOST_FRAME_FRONT) {
        ta_video_poke();
    }
    return 1;
}

int host_frame_read(unsigned char *pixels, int pitch, unsigned char *palette)
{
    const unsigned char *p;
    int ok;
    int row;

    pthread_mutex_lock(&g_lock);
    ok = g_screen != NULL && (g_dd_open || g_windowed != NULL);
    if (ok) {
        for (row = 0; row < g_screen_height; row++) {
            memcpy(pixels + (size_t)row * (size_t)pitch, g_screen + (size_t)row * (size_t)g_screen_width,
                   (size_t)g_screen_width);
        }
        p = active_palette();
        if (p != NULL) {
            memcpy(palette, p, 1024);
        } else {
            memset(palette, 0, 1024);
            ok = 0;
        }
    }
    pthread_mutex_unlock(&g_lock);
    return ok;
}

/* ---- Palette ------------------------------------------------------------- */

int host_palette_create(const unsigned char *entries)
{
    int ok = 1;

    pthread_mutex_lock(&g_lock);
    if (windowed_palette_active()) {
        memcpy(g_windowed_palette, entries, sizeof(g_windowed_palette));
        g_windowed_palette_set = 1;
    } else if (g_dd_open && g_front != NULL) {
        memcpy(g_dd_palette, entries, sizeof(g_dd_palette));
        g_dd_palette_set = 1;
    } else {
        ok = 0;
    }
    if (ok) {
        /* New colours for the picture that is already on the monitor. */
        colours_rebuild();
    }
    pthread_mutex_unlock(&g_lock);
    if (ok) {
        ta_video_poke();
    }
    return ok;
}

int host_palette_set(int start, int count, const unsigned char *entries)
{
    int ok = 0;

    pthread_mutex_lock(&g_lock);
    if (start >= 0 && count >= 0 && start + count <= 256) {
        if (windowed_palette_active()) {
            memcpy(g_windowed_palette + start * 4, entries, (size_t)count * 4);
            g_windowed_palette_set = 1;
            ok = 1;
        } else if (g_dd_palette_set) {
            memcpy(g_dd_palette + start * 4, entries, (size_t)count * 4);
            ok = 1;
        }
    }
    if (ok) {
        colours_rebuild();
    }
    pthread_mutex_unlock(&g_lock);
    if (ok) {
        ta_video_poke();
    }
    return ok;
}

int host_palette_get(unsigned char *entries)
{
    const unsigned char *p;
    int ok = 0;

    pthread_mutex_lock(&g_lock);
    if (windowed_palette_active()) {
        p = g_windowed_palette_set ? g_windowed_palette : NULL;
    } else {
        p = g_dd_palette_set ? g_dd_palette : NULL;
    }
    if (p != NULL) {
        memcpy(entries, p, 1024);
        ok = 1;
    }
    pthread_mutex_unlock(&g_lock);
    return ok;
}

int host_palette_system(unsigned char *entries)
{
    /* A true-colour screen has no system palette. */
    (void)entries;
    return 0;
}

int host_palette_apply(void)
{
    int ok;

    pthread_mutex_lock(&g_lock);
    if (windowed_palette_active()) {
        ok = g_windowed_palette_set;
    } else {
        ok = g_front != NULL && g_dd_palette_set;
    }
    if (ok) {
        colours_rebuild();
    }
    pthread_mutex_unlock(&g_lock);
    if (ok) {
        ta_video_poke();
    }
    return ok;
}
