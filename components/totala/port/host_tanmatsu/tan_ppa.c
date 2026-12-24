/* SPDX-License-Identifier: MIT */
/*
 * A picture to the panel in strips: the CPU turns 32 columns of 8-bit pixels
 * into a buffer in internal RAM, and the PPA colours them into the panel's
 * memory while the CPU turns the next 32. For a whole picture of 800x480 the
 * CPU reads 375 KB of PSRAM and writes none, and the PPA writes 750 KB.
 *
 * Measured on the badge with strips of 64 columns (TA_BENCH=1), against the
 * CPU doing it all: 7.9 ms and 12.9 ms, and 20.8 ms and 45.1 ms while the other
 * core copies blocks in PSRAM. Both cores share the first data cache, so the
 * CPU's part suffers from the game and the PPA's does not.
 *
 * 32 columns and not 64: the two strips are 30 KB in place of 60, and with music
 * 120 KB of internal RAM must stay free. What the 12 jobs more cost is not
 * measured for the PPA. The benchmark has it for the old strips by DMA, with
 * the same two sizes: 1.0 ms, and 3.5 ms with the other core busy.
 *
 * The PPA's interrupt comes on the game's core: the panel's driver, which
 * app_main() starts there, was the first to take the 2D-DMA. It ends each job
 * and starts the next one if that waits already. So the end of a job and
 * ppa_do_blend() can meet on two cores (see ppa_transaction_done_cb() in the
 * driver).
 *
 * The cache. The driver (components/esp_driver_ppa) writes a strip back
 * before the PPA reads it, and drops the lines of the output before the PPA
 * writes. It drops whole rows of the panel, also when a job has only a part
 * of each, rounded to lines of 128 bytes. A job has an even number of rows and
 * starts on an even one: that is whole lines, so its neighbours keep theirs.
 * No line of the output may be dirty: the caller sees to that.
 *
 * The colours. The PPA has a table of its own for each of its two inputs. The
 * driver fills them at the first job after ppa_blend_set_l8_clut(): 512
 * writes to registers. That takes at most 28 us on the idle badge: with a table
 * for each job, 13 jobs took 0.33 ms longer than one for the whole picture. It
 * reads our table then, so that changes only between two pictures.
 */
#include "../ta_port.h"
#include "tan_local.h"

#include <string.h>

#include "driver/ppa.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

/* Two strips: the CPU fills one while the PPA reads the other. */
#define STRIPS 2
#define COLUMNS 32
#define STRIP_BYTES (COLUMNS * TAN_PANEL_WIDTH)
/* The rows of a change are rounded to this: 64 bytes in each row of the panel, and whole cache lines in a strip. */
#define ROWS 32
/* The PPA colours a strip in 0.3 ms. */
#define TIMEOUT_MS 100

_Static_assert(TAN_PANEL_WIDTH % ROWS == 0 && 4 * ROWS % 128 == 0, "whole cache lines");

static uint8_t *g_strip[STRIPS];
static ppa_client_handle_t g_client;    /* NULL when the PPA is not used */
static SemaphoreHandle_t g_free;        /* strips that the PPA does not read */
static int g_next;
static uint32_t g_table[256];
static int g_table_given;
static enum tan_ppa_result g_result;    /* of the picture so far */
static struct tan_ppa_times g_times;

static IRAM_ATTR bool job_done(ppa_client_handle_t client, ppa_event_data_t *event, void *unused)
{
    BaseType_t woken = pdFALSE;

    (void)client;
    (void)event;
    (void)unused;
    xSemaphoreGiveFromISR(g_free, &woken);
    return woken == pdTRUE;
}

static IRAM_ATTR __attribute__((noinline)) void turn(uint8_t *strip, const uint8_t *picture, int stride, int x0, int x1,
                                                     int y0, int y1)
{
    int x;

    for (x = x0; x < x1; x += 4) {
        tan_turn_four_inline(strip + (size_t)(x - x0) * (size_t)(y1 - y0), picture, stride, x, y0, y1);
    }
}

/* Adds the time since `since` to a sum. Returns the time now. */
static int64_t took(int64_t *sum, int64_t since)
{
    int64_t now = esp_timer_get_time();

    *sum += now - since;
    return now;
}

int tan_ppa_open(void)
{
    /* The driver takes a job back before it calls job_done(), so it never has more jobs than there are strips. */
    const ppa_client_config_t config = { .oper_type = PPA_OPERATION_BLEND, .max_pending_trans_num = STRIPS };
    const ppa_event_callbacks_t done = { .on_trans_done = job_done };
    int i;

    if (g_result == TAN_PPA_SILENT) {
        return 0;
    }
    g_result = TAN_PPA_DONE;
    g_table_given = 0;
    if (g_client != NULL) {
        return 1;
    }
    for (i = 0; i < STRIPS; i++) {
        g_strip[i] = heap_caps_aligned_alloc(128, STRIP_BYTES, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA | MALLOC_CAP_8BIT);
    }
    g_free = xSemaphoreCreateCounting(STRIPS, STRIPS);
    if (g_strip[0] != NULL && g_strip[1] != NULL && g_free != NULL) {
        if (ppa_register_client(&config, &g_client) != ESP_OK) {
            g_client = NULL;
        } else if (ppa_client_register_event_callbacks(g_client, &done) == ESP_OK) {
            return 1;
        }
    }
    tan_ppa_close();
    return 0;
}

