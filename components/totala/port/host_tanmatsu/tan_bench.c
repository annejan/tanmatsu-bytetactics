/* SPDX-License-Identifier: MIT */
/*
 * Times the ways to bring a picture of 800x480 to the panel, on the badge.
 * TA_BENCH=1 in ta.cfg runs this before the game starts, for at most 20 s.
 * The log then has one line for each case:
 *
 *   bench: <case>: <median> us, most <maximum>; with traffic <median> us, most <maximum>, other core <n> MB/s
 *
 * Each case runs on the scan-out's core and priority while the panel shows a
 * picture from the same PSRAM. "With traffic" is the same while the other
 * core copies blocks in PSRAM, as the game does all the time. The MB/s is
 * what that copy got done meanwhile: compare it with the line "nothing" to
 * see how much a case slows the game down.
 *
 * All times are for a whole picture, also where the work is done in pieces.
 * Before each run the panel's buffer is written back and dropped from the
 * cache, which is not in the time. A case that makes a whole picture is
 * compared with the plain converter's; "WRONG PICTURE" would follow its line.
 *
 * The PPA cases use the colour table of components/esp_driver_ppa, a copy of
 * ESP-IDF's driver with one function more (from tanmatsu-redalert, which has
 * it from tanmatsu-descent).
 */
#include "tan_main.h"

#include "sdkconfig.h"

#if !CONFIG_LOG_DEFAULT_LEVEL_NONE

#include "../ta_port.h"
#include "tan_local.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bsp/display.h"
#include "driver/ppa.h"
#include "esp_async_memcpy.h"
#include "esp_attr.h"
#include "esp_cache.h"
#include "esp_heap_caps.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "tpk_sdlog.h"

#define WIDTH TAN_PANEL_HEIGHT
#define HEIGHT TAN_PANEL_WIDTH
#define PICTURE_BYTES (WIDTH * HEIGHT)
#define PANEL_BYTES (WIDTH * HEIGHT * 2)
/* The widest strip. Two of them are in internal RAM. */
#define MOST_COLUMNS 64
#define STRIP_BYTES (MOST_COLUMNS * HEIGHT * 2)
#define STRIPS 2
/* The width of the picture that fits in a strip's memory. */
#define SMALL_WIDTH (STRIP_BYTES / HEIGHT)

#define BENCH_STACK 8192
#define BENCH_PRIORITY 6        /* that of the scan-out */
#define TRAFFIC_BYTES (512 * 1024)
#define TRAFFIC_PIECE 4096

#define MOST_RUNS 15
#define LEAST_RUNS 3
#define CASE_US 280000
/* No new series of runs after this. The last one, with its log line, takes less than a second. */
#define ALL_US 18500000
#define WAIT_MS 200
/* PSRAM is also at this distance, without the cache. */
#ifndef UNCACHED
#define UNCACHED 0x40000000u
#endif

/* A run answers 0 when it cannot be done. */
struct test {
    const char *name;
    int (*run)(int arg);
    int arg;
    int (*before)(int arg);     /* not timed */
    int whole;                  /* the panel's buffer has the whole picture after it */
};

static uint16_t *g_back;        /* the panel's buffer that is written */
static uint16_t *g_first;       /* the one that is on screen before the benchmark and after it */
static uint8_t *g_picture;
static uint8_t *g_other;        /* an 8-bit picture: the copy, or the turned one */
static uint16_t *g_rgb;         /* for the PPA's two passes */
static uint16_t *g_strip[STRIPS];
static uint8_t *g_traffic;
static struct tan_place g_place;
static uint16_t *g_colours;     /* in internal RAM, like the PPA's table */
static uint32_t *g_table;
static async_memcpy_handle_t g_dma[2];  /* bursts of 64 and of 128 bytes */
static ppa_client_handle_t g_blend, g_turn;
static SemaphoreHandle_t g_free;        /* strips that nobody reads */
static SemaphoreHandle_t g_done;
static atomic_int g_traffic_on, g_traffic_end;
static atomic_uint g_traffic_pieces;
static int g_real;              /* the scan-out's own way is there (tan_ppa.c) */
static int g_stuck;             /* the DMA or the PPA did not answer: its memory cannot be used again */

