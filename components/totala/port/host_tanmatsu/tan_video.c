/* SPDX-License-Identifier: MIT */
/*
 * The game window on the badge's panel: the scan-out, the message pump and
 * the message box.
 *
 * The scan-out works like a monitor. The game's frame calls change a picture
 * in memory (ta_frames.c) from whatever thread. A task on core 1 brings the
 * changed part of that picture to the panel buffer that is not on screen,
 * under the picture's lock, and then flips. The panel never shows a picture
 * that is half drawn. The game's full-screen display has a spare frame, so
 * the game puts out its next picture while this one is still locked. Only its
 * windowed frame, and the thread that draws the cursor, wait for the lock.
 *
 * There are three ways. A whole picture took 20 to 28 ms on the badge with
 * either of the last two, and the parts of that time are not known yet: they
 * are in the log ("pres: panel parts"), and TA_BENCH=1 (tan_bench.c) times
 * each alone.
 *
 * - Direct, the default: the CPU colours and turns the changed part straight
 *   into the panel's memory. (Few rows are counted apart in the log.)
 * - A copy in PSRAM under the lock, and the CPU's way from there without it:
 *   for the windowed frame, where the game would wait, and with TA_COPY=1.
 *   The copy took 2 to 6 ms on the badge.
 * - Strips, with TA_STRIPS=1, for a picture as high as the panel is wide: the
 *   CPU colours and turns 16 columns into a buffer in internal RAM, and the
 *   DMA puts that in the panel's memory while the CPU does the next 16. That
 *   reads 375 KB and writes 750 KB. It was not faster than the copy on the
 *   badge.
 *
 * The PPA is in the benchmark only. It cannot turn 8-bit pixels, so it needs
 * two passes with a third picture in PSRAM between them (tanmatsu-redalert),
 * or the CPU turns the picture and the PPA colours it.
 *
 * The flip: for a buffer of its own the driver writes the cache back for the
 * rows it is given (esp_cache_msync(), one call, with this core's interrupts
 * off) and notes the buffer. Its interrupt starts the next refresh with it.
 * Nothing is copied. After strips one row is enough.
 *
 * The cache and the DMA: the CPU's writes to a panel buffer are written back
 * at the flip, and the DMA driver drops the cache lines before it writes. So
 * no line of a panel buffer is dirty when the DMA writes there.
 *
 * Options, read once in ta_pres_init():
 *   TA_NO_DIALOG=1     host_message() writes the log only
 *   TA_STRIPS=1        strips by DMA in place of the direct way
 *   TA_COPY=1          the copy in place of the direct way, to compare them
 */
#include "../../btm/interfaces/host.h"

#include "../host_audio/ta_mixer.h"
#include "../host_sdl/ta_pres.h"
#include "../ta_port.h"
#include "tan_local.h"
#include "tan_main.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "bsp/display.h"
#include "esp_async_memcpy.h"
#include "esp_attr.h"
#include "esp_cache.h"
#include "esp_heap_caps.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "pax_fonts.h"
#include "pax_gfx.h"
#include "pax_text.h"
#include "tpk_panel_refresh.h"

#define SCAN_STACK 8192
#define SCAN_PRIORITY 6
#define SCAN_CORE 1
/* A little more than one refresh, for a panel without the refresh signal. */
#define REFRESH_US 16800
#define STATS_US 10000000
/* Two strips: the CPU fills one while the DMA empties the other. */
#define STRIPS 2
/* The PSRAM's burst, as tanmatsu-shockolate uses it. */
#define DMA_BURST 64
/* A strip takes the DMA well under a millisecond. */
#define DMA_TIMEOUT_MS 100
/* The game's loop never sleeps. The idle task of its core needs time now and then, for the watchdog and to free ended tasks. */
#define BREATHE_US 1000000

static int g_inited;
static atomic_int g_down;
static int g_no_dialog;
static int g_always_copy;
static int g_window;            /* its address is the window's handle */
static int g_window_open;
static TaskHandle_t g_main;