void tan_ppa_close(void)
{
    int i;

    if (g_result == TAN_PPA_SILENT) {
        /* The PPA can still read a strip and call job_done(). */
        return;
    }
    if (g_client != NULL) {
        ppa_unregister_client(g_client);
        g_client = NULL;
    }
    for (i = 0; i < STRIPS; i++) {
        heap_caps_free(g_strip[i]);
        g_strip[i] = NULL;
    }
    if (g_free != NULL) {
        vSemaphoreDelete(g_free);
        g_free = NULL;
    }
}

void tan_ppa_colours(const uint32_t *colours)
{
    if (!g_table_given || memcmp(g_table, colours, sizeof(g_table)) != 0) {
        memcpy(g_table, colours, sizeof(g_table));
        ppa_blend_set_l8_clut(g_table);
        g_table_given = 1;
    }
}

/* Waits for a strip that the PPA does not read any more. */
static int strip_wait(void)
{
    if (xSemaphoreTake(g_free, pdMS_TO_TICKS(TIMEOUT_MS)) == pdTRUE) {
        return 1;
    }
    g_result = TAN_PPA_SILENT;
    ta_log("pres: no answer from the PPA in %d ms: the CPU colours the pictures from here on", TIMEOUT_MS);
    return 0;
}

void tan_ppa_draw(uint16_t *panel, const uint8_t *picture, const struct tan_place *p, int x0, int y0, int x1, int y1)
{
    int64_t at = esp_timer_get_time();
    int rows, x;

    memset(&g_times, 0, sizeof(g_times));
    if (g_client == NULL) {
        g_result = TAN_PPA_REFUSED;
    }
    y0 &= ~(ROWS - 1);
    y1 = (y1 + ROWS - 1) & ~(ROWS - 1);
    rows = y1 - y0;
    for (x = x0; x < x1 && g_result == TAN_PPA_DONE; x += COLUMNS) {
        const int end = x + COLUMNS < x1 ? x + COLUMNS : x1;
        /* Column x of the picture is row x of the panel, from the bottom of the picture to its top. */
        const ppa_in_pic_blk_config_t from = {
            .buffer = g_strip[g_next],
            .pic_w = (uint32_t)rows,
            .pic_h = (uint32_t)(end - x),
            .block_w = (uint32_t)rows,
            .block_h = (uint32_t)(end - x),
            .blend_cm = PPA_BLEND_COLOR_MODE_A8,    /* read through the table */
        };
        const ppa_blend_oper_config_t job = {
            .in_bg = from,
            .in_fg = from,
            .out = {
                .buffer = panel,
                .buffer_size = TAN_PANEL_WIDTH * TAN_PANEL_HEIGHT * sizeof(*panel),
                .pic_w = TAN_PANEL_WIDTH,
                .pic_h = TAN_PANEL_HEIGHT,
                .block_offset_x = (uint32_t)(p->height - y1),
                .block_offset_y = (uint32_t)(p->row + x),
                .blend_cm = PPA_BLEND_COLOR_MODE_RGB565,
            },
            .bg_alpha_update_mode = PPA_ALPHA_FIX_VALUE,
            .bg_alpha_fix_val = 255,
            .fg_alpha_update_mode = PPA_ALPHA_FIX_VALUE,
            .fg_alpha_fix_val = 255,
            .mode = PPA_TRANS_MODE_NON_BLOCKING,
        };

        if (!strip_wait()) {
            break;
        }
        at = took(&g_times.wait_us, at);
        turn(g_strip[g_next], picture, p->width, x, end, y0, y1);
        at = took(&g_times.turn_us, at);
        if (ppa_do_blend(g_client, &job) != ESP_OK) {
            xSemaphoreGive(g_free);
            g_result = TAN_PPA_REFUSED;
            ta_log("pres: the PPA refused a job: the CPU colours the pictures from here on");
        }
        at = took(&g_times.start_us, at);
        /* The PPA works in order, so the strip that is free is always the older one. */
        g_next = (g_next + 1) % STRIPS;
    }
}

enum tan_ppa_result tan_ppa_wait(struct tan_ppa_times *times)
{
    int64_t at = esp_timer_get_time();
    int i;

    for (i = 0; i < STRIPS && g_client != NULL && g_result != TAN_PPA_SILENT; i++) {
        strip_wait();
    }
    if (g_result != TAN_PPA_SILENT && g_client != NULL) {
        for (i = 0; i < STRIPS; i++) {
            xSemaphoreGive(g_free);
        }
        if (g_result == TAN_PPA_REFUSED) {
            tan_ppa_close();
        }
    }
    took(&g_times.wait_us, at);
    *times = g_times;
    return g_result;
}