/* ---- The other core ------------------------------------------------------ */

static void traffic_main(void *unused)
{
    size_t at = 0;

    (void)unused;
    while (!atomic_load(&g_traffic_end)) {
        if (!atomic_load(&g_traffic_on)) {
            vTaskDelay(1);
            continue;
        }
        memcpy(g_traffic + TRAFFIC_BYTES + at, g_traffic + at, TRAFFIC_PIECE);
        at = (at + TRAFFIC_PIECE) % TRAFFIC_BYTES;
        atomic_fetch_add(&g_traffic_pieces, 1);
    }
    xSemaphoreGive(g_done);
    vTaskDelete(NULL);
}

/* ---- Pieces of the cases ------------------------------------------------- */

static IRAM_ATTR bool dma_done(async_memcpy_handle_t dma, async_memcpy_event_t *event, void *unused)
{
    BaseType_t woken = pdFALSE;

    (void)dma;
    (void)event;
    (void)unused;
    xSemaphoreGiveFromISR(g_free, &woken);
    return woken == pdTRUE;
}

static IRAM_ATTR bool ppa_done(ppa_client_handle_t client, ppa_event_data_t *event, void *unused)
{
    BaseType_t woken = pdFALSE;

    (void)client;
    (void)event;
    (void)unused;
    xSemaphoreGiveFromISR(g_free, &woken);
    return woken == pdTRUE;
}

static int strip_wait(void)
{
    if (xSemaphoreTake(g_free, pdMS_TO_TICKS(WAIT_MS)) != pdTRUE) {
        g_stuck = 1;
        return 0;
    }
    return 1;
}

/* Waits until both strips are free. */
static int strips_wait(void)
{
    int i;

    for (i = 0; i < STRIPS; i++) {
        if (!strip_wait()) {
            return 0;
        }
    }
    for (i = 0; i < STRIPS; i++) {
        xSemaphoreGive(g_free);
    }
    return 1;
}

static uint16_t *panel_row(int row)
{
    return g_back + (size_t)row * TAN_PANEL_WIDTH;
}

static void panel_drop(void)
{
    esp_cache_msync(g_back, PANEL_BYTES, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_INVALIDATE);
}

/* The block of `rows` rows from `row` of a picture `width` wide, coloured by the PPA. The input has only that block. */
static int ppa_colour(const uint8_t *in, uint16_t *out, int width, int row, int rows)
{
    const ppa_in_pic_blk_config_t from = {
        .buffer = in,
        .pic_w = (uint32_t)width,
        .pic_h = (uint32_t)rows,
        .block_w = (uint32_t)width,
        .block_h = (uint32_t)rows,
        .blend_cm = PPA_BLEND_COLOR_MODE_A8,    /* read through the table */
    };
    const ppa_blend_oper_config_t job = {
        .in_bg = from,
        .in_fg = from,
        .out = {
            .buffer = out,
            .buffer_size = PANEL_BYTES,
            .pic_w = (uint32_t)width,
            .pic_h = (uint32_t)(PICTURE_BYTES / width),
            .block_offset_y = (uint32_t)row,
            .blend_cm = PPA_BLEND_COLOR_MODE_RGB565,
        },
        .bg_alpha_update_mode = PPA_ALPHA_FIX_VALUE,
        .bg_alpha_fix_val = 255,
        .fg_alpha_update_mode = PPA_ALPHA_FIX_VALUE,
        .fg_alpha_fix_val = 255,
        .mode = PPA_TRANS_MODE_NON_BLOCKING,
    };

    return g_blend != NULL && ppa_do_blend(g_blend, &job) == ESP_OK;
}

static IRAM_ATTR __attribute__((noinline)) void turn_columns(uint8_t *out, const uint8_t *picture, int x, int columns)
{
    int i;

    for (i = 0; i < columns; i += 4) {
        tan_turn_four_inline(out + (size_t)i * HEIGHT, picture, WIDTH, x + i, 0, HEIGHT);
    }
}