static int on_main(void)
{
    return g_inited && !atomic_load(&g_down) && xTaskGetCurrentTaskHandle() == g_main;
}

/* ---- The panel, used by the scan task only ------------------------------- */

struct part {                   /* of the picture */
    int x0;
    int y0;
    int x1;
    int y1;
};

static uint16_t *g_panel[2];    /* the driver's own buffers; the second can be missing */
static int g_back;              /* the one to draw into */
static struct part g_todo[2];   /* what each buffer does not show yet */
static int g_dirty_border[2];   /* the buffer has something outside the picture */
static int64_t g_flip_us;

static struct tan_place g_place;
static uint8_t *g_copy;         /* the picture as the scan-out took it */
static size_t g_copy_size;
static struct part g_copy_todo; /* what the copy does not have yet */
/* In internal RAM: read once for each pixel. */
static DRAM_ATTR uint16_t g_colours[256];

static TaskHandle_t volatile g_scan;

static uint16_t *g_strip[STRIPS];       /* in internal RAM; g_strip[0] is NULL when there are no strips */
static async_memcpy_handle_t g_dma;
static SemaphoreHandle_t g_strips_free;

enum way { WAY_FEW, WAY_STRIPS, WAY_COPY, WAY_DIRECT, WAYS };

static struct {
    unsigned pictures[WAYS];
    int64_t wait_us;            /* for the panel's refresh */
    int64_t lock_us;            /* for the picture's lock */
    int64_t locked_us;          /* with that lock: the cursor waits, and the game with its windowed frame */
    int64_t work_us[WAYS];      /* all but the waits, with the flip */
    int64_t since_us;
    /* Of the large pictures, those not of WAY_FEW. */
    int64_t parts_us[5];
    int64_t longest_us;
    int64_t pixels;
} g_stats;

/* What the time of one picture went to. Other tasks of this core are in it: the sound, the input, the log. */
enum { PART_COPY, PART_CONVERT, PART_DMA_START, PART_DMA_WAIT, PART_FLIP, PARTS };
static int64_t g_parts_us[PARTS];
_Static_assert(sizeof(g_parts_us) == sizeof(g_stats.parts_us), "a sum for each part");

/* Adds the time since `since` to a part. Returns the time now. */
static int64_t part_took(int part, int64_t since)
{
    int64_t now = esp_timer_get_time();

    g_parts_us[part] += now - since;
    return now;
}

IRAM_ATTR __attribute__((noinline)) void tan_convert(uint16_t *panel, const uint8_t *picture, const struct tan_place *p,
                                                     const uint16_t *colours, int x0, int y0, int x1, int y1)
{
    tan_convert_inline(panel, picture, p, colours, x0, y0, x1, y1);
}

IRAM_ATTR __attribute__((noinline)) void tan_strip_fill(uint16_t *strip, const uint8_t *picture, int stride,
                                                        const uint16_t *colours, int x)
{
    tan_strip_inline(strip, picture, stride, colours, x);
}

static void convert(const uint8_t *picture, const struct part *part)
{
    tan_convert(g_panel[g_back], picture, &g_place, g_colours, part->x0, part->y0, part->x1, part->y1);
}

static int part_empty(const struct part *p)
{
    return p->x0 >= p->x1 || p->y0 >= p->y1;
}

static void part_add(struct part *to, const struct part *p)
{
    if (part_empty(p)) {
        return;
    }
    if (part_empty(to)) {
        *to = *p;
        return;
    }
    to->x0 = p->x0 < to->x0 ? p->x0 : to->x0;
    to->y0 = p->y0 < to->y0 ? p->y0 : to->y0;
    to->x1 = p->x1 > to->x1 ? p->x1 : to->x1;
    to->y1 = p->y1 > to->y1 ? p->y1 : to->y1;
}

