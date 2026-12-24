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
 *
 * Then the benchmark (tan_bench.c), with a stand-in for the PPA too: every
 * case must run and give the right picture. Its times mean nothing here.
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
/* The game's full-screen display, with calls like those in its code; without it the windowed frame. */
static int g_full;
static unsigned char g_surface[1024 * 768];

/* The benchmark. Its jobs for the PPA wait like those for the DMA. */
static int g_bench, g_bench_lines, g_bench_wrong;
static struct {
    int turn;
    ppa_blend_oper_config_t blend;
    ppa_srm_oper_config_t srm;
} g_ppa_jobs[2];
static int g_ppa_count;
static ppa_event_callbacks_t g_ppa_done;
static const uint32_t *g_clut;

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
    static int one;

    *mcp = (async_memcpy_handle_t)(void *)&one;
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
    check(g_bench || at / sizeof(g_seen_by_cpu[0]) != (size_t)g_shown, "the DMA does not write what is on screen");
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

esp_err_t esp_async_memcpy_uninstall(async_memcpy_handle_t mcp)
{
    (void)mcp;
    check(g_job_count == 0, "the DMA has no job at the end");
    return ESP_OK;
}

esp_err_t ppa_register_client(const ppa_client_config_t *config, ppa_client_handle_t *client)
{
    static int one;

    (void)config;
    *client = (ppa_client_handle_t)(void *)&one;
    return ESP_OK;
}

esp_err_t ppa_unregister_client(ppa_client_handle_t client)
{
    (void)client;
    check(g_ppa_count == 0, "the PPA has no job at the end");
    return ESP_OK;
}

esp_err_t ppa_client_register_event_callbacks(ppa_client_handle_t client, const ppa_event_callbacks_t *cbs)
{
    (void)client;
    g_ppa_done = *cbs;
    return ESP_OK;
}

void ppa_blend_set_l8_clut(const uint32_t *clut)
{
    g_clut = clut;
}

/* The output of the PPA: what the CPU has in the cache of it is dropped, so nothing may wait there. */
static void ppa_out(const ppa_out_pic_blk_config_t *out)
{
    const size_t bytes = (size_t)out->pic_w * out->pic_h * 2;

    check((uintptr_t)out->buffer % 128 == 0 && out->buffer_size % 128 == 0 && bytes <= out->buffer_size,
          "the PPA's output is whole cache lines");
    if ((uint8_t *)out->buffer >= (uint8_t *)g_seen_by_cpu && (uint8_t *)out->buffer < (uint8_t *)(g_seen_by_cpu + 2)) {
        check(memcmp(out->buffer, (uint8_t *)g_seen_by_panel + ((uint8_t *)out->buffer - (uint8_t *)g_seen_by_cpu),
                     bytes) == 0,
              "no CPU write waits in the cache where the PPA writes");
    }
}

esp_err_t ppa_do_blend(ppa_client_handle_t client, const ppa_blend_oper_config_t *config)
{
    (void)client;
    check(g_ppa_count < 2 && g_clut != NULL, "room for a job of the PPA");
    check(config->in_fg.buffer == config->in_bg.buffer && config->in_fg.block_w <= config->out.pic_w
              && config->out.block_offset_y + config->in_fg.block_h <= config->out.pic_h,
          "the PPA's block fits");
    if (g_ppa_count == 0) {
        ppa_out(&config->out);
    }
    g_ppa_jobs[g_ppa_count].turn = 0;
    g_ppa_jobs[g_ppa_count++].blend = *config;
    return ESP_OK;
}

esp_err_t ppa_do_scale_rotate_mirror(ppa_client_handle_t client, const ppa_srm_oper_config_t *config)
{
    (void)client;
    check(g_ppa_count < 2 && config->rotation_angle == PPA_SRM_ROTATION_ANGLE_270, "a turn by the PPA");
    ppa_out(&config->out);
    g_ppa_jobs[g_ppa_count].turn = 1;
    g_ppa_jobs[g_ppa_count++].srm = *config;
    return ESP_OK;
}

static void ppa_do_one(void)
{
    const ppa_in_pic_blk_config_t *in = g_ppa_jobs[0].turn ? &g_ppa_jobs[0].srm.in : &g_ppa_jobs[0].blend.in_fg;
    const ppa_out_pic_blk_config_t *out = g_ppa_jobs[0].turn ? &g_ppa_jobs[0].srm.out : &g_ppa_jobs[0].blend.out;
    uint16_t *to = out->buffer;
    uint32_t x, y;

    for (y = 0; y < in->block_h; y++) {
        for (x = 0; x < in->block_w; x++) {
            if (g_ppa_jobs[0].turn) {
                to[x * out->pic_w + out->pic_w - 1 - y] = ((const uint16_t *)in->buffer)[y * in->pic_w + x];
            } else {
                to[(out->block_offset_y + y) * out->pic_w + x]
                    = tan_rgb565(g_clut[((const uint8_t *)in->buffer)[y * in->pic_w + x]]);
            }
        }
    }
    if ((uint8_t *)to >= (uint8_t *)g_seen_by_cpu && (uint8_t *)to < (uint8_t *)(g_seen_by_cpu + 2)) {
        cache_write_back(to, (size_t)out->pic_w * out->pic_h * 2);
    }
    g_ppa_jobs[0] = g_ppa_jobs[1];
    g_ppa_count--;
    g_ppa_done.on_trans_done(NULL, NULL, NULL);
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
    } else if (s->count == 0 && g_ppa_count > 0) {
        ppa_do_one();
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
    (void)stack, (void)priority, (void)task, (void)core;
    if (strcmp(name, "ta-bench") == 0) {
        code(arg);
        return pdPASS;
    }
    /* The other core's traffic would never return. It is not in this test. */
    return strcmp(name, "ta-traffic") == 0 ? pdPASS : pdFALSE;
}
void vTaskDelete(TaskHandle_t task) { (void)task; }
void tpk_sdlog_flush(void) { }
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
    char line[1024];
    va_list args;

    if (strstr(fmt, "stack free") != NULL || strstr(fmt, "panel parts") != NULL) {
        return;
    }
    g_bench_lines += strstr(fmt, "with traffic") != NULL;
    va_start(args, fmt);
    vsnprintf(line, sizeof(line), fmt, args);
    va_end(args);
    g_bench_wrong += strstr(line, "WRONG") != NULL || strstr(line, "not done") != NULL || strstr(line, "left out") != NULL
        || strstr(line, "lost") != NULL;
    if (!g_bench || strstr(fmt, "with traffic") == NULL || strstr(line, "WRONG") != NULL) {
        printf("%s\n", line);
    }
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

