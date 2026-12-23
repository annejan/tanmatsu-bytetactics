/* SPDX-License-Identifier: MIT */
/*
 * Runs the scan-out of tan_video.c on the PC, with the real ta_frames.c and a
 * stand-in for the badge, and compares each picture on the "panel" with the
 * game's picture, pixel by pixel.
 *
 * The stand-in keeps the panel's memory twice: as the CPU sees it through the
 * cache, and as the panel sees it. A CPU write gets to the panel only when
 * the cache is written back, and a DMA write to memory that has such a write
 * waiting is an error. The DMA does its jobs late, so a strip that is
 * filled again too early shows as a wrong picture.
 */
#include "badge/badge.h"

#include "../tan_video.c"

#include <stdarg.h>
#include <stdio.h>

#define PIXELS (TAN_PANEL_WIDTH * TAN_PANEL_HEIGHT)
#define JOBS 4

struct semaphore {
    int count;
    int most;
};

static _Alignas(128) uint16_t g_seen_by_cpu[2][PIXELS];
static uint16_t g_seen_by_panel[2][PIXELS];
static int g_shown = -1;
static int g_bad;
static int64_t g_clock;

static struct {
    void *dst;
    void *src;
    size_t n;
    async_memcpy_isr_cb_t cb;
} g_jobs[JOBS];
static int g_job_count;
static int g_dma_absent, g_dma_refuse_at, g_dma_hang_at, g_dma_calls, g_no_internal, g_no_copy;
static unsigned g_way_seen[WAYS];

static void check(int good, const char *what)
{
    if (!good && g_bad++ < 10) {
        printf("BAD: %s\n", what);
    }
}

/* ---- The badge ----------------------------------------------------------- */

static void cache_write_back(const void *addr, size_t size)
{
    size_t at = (size_t)((const uint8_t *)addr - (const uint8_t *)g_seen_by_cpu);

    check(at + size <= sizeof(g_seen_by_cpu), "write-back inside the panel's memory");
    memcpy((uint8_t *)g_seen_by_panel + at, addr, size);
}

static void dma_do_one(void)
{
    size_t at = (size_t)((uint8_t *)g_jobs[0].dst - (uint8_t *)g_seen_by_cpu);
    async_memcpy_isr_cb_t cb = g_jobs[0].cb;

    memcpy(g_jobs[0].dst, g_jobs[0].src, g_jobs[0].n);
    memcpy((uint8_t *)g_seen_by_panel + at, g_jobs[0].src, g_jobs[0].n);
    memmove(&g_jobs[0], &g_jobs[1], sizeof(g_jobs[0]) * (JOBS - 1));
    g_job_count--;
    cb(NULL, NULL, NULL);
}

esp_err_t esp_async_memcpy_install_gdma_axi(const async_memcpy_config_t *config, async_memcpy_handle_t *mcp)
{
    (void)mcp;
    check(config->backlog >= 3, "room for the DMA's jobs");
    return g_dma_absent ? ESP_FAIL : ESP_OK;
}

esp_err_t esp_async_memcpy(async_memcpy_handle_t mcp, void *dst, void *src, size_t n, async_memcpy_isr_cb_t cb, void *arg)
{
    size_t at = (size_t)((uint8_t *)dst - (uint8_t *)g_seen_by_cpu);

    (void)mcp;
    (void)arg;
    if (++g_dma_calls == g_dma_refuse_at) {
        return ESP_FAIL;
    }
    check(at % 128 == 0 && n % 128 == 0 && (uintptr_t)src % 128 == 0, "the DMA gets whole cache lines");
    check(at + n <= sizeof(g_seen_by_cpu) && (at < sizeof(g_seen_by_cpu[0])) == (at + n <= sizeof(g_seen_by_cpu[0])),
          "the DMA writes inside one panel buffer");
    check(at / sizeof(g_seen_by_cpu[0]) != (size_t)g_shown, "the DMA does not write what is on screen");
    check(memcmp(dst, (uint8_t *)g_seen_by_panel + at, n) == 0, "no CPU write waits in the cache where the DMA writes");
    check(g_job_count < JOBS, "not too many jobs");
    g_jobs[g_job_count].dst = dst;
    g_jobs[g_job_count].src = src;
    g_jobs[g_job_count].n = n;
    g_jobs[g_job_count++].cb = cb;
    return ESP_OK;
}