static IRAM_ATTR __attribute__((noinline)) void strip_fill(uint16_t *strip, const uint8_t *picture, int stride,
                                                           const uint16_t *colours, int x)
{
    tan_strip_inline(strip, picture, stride, colours, x);
}

/* ---- The cases ----------------------------------------------------------- */

static int run_nothing(int arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(20));
    return 1;
}

/* The calls that the scan-out makes for a whole picture. */
static int run_real(int arg)
{
    struct tan_ppa_times times;
    enum tan_ppa_result result;

    (void)arg;
    if (!g_real) {
        return 0;
    }
    tan_ppa_colours(g_table);
    tan_ppa_draw(g_back, g_picture, &g_place, 0, 0, WIDTH, HEIGHT);
    result = tan_ppa_wait(&times);
    g_real = result == TAN_PPA_DONE;
    if (result == TAN_PPA_SILENT) {
        g_stuck = 1;
    }
    return g_real;
}

static int run_convert(int internal)
{
    int x;

    for (x = 0; x < WIDTH; x += TAN_STRIP) {
        if (internal) {
            strip_fill(g_strip[0], (const uint8_t *)g_strip[1], SMALL_WIDTH, g_colours, x % SMALL_WIDTH);
        } else {
            strip_fill(g_strip[0], g_picture, WIDTH, g_colours, x);
        }
    }
    return 1;
}

static int before_convert(int internal)
{
    int y;

    for (y = 0; internal && y < HEIGHT; y++) {
        memcpy((uint8_t *)g_strip[1] + y * SMALL_WIDTH, g_picture + y * WIDTH, SMALL_WIDTH);
    }
    return 1;
}

static int run_direct(int arg)
{
    (void)arg;
    tan_convert(g_back, g_picture, &g_place, g_colours, 0, 0, WIDTH, HEIGHT);
    return 1;
}

/* The same loop over blocks: the lines of a block fit in the first cache together. */
static int run_tiles(int size)
{
    int x, y;

    for (x = 0; x < WIDTH; x += size) {
        for (y = 0; y < HEIGHT; y += size) {
            tan_convert(g_back, g_picture, &g_place, g_colours, x, y, x + size < WIDTH ? x + size : WIDTH,
                        y + size < HEIGHT ? y + size : HEIGHT);
        }
    }
    return 1;
}

static int run_copy(int arg)
{
    int y;

    (void)arg;
    for (y = 0; y < HEIGHT; y++) {
        memcpy(g_other + (size_t)y * WIDTH, g_picture + (size_t)y * WIDTH, WIDTH);
    }
    return 1;
}

/* With `fill` the CPU makes each strip. Columns of a strip; plus 1 for the long bursts. */
static int strips(int arg, int fill)
{
    const int columns = arg & ~1;
    async_memcpy_handle_t dma = g_dma[arg & 1];
    int next = 0;
    int x, i;

    if (dma == NULL) {
        return 0;
    }
    for (x = 0; x < WIDTH; x += columns) {
        const int now = x + columns < WIDTH ? columns : WIDTH - x;

        if (!strip_wait()) {
            return 0;
        }
        for (i = 0; fill && i < now; i += TAN_STRIP) {
            strip_fill(g_strip[next] + (size_t)i * HEIGHT, g_picture, WIDTH, g_colours, x + i);
        }
        if (esp_async_memcpy(dma, panel_row(x), g_strip[next], (size_t)now * HEIGHT * 2, dma_done, NULL) != ESP_OK) {
            xSemaphoreGive(g_free);
            strips_wait();
            return 0;
        }
        next ^= 1;
    }
    return strips_wait();
}

static int run_strips(int arg)
{
    return strips(arg, 1);
}

static int run_dma(int arg)
{
    return strips(arg, 0);
}

enum { WRITE_CACHED, WRITE_BACK, WRITE_UNCACHED };