static int panel_open(void)
{
    size_t width = 0, height = 0;
    bsp_display_color_format_t format = 0;
    bsp_display_endianness_t endian = BSP_DISPLAY_ENDIAN_LITTLE;
    esp_lcd_panel_handle_t panel = NULL;

    if (bsp_display_get_parameters(&width, &height, &format, &endian) != ESP_OK || width != TAN_PANEL_WIDTH
        || height != TAN_PANEL_HEIGHT || format != BSP_DISPLAY_COLOR_FORMAT_16_565RGB
        || endian != BSP_DISPLAY_ENDIAN_LITTLE || bsp_display_get_default_rotation() != BSP_DISPLAY_ROTATION_270) {
        ta_log("pres: not the panel this code is for: %ux%u, format %d", (unsigned)width, (unsigned)height, (int)format);
        return 0;
    }
    if (bsp_display_get_panel(&panel) != ESP_OK) {
        ta_log("pres: no panel");
        return 0;
    }
    if (esp_lcd_dpi_panel_get_frame_buffer(panel, 2, (void **)&g_panel[0], (void **)&g_panel[1]) != ESP_OK) {
        g_panel[1] = NULL;
        if (esp_lcd_dpi_panel_get_frame_buffer(panel, 1, (void **)&g_panel[0]) != ESP_OK) {
            ta_log("pres: no access to the panel's memory");
            return 0;
        }
        ta_log("pres: one panel buffer (num_fbs = 2 is missing in the BSP configuration): the picture can tear");
    }
    g_back = g_panel[1] != NULL;
    g_dirty_border[0] = 1;
    g_dirty_border[1] = 1;
    return 1;
}

static IRAM_ATTR bool strip_done(async_memcpy_handle_t dma, async_memcpy_event_t *event, void *unused)
{
    BaseType_t woken = pdFALSE;

    (void)dma;
    (void)event;
    (void)unused;
    xSemaphoreGiveFromISR(g_strips_free, &woken);
    return woken == pdTRUE;
}

