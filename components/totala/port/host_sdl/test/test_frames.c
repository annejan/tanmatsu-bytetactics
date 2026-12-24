/* SPDX-License-Identifier: MIT */
/*
 * ta_frames.c as the badge compiles it (ESP_PLATFORM), with the game's thread,
 * the cursor thread, a slow scan-out and a second reader at the same time.
 *
 * Each picture has one colour and the cursor, a square of another. A reader
 * must never see a picture that changes while it reads, two colours in the
 * ground, or two cursors. The scan-out keeps a copy and brings only the
 * changed part up to date, as the panel's memory is: that copy must be the
 * picture.
 */
#include "../../../btm/interfaces/host.h"

#include "../ta_pres.h"

#include <pthread.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define W 640
#define H 480
#define CURSOR 12
#define CURSOR_COLOUR 255

static pthread_mutex_t g_game_lock = PTHREAD_MUTEX_INITIALIZER; /* the game's g_gfxBlitLock */
static atomic_int g_stop;
static atomic_int g_failed;
static atomic_int g_scans, g_shots, g_cursors;
static int g_scan_us;

/* Where the cursor is drawn in the picture on the monitor, and what it covers. Under g_game_lock. */
static int g_x = 100, g_y = 100, g_ground;
static atomic_int g_want_x = 100, g_want_y = 100;

uint64_t ta_pres_us(void)
{
    struct timespec now;

    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * 1000000u + (uint64_t)now.tv_nsec / 1000u;
}

void ta_log(const char *fmt, ...)
{
    va_list args;

    va_start(args, fmt);
    vprintf(fmt, args);
    va_end(args);
    printf("\n");
}

void ta_video_poke(void)
{
}

static void check(int good, const char *what)
{
    if (!good && atomic_fetch_add(&g_failed, 1) < 20) {
        printf("FAIL %s\n", what);
    }
}

static void nap_us(long us)
{
    struct timespec nap = { us / 1000000, us % 1000000 * 1000 };

    nanosleep(&nap, NULL);
}

static void square(unsigned char *pixels, int pitch, int x, int y, int colour)
{
    int row;

    for (row = y; row < y + CURSOR; row++) {
        memset(pixels + row * pitch + x, colour, CURSOR);
    }
}

/* One ground colour and one whole cursor. */
static void check_picture(const unsigned char *pixels, const char *who)
{
    int ground = pixels[0] != CURSOR_COLOUR ? pixels[0] : pixels[W * H - 1];
    int i, cursor = 0, other = 0, x0 = W, y0 = H, x1 = -1, y1 = -1;

    for (i = 0; i < W * H; i++) {
        if (pixels[i] == CURSOR_COLOUR) {
            cursor++;
            x0 = i % W < x0 ? i % W : x0;
            x1 = i % W > x1 ? i % W : x1;
            y0 = i / W < y0 ? i / W : y0;
            y1 = i / W > y1 ? i / W : y1;
        } else {
            other += pixels[i] != ground;
        }
    }
    check(other == 0, who);
    check(cursor == CURSOR * CURSOR && x1 - x0 == CURSOR - 1 && y1 - y0 == CURSOR - 1, "one whole cursor");
}

static void *scan_main(void *unused)
{
    static unsigned char panel[W * H];

    (void)unused;
    while (!atomic_load(&g_stop) || ta_frames_changed()) {
        const unsigned char *pixels;
        const uint32_t *colours;
        int width, height, x0, y0, x1, y1, y;

        if (!ta_frames_changed()) {
            nap_us(200);
            continue;
        }
        ta_frames_screen_lock(&pixels, &width, &height, &colours, 1);
        ta_frames_changed_part(&x0, &y0, &x1, &y1);
        for (y = y0; y < y1; y++) {
            memcpy(panel + y * W + x0, pixels + y * W + x0, (size_t)(x1 - x0));
            if (y % 48 == 0) {
                nap_us(g_scan_us / 10);
            }
        }
        check(memcmp(panel, pixels, sizeof(panel)) == 0, "the changed part is all that changed");
        ta_frames_screen_unlock();
        check_picture(panel, "the scan-out sees one picture");
        atomic_fetch_add(&g_scans, 1);
    }
    return NULL;
}