static int run_write(int how)
{
    int x;
    size_t i;

    for (x = 0; x < WIDTH; x += TAN_STRIP) {
        uint16_t *to = panel_row(x);

        if (how == WRITE_UNCACHED) {
            for (i = 0; i < TAN_STRIP_BYTES / 4; i += 4) {
                volatile uint32_t *d = (volatile uint32_t *)((uintptr_t)to + UNCACHED) + i;
                const uint32_t *s = (const uint32_t *)(const void *)g_strip[0] + i;

                d[0] = s[0];
                d[1] = s[1];
                d[2] = s[2];
                d[3] = s[3];
            }
        } else {
            memcpy(to, g_strip[0], TAN_STRIP_BYTES);
            if (how == WRITE_BACK) {
                esp_cache_msync(to, TAN_STRIP_BYTES, ESP_CACHE_MSYNC_FLAG_DIR_C2M);
            }
        }
    }
    return 1;
}

/* Only the flip: the driver's write-back of that many rows. */
static int run_flip(int rows)
{
    return bsp_display_blit(0, 0, TAN_PANEL_WIDTH, (size_t)rows, g_back) == ESP_OK && bsp_display_wait(WAIT_MS) == ESP_OK;
}

static int run_ppa_colour(int turned)
{
    /* One strip's place stands for the one job. */
    if (!strip_wait()) {
        return 0;
    }
    if (!(turned ? ppa_colour(g_other, g_back, HEIGHT, 0, WIDTH) : ppa_colour(g_picture, g_rgb, WIDTH, 0, HEIGHT))) {
        xSemaphoreGive(g_free);
        return 0;
    }
    return strips_wait();
}

static int run_ppa_turn(int arg)
{
    const ppa_srm_oper_config_t job = {
        .in = {
            .buffer = g_rgb,
            .pic_w = WIDTH,
            .pic_h = HEIGHT,
            .block_w = WIDTH,
            .block_h = HEIGHT,
            .srm_cm = PPA_SRM_COLOR_MODE_RGB565,
        },
        .out = {
            .buffer = g_back,
            .buffer_size = PANEL_BYTES,
            .pic_w = TAN_PANEL_WIDTH,
            .pic_h = TAN_PANEL_HEIGHT,
            .srm_cm = PPA_SRM_COLOR_MODE_RGB565,
        },
        .rotation_angle = PPA_SRM_ROTATION_ANGLE_270,
        .scale_x = 1.0f,
        .scale_y = 1.0f,
        .mode = PPA_TRANS_MODE_NON_BLOCKING,
    };

    (void)arg;
    if (g_turn == NULL || !strip_wait()) {
        return 0;
    }
    if (ppa_do_scale_rotate_mirror(g_turn, &job) != ESP_OK) {
        xSemaphoreGive(g_free);
        return 0;
    }
    return strips_wait();
}

static int run_turn(int arg)
{
    (void)arg;
    turn_columns(g_other, g_picture, 0, WIDTH);
    return 1;
}

/* The CPU turns 8-bit strips in internal RAM, the PPA colours them into the panel's memory. */
static int run_turn_and_colour(int columns)
{
    int next = 0;
    int x;

    for (x = 0; x < WIDTH; x += columns) {
        const int now = x + columns < WIDTH ? columns : WIDTH - x;

        if (!strip_wait()) {
            return 0;
        }
        turn_columns((uint8_t *)g_strip[next], g_picture, x, now);
        if (!ppa_colour((const uint8_t *)g_strip[next], g_back, HEIGHT, x, now)) {
            xSemaphoreGive(g_free);
            strips_wait();
            return 0;
        }
        next ^= 1;
    }
    return strips_wait();
}