/* In the scan task: the DMA's interrupt is then on its core and not on the game's. */
static void strips_open(void)
{
    const char *value = getenv("TA_STRIPS");
    /* The driver takes a job back after it has called strip_done(): more jobs than strips. */
    const async_memcpy_config_t config = { .backlog = STRIPS * 2, .dma_burst_size = DMA_BURST };
    int i;

    if (value == NULL || *value == 0 || strcmp(value, "0") == 0) {
        ta_log("pres: pictures go to the panel %s", g_always_copy ? "by a copy" : "directly (TA_STRIPS=1: in strips, by DMA)");
        return;
    }
    for (i = 0; i < 2; i++) {
        if (g_panel[i] != NULL && (uintptr_t)g_panel[i] % 128 != 0) {
            ta_log("pres: no strips: the panel's memory is not on a cache line");
            return;
        }
    }
    for (i = 0; i < STRIPS; i++) {
        g_strip[i] = heap_caps_aligned_alloc(128, TAN_STRIP_BYTES, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    }
    g_strips_free = xSemaphoreCreateCounting(STRIPS, STRIPS);
    if (g_strip[0] != NULL && g_strip[1] != NULL && g_strips_free != NULL
        && esp_async_memcpy_install_gdma_axi(&config, &g_dma) == ESP_OK) {
        ta_log("pres: pictures go to the panel in strips, by DMA");
        return;
    }
    ta_log("pres: no strips: no internal memory or no DMA channel");
    for (i = 0; i < STRIPS; i++) {
        heap_caps_free(g_strip[i]);
        g_strip[i] = NULL;
    }
    if (g_strips_free != NULL) {
        vSemaphoreDelete(g_strips_free);
        g_strips_free = NULL;
    }
}

/*
 * The columns x0 to x1 - 1 to the back buffer, over the picture's whole
 * height. Returns 0 when the DMA fails: from then on there are no strips.
 * Their memory stays, because the DMA can still be reading it.
 */
static int strips_out(const uint8_t *picture, int x0, int x1)
{
    int free_strips = 0;
    int next = 0;
    int good = 1;
    int x;
    int64_t at = esp_timer_get_time();

    for (x = x0; x < x1 && good; x += TAN_STRIP) {
        uint16_t *to = g_panel[g_back] + (size_t)(g_place.row + x) * TAN_PANEL_WIDTH;

        if (xSemaphoreTake(g_strips_free, pdMS_TO_TICKS(DMA_TIMEOUT_MS)) != pdTRUE) {
            good = 0;
            break;
        }
        at = part_took(PART_DMA_WAIT, at);
        tan_strip_fill(g_strip[next], picture, g_place.width, g_colours, x);
        at = part_took(PART_CONVERT, at);
        if (esp_async_memcpy(g_dma, to, g_strip[next], TAN_STRIP_BYTES, strip_done, NULL) != ESP_OK) {
            xSemaphoreGive(g_strips_free);
            good = 0;
        }
        at = part_took(PART_DMA_START, at);
        /* The DMA works in order, so the strip that is free is always the older one. */
        next = (next + 1) % STRIPS;
    }
    while (free_strips < STRIPS && xSemaphoreTake(g_strips_free, pdMS_TO_TICKS(DMA_TIMEOUT_MS)) == pdTRUE) {
        free_strips++;
    }
    part_took(PART_DMA_WAIT, at);
    good = good && free_strips == STRIPS;
    while (free_strips-- > 0) {
        xSemaphoreGive(g_strips_free);
    }
    if (!good) {
        g_strip[0] = NULL;
        ta_log("pres: the DMA failed: no strips from here on");
    }
    return good;
}

/* Waits until the panel has stopped reading the buffer that was on screen before the last flip. */
static void panel_wait_free(void)
{
    if (g_panel[1] == NULL || g_flip_us == 0) {
        return;
    }
    if (!tpk_panel_refresh_wait(100)) {
        while (esp_timer_get_time() - g_flip_us < REFRESH_US) {
            vTaskDelay(1);
        }
    }
}

/* Shows the back buffer. Only the rows first to last - 1 were written. */
static void panel_flip(int first, int last)
{
    int64_t start = esp_timer_get_time();

    bsp_display_blit(0, (size_t)first, TAN_PANEL_WIDTH, (size_t)last,
                     g_panel[g_back] + (size_t)first * TAN_PANEL_WIDTH);
    bsp_display_wait(1000);
    tpk_panel_refresh_clear();
    g_flip_us = part_took(PART_FLIP, start);
    if (g_panel[1] != NULL) {
        g_back ^= 1;
    }
}

/* ---- Pictures ------------------------------------------------------------ */

static void stats(enum way way, int64_t pixels, int64_t wait_us, int64_t lock_us, int64_t locked_us, int64_t work_us)
{
    int64_t now = esp_timer_get_time();
    unsigned all, i, mean[WAYS];

    g_stats.pictures[way]++;
    g_stats.wait_us += wait_us;
    g_stats.lock_us += lock_us;
    g_stats.locked_us += locked_us;
    g_stats.work_us[way] += work_us;
    if (way != WAY_FEW) {
        for (i = 0; i < PARTS; i++) {
            g_stats.parts_us[i] += g_parts_us[i];
        }
        g_stats.longest_us = work_us > g_stats.longest_us ? work_us : g_stats.longest_us;
        g_stats.pixels += pixels;
    }
    if (g_stats.since_us == 0) {
        g_stats.since_us = now;
    } else if (now - g_stats.since_us >= STATS_US) {
        for (all = 0, i = 0; i < WAYS; i++) {
            unsigned n = g_stats.pictures[i];

            all += n;
            mean[i] = n != 0 ? (unsigned)(g_stats.work_us[i] / n) : 0;
        }
        ta_log("pres: panel %.1f pictures/s, wait %u us, lock %u us, locked %u us; strips %u of %u us, few rows %u of "
               "%u us, copied %u of %u us, direct %u of %u us; %u bytes of stack free",
               (double)((float)all * 1e6f / (float)(now - g_stats.since_us)), (unsigned)(g_stats.wait_us / all),
               (unsigned)(g_stats.lock_us / all), (unsigned)(g_stats.locked_us / all), g_stats.pictures[WAY_STRIPS],
               mean[WAY_STRIPS], g_stats.pictures[WAY_FEW], mean[WAY_FEW], g_stats.pictures[WAY_COPY],
               mean[WAY_COPY], g_stats.pictures[WAY_DIRECT], mean[WAY_DIRECT],
               (unsigned)uxTaskGetStackHighWaterMark(NULL));
        all -= g_stats.pictures[WAY_FEW];
        if (all != 0) {
            ta_log("pres: panel parts, %u large pictures of %u pixels: copy %u us, convert %u us, DMA start %u us, "
                   "DMA wait %u us, flip %u us; longest %u us",
                   all, (unsigned)(g_stats.pixels / all), (unsigned)(g_stats.parts_us[PART_COPY] / all),
                   (unsigned)(g_stats.parts_us[PART_CONVERT] / all), (unsigned)(g_stats.parts_us[PART_DMA_START] / all),
                   (unsigned)(g_stats.parts_us[PART_DMA_WAIT] / all), (unsigned)(g_stats.parts_us[PART_FLIP] / all),
                   (unsigned)g_stats.longest_us);
        }
        memset(&g_stats, 0, sizeof(g_stats));
        g_stats.since_us = now;
    }
}

static void copy_free(void)
{
    free(g_copy);
    g_copy = NULL;
    g_copy_size = 0;
}

/* Brings the copy up to date. Returns 0 without memory for it. */
static int copy_picture(const uint8_t *pixels)
{
    const struct part *part = &g_copy_todo;
    size_t size = (size_t)g_place.width * (size_t)g_place.height;
    int y;

    if (size > g_copy_size) {
        copy_free();
        g_copy = heap_caps_aligned_alloc(128, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        g_copy_size = g_copy != NULL ? size : 0;
        g_copy_todo = (struct part){ 0, 0, g_place.width, g_place.height };
    }
    if (g_copy == NULL) {
        return 0;
    }
    for (y = part->y0; y < part->y1; y++) {
        size_t at = (size_t)y * (size_t)g_place.width + (size_t)part->x0;

        memcpy(g_copy + at, pixels + at, (size_t)(part->x1 - part->x0));
    }
    g_copy_todo = (struct part){ 0, 0, 0, 0 };
    return 1;
}

static void scan_out(void)
{
    const unsigned char *pixels;
    const uint32_t *colours;
    struct part part;
    struct part *todo;
    enum way way;
    int width, height, first, last, i;
    int locked = 1;
    int64_t asked, start, unlocked = 0, waited, pixels_out;

    waited = esp_timer_get_time();
    panel_wait_free();
    asked = esp_timer_get_time();
    waited = asked - waited;
    ta_frames_screen_lock(&pixels, &width, &height, &colours, 1);
    start = esp_timer_get_time();
    if (pixels == NULL || width <= 0 || height <= 0) {
        ta_frames_screen_unlock();
        /* The flip's signal was taken: the next picture has nothing to wait for. */
        g_flip_us = 0;
        return;
    }
    ta_frames_changed_part(&part.x0, &part.y0, &part.x1, &part.y1);
    if (width != g_place.width || height != g_place.height) {
        tan_place_for(&g_place, width, height);
        g_copy_todo = (struct part){ 0, 0, width, height };
        g_dirty_border[0] = 1;
        g_dirty_border[1] = 1;
    }
    for (i = 0; i < 256; i++) {
        g_colours[i] = tan_rgb565(colours[i]);
    }
    part.x0 &= ~3;
    part.x1 = (part.x1 + 3) & ~3;
    part.y0 &= ~1;
    part.y1 = (part.y1 + 1) & ~1;
    if (!tan_place_direct(&g_place)) {
        part = (struct part){ 0, 0, width, height };
    }
    part_add(&g_todo[0], &part);
    part_add(&g_todo[1], &part);
    /* Not all of *todo: what changed one picture ago is in the copy already. */
    part_add(&g_copy_todo, &part);
    todo = &g_todo[g_back];
    if (g_dirty_border[g_back]) {
        memset(g_panel[g_back], 0, TAN_PANEL_WIDTH * TAN_PANEL_HEIGHT * sizeof(uint16_t));
        *todo = (struct part){ 0, 0, width, height };
        if (g_strip[0] != NULL) {
            /* The DMA is about to write there. */
            esp_cache_msync(g_panel[g_back], TAN_PANEL_WIDTH * TAN_PANEL_HEIGHT * sizeof(uint16_t),
                            ESP_CACHE_MSYNC_FLAG_DIR_C2M);
        }
        first = 0;
        last = TAN_PANEL_HEIGHT;
        g_dirty_border[g_back] = 0;
    } else if (tan_place_direct(&g_place)) {
        first = g_place.row + todo->x0;
        last = g_place.row + todo->x1;
    } else {
        first = g_place.row;
        last = g_place.row + g_place.shown_width;
    }

    memset(g_parts_us, 0, sizeof(g_parts_us));
    pixels_out = (int64_t)(todo->x1 - todo->x0) * (todo->y1 - todo->y0);
    if (tan_place_direct(&g_place) && todo->y1 - todo->y0 <= TAN_FEW_ROWS) {
        way = WAY_FEW;
        convert(pixels, todo);
    } else if (g_strip[0] != NULL && tan_place_strips(&g_place)
               && strips_out(pixels, todo->x0 & ~(TAN_STRIP - 1), (todo->x1 + TAN_STRIP - 1) & ~(TAN_STRIP - 1))) {
        way = WAY_STRIPS;
        /* The flip writes the cache back, and the CPU wrote nothing here: one row is enough for it. */
        last = first + 1;
    } else {
        int64_t at = esp_timer_get_time();
        int needs_copy = g_always_copy || !ta_frames_screen_spare();

        way = WAY_DIRECT;
        if (!needs_copy) {
            /* The windowed frame had one. In a match that memory is worth more to the game. */
            copy_free();
        }
        /* Without memory for the copy the lock is held until the end: the game then waits. */
        if (needs_copy && copy_picture(pixels)) {
            way = WAY_COPY;
            pixels = g_copy;
            ta_frames_screen_unlock();
            unlocked = esp_timer_get_time();
            locked = 0;
            at = part_took(PART_COPY, at);
        }
        if (tan_place_direct(&g_place)) {
            convert(pixels, todo);
        } else {
            tan_convert_any(g_panel[g_back], pixels, &g_place, g_colours);
        }
        part_took(PART_CONVERT, at);
    }
    if (locked) {
        ta_frames_screen_unlock();
        unlocked = esp_timer_get_time();
    }
    *todo = (struct part){ 0, 0, 0, 0 };
    panel_flip(first, last);
    ta_frames_count_present();
    stats(way, pixels_out, waited, start - asked, unlocked - start, esp_timer_get_time() - start);
}

/* ---- The message box ----------------------------------------------------- */

enum { MESSAGE_NONE, MESSAGE_ASKED, MESSAGE_SHOWN };

static pthread_mutex_t g_message_lock = PTHREAD_MUTEX_INITIALIZER;
static atomic_int g_message;
static char g_message_title[128];
static char g_message_text[1536];

/* Breaks the text into lines of at most `columns` characters. The panel's font has no Windows-1252 characters. */
static void message_copy(char *out, size_t size, const char *in, int columns)
{
    size_t n = 0;
    size_t space = 0;           /* where the line can break, plus one */
    int column = 0;

    for (; in != NULL && *in != 0 && n + 1 < size; in++) {
        unsigned char c = (unsigned char)*in;

        if (c == '\r') {
            continue;
        }
        if (c == '\n') {
            column = 0;
            space = 0;
            out[n++] = '\n';
            continue;
        }
        out[n++] = c == '\t' ? ' ' : c >= 0x20 && c < 0x7f ? (char)c : '?';
        column++;
        if (c == ' ') {
            space = n;
        }
        if (column >= columns) {
            if (space != 0) {
                out[space - 1] = '\n';
                column = (int)(n - space);
            } else if (n + 1 < size) {
                out[n++] = '\n';
                column = 0;
            }
            space = 0;
        }
    }
    out[n] = 0;
}

static void message_draw(void)
{
    pax_buf_t buf = { 0 };

    panel_wait_free();
    pax_buf_init(&buf, g_panel[g_back], TAN_PANEL_WIDTH, TAN_PANEL_HEIGHT, PAX_BUF_16_565RGB);
    pax_buf_reversed(&buf, false);
    pax_buf_set_orientation(&buf, PAX_O_ROT_CW);
    pax_background(&buf, 0xFF101418);
    pax_simple_rect(&buf, 0xFF406080, 24, 24, 752, 48);
    pax_draw_text(&buf, 0xFFFFFFFF, pax_font_sky_mono, 24, 40, 36, g_message_title);
    pax_draw_text(&buf, 0xFFFFFFFF, pax_font_sky_mono, 16, 40, 96, g_message_text);
    pax_draw_text(&buf, 0xFFA0A0A0, pax_font_sky_mono, 16, 40, 440, "Press any key to go on");
    pax_buf_destroy(&buf);
    /* Neither buffer has the game's picture at its place after this. */
    g_dirty_border[0] = 1;
    g_dirty_border[1] = 1;
    panel_flip(0, TAN_PANEL_HEIGHT);
}

void host_message(void *owner, const char *title, const char *text, unsigned int style)
{
    (void)owner;
    (void)style;
    ta_log("message box \"%s\": %s", title != NULL ? title : "", text != NULL ? text : "");
    if (g_no_dialog || g_scan == NULL || atomic_load(&g_down) || xTaskGetCurrentTaskHandle() == g_scan) {
        /* Answered as a click on OK. */
        return;
    }
    pthread_mutex_lock(&g_message_lock);
    message_copy(g_message_title, sizeof(g_message_title), title, 44);
    message_copy(g_message_text, sizeof(g_message_text), text, 72);
    atomic_store(&g_message, MESSAGE_ASKED);
    xTaskNotifyGive(g_scan);
    tan_input_wait_key();
    atomic_store(&g_message, MESSAGE_NONE);
    pthread_mutex_unlock(&g_message_lock);
    ta_frames_touch();
    ta_video_poke();
}

void host_alert(void)
{
    ta_log("alert: the game asked for the error sound");
}

/* ---- The scan task ------------------------------------------------------- */

static void scan_main(void *unused)
{
    (void)unused;
    strips_open();
    while (!atomic_load(&g_down)) {
        int asked = MESSAGE_ASKED;

        /* The time limit is for a wake-up that came while a picture was on its way. */
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100));
        if (atomic_load(&g_down)) {
            break;
        }
        if (atomic_compare_exchange_strong(&g_message, &asked, MESSAGE_SHOWN)) {
            message_draw();
        }
        if (atomic_load(&g_message) == MESSAGE_NONE && ta_frames_changed()) {
            scan_out();
        }
    }
    g_scan = NULL;
    /* Not deleted: another thread may be about to notify this task. */
    vTaskSuspend(NULL);
}