static void *shot_main(void *unused)
{
    static unsigned char copy[W * H];
    unsigned char palette[1024];

    (void)unused;
    while (!atomic_load(&g_stop)) {
        check(host_frame_read(copy, W, palette) == 1, "a read");
        check_picture(copy, "the screenshot sees one picture");
        atomic_fetch_add(&g_shots, 1);
        nap_us(7000);
    }
    return NULL;
}

/* RedrawMouseCursor() with the edits of tools/host/overlay.py: a composite over the old place, then the new place. */
static void *cursor_main(void *unused)
{
    (void)unused;
    while (!atomic_load(&g_stop)) {
        struct host_frame frame;

        ta_frame_front_wait();
        pthread_mutex_lock(&g_game_lock);
        if (ta_frame_front_free() && host_frame_lock(HOST_FRAME_FRONT, &frame) == HOST_FRAME_OK) {
            unsigned char old[CURSOR * CURSOR], now[CURSOR * CURSOR];
            int x = atomic_load(&g_want_x), y = atomic_load(&g_want_y), i;

            check(frame.pixels[g_y * frame.pitch + g_x] == CURSOR_COLOUR, "the front frame has the cursor");
            for (i = 0; i < CURSOR * CURSOR; i++) {
                int px = g_x + i % CURSOR, py = g_y + i / CURSOR;

                old[i] = (unsigned char)(px >= x && px < x + CURSOR && py >= y && py < y + CURSOR ? CURSOR_COLOUR : g_ground);
                now[i] = CURSOR_COLOUR;
            }
            ta_frame_front_put(old, CURSOR, CURSOR, CURSOR, g_x, g_y);
            ta_frame_front_put(now, CURSOR, CURSOR, CURSOR, x, y);
            g_x = x;
            g_y = y;
            host_frame_unlock(HOST_FRAME_FRONT);
            atomic_fetch_add(&g_cursors, 1);
        }
        pthread_mutex_unlock(&g_game_lock);
        nap_us(3000);
    }
    return NULL;
}

/* A picture of the game: FlipScreen(). */
static void flip(int ground)
{
    struct host_frame frame;

    pthread_mutex_lock(&g_game_lock);
    check(ta_frame_next(&frame) == HOST_FRAME_OK, "a frame");
    memset(frame.pixels, ground, W * H);
    g_ground = ground;
    g_x = atomic_load(&g_want_x);
    g_y = atomic_load(&g_want_y);
    square(frame.pixels, (int)frame.pitch, g_x, g_y, CURSOR_COLOUR);
    ta_frame_show();
    pthread_mutex_unlock(&g_game_lock);
}

static void run(const char *name, int pictures, int scan_us, int game_us)
{
    pthread_t scan, shot, cursor;
    uint64_t start, longest = 0;
    int i;

    printf("-- %s\n", name);
    g_scan_us = scan_us;
    atomic_store(&g_stop, 0);
    flip(1);
    pthread_create(&scan, NULL, scan_main, NULL);
    pthread_create(&shot, NULL, shot_main, NULL);
    pthread_create(&cursor, NULL, cursor_main, NULL);
    for (i = 0; i < pictures; i++) {
        start = ta_pres_us();
        /* Some pictures twice, as the menus do. */
        flip(i % 5 == 4 ? g_ground : 1 + i % 250);
        start = ta_pres_us() - start;
        longest = start > longest ? start : longest;
        nap_us(game_us / 2);
        if (i % 5 != 3) {
            /* The mouse moves between two pictures. */
            atomic_store(&g_want_x, rand() % (W - CURSOR));
            atomic_store(&g_want_y, rand() % (H - CURSOR));
        }
        nap_us(game_us / 2);
    }
    atomic_store(&g_stop, 1);
    pthread_join(cursor, NULL);
    pthread_join(shot, NULL);
    pthread_join(scan, NULL);
    ta_frames_log(1.0);
    printf("%d pictures, %d scan-outs, %d screenshots, %d cursors, longest flip %u us\n", pictures,
           atomic_exchange(&g_scans, 0), atomic_exchange(&g_shots, 0), atomic_exchange(&g_cursors, 0), (unsigned)longest);
}