/* In order of interest: the last ones are left out when the time is up. */
static const struct test g_tests[] = {
    { "nothing (20 ms)", run_nothing, 0, NULL, 0 },
    { "the game's way (tan_ppa.c, strips of 32)", run_real, 0, NULL, 1 },
    { "convert, PSRAM to internal", run_convert, 0, before_convert, 0 },
    { "convert, internal to internal", run_convert, 1, before_convert, 0 },
    { "convert, PSRAM to the panel, 4 columns", run_direct, 0, NULL, 1 },
    { "copy of the 8-bit picture in PSRAM", run_copy, 0, NULL, 0 },
    { "flip, nothing to write back", run_flip, TAN_PANEL_HEIGHT, NULL, 0 },
    { "flip after the CPU wrote all", run_flip, TAN_PANEL_HEIGHT, run_direct, 0 },
    { "flip, one row", run_flip, 1, NULL, 0 },
    { "strips by DMA, 16 columns", run_strips, 16, NULL, 1 },
    { "strips by DMA, 32 columns", run_strips, 32, NULL, 1 },
    { "strips by DMA, 64 columns", run_strips, 64, NULL, 1 },
    { "strips by DMA, 64 columns, burst 128", run_strips, 64 | 1, NULL, 1 },
    { "DMA write, 16 columns", run_dma, 16, NULL, 0 },
    { "DMA write, 32 columns", run_dma, 32, NULL, 0 },
    { "DMA write, 64 columns", run_dma, 64, NULL, 0 },
    { "DMA write, 64 columns, burst 128", run_dma, 64 | 1, NULL, 0 },
    { "CPU write", run_write, WRITE_CACHED, NULL, 0 },
    { "CPU write, written back every 16 rows", run_write, WRITE_BACK, NULL, 0 },
    { "CPU write without the cache", run_write, WRITE_UNCACHED, NULL, 0 },
    { "PPA colours, PSRAM to PSRAM", run_ppa_colour, 0, NULL, 0 },
    { "PPA turns, PSRAM to the panel", run_ppa_turn, 0, NULL, 1 },
    { "CPU turns 8-bit, PSRAM to PSRAM", run_turn, 0, NULL, 0 },
    { "PPA colours the turned, PSRAM to the panel", run_ppa_colour, 1, run_turn, 1 },
    { "CPU turns 8-bit strips of 64, PPA colours", run_turn_and_colour, 64, NULL, 1 },
    { "convert, PSRAM to the panel, blocks of 32", run_tiles, 32, NULL, 1 },
    { "convert, PSRAM to the panel, blocks of 64", run_tiles, 64, NULL, 1 },
};

/* ---- Measuring ----------------------------------------------------------- */

struct result {
    int runs;
    unsigned median;
    unsigned most;
    unsigned traffic;   /* MB/s */
};

static void measure(const struct test *t, int64_t end, struct result *r)
{
    unsigned took[MOST_RUNS];
    int64_t begin = esp_timer_get_time(), in_runs = 0;
    unsigned pieces = 0;
    int i;

    memset(r, 0, sizeof(*r));
    while (r->runs < MOST_RUNS && (r->runs < LEAST_RUNS || esp_timer_get_time() - begin < CASE_US)) {
        int64_t start;
        unsigned was, us;

        if (esp_timer_get_time() >= end || g_stuck) {
            break;
        }
        panel_drop();
        if (t->before != NULL && !t->before(t->arg)) {
            break;
        }
        was = atomic_load(&g_traffic_pieces);
        start = esp_timer_get_time();
        if (!t->run(t->arg)) {
            break;
        }
        us = (unsigned)(esp_timer_get_time() - start);
        pieces += atomic_load(&g_traffic_pieces) - was;
        in_runs += us;
        for (i = r->runs++; i > 0 && took[i - 1] > us; i--) {
            took[i] = took[i - 1];
        }
        took[i] = us;
    }
    if (r->runs > 0) {
        r->median = took[r->runs / 2];
        r->most = took[r->runs - 1];
        r->traffic = in_runs > 0 ? (unsigned)((int64_t)pieces * TRAFFIC_PIECE / in_runs) : 0;
    }
}

static uint32_t panel_sum(void)
{
    const uint32_t *p = (const uint32_t *)(const void *)g_back;
    uint32_t sum = 2166136261u;
    size_t i;

    panel_drop();
    for (i = 0; i < PANEL_BYTES / 4; i++) {
        sum = (sum ^ p[i]) * 16777619u;
    }
    return sum;
}

