/* SPDX-License-Identifier: MIT */
/*
 * Test of the presentation layer through interfaces/host.h only, as the
 * game drives it. No SDL call in this file.
 *
 *   test_pres main <folder>      the whole sequence; writes a script and screenshots in <folder>
 *   test_pres exit-normal        TA_EXIT_AFTER_MS, a game that quits when asked
 *   test_pres exit-ignore        ... a game that pumps but does not quit
 *   test_pres exit-blocked       ... a game whose main thread hangs
 *   test_pres show               two seconds of both drawing paths, for a look on a real screen
 *   test_pres audio              the sound part alone with the output volume at 0, for a real sound card
 *   test_pres listen [ms]        a window that prints every event it gets, for a try with real keys (default 5000 ms);
 *                                the key "w" moves the pointer to frame position 100,50
 *   test_pres message            a window and one message box; prints how long the box stayed open
 *
 * "main" expects the SDL dummy video driver: a real pointer would add
 * events of its own to the exact sequence it checks.
 */
#include "../../../btm/interfaces/host.h"

#include "../../ta_port.h"

#include <dirent.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

int test_log_has(const char *text); /* stand_ins.c */

static int g_checks;
static int g_failed;

#define CHECK(cond, ...) \
    do { \
        g_checks++; \
        if (!(cond)) { \
            g_failed++; \
            printf("FAIL %s:%d: %s: ", __FILE__, __LINE__, #cond); \
            printf(__VA_ARGS__); \
            printf("\n"); \
        } \
    } while (0)

#define W 640
#define H 480
#define RED 250
#define GREEN 251
#define BLUE 252
#define WHITE 255

static struct timespec g_t0;
static unsigned char g_palette[1024];

static unsigned now_ms(void)
{
    struct timespec now;

    clock_gettime(CLOCK_MONOTONIC, &now);
    return (unsigned)((now.tv_sec - g_t0.tv_sec) * 1000 + (now.tv_nsec - g_t0.tv_nsec) / 1000000);
}

static void sleep_ms(unsigned ms)
{
    struct timespec nap = { (time_t)(ms / 1000u), (long)(ms % 1000u) * 1000000L };

    nanosleep(&nap, NULL);
}

/* ---- Events, as the game's main loop takes them --------------------------- */

static struct host_event g_seen[2048];
static int g_seen_count;
static int g_shift_seen_down;
static int g_shift_seen_up;
static unsigned g_longest_pump_ms;

static void pump_collect(void)
{
    struct host_event ev;
    unsigned before = now_ms();
    unsigned took;
    int alive = host_pump_events(0);

    took = now_ms() - before;
    if (took > g_longest_pump_ms) {
        g_longest_pump_ms = took;
    }
    CHECK(alive == 1, "pump returned %d without a quit", alive);
    while (host_event_next(&ev)) {
        if (ev.type == HOST_EVENT_KEY_DOWN && ev.a == 0x10) {
            /* The release comes 150 ms later: the key is down now. */
            g_shift_seen_down = (host_key_state(0x10) & 0x8000) != 0 && (host_key_state(0xA0) & 0x8000) != 0
                && (host_key_state(0x11) & 0x8000) == 0;
        }
        if (ev.type == HOST_EVENT_KEY_UP && ev.a == 0x10) {
            g_shift_seen_up = (host_key_state(0x10) & 0x8000) == 0;
        }
        if (g_seen_count < (int)(sizeof(g_seen) / sizeof(g_seen[0]))) {
            g_seen[g_seen_count++] = ev;
        }
    }
}

static void run_until(unsigned ms)
{
    while (now_ms() < ms) {
        pump_collect();
        sleep_ms(2);
    }
}

struct expect {
    unsigned type;
    unsigned a;
    int x;
    int y;
    unsigned buttons;
};

static void expect_events(const char *what, const struct expect *want, int count)
{
    int i;
    int bad = g_seen_count != count;

    for (i = 0; i < count && i < g_seen_count && !bad; i++) {
        const struct host_event *got = &g_seen[i];

        bad = got->type != want[i].type || got->a != want[i].a || got->x != want[i].x || got->y != want[i].y
            || got->buttons != want[i].buttons || got->time_ms == 0;
    }
    CHECK(!bad, "%s: the events differ from the %d expected", what, count);
    if (bad) {
        for (i = 0; i < count || i < g_seen_count; i++) {
            if (i < g_seen_count) {
                printf("    got  %03x a=%02x x=%d y=%d buttons=%x", g_seen[i].type, g_seen[i].a, g_seen[i].x, g_seen[i].y,
                       g_seen[i].buttons);
            } else {
                printf("    got  nothing                      ");
            }
            if (i < count) {
                printf("   want %03x a=%02x x=%d y=%d buttons=%x", want[i].type, want[i].a, want[i].x, want[i].y, want[i].buttons);
            }
            printf("\n");
        }
    }
    g_seen_count = 0;
}

/* ---- Drawing --------------------------------------------------------------- */

static void box(unsigned char *pixels, int pitch, int width, int height, int x, int y, int size, int colour)
{
    int row, col;

    for (row = y; row < y + size; row++) {
        for (col = x; col < x + size; col++) {
            if (row >= 0 && row < height && col >= 0 && col < width) {
                pixels[row * pitch + col] = (unsigned char)colour;
            }
        }
    }
}

static void gradient(unsigned char *pixels, int pitch, int width, int height, int vertical)
{
    int x, y;

    for (y = 0; y < height; y++) {
        for (x = 0; x < width; x++) {
            pixels[y * pitch + x] = (unsigned char)(vertical ? y * 250 / height : x * 250 / width);
        }
    }
}

static void make_palette(unsigned char *p)
{
    int i;

    for (i = 0; i < 256; i++) {
        p[i * 4] = p[i * 4 + 1] = p[i * 4 + 2] = (unsigned char)i;
        p[i * 4 + 3] = 0;
    }
    p[RED * 4] = 255, p[RED * 4 + 1] = 0, p[RED * 4 + 2] = 0;
    p[GREEN * 4] = 0, p[GREEN * 4 + 1] = 255, p[GREEN * 4 + 2] = 0;
    p[BLUE * 4] = 0, p[BLUE * 4 + 1] = 0, p[BLUE * 4 + 2] = 255;
}

/* ---- The game's second thread: draws the cursor every 33 ms under the game's lock ---- */

static pthread_mutex_t g_blit = PTHREAD_MUTEX_INITIALIZER;
static pthread_t g_cursor_thread;
static volatile int g_cursor_run;
static volatile int g_cursor_windowed;
static volatile int g_cursor_draws;
static volatile int g_cursor_colour;
static unsigned char *g_window_pixels;  /* the windowed frame, from one lock */
static int g_window_pitch;

static void *cursor_main(void *unused)
{
    (void)unused;
    while (g_cursor_run) {
        struct host_frame frame;
        int x, y;

        pthread_mutex_lock(&g_blit);
        host_cursor_get(&x, &y);
        if (g_cursor_windowed) {
            box(g_window_pixels, g_window_pitch, W, H, x, y, 8, g_cursor_colour);
            host_frame_present_rect(x, y, 8, 8);
        } else if (host_frame_lock(HOST_FRAME_FRONT, &frame) == HOST_FRAME_OK) {
            box(frame.pixels, frame.pitch, frame.width, frame.height, x, y, 8, g_cursor_colour);
            host_frame_unlock(HOST_FRAME_FRONT);
        }
        g_cursor_draws++;
        pthread_mutex_unlock(&g_blit);
        /* A host call that needs the main thread would hang or crash here, not there. */
        host_pump_events(0);
        sleep_ms(33);
    }
    return NULL;
}

static void cursor_start(int windowed, int colour)
{
    g_cursor_windowed = windowed;
    g_cursor_colour = colour;
    g_cursor_run = 1;
    pthread_create(&g_cursor_thread, NULL, cursor_main, NULL);
}

/* Lets the cursor thread draw on the final picture, then stops it. */
static void cursor_stop(void)
{
    int draws = g_cursor_draws;

    while (g_cursor_draws < draws + 2) {
        pump_collect();
        sleep_ms(2);
    }
    g_cursor_run = 0;
    pthread_join(g_cursor_thread, NULL);
}

/* ---- Screenshots ----------------------------------------------------------- */

struct shot {
    unsigned ms;
    char path[600];
};

static struct shot g_shots[256];
static int g_shot_count;

static int shot_compare(const void *a, const void *b)
{
    return (int)((const struct shot *)a)->ms - (int)((const struct shot *)b)->ms;
}

static void shots_list(const char *dir)
{
    DIR *d = opendir(dir);
    struct dirent *e;

    g_shot_count = 0;
    CHECK(d != NULL, "no folder %s", dir);
    if (d == NULL) {
        return;
    }
    while ((e = readdir(d)) != NULL) {
        unsigned ms;
        char tail[8];

        if (sscanf(e->d_name, "shot_%7u.pp%1s", &ms, tail) == 2 && strlen(e->d_name) == 16 && g_shot_count < 256) {
            g_shots[g_shot_count].ms = ms;
            snprintf(g_shots[g_shot_count].path, sizeof(g_shots[0].path), "%s/%s", dir, e->d_name);
            g_shot_count++;
        } else if (e->d_name[0] != '.') {
            CHECK(0, "a file that is not a screenshot: %s", e->d_name);
        }
    }
    closedir(d);
    qsort(g_shots, (size_t)g_shot_count, sizeof(g_shots[0]), shot_compare);
}

/* The first screenshot from a time window, or NULL. */
static const struct shot *shot_between(unsigned from, unsigned to)
{
    int i;

    for (i = 0; i < g_shot_count; i++) {
        if (g_shots[i].ms >= from && g_shots[i].ms <= to) {
            return &g_shots[i];
        }
    }
    return NULL;
}

static unsigned char *ppm_load(const char *path, int *width, int *height)
{
    FILE *f = fopen(path, "rb");
    unsigned char *rgb = NULL;
    int max = 0;

    *width = *height = 0;
    if (f != NULL && fscanf(f, "P6 %d %d %d", width, height, &max) == 3 && max == 255 && fgetc(f) == '\n') {
        size_t bytes = (size_t)*width * (size_t)*height * 3;

        rgb = malloc(bytes);
        if (fread(rgb, 1, bytes, f) != bytes || fgetc(f) != EOF) {
            free(rgb);
            rgb = NULL;
        }
    }
    if (f != NULL) {
        fclose(f);
    }
    return rgb;
}

static int rgb_is(const unsigned char *rgb, int width, int x, int y, int r, int g, int b)
{
    const unsigned char *p = rgb + ((size_t)y * (size_t)width + (size_t)x) * 3;

    return p[0] == r && p[1] == g && p[2] == b;
}

/* ---- The sequence ---------------------------------------------------------- */

static const char g_script[] =
    "# test_pres main\n"
    "1100 shot\n"
    "1300 shot\n"
    "1500 key 41\n"
    "1600 text Hi!\n"
    "1700 move 100 120\n"
    "1800 click 200 150\n"
    "1900 click 201 151\n"
    "2000 rclick 300 200\n"
    "2100 key 1B\n"
    "2200 keydown 10\n"
    "2250 key 41\n"
    "2310 click 50 50\n"
    "2350 keyup 10\n"
    "2400 keydown 12\n"
    "2450 key 58\n"
    "2550 keyup 12\n"
    "  # the pump that waits returns for this one\n"
    "3200 move 10 10\n"
    "3250 close\n"
    "3260 ldown 10 10\n"
    "3280 lup 10 10\n"
    "4300 shot\n"
    "this line is wrong\n";

static const struct expect g_script_events[] = {
    { HOST_EVENT_KEY_DOWN, 0x41, 0, 0, 0 },
    { HOST_EVENT_CHAR, 'a', 0, 0, 0 },
    { HOST_EVENT_KEY_UP, 0x41, 0, 0, 0 },
    { HOST_EVENT_CHAR, 'H', 0, 0, 0 },
    { HOST_EVENT_CHAR, 'i', 0, 0, 0 },
    { HOST_EVENT_CHAR, '!', 0, 0, 0 },
    { HOST_EVENT_MOUSE_MOVE, 0, 100, 120, 0 },
    { HOST_EVENT_MOUSE_MOVE, 0, 200, 150, 0 },
    { HOST_EVENT_LBUTTON_DOWN, 0, 200, 150, HOST_BUTTON_LEFT },
    { HOST_EVENT_LBUTTON_UP, 0, 200, 150, 0 },
    { HOST_EVENT_MOUSE_MOVE, 0, 201, 151, 0 },
    /* The second press within 500 ms and 2 pixels. */
    { HOST_EVENT_LBUTTON_DOUBLE, 0, 201, 151, HOST_BUTTON_LEFT },
    { HOST_EVENT_LBUTTON_UP, 0, 201, 151, 0 },
    { HOST_EVENT_MOUSE_MOVE, 0, 300, 200, 0 },
    { HOST_EVENT_RBUTTON_DOWN, 0, 300, 200, HOST_BUTTON_RIGHT },
    { HOST_EVENT_RBUTTON_UP, 0, 300, 200, 0 },
    { HOST_EVENT_KEY_DOWN, 0x1B, 0, 0, 0 },
    { HOST_EVENT_CHAR, 27, 0, 0, 0 },
    { HOST_EVENT_KEY_UP, 0x1B, 0, 0, 0 },
    { HOST_EVENT_KEY_DOWN, 0x10, 0, 0, 0 },
    { HOST_EVENT_KEY_DOWN, 0x41, 0, 0, 0 },
    { HOST_EVENT_CHAR, 'A', 0, 0, 0 },
    { HOST_EVENT_KEY_UP, 0x41, 0, 0, 0 },
    { HOST_EVENT_MOUSE_MOVE, 0, 50, 50, HOST_BUTTON_SHIFT },
    /* Far from the last left press and after a right press: not a double click. */
    { HOST_EVENT_LBUTTON_DOWN, 0, 50, 50, HOST_BUTTON_LEFT | HOST_BUTTON_SHIFT },
    { HOST_EVENT_KEY_UP, 0x10, 0, 0, 0 },
    { HOST_EVENT_LBUTTON_UP, 0, 50, 50, 0 },
    /* Alt and a key with Alt are system keys, and type nothing. */
    { HOST_EVENT_SYS_KEY_DOWN, 0x12, 0, 0, 0 },
    { HOST_EVENT_SYS_KEY_DOWN, 0x58, 0, 0, 0 },
    { HOST_EVENT_SYS_KEY_UP, 0x58, 0, 0, 0 },
    { HOST_EVENT_SYS_KEY_UP, 0x12, 0, 0, 0 },
};

static const struct expect g_script_tail[] = {
    /* As a click on the window's close button: the game decides what to do. */
    { HOST_EVENT_CLOSE, 0, 0, 0, 0 },
    { HOST_EVENT_MOUSE_MOVE, 0, 10, 10, 0 },
    { HOST_EVENT_LBUTTON_DOWN, 0, 10, 10, HOST_BUTTON_LEFT },
    { HOST_EVENT_MOUSE_MOVE, 0, 10, 10, HOST_BUTTON_LEFT },
    { HOST_EVENT_LBUTTON_UP, 0, 10, 10, 0 },
};

static void inject(unsigned type, unsigned a, int x, int y)
{
    struct host_event ev;

    memset(&ev, 0, sizeof(ev));
    ev.type = type;
    ev.a = a;
    ev.x = x;
    ev.y = y;
    host_inject_event(&ev);
}

static void drain_without_pump(void)
{
    struct host_event ev;

    while (host_event_next(&ev)) {
        if (g_seen_count < (int)(sizeof(g_seen) / sizeof(g_seen[0]))) {
            g_seen[g_seen_count++] = ev;
        }
    }
}

static void part_fullscreen(void)
{
    static unsigned char read[H * 700];
    unsigned char palette[1024];
    struct host_display_mode modes[16];
    struct host_pixel_format format;
    struct host_frame back, front;
    int count = -1, frame, i, x, y;

    CHECK(host_display_mode_list(modes, 16, &count) == 0 && count == 0, "a mode list without a display: %d", count);
    CHECK(host_frame_lock(HOST_FRAME_FRONT, &front) == HOST_FRAME_FAILED, "a frame without a display");
    CHECK(host_frame_read(read, W, palette) == 0, "a read without a display");
    CHECK(host_palette_set(0, 1, g_palette) == 0, "a palette without a display");
    CHECK(host_display_is_open() == 0, "no display yet");

    CHECK(host_display_mode_set(W, H, 0, g_palette) == HOST_DISPLAY_OK, "mode set");
    CHECK(host_display_is_open() == 1 && host_display_has_back_buffer() == 1, "display with a back frame");
    CHECK(host_display_mode_list(modes, 16, &count) == 1 && count >= 3, "mode list: %d", count);
    for (i = 0; i < count; i++) {
        printf("mode %d: %dx%d %d bits\n", i, modes[i].width, modes[i].height, modes[i].bits);
    }
    CHECK(modes[0].width == 640 && modes[0].height == 480 && modes[0].bits == 8, "first mode");
    CHECK(modes[1].width == 800 && modes[1].height == 600 && modes[2].width == 1024 && modes[2].height == 768, "800x600 and 1024x768");
    CHECK(host_display_mode_list(modes, 2, &count) == 1 && count == 2, "a short list: %d", count);
    host_display_screen_size(&x, &y);
    CHECK(x >= 640 && y >= 480, "screen size %dx%d", x, y);
    CHECK(host_frame_pixel_format(&format) == 1 && format.bits == 8 && format.red == 0, "pixel format");
    CHECK(host_frame_is_lost() == 0 && host_frame_restore() == 1, "frames are never lost");

    cursor_start(0, GREEN);
    for (frame = 0; frame < 60; frame++) {
        pthread_mutex_lock(&g_blit);
        CHECK(host_frame_lock(HOST_FRAME_BACK, &back) == HOST_FRAME_OK, "lock back");
        CHECK(back.pitch == W && back.width == W && back.height == H && back.pixels != NULL, "back frame %d %d %d", back.pitch, back.width, back.height);
        gradient(back.pixels, back.pitch, W, H, 0);
        box(back.pixels, back.pitch, W, H, 10 + 8 * frame, 200, 32, RED);
        CHECK(host_frame_unlock(HOST_FRAME_BACK) == 1, "unlock back");
        /* The game's present: copy to the frame on the screen. The unlock shows it. */
        CHECK(host_frame_lock(HOST_FRAME_FRONT, &front) == HOST_FRAME_OK && front.pixels != back.pixels, "lock front");
        for (y = 0; y < H; y++) {
            memcpy(front.pixels + y * front.pitch, back.pixels + y * back.pitch, W);
        }
        CHECK(host_frame_unlock(HOST_FRAME_FRONT) == 1, "unlock front");
        pthread_mutex_unlock(&g_blit);
        pump_collect();
        sleep_ms(8);
    }
    cursor_stop();
    CHECK(g_cursor_draws >= 10, "the cursor thread drew %d times", g_cursor_draws);
    printf("full-screen path: 60 frames and %d cursor draws done at %u ms\n", g_cursor_draws, now_ms());
    CHECK(now_ms() < 1050, "too slow for the timed screenshots: %u ms", now_ms());

    memset(read, 0xEE, sizeof(read));
    CHECK(host_frame_read(read, 700, palette) == 1, "read");
    CHECK(read[50 * 700 + 100] == 100 * 250 / W && read[400 * 700 + 639] == 639 * 250 / W, "gradient on the screen");
    CHECK(read[205 * 700 + 482 + 5] == RED && read[205 * 700 + 470] != RED, "the box at its last place");
    CHECK(read[242 * 700 + 322] == GREEN && read[247 * 700 + 327] == GREEN && read[248 * 700 + 328] != GREEN, "the cursor thread's box on the screen");
    CHECK(read[50 * 700 + 640] == 0xEE, "read keeps to the frame width");
    CHECK(memcmp(palette, g_palette, 1024) == 0, "read returns the palette");
    /* The frame on the screen can be read back, as the game's cursor code does. */
    CHECK(host_frame_lock(HOST_FRAME_FRONT, &front) == HOST_FRAME_OK && front.pixels[242 * front.pitch + 322] == GREEN, "front frame holds the picture");
    host_frame_unlock(HOST_FRAME_FRONT);
}

static void part_palette(void)
{
    static unsigned char read[H * W];
    unsigned char palette[1024];
    unsigned char blue[4] = { 0, 0, 255, 0 };

    /* The game's fade: some entries, from the first changed one. The picture stays. */
    CHECK(host_palette_set(RED, 1, blue) == 1, "palette set");
    CHECK(host_palette_set(250, 7, blue) == 0 && host_palette_set(-1, 1, blue) == 0, "palette set outside 0..255");
    CHECK(host_frame_read(read, W, palette) == 1 && memcmp(palette + RED * 4, blue, 4) == 0, "the new colour is in the palette");
    CHECK(read[205 * W + 487] == RED, "the pixels did not change");
    CHECK(host_palette_get(palette) == 1 && palette[RED * 4 + 2] == 255 && palette[GREEN * 4 + 1] == 255, "palette get");
    CHECK(host_palette_apply() == 1, "palette apply");
    CHECK(host_palette_system(palette) == 0, "no system palette");
}

static void part_events(void)
{
    static const struct expect injected[] = {
        { HOST_EVENT_KEY_DOWN, 0x25, 0, 0, 0 },
        { HOST_EVENT_CHAR, 'z', 0, 0, 0 },
        { HOST_EVENT_MOUSE_MOVE, 0, 50, 60, 0 },
        { HOST_EVENT_LBUTTON_DOWN, 0, 50, 60, HOST_BUTTON_LEFT },
        { HOST_EVENT_LBUTTON_UP, 0, 50, 60, 0 },
        { HOST_EVENT_WHEEL, 120, 7, 8, 0 },
        { HOST_EVENT_KEY_UP, 0x25, 0, 0, 0 },
    };
    static const struct expect keys[] = { { HOST_EVENT_KEY_DOWN, 0x26, 0, 0, 0 }, { HOST_EVENT_KEY_UP, 0x26, 0, 0, 0 } };
    static const struct expect posted[] = { { HOST_EVENT_CLOSE, 0, 0, 0, 0 }, { HOST_EVENT_PALETTE_CHANGED, 0, 0, 0, 0 } };
    static const struct expect moved[] = { { HOST_EVENT_MOUSE_MOVE, 0, 10, 10, 0 } };
    struct host_event ev;
    unsigned before, waited;
    int x = -1, y = -1, i;

    /* The script's input, in order. */
    run_until(2700);
    expect_events("script", g_script_events, (int)(sizeof(g_script_events) / sizeof(g_script_events[0])));
    CHECK(g_shift_seen_down, "host_key_state while Shift is down");
    CHECK(g_shift_seen_up, "host_key_state after Shift");
    host_cursor_get(&x, &y);
    CHECK(x == 50 && y == 50, "the cursor is where the last click was: %d %d", x, y);

    /* Injected events: in the queue at once, and in the key state. */
    CHECK(host_key_state(0x25) == 0, "left arrow up");
    inject(HOST_EVENT_KEY_DOWN, 0x25, 0, 0);
    CHECK(host_key_state(0x25) == 0x8001, "left arrow down, pressed since the last call: %x", host_key_state(0x25));
    CHECK(host_key_state(0x25) == 0x8000, "left arrow still down: %x", host_key_state(0x25));
    inject(HOST_EVENT_CHAR, 'z', 0, 0);
    inject(HOST_EVENT_MOUSE_MOVE, 0, 50, 60);
    inject(HOST_EVENT_LBUTTON_DOWN, 0, 50, 60);
    CHECK((host_key_state(0x01) & 0x8000) != 0, "left button down");
    inject(HOST_EVENT_LBUTTON_UP, 0, 50, 60);
    CHECK((host_key_state(0x01) & 0x8000) == 0, "left button up");
    inject(HOST_EVENT_WHEEL, 120, 7, 8);
    inject(HOST_EVENT_KEY_UP, 0x25, 0, 0);
    CHECK(host_key_state(0x25) == 0, "left arrow up again");
    inject(0x7777, 1, 2, 3); /* not an event of the game's window */
    host_inject_event(NULL);
    drain_without_pump();
    expect_events("injected", injected, 7);
    host_cursor_get(&x, &y);
    CHECK(x == 50 && y == 60, "the cursor follows injected moves and clicks: %d %d", x, y);
    CHECK(host_key_state(-1) == 0 && host_key_state(256) == 0, "key codes outside 0..255");

    /* Posted events wait for the pump, behind what is queued. */
    inject(HOST_EVENT_KEY_DOWN, 0x26, 0, 0);
    host_window_post(HOST_EVENT_CLOSE);
    host_window_post(HOST_EVENT_PALETTE_CHANGED);
    host_window_post(0x7777);
    inject(HOST_EVENT_KEY_UP, 0x26, 0, 0);
    drain_without_pump();
    expect_events("before the pump", keys, 2);
    pump_collect();
    expect_events("posted", posted, 2);

    /* The cursor jumps where the game puts it. */
    host_cursor_set(123, 77);
    host_cursor_get(&x, &y);
    CHECK(x == 123 && y == 77, "cursor after set: %d %d", x, y);
    run_until(2900);
    host_cursor_get(&x, &y);
    CHECK(x == 123 && y == 77, "cursor 200 ms after set: %d %d", x, y);
    for (i = 0; i < g_seen_count; i++) {
        CHECK(g_seen[i].type == HOST_EVENT_MOUSE_MOVE && g_seen[i].x == 123 && g_seen[i].y == 77, "only the jump's own move may follow: %03x %d %d",
              g_seen[i].type, g_seen[i].x, g_seen[i].y);
    }
    g_seen_count = 0;

    /* The pump that waits: back when the script moves the pointer at 3200 ms. */
    before = now_ms();
    CHECK(host_pump_events(1) == 1, "pump with wait");
    waited = now_ms() - before;
    printf("pump(1) waited %u ms, back at %u ms\n", waited, now_ms());
    CHECK(waited >= 200 && now_ms() >= 3200 && now_ms() < 3260, "the wait ended at %u ms", now_ms());
    CHECK(host_event_next(&ev) == 1, "an event after the wait");
    g_seen[g_seen_count++] = ev;
    expect_events("after the wait", moved, 1);
}

/* The other ways to put a picture on the screen. */
static void part_fullscreen_calls(void)
{
    static unsigned char read[H * W];
    unsigned char palette[1024];
    struct host_frame frame;
    int i, lit = 0;

    CHECK(host_frame_fill(HOST_FRAME_BACK, 5) == 1, "fill back");
    CHECK(host_frame_read(read, W, palette) == 1 && read[0] != 5, "a fill of the back frame is not on the screen");
    CHECK(host_frame_present(0) == HOST_FRAME_OK, "present by copy");
    CHECK(host_frame_read(read, W, palette) == 1 && read[0] == 5 && read[H * W - 1] == 5, "the copy is on the screen");
    CHECK(host_frame_lock(HOST_FRAME_BACK, &frame) == HOST_FRAME_OK && frame.pixels[0] == 5, "the back frame is kept by a copy");
    host_frame_unlock(HOST_FRAME_BACK);
    CHECK(host_frame_fill(HOST_FRAME_BACK, 6) == 1 && host_frame_present(1) == HOST_FRAME_OK, "present by flip");
    CHECK(host_frame_read(read, W, palette) == 1 && read[0] == 6, "the flip is on the screen");
    CHECK(host_frame_lock(HOST_FRAME_BACK, &frame) == HOST_FRAME_OK && frame.pixels[0] == 5, "after a flip the back frame is the old screen");
    host_frame_unlock(HOST_FRAME_BACK);
    CHECK(host_frame_fill(HOST_FRAME_FRONT, 9) == 1, "fill front");
    CHECK(host_frame_read(read, W, palette) == 1 && read[W + 1] == 9, "a fill of the front frame is on the screen");

    CHECK(host_frame_text(HOST_FRAME_FRONT, NULL, 20, 30, "FPS 60", 6, 0xffffff) == 1, "text");
    CHECK(host_frame_read(read, W, palette) == 1, "read");
    for (i = 0; i < W * H; i++) {
        lit += read[i] == WHITE;
    }
    /* White is entry 255 of the test palette. Outside the text box nothing changes. */
    CHECK(lit > 40 && lit < 6 * 35, "text drew %d pixels", lit);
    CHECK(read[29 * W + 20] == 9 && read[37 * W + 20] == 9 && read[30 * W + 19] == 9 && read[30 * W + 20 + 36] == 9, "text stays in its box");
    CHECK(read[30 * W + 20] == WHITE, "the F starts at the top left");
}

static void part_windowed(void)
{
    static unsigned char read[H * W];
    unsigned char palette[1024], second[1024];
    struct host_frame frame, again;
    int frame_number, i, wrong, x, y;

    host_display_close();
    CHECK(host_display_is_open() == 0, "closed");
    CHECK(host_frame_lock(HOST_FRAME_BACK, &frame) == HOST_FRAME_FAILED, "no frame after close");

    CHECK(host_display_mode_set(W, H, HOST_DISPLAY_WINDOWED, g_palette) == HOST_DISPLAY_OK, "windowed mode");
    CHECK(host_display_is_open() == 0 && host_display_has_back_buffer() == 0, "the windowed frame is not a display with a back frame");
    CHECK(host_frame_lock(HOST_FRAME_BACK, &frame) == HOST_FRAME_OK, "lock");
    CHECK(frame.pitch == W && frame.width == W && frame.height == H, "windowed frame %d %d %d", frame.pitch, frame.width, frame.height);
    CHECK(host_frame_unlock(HOST_FRAME_BACK) == 1, "unlock");
    CHECK(host_frame_lock(HOST_FRAME_FRONT, &again) == HOST_FRAME_FAILED, "there is no front frame to lock");
    /* The game keeps this pointer for every later frame. */
    g_window_pixels = frame.pixels;
    g_window_pitch = frame.pitch;
    host_cursor_get(&x, &y);
    CHECK(x == 10 && y == 10, "cursor %d %d", x, y);

    cursor_start(1, BLUE);
    for (frame_number = 0; frame_number < 40; frame_number++) {
        pthread_mutex_lock(&g_blit);
        gradient(g_window_pixels, g_window_pitch, W, H, 1);
        box(g_window_pixels, g_window_pitch, W, H, 20 + 10 * frame_number, 300, 32, GREEN);
        CHECK(host_frame_present_rect(0, 0, W, H) == HOST_FRAME_OK, "present");
        pthread_mutex_unlock(&g_blit);
        pump_collect();
        sleep_ms(8);
    }
    cursor_stop();
    CHECK(host_frame_lock(HOST_FRAME_BACK, &again) == HOST_FRAME_OK && again.pixels == g_window_pixels, "the frame did not move");
    host_frame_unlock(HOST_FRAME_BACK);
    CHECK(host_frame_read(read, W, palette) == 1, "read");
    CHECK(read[100 * W + 50] == 100 * 250 / H && read[479 * W + 600] == 479 * 250 / H, "gradient on the screen");
    CHECK(read[305 * W + 415] == GREEN, "the box at its last place");
    CHECK(read[12 * W + 12] == BLUE && read[17 * W + 17] == BLUE && read[18 * W + 18] != BLUE, "the cursor thread's box on the screen");
    printf("windowed path: 40 frames done at %u ms\n", now_ms());
    CHECK(now_ms() < 4250, "too slow for the timed screenshot: %u ms", now_ms());
    run_until(4400);

    /* The screen shows what was presented, not what the game is drawing now. */
    memset(g_window_pixels, 7, (size_t)g_window_pitch * H);
    host_frame_present_rect(0, 0, W, H);
    memset(g_window_pixels, 9, (size_t)g_window_pitch * H);
    CHECK(host_frame_read(read, W, palette) == 1, "read");
    for (i = 0, wrong = 0; i < W * H; i++) {
        wrong += read[i] != 7;
    }
    CHECK(wrong == 0, "%d pixels of a frame that was not presented are on the screen", wrong);
    CHECK(host_frame_present_rect(10, 20, 30, 40) == HOST_FRAME_OK, "present a part");
    CHECK(host_frame_read(read, W, palette) == 1, "read");
    for (i = 0, wrong = 0; i < W * H; i++) {
        int inside = i % W >= 10 && i % W < 40 && i / W >= 20 && i / W < 60;

        wrong += read[i] != (inside ? 9 : 7);
    }
    CHECK(wrong == 0, "a part presented: %d pixels wrong", wrong);
    /* The cursor's rectangle may hang over the edge. */
    CHECK(host_frame_present_rect(-20, -20, 30, 30) == HOST_FRAME_OK && host_frame_present_rect(630, 470, 64, 64) == HOST_FRAME_OK, "clipped");
    CHECK(host_frame_present_rect(700, 500, 10, 10) == HOST_FRAME_OK, "outside");
    CHECK(host_frame_read(read, W, palette) == 1 && read[0] == 9 && read[9 * W + 9] == 9 && read[10 * W + 10] == 7 && read[H * W - 1] == 9, "clipped parts");
    CHECK(host_frame_present(0) == HOST_FRAME_OK && host_frame_read(read, W, palette) == 1 && read[100 * W + 300] == 9, "present of the whole windowed frame");

    /* The windowed path replaces all 256 colours on each change. */
    for (i = 0; i < 1024; i++) {
        second[i] = (unsigned char)(i * 7);
    }
    CHECK(host_palette_create(second) == 1, "palette create");
    CHECK(host_frame_read(read, W, palette) == 1 && memcmp(palette, second, 1024) == 0, "the new palette is the screen's");
    CHECK(host_palette_get(palette) == 1 && memcmp(palette, second, 1024) == 0, "palette get");
    CHECK(host_palette_set(1, 2, g_palette) == 1 && host_palette_get(palette) == 1 && memcmp(palette + 4, g_palette, 8) == 0, "palette set");
    CHECK(host_palette_apply() == 1, "palette apply");

    /* A width that is not a multiple of 4: rows are 4-byte aligned. */
    CHECK(host_display_mode_set(322, 200, HOST_DISPLAY_WINDOWED, g_palette) == HOST_DISPLAY_OK, "322 wide");
    CHECK(host_frame_lock(HOST_FRAME_BACK, &frame) == HOST_FRAME_OK && frame.pitch == 324 && frame.width == 322 && frame.height == 200,
          "pitch %d for width %d", frame.pitch, frame.width);
    for (y = 0; y < 200; y++) {
        memset(frame.pixels + y * frame.pitch, y, 322);
        memset(frame.pixels + y * frame.pitch + 322, 0xEE, 2);
    }
    host_frame_unlock(HOST_FRAME_BACK);
    CHECK(host_frame_present_rect(0, 0, 322, 200) == HOST_FRAME_OK, "present");
    memset(read, 0, sizeof(read));
    CHECK(host_frame_read(read, 322, palette) == 1, "read");
    for (i = 0, wrong = 0; i < 322 * 200; i++) {
        wrong += read[i] != i / 322;
    }
    CHECK(wrong == 0, "322 wide: %d pixels wrong", wrong);

    /* The video player: a display with only a front frame, beside the windowed frame. */
    CHECK(host_display_mode_set(0, 0, HOST_DISPLAY_PRIMARY_ONLY, NULL) == HOST_DISPLAY_OK, "primary only");
    CHECK(host_display_is_open() == 1 && host_display_has_back_buffer() == 0, "a display without a back frame");
    CHECK(host_frame_lock(HOST_FRAME_FRONT, &again) == HOST_FRAME_OK && again.width == 322 && again.height == 200, "its frame has the screen's size: %d %d",
          again.width, again.height);
    CHECK(again.pixels[50 * again.pitch + 5] == 50, "its frame starts as the screen");
    host_frame_unlock(HOST_FRAME_FRONT);
    CHECK(host_frame_lock(HOST_FRAME_BACK, &again) == HOST_FRAME_OK && again.pixels == frame.pixels, "the windowed frame is still the back frame");
    host_frame_unlock(HOST_FRAME_BACK);
    CHECK(host_palette_create(g_palette) == 1, "its palette");
    host_display_close();
    CHECK(host_display_is_open() == 0, "the first close releases the display");
    CHECK(host_frame_lock(HOST_FRAME_BACK, &again) == HOST_FRAME_OK && again.pixels == frame.pixels, "the windowed frame outlives it");
    host_frame_unlock(HOST_FRAME_BACK);
    host_display_close();
    CHECK(host_frame_lock(HOST_FRAME_BACK, &again) == HOST_FRAME_FAILED, "the second close releases the windowed frame");
    host_display_close();
    CHECK(host_display_mode_set(W, H, HOST_DISPLAY_WINDOWED, g_palette) == HOST_DISPLAY_OK, "windowed again");
    CHECK(host_display_mode_set(100000, 100, 0, NULL) == HOST_DISPLAY_FAILED, "a size no machine has");
}

/* Sound through the real path: the device thread pulls, the game polls. */
static int g_silent;

static void part_sound(void)
{
    enum { RATE = 22050, HALF = RATE * 2 };
    void *tone, *stream, *data = NULL;
    unsigned size = 0, play = 0, write = 0, last = 0, volume = 0;
    unsigned start, tone_end = 0, tone_far = 0;
    unsigned long long consumed = 0;
    int error = 0, next_half = 1, refills = 1, i;
    double rate;

    CHECK(host_sound_open(NULL, 22050, 16, 2, &error) != NULL, "sound open, error %d", error);
    tone = host_sound_buffer_create(3308, 11025, 8, 1, 0); /* 0.3 s */
    stream = host_sound_buffer_create(2 * HALF, RATE, 16, 1, 0);
    CHECK(tone != NULL && stream != NULL, "buffers");
    CHECK(host_sound_buffer_lock(tone, 0, 3308, &data, &size) == 1 && size == 3308, "lock");
    for (i = 0; i < 3308; i++) {
        ((unsigned char *)data)[i] = (unsigned char)(128 + ((i / 12) & 1 ? 20 : -20)); /* a soft 459 Hz square */
    }
    host_sound_buffer_unlock(tone, data, size);
    CHECK(host_sound_buffer_set_volume(tone, -585) == 1 && host_sound_buffer_set_volume(stream, -1585) == 1, "volume");
    CHECK(host_mixer_set(HOST_MIXER_WAVE, 0, (27u << 26) | (27u << 10)) == 1, "the game's effects volume");
    CHECK(host_mixer_get(HOST_MIXER_WAVE, 0, &volume) == 1 && volume == ((27u << 26) | (27u << 10)), "kept: %08x", volume);
    if (g_silent) {
        /* Everything runs, nothing is heard. */
        host_mixer_set(HOST_MIXER_WAVE, 0, 0);
    }

    CHECK(host_sound_buffer_lock(stream, 0, HALF, &data, &size) == 1 && size == HALF, "lock half");
    for (i = 0; i < HALF / 2; i++) {
        ((short *)data)[i] = (short)((i % 50) * 40 - 1000); /* a soft 441 Hz saw */
    }
    host_sound_buffer_unlock(stream, data, size);

    start = now_ms();
    CHECK(host_sound_buffer_play(tone, 0) == 1 && host_sound_buffer_play(stream, 1) == 1, "play");
    while (now_ms() - start < 2600) {
        unsigned t = now_ms() - start;

        pump_collect();
        sleep_ms(20);
        if (tone_end == 0) {
            /* The game looks for finished buffers every 100 ms. */
            if (host_sound_buffer_status(tone) == 0) {
                tone_end = now_ms() - start;
            } else if (host_sound_buffer_position(tone, &play, NULL) == 1 && play > tone_far) {
                tone_far = play;
            }
        }
        if (t / 100 != (now_ms() - start) / 100) {
            /* Every 100 ms: where is the play cursor, which half is free. */
            CHECK(host_sound_buffer_position(stream, &play, &write) == 1 && play < 2 * HALF, "stream position");
            consumed += (play + 2 * HALF - last) % (2 * HALF);
            last = play;
            if ((int)(play / HALF) != next_half) {
                CHECK(host_sound_buffer_lock(stream, (unsigned)next_half * HALF, HALF, &data, &size) == 1, "lock half");
                memset(data, 0, size);
                host_sound_buffer_unlock(stream, data, size);
                next_half ^= 1;
                refills++;
            }
        }
    }
    rate = consumed * 1000.0 / (now_ms() - start);
    printf("sound: tone reached byte %u of 3308 and ended after %u ms; stream %llu bytes in %u ms = %.0f bytes/s, %d refills\n", tone_far,
           tone_end, consumed, now_ms() - start, rate, refills);
    CHECK(tone_end >= 250 && tone_end <= 500, "a 0.3 s buffer ended after %u ms", tone_end);
    CHECK(tone_far > 1000, "its play cursor moved: %u", tone_far);
    CHECK(host_sound_buffer_position(tone, &play, NULL) == 1 && play == 0, "at the start again");
    CHECK(rate > 44100 * 0.9 && rate < 44100 * 1.1, "the stream plays at %.0f bytes/s", rate);
    CHECK(refills >= 3, "%d refills", refills);
    CHECK(host_sound_buffer_status(stream) == (HOST_SOUND_PLAYING | HOST_SOUND_LOOPING), "stream status");
    host_sound_buffer_stop(stream);
    host_sound_buffer_free(stream);
    host_sound_buffer_free(tone);
    host_sound_close();
    host_sound_close();
}

static void part_small_calls(void *window)
{
    host_media_version version;
    int x = 5, y = 5;

    memset(&version, 0xff, sizeof(version));
    CHECK(host_media_version_get(&version) == 1, "media version");
    /* The game's own test: version 4.05.00.0155 or later, or major_only with major_lo of 3 or more. */
    CHECK(version.major_only == 0 && version.major_hi == 4 && version.major_lo >= 5, "version %u.%u.%u.%u", version.major_hi, version.major_lo,
          version.minor_hi, version.minor_lo);
    host_message(window, "Total Annihilation", "A message box\nof two lines.", HOST_MESSAGE_ERROR);
    CHECK(test_log_has("A message box of two lines."), "the message is in the log, on one line");
    host_alert();
    CHECK(test_log_has("alert"), "the alert is in the log");
    host_window_client_origin(&x, &y);
    CHECK(x == 0 && y == 0, "client origin %d %d", x, y);
    host_window_place(0, 0, W, H);
    host_window_resize(W, H);
    host_window_raise();
    host_window_set_topmost(1);
    host_window_set_topmost(0);
    CHECK(host_window_has_focus() == 1, "focus");
    CHECK(host_window_open("again", W, H, 0) == window, "a second open gives the same window");
    pump_collect();
    CHECK(g_seen_count == 0, "%d events from the small calls, first %03x", g_seen_count, g_seen[0].type);
    g_seen_count = 0;
}

static void check_shots(const char *dir)
{
    const struct shot *s;
    unsigned char *rgb;
    int width, height, i;

    shots_list(dir);
    printf("%d screenshots:", g_shot_count);
    for (i = 0; i < g_shot_count; i++) {
        printf(" %u", g_shots[i].ms);
    }
    printf("\n");

    s = shot_between(1100, 1140);
    CHECK(s != NULL, "the script's screenshot of 1100 ms");
    if (s != NULL) {
        rgb = ppm_load(s->path, &width, &height);
        CHECK(rgb != NULL && width == W && height == H, "%s is not a %dx%d PPM", s->path, W, H);
        if (rgb != NULL) {
            CHECK(rgb_is(rgb, width, 100, 50, 39, 39, 39) && rgb_is(rgb, width, 639, 479, 249, 249, 249), "gradient");
            CHECK(rgb_is(rgb, width, 487, 205, 255, 0, 0), "red box");
            CHECK(rgb_is(rgb, width, 322, 242, 0, 255, 0), "green cursor box");
            free(rgb);
        }
    }
    s = shot_between(1300, 1340);
    CHECK(s != NULL, "the script's screenshot of 1300 ms");
    if (s != NULL) {
        rgb = ppm_load(s->path, &width, &height);
        CHECK(rgb != NULL && width == W && height == H, "%s", s->path);
        if (rgb != NULL) {
            CHECK(rgb_is(rgb, width, 487, 205, 0, 0, 255), "the palette change turned the box blue");
            CHECK(rgb_is(rgb, width, 100, 50, 39, 39, 39), "and nothing else");
            free(rgb);
        }
    }
    /* Nothing was drawn from 1300 to 3300 ms: no file, though the period is 500 ms. */
    s = shot_between(1341, 3290);
    CHECK(s == NULL, "a screenshot of an unchanged picture at %u ms", s != NULL ? s->ms : 0);
    s = shot_between(4300, 4340);
    CHECK(s != NULL, "the script's screenshot of 4300 ms");
    if (s != NULL) {
        rgb = ppm_load(s->path, &width, &height);
        CHECK(rgb != NULL && width == W && height == H, "%s", s->path);
        if (rgb != NULL) {
            CHECK(rgb_is(rgb, width, 50, 100, 52, 52, 52), "vertical gradient");
            CHECK(rgb_is(rgb, width, 415, 305, 0, 255, 0), "green box");
            CHECK(rgb_is(rgb, width, 12, 12, 0, 0, 255), "blue cursor box");
            free(rgb);
        }
    }
    /* The periodic ones: at multiples of 500 ms while the picture moved. */
    CHECK(shot_between(490, 560) != NULL, "a periodic screenshot at 500 ms");
    CHECK(shot_between(990, 1060) != NULL, "a periodic screenshot at 1000 ms");
    CHECK(shot_between(3990, 4060) != NULL, "a periodic screenshot at 4000 ms");
}

static int run_main(const char *dir)
{
    static const struct expect focus[] = { { HOST_EVENT_FOCUS, 1, 0, 0, 0 } };
    static const struct expect destroy[] = { { HOST_EVENT_DESTROY, 0, 0, 0, 0 } };
    char script[512], shots[512];
    struct host_event ev;
    void *window;
    FILE *f;
    int i;

    mkdir(dir, 0777);
    snprintf(script, sizeof(script), "%s/script.txt", dir);
    snprintf(shots, sizeof(shots), "%s/shots", dir);
    mkdir(shots, 0777);
    f = fopen(script, "w");
    CHECK(f != NULL, "cannot write %s", script);
    if (f == NULL) {
        return 1;
    }
    fputs(g_script, f);
    fclose(f);
    /* Screenshots of an earlier run would be counted. */
    shots_list(shots);
    for (i = 0; i < g_shot_count; i++) {
        remove(g_shots[i].path);
    }
    setenv("TA_SCRIPT", script, 1);
    setenv("TA_SHOT_DIR", shots, 1);
    setenv("TA_SHOT_EVERY_MS", "500", 1);
    unsetenv("TA_EXIT_AFTER_MS");
    make_palette(g_palette);

    clock_gettime(CLOCK_MONOTONIC, &g_t0);
    ta_pres_init();
    CHECK(test_log_has("script line 24: not understood"), "the wrong script line is reported");
    CHECK(host_event_next(&ev) == 0 && host_window_has_focus() == 0, "nothing before the window");
    window = host_window_open("PRES test", W, H, 1);
    CHECK(window != NULL, "window");
    if (window == NULL) {
        return 1;
    }
    /* The game draws nothing before this event. */
    pump_collect();
    expect_events("window open", focus, 1);
    CHECK(host_window_has_focus() == 1, "focus");

    part_fullscreen();          /* to about 800 ms; screenshot at 1100 */
    run_until(1200);
    part_palette();             /* screenshot at 1300 */
    run_until(1400);
    g_seen_count = 0;
    part_events();              /* 1400 to 3200 */
    run_until(3300);
    expect_events("the script's close and drag lines", g_script_tail, 5);
    part_fullscreen_calls();
    part_windowed();            /* screenshot at 4300 */
    part_sound();               /* 2.6 s */
    part_small_calls(window);
    CHECK(test_log_has("presents/s"), "the 5-second line is in the log");

    /* The game's way out: it posts DESTROY, takes it, asks to quit, and the pump says so once. */
    g_seen_count = 0;
    host_window_post(HOST_EVENT_DESTROY);
    pump_collect();
    expect_events("quit", destroy, 1);
    host_post_quit();
    CHECK(host_pump_events(0) == 0, "the pump reports the quit");
    CHECK(host_pump_events(0) == 1, "once");
    host_display_close();
    host_window_close();
    CHECK(host_window_has_focus() == 0, "no focus without a window");
    drain_without_pump();
    expect_events("window close", destroy, 1);
    host_window_close();
    CHECK(host_event_next(&ev) == 0, "a second close does nothing");
    printf("longest host_pump_events(0): %u ms\n", g_longest_pump_ms);
    CHECK(g_longest_pump_ms < 50, "a pump took %u ms", g_longest_pump_ms);
    ta_pres_shutdown();
    ta_pres_shutdown();
    check_shots(shots);
    return 0;
}

/* ---- TA_EXIT_AFTER_MS ------------------------------------------------------ */

static int run_exit(const char *mode)
{
    struct host_event ev;
    int quitting = 0;

    setenv("TA_EXIT_AFTER_MS", "500", 1);
    unsetenv("TA_SCRIPT");
    unsetenv("TA_SHOT_DIR");
    make_palette(g_palette);
    clock_gettime(CLOCK_MONOTONIC, &g_t0);
    ta_pres_init();
    if (host_window_open("PRES exit test", W, H, 1) == NULL || host_display_mode_set(W, H, 0, g_palette) != HOST_DISPLAY_OK) {
        printf("FAIL: no window\n");
        return 1;
    }
    if (strcmp(mode, "exit-blocked") == 0) {
        /* A game that hangs outside every host call. */
        for (;;) {
            sleep_ms(1000);
        }
    }
    for (;;) {
        if (!host_pump_events(0)) {
            printf("%s: the pump reported the quit at %u ms\n", mode, now_ms());
            /* The lead's runtime ends the program after the game's loop. */
            ta_rt_exit(quitting ? 0 : 3);
        }
        while (host_event_next(&ev)) {
            if (ev.type == HOST_EVENT_DESTROY && strcmp(mode, "exit-normal") == 0) {
                printf("%s: DESTROY at %u ms\n", mode, now_ms());
                quitting = 1;
                host_post_quit();
            }
        }
        host_frame_fill(HOST_FRAME_FRONT, now_ms() / 100);
        sleep_ms(5);
    }
}

/* ---- A look on a real screen ------------------------------------------------ */

static int run_show(void)
{
    struct host_frame back, front;
    struct host_event ev;
    unsigned longest_unlock = 0, started;
    int frames = 0, y, running = 1, focus = 0, events = 0;

    setenv("TA_EXIT_AFTER_MS", "2000", 1);
    setenv("TA_STATS_EVERY_MS", "500", 1);
    make_palette(g_palette);
    clock_gettime(CLOCK_MONOTONIC, &g_t0);
    ta_pres_init();
    if (host_window_open("PRES test: both drawing paths", W, H, 1) == NULL) {
        printf("FAIL: no window\n");
        return 1;
    }
    CHECK(host_display_mode_set(W, H, 0, g_palette) == HOST_DISPLAY_OK, "mode set");
    cursor_start(0, WHITE);
    while (running) {
        unsigned t = now_ms();

        if (!host_pump_events(0)) {
            break;
        }
        while (host_event_next(&ev)) {
            events++;
            if (ev.type == HOST_EVENT_FOCUS && ev.a) {
                focus = 1;
            }
            if (ev.type == HOST_EVENT_DESTROY || ev.type == HOST_EVENT_CLOSE) {
                host_post_quit();
            }
        }
        if (t >= 1000 && !g_cursor_windowed) {
            /* The second half through the windowed path. */
            pthread_mutex_lock(&g_blit);
            host_display_close();
            CHECK(host_display_mode_set(W, H, HOST_DISPLAY_WINDOWED, g_palette) == HOST_DISPLAY_OK, "windowed");
            CHECK(host_frame_lock(HOST_FRAME_BACK, &back) == HOST_FRAME_OK, "lock");
            host_frame_unlock(HOST_FRAME_BACK);
            g_window_pixels = back.pixels;
            g_window_pitch = back.pitch;
            g_cursor_windowed = 1;
            pthread_mutex_unlock(&g_blit);
        }
        pthread_mutex_lock(&g_blit);
        started = now_ms();
        if (g_cursor_windowed) {
            gradient(g_window_pixels, g_window_pitch, W, H, 1);
            box(g_window_pixels, g_window_pitch, W, H, (int)(t / 3 % 600), 300, 32, GREEN);
            host_frame_present_rect(0, 0, W, H);
        } else {
            host_frame_lock(HOST_FRAME_BACK, &back);
            gradient(back.pixels, back.pitch, W, H, 0);
            box(back.pixels, back.pitch, W, H, (int)(t / 3 % 600), 200, 32, RED);
            host_frame_unlock(HOST_FRAME_BACK);
            host_frame_lock(HOST_FRAME_FRONT, &front);
            for (y = 0; y < H; y++) {
                memcpy(front.pixels + y * front.pitch, back.pixels + y * back.pitch, W);
            }
            host_frame_unlock(HOST_FRAME_FRONT);
        }
        if (now_ms() - started > longest_unlock) {
            longest_unlock = now_ms() - started;
        }
        pthread_mutex_unlock(&g_blit);
        frames++;
    }
    g_cursor_run = 0;
    pthread_join(g_cursor_thread, NULL);
    printf("show: %d frames drawn in %u ms without a sleep, %d events, focus event %d, longest frame %u ms, longest pump %u ms\n", frames, now_ms(),
           events, focus, longest_unlock, g_longest_pump_ms);
    CHECK(focus, "no focus event");
    CHECK(frames > 200, "only %d frames: a host call waits for the display", frames);
    CHECK(test_log_has("presents/s"), "no log line");
    host_display_close();
    host_window_close();
    ta_pres_shutdown();
    return 0;
}

/* ---- Real keys and a real pointer: print what the game would get ------------- */

static int run_listen(const char *ms)
{
    struct host_event ev;
    struct host_frame frame;
    int x, y;

    setenv("TA_EXIT_AFTER_MS", ms, 1);
    make_palette(g_palette);
    clock_gettime(CLOCK_MONOTONIC, &g_t0);
    ta_pres_init();
    if (host_window_open("PRES test: events", W, H, 1) == NULL || host_display_mode_set(W, H, 0, g_palette) != HOST_DISPLAY_OK) {
        printf("FAIL: no window\n");
        return 1;
    }
    while (host_pump_events(0)) {
        while (host_event_next(&ev)) {
            printf("%6u event %03x a=%02x x=%d y=%d buttons=%x\n", now_ms(), ev.type, ev.a, ev.x, ev.y, ev.buttons);
            if (ev.type == HOST_EVENT_DESTROY || ev.type == HOST_EVENT_CLOSE) {
                host_post_quit();
            }
            if (ev.type == HOST_EVENT_CHAR && ev.a == 'w') {
                /* "w" for warp: the game puts the pointer somewhere. */
                host_cursor_set(100, 50);
                host_cursor_get(&x, &y);
                printf("%6u cursor set to 100,50 and read back as %d,%d\n", now_ms(), x, y);
            }
        }
        /* The game's own cursor: a box at the pointer. */
        host_cursor_get(&x, &y);
        host_frame_lock(HOST_FRAME_FRONT, &frame);
        gradient(frame.pixels, frame.pitch, W, H, 0);
        box(frame.pixels, frame.pitch, W, H, x, y, 8, (host_key_state(0x01) & 0x8000) ? RED : GREEN);
        host_frame_unlock(HOST_FRAME_FRONT);
        sleep_ms(5);
    }
    host_display_close();
    host_window_close();
    ta_pres_shutdown();
    return 0;
}

int main(int argc, char **argv)
{
    const char *mode = argc > 1 ? argv[1] : "main";
    int result;

    setvbuf(stdout, NULL, _IOLBF, 0);
    if (strncmp(mode, "exit-", 5) == 0) {
        return run_exit(mode);
    }
    if (strcmp(mode, "show") == 0) {
        result = run_show();
    } else if (strcmp(mode, "message") == 0) {
        unsigned before;
        void *window;

        unsetenv("TA_EXIT_AFTER_MS");
        make_palette(g_palette);
        clock_gettime(CLOCK_MONOTONIC, &g_t0);
        ta_pres_init();
        window = host_window_open("PRES test: message", W, H, 1);
        CHECK(window != NULL && host_display_mode_set(W, H, 0, g_palette) == HOST_DISPLAY_OK, "window");
        host_frame_fill(HOST_FRAME_FRONT, 100);
        pump_collect();
        before = now_ms();
        host_message(window, "Total Annihilation", "Error:  Environment Initialization Failed!\nCheck your DirectX setup", HOST_MESSAGE_ERROR);
        printf("message box answered after %u ms\n", now_ms() - before);
        pump_collect();
        host_display_close();
        host_window_close();
        ta_pres_shutdown();
        result = 0;
    } else if (strcmp(mode, "listen") == 0) {
        result = run_listen(argc > 2 ? argv[2] : "5000");
    } else if (strcmp(mode, "audio") == 0) {
        g_silent = 1;
        unsetenv("TA_EXIT_AFTER_MS");
        clock_gettime(CLOCK_MONOTONIC, &g_t0);
        ta_pres_init();
        part_sound();
        CHECK(!test_log_has("no sound device"), "the sound device did not open");
        ta_pres_shutdown();
        result = 0;
    } else if (strcmp(mode, "main") == 0 && argc > 2) {
        result = run_main(argv[2]);
    } else {
        printf("usage: test_pres main <folder> | exit-normal | exit-ignore | exit-blocked | show | audio | listen [ms] | message\n");
        return 2;
    }
    printf("test_pres %s: %d checks, %d failed\n", mode, g_checks, g_failed);
    return result != 0 || g_failed != 0;
}
