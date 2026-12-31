/* SPDX-License-Identifier: MIT */
/*
 * The display of interfaces/host.h as plain memory. No SDL in this file.
 *
 * The "screen" is the picture a monitor would show now. Its rows are `width`
 * bytes apart. The scan-out and the screenshots read it, one reader at a
 * time, and nobody writes into a picture while it is read: the readers never
 * see a frame that is half drawn.
 *
 * The full-screen display has three such pictures: the screen, which is also
 * its front frame, the back frame and a spare one. The game puts each new
 * picture in the back frame (ta_frame_next), and ta_frame_show() swaps the
 * pointers. The frame that is still being read is never the next back frame,
 * so the game does not wait for the scan-out and the picture is copied once.
 * The game's cursor thread draws into the screen itself, when no one reads it.
 *
 * The windowed frame stands apart, because the game keeps its address. A
 * present call copies it to the screen. Its rows are (width + 3) & ~3 bytes
 * apart, which is the pitch the game assumes for it.
 */
#include "../../btm/interfaces/host.h"

#include "../ta_port.h"
#include "ta_pres.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define MAX_SIDE 4096
/* A reader waits this long at most for a front frame that the game locked: the cursor takes far less. */
#define WRITER_MS 100

/* For everything below. Held for a short time only: a reader does not keep it while it reads. */
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
/* One reader at a time. Taken before g_lock; also by the calls that free the frames. */
static pthread_mutex_t g_reader = PTHREAD_MUTEX_INITIALIZER;
/* A reader or a writer of a picture is done. */
static pthread_cond_t g_done = PTHREAD_COND_INITIALIZER;

/* The full-screen display. On Windows this is DirectDraw. */
static int g_dd_open;
static int g_dd_width;
static int g_dd_height;
static unsigned char *g_back;
static unsigned char *g_spare;          /* can be missing: the game then waits for the scan-out at times */
static int g_writers;                   /* locks of the front frame */
static int g_exact;                     /* since its lock only ta_frame_front_put() wrote into it */
static int g_next_is_front;             /* ta_frame_next() gave the front frame: there is no back frame */
static unsigned char g_dd_palette[1024];
static int g_dd_palette_set;

/* The windowed frame. On Windows this is a bitmap with a GDI palette. */
static unsigned char *g_windowed;
static int g_windowed_width;
static int g_windowed_height;
static unsigned char g_windowed_palette[1024];
static int g_windowed_palette_set;

/* The monitor. While the full-screen display is set up this is its front frame. */
static unsigned char *g_screen;
static int g_screen_width;
static int g_screen_height;
static uint32_t g_colours[256];
static int g_changed;
#ifdef ESP_PLATFORM
/* The changed part of the picture: the game's cursor thread presents its small rectangle 30 times a second. */
static int g_part_x0, g_part_y0, g_part_x1, g_part_y1;
#endif

/* What the reader got. It stays the same until the reader is done. */
static const unsigned char *g_reading;
static uint32_t g_read_colours[256];
#ifdef ESP_PLATFORM
static int g_read_x0, g_read_y0, g_read_x1, g_read_y1;
#endif

/* Since the last line in the log. */
static struct {
    unsigned pictures;          /* ta_frame_show() */
    unsigned same;              /* of these, equal to the one before */
    unsigned unseen;            /* replaced before the scan-out took them */
    unsigned cursor;            /* locks of the front frame, or rectangles of the windowed frame */
    unsigned cursor_new;        /* of these, with a change */
    unsigned wait_us;           /* the game's thread: for a frame that the scan-out has */
    unsigned copy_us;           /* from ta_frame_next() to ta_frame_show(): the copy and the cursor */
    unsigned compare_us;
    unsigned cursor_wait_us;
} g_count;
static uint64_t g_next_us;
static int g_shown_unread;      /* the last picture of ta_frame_show() is not taken yet */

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

/* Waits until no reader has this frame. Releases g_lock meanwhile. */
static void wait_unread(const unsigned char *frame)
{
    while (g_reading != NULL && g_reading == frame) {
        pthread_cond_wait(&g_done, &g_lock);
    }
}