/* The same with the full-screen display: the game draws in its own surface, and FlipScreen() copies all of it. */
static void full_picture(int width, int height, int y, int h)
{
    struct host_frame f;
    int i, colour = rand();

    for (i = y * width; i < (y + h) * width && i < width * height; i++) {
        g_surface[i] = (unsigned char)(colour + i * 7 + i / width);
    }
    check(ta_frame_next(&f) == HOST_FRAME_OK && (int)f.pitch == width, "a frame for the next picture");
    memcpy(f.pixels, g_surface, (size_t)width * (size_t)height);
    ta_frame_show();
}

static void full_cursor(int x, int y)
{
    static unsigned char arrow[32 * 32];
    struct host_frame f;

    memset(arrow, rand(), sizeof(arrow));
    ta_frame_front_wait();
    check(ta_frame_front_free() && host_frame_lock(HOST_FRAME_FRONT, &f) == HOST_FRAME_OK, "the cursor gets the frame");
    ta_frame_front_put(arrow, 32, 32, 32, x, y);
    host_frame_unlock(HOST_FRAME_FRONT);
}

static void mode(int width, int height)
{
    unsigned char palette[1024];
    int i;

    for (i = 0; i < 1024; i++) {
        palette[i] = (unsigned char)rand();
    }
    if (g_full) {
        /* The calls of SetFullScreen(). The scan-out can come between them, when no display is set up. */
        int old_width, old_height;

        host_display_close();
        host_window_resize(width, height);
        ta_frames_screen_size(&old_width, &old_height);
        if (old_width > 0) {
            show();
        }
    }
    check(host_display_mode_set(width, height, g_full ? 0 : HOST_DISPLAY_WINDOWED, palette) == HOST_DISPLAY_OK, "a mode");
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

            if (g_full) {
                full_cursor(x, y);
            } else {
                draw(x, y, 32, 32);
                host_frame_present_rect(x, y, 32, 32);
            }
        } else if (k < 90 && g_full) {
            full_picture(width, height, k < 60 ? rand() % height : 0, k < 60 ? 1 + rand() % 60 : height);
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
    printf("   pictures: %u with few rows, %u in strips, %u copied, %u direct\n", g_way_seen[WAY_FEW],
           g_way_seen[WAY_STRIPS], g_way_seen[WAY_COPY], g_way_seen[WAY_DIRECT]);
}

int main(void)
{
    g_full = 1;
    run("the default", 1500);
    check(g_way_seen[WAY_STRIPS] == 0 && g_way_seen[WAY_FEW] > 20 && g_way_seen[WAY_COPY] == 0
              && g_way_seen[WAY_DIRECT] > 100,
          "directly by default");
    check(g_copy == NULL, "no memory for a copy, also not while the size of the picture changes");
    g_always_copy = 1;
    run("TA_COPY=1", 1500);
    check(g_way_seen[WAY_COPY] > 100 && g_way_seen[WAY_DIRECT] == 0, "always the copy");
    g_always_copy = 0;
    setenv("TA_STRIPS", "1", 1);
    run("strips", 1500);
    check(g_way_seen[WAY_STRIPS] > 100 && g_way_seen[WAY_FEW] > 20 && g_way_seen[WAY_DIRECT] > 10, "every way is used");
    unsetenv("TA_STRIPS");
    g_full = 0;
    run("windowed", 1500);
    check(g_way_seen[WAY_COPY] > 100 && g_way_seen[WAY_DIRECT] == 0, "the copy where the game would wait");
    check(g_copy != NULL, "the windowed frame has a copy");
    g_full = 1;
    mode(640, 480);
    show();
    full_picture(640, 480, 0, 480);
    show();
    check(g_copy == NULL, "the full-screen display gives the memory of the copy back");
    g_full = 0;
    setenv("TA_STRIPS", "1", 1);
    run("windowed, strips", 1500);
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
    check(g_way_seen[WAY_COPY] == 0 && g_way_seen[WAY_DIRECT] > 20, "directly without memory for a copy");
    g_no_internal = g_no_copy = 0;
    printf("-- the benchmark\n");
    g_bench = 1;
    memset(g_seen_by_cpu, 0, sizeof(g_seen_by_cpu));
    memset(g_seen_by_panel, 0, sizeof(g_seen_by_panel));
    g_job_count = 0;
    tan_bench();
    printf("   %d cases\n", g_bench_lines);
    check(g_bench_lines == 26 && g_bench_wrong == 0 && g_shown == 0, "every case of the benchmark is done and right");
    printf("%s\n", g_bad == 0 ? "VIDEO TEST OK" : "VIDEO TEST FAILED");
    return g_bad != 0;
}