/* What the calls promise, one thread. */
static void rules(void)
{
    const unsigned char *pixels, *before;
    const uint32_t *colours;
    struct host_frame a, b;
    unsigned char dot = 77;
    int width, height, x0, y0, x1, y1;

    printf("-- rules\n");
    flip(3);
    ta_frames_screen_lock(&before, &width, &height, &colours, 1);
    check(before[0] == 3, "the picture is on the screen");
    /* The scan-out has this picture: the game presents more and does not wait (it would wait for ever here). */
    flip(8);
    flip(7);
    flip(4);
    flip(5);
    check(before[0] == 3 && before[W * H - 1] == 3, "the picture that is read stays");
    ta_frames_screen_unlock();
    ta_frames_screen_lock(&pixels, &width, &height, &colours, 1);
    check(pixels[0] == 5, "the last picture comes next");
    ta_frames_screen_unlock();
    flip(5);
    check(!ta_frames_changed(), "the same picture again is no change");

    /* The cursor hangs over the edge: only the part on the screen changes. */
    check(host_frame_lock(HOST_FRAME_FRONT, &a) == HOST_FRAME_OK, "front");
    ta_frame_front_put(&dot, 0, 1, 1, W, 3);
    ta_frame_front_put(&dot, 0, 1, 1, -1, 3);
    host_frame_unlock(HOST_FRAME_FRONT);
    check(!ta_frames_changed(), "a put outside is no change");
    host_frame_lock(HOST_FRAME_FRONT, &a);
    ta_frame_front_put(&dot, 0, 1, 1, W - 1, 3);
    host_frame_unlock(HOST_FRAME_FRONT);
    ta_frames_screen_lock(&pixels, &width, &height, &colours, 1);
    ta_frames_changed_part(&x0, &y0, &x1, &y1);
    check(x0 == W - 1 && x1 == W && y0 == 3 && y1 == 4 && pixels[3 * W + W - 1] == 77, "a put changes its own part");
    ta_frames_screen_unlock();
    /* Other writes to the front frame count as a whole picture. */
    host_frame_lock(HOST_FRAME_FRONT, &a);
    host_frame_unlock(HOST_FRAME_FRONT);
    ta_frames_screen_lock(&pixels, &width, &height, &colours, 1);
    ta_frames_changed_part(&x0, &y0, &x1, &y1);
    check(x0 == 0 && x1 == W && y0 == 0 && y1 == H, "an unlock without a put is a whole change");
    ta_frames_screen_unlock();

    /* A display with a front frame only. */
    host_display_close();
    check(ta_frame_next(&a) == HOST_FRAME_FAILED, "no frame without a display");
    ta_frame_show();
    check(host_display_mode_set(0, 0, HOST_DISPLAY_PRIMARY_ONLY, NULL) == HOST_DISPLAY_OK, "front only");
    check(ta_frame_next(&a) == HOST_FRAME_OK && a.pixels[0] == 5, "its front frame has the picture that was on the screen");
    ta_frame_show();
    check(host_frame_lock(HOST_FRAME_FRONT, &b) == HOST_FRAME_OK && a.pixels == b.pixels, "it stays the front frame");
    host_frame_unlock(HOST_FRAME_FRONT);
    host_display_close();
}

int main(void)
{
    unsigned char palette[1024];
    int i;

    setvbuf(stdout, NULL, _IOLBF, 0);
    for (i = 0; i < 1024; i++) {
        palette[i] = (unsigned char)i;
    }
    check(host_display_mode_set(W, H, 0, palette) == HOST_DISPLAY_OK, "a mode");
    run("the panel is slower than the game", 300, 20000, 1000);
    run("the game is slower than the panel", 100, 2000, 12000);
    rules();
    printf("%s\n", atomic_load(&g_failed) == 0 ? "frames: ok" : "frames: FAILED");
    return atomic_load(&g_failed) != 0;
}