#ifdef ESP_PLATFORM
/*
 * The first and the last row that differ, or 0 when none does. The scan-out
 * takes the rows between them in any case, so nothing is read there: in a
 * battle this ends after a few rows, and only a picture that repeats (menus)
 * is read to its end.
 */
static int rows_differ(const unsigned char *a, int a_pitch, const unsigned char *b, int b_pitch, int width, int height,
                       int *first, int *last)
{
    int y0 = 0;
    int y1 = height - 1;

    while (y0 < height
           && memcmp(a + (size_t)y0 * (size_t)a_pitch, b + (size_t)y0 * (size_t)b_pitch, (size_t)width) == 0) {
        y0++;
    }
    if (y0 == height) {
        return 0;
    }
    while (y1 > y0
           && memcmp(a + (size_t)y1 * (size_t)a_pitch, b + (size_t)y1 * (size_t)b_pitch, (size_t)width) == 0) {
        y1--;
    }
    *first = y0;
    *last = y1;
    return 1;
}
#endif

/* Copies a rectangle that lies on the screen to it. No reader has the screen. Returns 1 when something changed. */
static int screen_put(int x, int y, const unsigned char *from, int pitch, int width, int height)
{
    int first = 0;
    int last = height - 1;
    int row;

#ifdef ESP_PLATFORM
    /* The menus and the cursor thread present the same bytes again and again: that needs no scan-out. */
    if (!rows_differ(g_screen + (size_t)y * (size_t)g_screen_width + x, g_screen_width, from, pitch, width, height,
                     &first, &last)) {
        return 0;
    }
#endif
    for (row = first; row <= last; row++) {
        memcpy(g_screen + (size_t)(y + row) * (size_t)g_screen_width + x, from + (size_t)row * (size_t)pitch,
               (size_t)width);
    }
    part_changed(x, y + first, x + width, y + last + 1);
    return 1;
}

/*
 * The memory of the three frames stays with them. When a match has another size
 * than the menus, the game changes the size after the match is loaded. On the
 * badge the heap is in pieces then: 3 MB free, and no 384,000 bytes in one.
 */
static struct {
    unsigned char *bytes;
    size_t size;
    int used;
} g_kept[3];
static size_t g_kept_least; /* ta_frames_reserve() */

static unsigned char *frame_take(size_t size)
{
    int i, found = -1;

    for (i = 0; i < 3; i++) {
        if (!g_kept[i].used && (found < 0 || (g_kept[i].size >= size && g_kept[found].size < size))) {
            found = i;
        }
    }
    if (found < 0) {
        return NULL;
    }
    if (g_kept[found].size < size) {
        free(g_kept[found].bytes);
        g_kept[found].size = size > g_kept_least ? size : g_kept_least;
        g_kept[found].bytes = malloc(g_kept[found].size);
        if (g_kept[found].bytes == NULL) {
            g_kept[found].size = 0;
            return NULL;
        }
    }
    g_kept[found].used = 1;
    return g_kept[found].bytes;
}

static void frame_give(const unsigned char *frame)
{
    int i;

    for (i = 0; i < 3; i++) {
        if (frame != NULL && g_kept[i].bytes == frame) {
            g_kept[i].used = 0;
        }
    }
}

static void screen_resize(int width, int height)
{
    if (width != g_screen_width || height != g_screen_height || g_screen == NULL) {
        frame_give(g_screen);
        g_screen = frame_take((size_t)width * (size_t)height);
        g_screen_width = g_screen != NULL ? width : 0;
        g_screen_height = g_screen != NULL ? height : 0;
    }
    if (g_screen != NULL) {
        memset(g_screen, 0, (size_t)width * (size_t)height);
    }
    all_changed();
}