esp_err_t esp_cache_msync(void *addr, size_t size, int flags)
{
    (void)flags;
    cache_write_back(addr, size);
    return ESP_OK;
}

SemaphoreHandle_t xSemaphoreCreateCounting(unsigned most, unsigned first)
{
    SemaphoreHandle_t s = malloc(sizeof(*s));

    s->count = (int)first;
    s->most = (int)most;
    return s;
}

BaseType_t xSemaphoreTake(SemaphoreHandle_t s, TickType_t ticks)
{
    (void)ticks;
    if (s->count == 0 && g_job_count > 0 && !(g_dma_hang_at != 0 && g_dma_calls >= g_dma_hang_at)) {
        dma_do_one();
    }
    if (s->count == 0) {
        return pdFALSE;
    }
    s->count--;
    return pdTRUE;
}

BaseType_t xSemaphoreGive(SemaphoreHandle_t s)
{
    check(s->count < s->most, "a strip is not given back twice");
    s->count++;
    return pdTRUE;
}

BaseType_t xSemaphoreGiveFromISR(SemaphoreHandle_t s, BaseType_t *woken)
{
    *woken = pdFALSE;
    return xSemaphoreGive(s);
}

void vSemaphoreDelete(SemaphoreHandle_t s)
{
    free(s);
}

void *heap_caps_aligned_alloc(size_t alignment, size_t size, uint32_t caps)
{
    if ((caps & MALLOC_CAP_INTERNAL ? g_no_internal : g_no_copy) != 0) {
        return NULL;
    }
    return aligned_alloc(alignment, (size + alignment - 1) / alignment * alignment);
}

void heap_caps_free(void *p)
{
    free(p);
}

esp_err_t bsp_display_get_parameters(size_t *width, size_t *height, bsp_display_color_format_t *format,
                                     bsp_display_endianness_t *endian)
{
    *width = TAN_PANEL_WIDTH;
    *height = TAN_PANEL_HEIGHT;
    *format = BSP_DISPLAY_COLOR_FORMAT_16_565RGB;
    *endian = BSP_DISPLAY_ENDIAN_LITTLE;
    return ESP_OK;
}

int bsp_display_get_default_rotation(void)
{
    return BSP_DISPLAY_ROTATION_270;
}

esp_err_t bsp_display_get_panel(esp_lcd_panel_handle_t *panel)
{
    *panel = (esp_lcd_panel_handle_t)g_seen_by_cpu;
    return ESP_OK;
}

esp_err_t esp_lcd_dpi_panel_get_frame_buffer(esp_lcd_panel_handle_t panel, uint32_t count, void **fb0, ...)
{
    va_list args;

    (void)panel;
    *fb0 = g_seen_by_cpu[0];
    if (count > 1) {
        va_start(args, fb0);
        *va_arg(args, void **) = g_seen_by_cpu[1];
        va_end(args);
    }
    return ESP_OK;
}

esp_err_t bsp_display_blit(size_t x0, size_t y0, size_t x1, size_t y1, const void *buffer)
{
    size_t at = (size_t)((const uint8_t *)buffer - (const uint8_t *)g_seen_by_cpu);

    check(g_job_count == 0 || g_dma_hang_at != 0, "the DMA is done before the flip");
    check(x0 == 0 && x1 == TAN_PANEL_WIDTH && y0 <= y1 && y1 <= TAN_PANEL_HEIGHT, "the flip's rows");
    g_shown = at >= sizeof(g_seen_by_cpu[0]);
    cache_write_back(g_seen_by_cpu[g_shown] + y0 * TAN_PANEL_WIDTH, (y1 - y0) * TAN_PANEL_WIDTH * 2);
    return ESP_OK;
}

esp_err_t bsp_display_wait(uint32_t ms)
{
    (void)ms;
    return ESP_OK;
}

bool tpk_panel_refresh_wait(uint32_t ms)
{
    (void)ms;
    return true;
}

void tpk_panel_refresh_clear(void)
{
}