void ta_video_poke(void)
{
    TaskHandle_t scan = g_scan;

    if (scan != NULL && !atomic_load(&g_down)) {
        xTaskNotifyGive(scan);
    }
}

void ta_video_warp(int x, int y)
{
    /* tan_input.c moves the pointer from where host_cursor_get() says it is. */
    (void)x;
    (void)y;
}

/* ---- The pump ------------------------------------------------------------ */

static void main_tick(void)
{
    static int64_t breathed_us;
    int64_t now = esp_timer_get_time();

    if (ta_service_exit_due() && ta_service_claim_exit()) {
        ta_log("pres: TA_EXIT_AFTER_MS: the game did not end, exit now");
        ta_rt_exit(0);
    }
    /* Ends the program here after the power button. */
    tan_progress();
    if (now - breathed_us >= BREATHE_US) {
        breathed_us = now;
        vTaskDelay(1);
    }
}

void ta_pres_poll(void)
{
    if (on_main()) {
        main_tick();
    }
}

int host_pump_events(int wait)
{
    /* The input task queues the platform's events by itself. */
    if (!on_main()) {
        /* Another thread has no messages. It must not spin either. */
        if (wait) {
            vTaskDelay(1);
        }
        return !ta_ev_take_quit();
    }
    for (;;) {
        ta_ev_flush_posted();
        tan_input_pumped();
        main_tick();
        if (ta_ev_take_quit()) {
            return 0;
        }
        if (!wait || ta_ev_pending()) {
            return 1;
        }
        vTaskDelay(1);
    }
}