static void run_all(void)
{
    const int64_t end = esp_timer_get_time() + ALL_US;
    uint32_t want;
    size_t i;

    run_direct(0);
    want = panel_sum();
    for (i = 0; i < sizeof(g_tests) / sizeof(g_tests[0]) && !g_stuck; i++) {
        const struct test *t = &g_tests[i];
        struct result alone, busy;
        const char *wrong = "";

        if (esp_timer_get_time() >= end) {
            ta_log("bench: the time is up: %u cases left out", (unsigned)(sizeof(g_tests) / sizeof(g_tests[0]) - i));
            break;
        }
        if (t->whole) {
            memset(g_back, 0, PANEL_BYTES);
        }
        measure(t, end, &alone);
        if (t->whole && alone.runs > 0 && !g_stuck && panel_sum() != want) {
            wrong = " WRONG PICTURE";
        }
        atomic_store(&g_traffic_on, 1);
        vTaskDelay(pdMS_TO_TICKS(3));
        measure(t, end, &busy);
        atomic_store(&g_traffic_on, 0);
        if (alone.runs == 0) {
            ta_log("bench: %s: not done%s", t->name, g_stuck ? ", no answer from the DMA or the PPA" : "");
        } else {
            ta_log("bench: %s: %u us, most %u; with traffic %u us, most %u, other core %u MB/s%s%s", t->name,
                   alone.median, alone.most, busy.median, busy.most, busy.traffic,
                   busy.runs == 0 ? " (no time for the second part)" : "", wrong);
        }
        /* Now, and not in the next case. */
        tpk_sdlog_flush();
    }
}

/* ---- Start and end ------------------------------------------------------- */

static int memory_open(void)
{
    const uint32_t outside = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
    const uint32_t inside = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    int i;

    g_picture = heap_caps_aligned_alloc(128, PICTURE_BYTES, outside);
    g_other = heap_caps_aligned_alloc(128, PICTURE_BYTES, outside);
    g_rgb = heap_caps_aligned_alloc(128, PANEL_BYTES, outside);
    g_traffic = heap_caps_aligned_alloc(128, 2 * TRAFFIC_BYTES, outside);
    g_colours = heap_caps_aligned_alloc(128, 256 * sizeof(*g_colours), inside);
    g_table = heap_caps_aligned_alloc(128, 256 * sizeof(*g_table), inside);
    for (i = 0; i < STRIPS; i++) {
        g_strip[i] = heap_caps_aligned_alloc(128, STRIP_BYTES, inside | MALLOC_CAP_DMA);
    }
    if (g_picture == NULL || g_other == NULL || g_rgb == NULL || g_traffic == NULL || g_colours == NULL
        || g_table == NULL || g_strip[0] == NULL || g_strip[1] == NULL) {
        return 0;
    }
    for (i = 0; i < 256; i++) {
        g_table[i] = 0xff000000u | (uint32_t)i << 16 | (uint32_t)(i * 7 & 0xff) << 8 | (uint32_t)(255 - i);
        g_colours[i] = tan_rgb565(g_table[i]);
    }
    for (i = 0; i < PICTURE_BYTES; i++) {
        g_picture[i] = (uint8_t)((i % WIDTH ^ i / WIDTH) + (i >> 13));
    }
    memset(g_traffic, 1, 2 * TRAFFIC_BYTES);
    memset(g_strip[0], 0x55, STRIP_BYTES);
    memset(g_strip[1], 0xaa, STRIP_BYTES);
    return 1;
}

static void memory_close(void)
{
    int i;

    heap_caps_free(g_picture);
    heap_caps_free(g_other);
    heap_caps_free(g_rgb);
    heap_caps_free(g_traffic);
    heap_caps_free(g_colours);
    heap_caps_free(g_table);
    for (i = 0; i < STRIPS; i++) {
        heap_caps_free(g_strip[i]);
    }
}