void pax_buf_init(pax_buf_t *buf, void *pixels, int width, int height, int type)
{
    (void)width;
    (void)height;
    (void)type;
    buf->pixels = pixels;
}

void pax_background(pax_buf_t *buf, uint32_t colour)
{
    memset(buf->pixels, (int)(colour & 0xff), PIXELS * 2);
}

int64_t esp_timer_get_time(void)
{
    return g_clock += 100;
}

/* ---- The rest of the port, not used here --------------------------------- */

TaskHandle_t xTaskGetCurrentTaskHandle(void) { return NULL; }
BaseType_t xTaskCreatePinnedToCore(void (*code)(void *), const char *name, unsigned stack, void *arg, int priority,
                                   TaskHandle_t *task, int core)
{
    (void)code, (void)name, (void)stack, (void)arg, (void)priority, (void)task, (void)core;
    return pdFALSE;
}
void vTaskDelay(TickType_t ticks) { (void)ticks; }
void vTaskSuspend(TaskHandle_t task) { (void)task; }
uint32_t ulTaskNotifyTake(BaseType_t clear, TickType_t ticks) { (void)clear, (void)ticks; return 0; }
void xTaskNotifyGive(TaskHandle_t task) { (void)task; }
unsigned uxTaskGetStackHighWaterMark(TaskHandle_t task) { (void)task; return 0; }
void ta_audio_device_close(void) { }
void ta_ev_window_opened(int w, int h) { (void)w, (void)h; }
void ta_ev_window_closed(void) { }
int ta_ev_focused(void) { return 1; }
void ta_ev_flush_posted(void) { }
int ta_ev_take_quit(void) { return 0; }
int ta_ev_pending(void) { return 0; }
void ta_service_start(void) { }
void ta_service_stop(void) { }
int ta_service_exit_due(void) { return 0; }
int ta_service_claim_exit(void) { return 0; }
uint64_t ta_pres_us(void) { return 0; }
void ta_rt_exit(int code) { exit(code); }
void tan_input_start(void) { }
void tan_input_stop(void) { }
void tan_input_pumped(void) { }
void tan_input_wait_key(void) { }
void tan_progress(void) { }
void ta_log(const char *fmt, ...)
{
    va_list args;

    if (strstr(fmt, "stack free") != NULL) {
        return;
    }
    va_start(args, fmt);
    vprintf(fmt, args);
    va_end(args);
    printf("\n");
}

/* ---- The test ------------------------------------------------------------ */

/* The buffer on screen against the game's picture, by the rule and not by the converters. */
static void compare(void)
{
    static uint16_t want[PIXELS];
    const unsigned char *pixels;
    const uint32_t *colours;
    struct tan_place p;
    int width, height, x, y;

    memset(want, 0, sizeof(want));
    ta_frames_screen_lock(&pixels, &width, &height, &colours, 0);
    tan_place_for(&p, width, height);
    for (y = 0; y < p.shown_height; y++) {
        for (x = 0; x < p.shown_width; x++) {
            int from = y * height / p.shown_height * width + x * width / p.shown_width;

            want[(p.row + x) * TAN_PANEL_WIDTH + p.column + p.shown_height - 1 - y] = tan_rgb565(colours[pixels[from]]);
        }
    }
    ta_frames_screen_unlock();
    check(g_shown >= 0 && memcmp(want, g_seen_by_panel[g_shown], sizeof(want)) == 0, "the panel shows the game's picture");
}

static void show(void)
{
    unsigned before[WAYS];
    int i;

    if (!ta_frames_changed()) {
        return;
    }
    memcpy(before, g_stats.pictures, sizeof(before));
    scan_out();
    for (i = 0; i < WAYS; i++) {
        g_way_seen[i] += g_stats.pictures[i] != before[i];
    }
    compare();
}

static void draw(int x, int y, int w, int h)
{
    struct host_frame f;
    int i, j, colour = rand();

    host_frame_lock(HOST_FRAME_BACK, &f);
    for (j = y; j < y + h && j < (int)f.height; j++) {
        for (i = x; i < x + w && i < (int)f.width; i++) {
            ((unsigned char *)f.pixels)[j * (int)f.pitch + i] = (unsigned char)(colour + i * j);
        }
    }
    host_frame_unlock(HOST_FRAME_BACK);
}