/* Puts the whole windowed frame on the monitor. */
static void windowed_show(void)
{
    int width = g_windowed_width;
    int height = g_windowed_height;

    wait_unread(g_screen);
    if (width != g_screen_width || height != g_screen_height || g_screen == NULL) {
        screen_resize(width, height);
        if (g_screen == NULL) {
            return;
        }
    }
    (void)screen_put(0, 0, g_windowed, pitch_of(width), width, height);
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
    /* The picture stays on the monitor. */
    frame_give(g_back);
    frame_give(g_spare);
    g_back = NULL;
    g_spare = NULL;
    g_writers = 0;
    g_next_is_front = 0;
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

static unsigned char *frame_alloc(int pitch, int height)
{
    return calloc((size_t)pitch * (size_t)height, 1);
}

static unsigned char *dd_frame(int which)
{
    if (!g_dd_open) {
        return NULL;
    }
    return which == HOST_FRAME_FRONT ? g_screen : g_back;
}

/* For the calls that can free frames: no reader has one. */
static void lock_all(void)
{
    pthread_mutex_lock(&g_reader);
    pthread_mutex_lock(&g_lock);
}

static void unlock_all(void)
{
    pthread_mutex_unlock(&g_lock);
    pthread_mutex_unlock(&g_reader);
}

/* After a change of the monitor picture, outside every lock. */
static void shown(int changed)
{
    atomic_fetch_add(&g_calls, 1);
#ifdef ESP_PLATFORM
    if (!changed) {
        return;
    }
#else
    (void)changed;
#endif
    ta_video_poke();
}

/* ---- For the scan-out and the screenshots -------------------------------- */

void ta_frames_screen_lock(const unsigned char **pixels, int *width, int *height, const uint32_t **colours, int scan)
{
    pthread_mutex_lock(&g_reader);
    pthread_mutex_lock(&g_lock);
    if (g_writers > 0) {
        struct timespec until;

        clock_gettime(CLOCK_REALTIME, &until);
        until.tv_nsec += WRITER_MS * 1000000L;
        if (until.tv_nsec >= 1000000000L) {
            until.tv_nsec -= 1000000000L;
            until.tv_sec++;
        }
        while (g_writers > 0 && pthread_cond_timedwait(&g_done, &g_lock, &until) == 0) {
        }
    }
    g_reading = g_screen;
    memcpy(g_read_colours, g_colours, sizeof(g_read_colours));
    *pixels = g_screen;
    *width = g_screen_width;
    *height = g_screen_height;
    *colours = g_read_colours;
    if (scan) {
#ifdef ESP_PLATFORM
        g_read_x0 = g_part_x0;
        g_read_y0 = g_part_y0;
        g_read_x1 = g_part_x1 < g_screen_width ? g_part_x1 : g_screen_width;
        g_read_y1 = g_part_y1 < g_screen_height ? g_part_y1 : g_screen_height;
#endif
        g_changed = 0;
        g_shown_unread = 0;
    }
    pthread_mutex_unlock(&g_lock);
}

void ta_frames_screen_unlock(void)
{
    pthread_mutex_lock(&g_lock);
    g_reading = NULL;
    pthread_cond_broadcast(&g_done);
    pthread_mutex_unlock(&g_lock);
    pthread_mutex_unlock(&g_reader);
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
    *x0 = g_read_x0;
    *y0 = g_read_y0;
    *x1 = g_read_x1;
    *y1 = g_read_y1;
}
#endif

#ifdef ESP_PLATFORM
int ta_frames_screen_spare(void)
{
    int spare;

    pthread_mutex_lock(&g_lock);
    /* With no display set up nobody draws: so it is for a moment at each change of the picture's size. */
    spare = g_dd_open ? g_back != NULL && g_spare != NULL : g_windowed == NULL;
    pthread_mutex_unlock(&g_lock);
    return spare;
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

void ta_frames_log(double seconds)
{
    unsigned n, c;

    pthread_mutex_lock(&g_lock);
    __typeof__(g_count) count = g_count;
    memset(&g_count, 0, sizeof(g_count));
    pthread_mutex_unlock(&g_lock);
    if (count.pictures == 0 && count.cursor == 0) {
        return;
    }
    n = count.pictures != 0 ? count.pictures : 1;
    c = count.cursor != 0 ? count.cursor : 1;
    ta_log("pres: game %.1f pictures/s: wait %u us, copy %u us, compare %u us; %u the same, %u never on the panel; "
           "cursor %.1f/s, %u changed, wait %u us",
           count.pictures / seconds, count.wait_us / n, count.copy_us / n, count.compare_us / n, count.same,
           count.unseen, count.cursor / seconds, count.cursor_new, count.cursor_wait_us / c);
}

/* ---- Display ------------------------------------------------------------- */

int host_display_mode_set(int width, int height, int flags, const unsigned char *palette)
{
    int result = HOST_DISPLAY_OK;

    if (width > MAX_SIDE || height > MAX_SIDE) {
        return HOST_DISPLAY_FAILED;
    }
    lock_all();
    if (!(flags & HOST_DISPLAY_PRIMARY_ONLY)) {
        windowed_free();
    }
    dd_free();
    if (flags & HOST_DISPLAY_WINDOWED) {
        if (width <= 0 || height <= 0 || (g_windowed = frame_alloc(pitch_of(width), height)) == NULL) {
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
        if (width <= 0 || height <= 0) {
            result = HOST_DISPLAY_FAILED;
        } else {
            if (primary_only && g_screen != NULL && g_screen_width == width && g_screen_height == height) {
                /* The frame on the screen starts as what the screen shows. */
                all_changed();
            } else {
                screen_resize(width, height);
            }
            if (!primary_only) {
                size_t size = (size_t)width * (size_t)height;

                g_back = frame_take(size);
                g_spare = frame_take(size);
                if (g_back != NULL) {
                    memset(g_back, 0, size);
                }
                if (g_spare != NULL) {
                    memset(g_spare, 0, size);
                }
            }
            if (g_screen == NULL || (!primary_only && g_back == NULL)) {
                dd_free();
                result = HOST_DISPLAY_FAILED;
            } else {
                g_dd_open = 1;
                g_dd_width = width;
                g_dd_height = height;
                if (!primary_only && palette != NULL) {
                    memcpy(g_dd_palette, palette, sizeof(g_dd_palette));
                    g_dd_palette_set = 1;
                }
            }
        }
    }
    colours_rebuild();
    unlock_all();
    ta_video_poke();
    return result;
}

void ta_frames_reserve(int width, int height)
{
    unsigned char **frames[3] = { &g_screen, &g_back, &g_spare };
    int i, k;

    lock_all();
    g_kept_least = (size_t)width * (size_t)height;
    for (i = 0; i < 3; i++) {
        size_t size = g_kept_least;
        size_t now = (size_t)g_screen_width * (size_t)g_screen_height;
        unsigned char *bytes;

        if (g_kept[i].used && size < now) {
            size = now;
        }
        if (g_kept[i].size == size || (bytes = realloc(g_kept[i].bytes, size)) == NULL) {
            continue;
        }
        for (k = 0; k < 3; k++) {
            if (g_kept[i].used && *frames[k] == g_kept[i].bytes) {
                *frames[k] = bytes;
            }
        }
        g_kept[i].bytes = bytes;
        g_kept[i].size = size;
    }
    unlock_all();
}

void host_display_close(void)
{
    lock_all();
    if (g_dd_open) {
        dd_free();
        if (g_windowed != NULL) {
            /* The windowed frame was beside it and is on the monitor again. */
            windowed_show();
            colours_rebuild();
            unlock_all();
            ta_video_poke();
            return;
        }
    }
    windowed_free();
    colours_rebuild();
    unlock_all();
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
#if defined(ESP_PLATFORM) || defined(TA_PANEL_SIZES)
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

static void dd_describe(unsigned char *pixels, struct host_frame *frame)
{
    frame->pixels = pixels;
    frame->pitch = g_dd_width;
    frame->width = g_dd_width;
    frame->height = g_dd_height;
}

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
    pthread_mutex_lock(&g_lock);
    pixels = dd_frame(which);
    if (pixels == NULL) {
        pthread_mutex_unlock(&g_lock);
        return HOST_FRAME_FAILED;
    }
    wait_unread(pixels);
    if (which == HOST_FRAME_FRONT) {
        /* A new reader waits until the unlock. */
        g_writers++;
        g_exact = 0;
    }
    dd_describe(pixels, frame);
    pthread_mutex_unlock(&g_lock);
    return HOST_FRAME_OK;
}

int host_frame_unlock(int which)
{
    int changed;

    if (which == HOST_FRAME_BACK && windowed_back_active()) {
        return 1;
    }
    if (dd_frame(which) == NULL) {
        return 0;
    }
    if (which == HOST_FRAME_FRONT) {
        /* The front frame is the screen: what the game wrote is visible from here on. */
        pthread_mutex_lock(&g_lock);
        if (g_writers > 0) {
            g_writers--;
        }
        if (!g_exact) {
            all_changed();
        }
        g_exact = 0;
        changed = g_changed;
        pthread_cond_broadcast(&g_done);
        pthread_mutex_unlock(&g_lock);
        shown(changed);
    }
    return 1;
}

int ta_frame_next(struct host_frame *frame)
{
    uint64_t start = ta_pres_us();

    pthread_mutex_lock(&g_lock);
    g_next_is_front = g_dd_open && g_back == NULL;
    if (g_next_is_front || !g_dd_open) {
        pthread_mutex_unlock(&g_lock);
        return host_frame_lock(HOST_FRAME_FRONT, frame);
    }
    wait_unread(g_back);
    dd_describe(g_back, frame);
    g_next_us = ta_pres_us();
    g_count.wait_us += (unsigned)(g_next_us - start);
    pthread_mutex_unlock(&g_lock);
    return HOST_FRAME_OK;
}

void ta_frame_show(void)
{
    uint64_t copied, compared;
    unsigned char *old;
    int first = 0, last = g_dd_height - 1;
    int differ = 1;

    if (g_next_is_front) {
        g_next_is_front = 0;
        (void)host_frame_unlock(HOST_FRAME_FRONT);
        return;
    }
    if (g_back == NULL) {
        return;
    }
    copied = ta_pres_us();
#ifdef ESP_PLATFORM
    /* Without g_lock: the game's own lock keeps its other thread out of both frames, and readers only read. */
    differ = rows_differ(g_screen, g_dd_width, g_back, g_dd_width, g_dd_width, g_dd_height, &first, &last);
#endif
    compared = ta_pres_us();
    pthread_mutex_lock(&g_lock);
    g_count.pictures++;
    g_count.copy_us += (unsigned)(copied - g_next_us);
    g_count.compare_us += (unsigned)(compared - copied);
    if (differ) {
        g_count.unseen += (unsigned)g_shown_unread;
        g_shown_unread = 1;
        old = g_screen;
        g_screen = g_back;
        if (g_spare != NULL && g_reading != g_spare) {
            g_back = g_spare;
            g_spare = old;
        } else {
            g_back = old;
        }
        part_changed(0, first, g_dd_width, last + 1);
    } else {
        g_count.same++;
    }
    pthread_mutex_unlock(&g_lock);
    shown(differ);
}

void ta_frame_front_put(const unsigned char *pixels, int pitch, int width, int height, int x, int y)
{
    int x0 = x > 0 ? x : 0;
    int y0 = y > 0 ? y : 0;
    int x1, y1;

    pthread_mutex_lock(&g_lock);
    x1 = x + width < g_dd_width ? x + width : g_dd_width;
    y1 = y + height < g_dd_height ? y + height : g_dd_height;
    if (g_dd_open && g_writers > 0) {
        g_exact = 1;
        if (x0 < x1 && y0 < y1) {
            g_count.cursor_new += (unsigned)screen_put(x0, y0, pixels + (size_t)(y0 - y) * (size_t)pitch + (x0 - x),
                                                       pitch, x1 - x0, y1 - y0);
        }
    }
    pthread_mutex_unlock(&g_lock);
}

void ta_frame_front_wait(void)
{
    uint64_t start = ta_pres_us();

    pthread_mutex_lock(&g_lock);
    while (g_reading != NULL && g_reading == g_screen) {
        pthread_cond_wait(&g_done, &g_lock);
    }
    g_count.cursor++;
    g_count.cursor_wait_us += (unsigned)(ta_pres_us() - start);
    pthread_mutex_unlock(&g_lock);
}

int ta_frame_front_free(void)
{
    int is_free;

    pthread_mutex_lock(&g_lock);
    is_free = g_reading == NULL || g_reading != g_screen;
    pthread_mutex_unlock(&g_lock);
    return is_free;
}

int host_frame_present(int flip)
{
    int result = HOST_FRAME_OK;
    int changed;

    pthread_mutex_lock(&g_lock);
    if (windowed_back_active()) {
        if (!g_dd_open) {
            windowed_show();
        }
    } else if (dd_frame(HOST_FRAME_BACK) == NULL || g_screen == NULL) {
        result = HOST_FRAME_FAILED;
    } else {
        size_t size = (size_t)g_dd_width * (size_t)g_dd_height;
        unsigned char *old = g_screen;

        if (flip) {
            /* The game draws on in the frame that was on the screen. */
            wait_unread(old);
            g_screen = g_back;
            g_back = old;
        } else if (g_spare != NULL && g_reading != g_spare) {
            memcpy(g_spare, g_back, size);
            g_screen = g_spare;
            g_spare = old;
        } else {
            wait_unread(old);
            memcpy(old, g_back, size);
        }
        all_changed();
    }
    changed = g_changed;
    pthread_mutex_unlock(&g_lock);
    if (result == HOST_FRAME_OK) {
        shown(changed);
    }
    return result;
}

int host_frame_present_rect(int x, int y, int width, int height)
{
    int x1 = x + width;
    int y1 = y + height;
    int changed;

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

        wait_unread(g_screen);
        (void)screen_put(x, y, g_windowed + (size_t)y * (size_t)pitch + x, pitch, x1 - x, y1 - y);
    }
    changed = g_changed;
    pthread_mutex_unlock(&g_lock);
    shown(changed);
    return HOST_FRAME_OK;
}

int host_frame_is_lost(void)
{
    /* Memory is never lost. */
    return 0;
}

int host_frame_restore(void)
{
    return g_dd_open && g_back != NULL;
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
    wait_unread(pixels);
    memset(pixels, (int)(colour & 0xff), (size_t)g_dd_width * (size_t)g_dd_height);
    if (which == HOST_FRAME_FRONT) {
        all_changed();
    }
    pthread_mutex_unlock(&g_lock);
    if (which == HOST_FRAME_FRONT) {
        shown(1);
    }
    return 1;
}

int host_frame_pixel_format(struct host_pixel_format *format)
{
    if (!g_dd_open) {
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
    wait_unread(pixels);
    pitch = g_dd_width;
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
        all_changed();
    }
    pthread_mutex_unlock(&g_lock);
    if (which == HOST_FRAME_FRONT) {
        ta_video_poke();
    }
    return 1;
}

int host_frame_read(unsigned char *pixels, int pitch, unsigned char *palette)
{
    const unsigned char *screen;
    const unsigned char *p;
    const uint32_t *colours;
    int width, height, row;
    int ok;

    ta_frames_screen_lock(&screen, &width, &height, &colours, 0);
    pthread_mutex_lock(&g_lock);
    ok = screen != NULL && (g_dd_open || g_windowed != NULL);
    p = active_palette();
    if (ok && p != NULL) {
        memcpy(palette, p, 1024);
    } else if (ok) {
        memset(palette, 0, 1024);
    }
    pthread_mutex_unlock(&g_lock);
    for (row = 0; ok && row < height; row++) {
        memcpy(pixels + (size_t)row * (size_t)pitch, screen + (size_t)row * (size_t)width, (size_t)width);
    }
    ta_frames_screen_unlock();
    return ok && p != NULL;
}

/* ---- Palette ------------------------------------------------------------- */

int host_palette_create(const unsigned char *entries)
{
    int ok = 1;

    pthread_mutex_lock(&g_lock);
    if (windowed_palette_active()) {
        memcpy(g_windowed_palette, entries, sizeof(g_windowed_palette));
        g_windowed_palette_set = 1;
    } else if (g_dd_open) {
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
        ok = g_dd_open && g_dd_palette_set;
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