/* ---- Window -------------------------------------------------------------- */

void *host_window_open(const char *title, int width, int height, int fullscreen)
{
    /* The game's full-screen flag selects how it draws. The panel is always the whole screen. */
    (void)fullscreen;
    if (!g_inited) {
        ta_pres_init();
    }
    if (!on_main() || width <= 0 || height <= 0) {
        ta_log("pres: host_window_open refused (not the main thread, or no size)");
        return NULL;
    }
    if (!g_window_open) {
        g_window_open = 1;
        ta_ev_window_opened(width, height);
        ta_frames_touch();
        ta_log("pres: window \"%s\" %dx%d", title != NULL ? title : "", width, height);
    }
    return &g_window;
}

void host_window_close(void)
{
    g_window_open = 0;
    ta_ev_window_closed();
}

int host_window_has_focus(void)
{
    return ta_ev_focused();
}

void host_window_place(int x, int y, int width, int height)
{
    (void)x;
    (void)y;
    host_window_resize(width, height);
}

void host_window_resize(int width, int height)
{
    /* The picture's own size counts. */
    (void)width;
    (void)height;
    ta_frames_touch();
    ta_video_poke();
}

void host_window_raise(void)
{
}

void host_window_set_topmost(int on)
{
    (void)on;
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

/* ---- Start and end ------------------------------------------------------- */

void ta_pres_init(void)
{
    const char *value;
    TaskHandle_t scan = NULL;

    if (g_inited) {
        return;
    }
    g_main = xTaskGetCurrentTaskHandle();
    (void)ta_pres_us();
    value = getenv("TA_NO_DIALOG");
    g_no_dialog = value != NULL && *value != 0 && strcmp(value, "0") != 0;
    value = getenv("TA_COPY");
    g_always_copy = value != NULL && *value != 0 && strcmp(value, "0") != 0;
    ta_frames_set_desktop(TAN_PANEL_HEIGHT, TAN_PANEL_WIDTH);
    if (panel_open()) {
        if (xTaskCreatePinnedToCore(scan_main, "ta-scan", SCAN_STACK, NULL, SCAN_PRIORITY, &scan, SCAN_CORE) == pdPASS) {
            g_scan = scan;
        } else {
            ta_log("pres: no memory for the scan task: no picture");
        }
    }
    g_inited = 1;
    tan_input_start();
    ta_service_start();
}

/* Asks the scan task to stop and waits for it, at most half a second. */
static void scan_stop(void)
{
    TaskHandle_t scan = g_scan;
    int i;

    if (scan != NULL) {
        xTaskNotifyGive(scan);
    }
    for (i = 0; i < 50 && g_scan != NULL; i++) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

void tan_video_quiet(void)
{
    atomic_store(&g_down, 1);
    ta_audio_device_close();
    scan_stop();
}

void ta_pres_shutdown(void)
{

    if (!g_inited || atomic_exchange(&g_down, 1)) {
        return;
    }
    ta_service_stop();
    /* A restart while the codec plays or the panel's memory is written can leave the badge on a light-blue screen. */
    ta_audio_device_close();
    tan_input_stop();
    scan_stop();
}