static void mode(int width, int height)
{
    unsigned char palette[1024];
    int i;

    for (i = 0; i < 1024; i++) {
        palette[i] = (unsigned char)rand();
    }
    check(host_display_mode_set(width, height, HOST_DISPLAY_WINDOWED, palette) == HOST_DISPLAY_OK, "a mode");
}

static void play(int steps)
{
    static const int sizes[][2] = { { 640, 480 }, { 800, 480 }, { 640, 480 }, { 320, 200 }, { 1024, 768 } };
    unsigned char palette[1024];
    int i, k;

    for (i = 0; i < steps; i++) {
        int width, height;

        if (i % 60 == 0) {
            k = i / 60 % 5;
            mode(sizes[k][0], sizes[k][1]);
        }
        ta_frames_screen_size(&width, &height);
        k = rand() % 100;
        if (k < 40) {
            /* The cursor thread. */
            int x = rand() % width, y = rand() % height;

            draw(x, y, 32, 32);
            host_frame_present_rect(x, y, 32, 32);
        } else if (k < 60) {
            draw(0, rand() % height, width, 1 + rand() % 60);
            host_frame_present(0);
        } else if (k < 90) {
            draw(0, 0, width, height);
            host_frame_present(0);
        } else if (k < 95) {
            for (k = 0; k < 1024; k++) {
                palette[k] = (unsigned char)rand();
            }
            host_palette_set(0, 256, palette);
        } else {
            message_draw();
            ta_frames_touch();
        }
        /* Not after every change: the panel is slower than the game. */
        if (rand() % 3 != 0) {
            show();
        }
    }
}

/* One start of the app, in the state that the flags describe. */
static void run(const char *name, int steps)
{
    int i;

    printf("-- %s\n", name);
    /* The memory of the run before stays with the DMA when that failed. */
    for (i = 0; i < STRIPS; i++) {
        g_strip[i] = NULL;
    }
    free(g_copy);
    g_copy = NULL;
    g_copy_size = 0;
    g_job_count = 0;
    g_dma_calls = 0;
    g_shown = -1;
    memset(g_way_seen, 0, sizeof(g_way_seen));
    memset(&g_stats, 0, sizeof(g_stats));
    memset(&g_place, 0, sizeof(g_place));
    memset(g_todo, 0, sizeof(g_todo));
    memset(g_seen_by_cpu, 0x55, sizeof(g_seen_by_cpu));
    memset(g_seen_by_panel, 0x55, sizeof(g_seen_by_panel));
    check(panel_open(), "the panel opens");
    strips_open();
    play(steps);
    printf("   pictures: %u with few rows, %u in strips, %u copied\n", g_way_seen[WAY_FEW], g_way_seen[WAY_STRIPS],
           g_way_seen[WAY_COPY]);
}

int main(void)
{
    run("strips", 1500);
    check(g_way_seen[WAY_STRIPS] > 100 && g_way_seen[WAY_FEW] > 20 && g_way_seen[WAY_COPY] > 10, "every way is used");
    g_dma_refuse_at = 1000;
    run("the DMA refuses a job", 400);
    check(g_way_seen[WAY_STRIPS] > 5 && g_way_seen[WAY_COPY] > 20 && g_strip[0] == NULL, "it goes on without strips");
    g_dma_refuse_at = 0;
    g_dma_hang_at = 777;
    run("the DMA stops", 400);
    check(g_way_seen[WAY_STRIPS] > 5 && g_way_seen[WAY_COPY] > 20 && g_strip[0] == NULL, "it goes on without strips");
    g_dma_hang_at = 0;
    g_dma_absent = 1;
    run("no DMA channel", 300);
    g_dma_absent = 0;
    g_no_internal = 1;
    run("no internal memory", 300);
    check(g_way_seen[WAY_STRIPS] == 0, "no strips without memory");
    g_no_copy = 1;
    run("no memory at all", 300);
    printf("%s\n", g_bad == 0 ? "VIDEO TEST OK" : "VIDEO TEST FAILED");
    return g_bad != 0;
}