static void engines_open(void)
{
    async_memcpy_config_t dma = { .backlog = STRIPS * 2, .dma_burst_size = 64 };
    const ppa_client_config_t blend = { .oper_type = PPA_OPERATION_BLEND, .max_pending_trans_num = STRIPS };
    const ppa_client_config_t turn = { .oper_type = PPA_OPERATION_SRM, .max_pending_trans_num = 1 };
    const ppa_event_callbacks_t done = { .on_trans_done = ppa_done };

    if (esp_async_memcpy_install_gdma_axi(&dma, &g_dma[0]) != ESP_OK) {
        g_dma[0] = NULL;
    }
    dma.dma_burst_size = 128;
    if (esp_async_memcpy_install_gdma_axi(&dma, &g_dma[1]) != ESP_OK) {
        g_dma[1] = NULL;
    }
    if (ppa_register_client(&blend, &g_blend) != ESP_OK
        || ppa_client_register_event_callbacks(g_blend, &done) != ESP_OK) {
        g_blend = NULL;
    }
    if (ppa_register_client(&turn, &g_turn) != ESP_OK
        || ppa_client_register_event_callbacks(g_turn, &done) != ESP_OK) {
        g_turn = NULL;
    }
    ppa_blend_set_l8_clut(g_table);
    /* Its table has the same colours, so it does not matter whose the PPA has. */
    g_real = tan_ppa_open();
}

static void engines_close(void)
{
    int i;

    /* The callbacks come just before the drivers are done with a job. */
    vTaskDelay(pdMS_TO_TICKS(5));
    for (i = 0; i < 2; i++) {
        if (g_dma[i] != NULL) {
            esp_async_memcpy_uninstall(g_dma[i]);
        }
    }
    if (g_blend != NULL) {
        ppa_unregister_client(g_blend);
    }
    if (g_turn != NULL) {
        ppa_unregister_client(g_turn);
    }
    tan_ppa_close();
    ppa_blend_set_l8_clut(NULL);
}

static void bench_main(void *caller)
{
    esp_lcd_panel_handle_t panel = NULL;
    void *first = NULL, *second = NULL;

    g_free = xSemaphoreCreateCounting(STRIPS, STRIPS);
    g_done = xSemaphoreCreateCounting(1, 0);
    if (bsp_display_get_panel(&panel) != ESP_OK
        || esp_lcd_dpi_panel_get_frame_buffer(panel, 2, &first, &second) != ESP_OK || second == NULL) {
        ta_log("bench: not done: the panel has no second buffer");
    } else if ((uintptr_t)second % 128 != 0) {
        ta_log("bench: not done: the panel's memory is not on a cache line");
    } else if (g_free == NULL || g_done == NULL || !memory_open()) {
        ta_log("bench: not done: no memory");
        memory_close();
    } else {
        g_first = first;
        g_back = second;
        tan_place_for(&g_place, WIDTH, HEIGHT);
        /* Here and not in the caller: the interrupt of the strips' DMA is then on this core. The PPA's is on the other one. */
        engines_open();
        if (xTaskCreatePinnedToCore(traffic_main, "ta-traffic", 2560, NULL, 1, NULL, TAN_GAME_CORE) == pdPASS) {
            ta_log("bench: a picture of %dx%d; median and most of %d runs or fewer", WIDTH, HEIGHT, MOST_RUNS);
            run_all();
            atomic_store(&g_traffic_end, 1);
            xSemaphoreTake(g_done, pdMS_TO_TICKS(1000));
        }
        /* The game expects the first buffer on screen. */
        bsp_display_blit(0, 0, TAN_PANEL_WIDTH, TAN_PANEL_HEIGHT, g_first);
        bsp_display_wait(WAIT_MS);
        if (!g_stuck) {
            engines_close();
            memory_close();
        }
        ta_log("bench: the end%s", g_stuck ? ". Its memory is lost: start again without TA_BENCH to play" : "");
        tpk_sdlog_flush();
    }
    xTaskNotifyGive((TaskHandle_t)caller);
    vTaskDelete(NULL);
}

void tan_bench(void)
{
    if (xTaskCreatePinnedToCore(bench_main, "ta-bench", BENCH_STACK, xTaskGetCurrentTaskHandle(), BENCH_PRIORITY, NULL,
                                TAN_HELPER_CORE) != pdPASS) {
        ta_log("bench: not done: no memory for its task");
        return;
    }
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    /* The panel can still read the second buffer: the game writes there first. */
    vTaskDelay(pdMS_TO_TICKS(40));
}

#else

void tan_bench(void)
{
}

#endif
