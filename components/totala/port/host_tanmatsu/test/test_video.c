/* SPDX-License-Identifier: MIT */
/*
 * Runs the scan-out of tan_video.c on the PC, with the real ta_frames.c and a
 * stand-in for the badge, and compares each picture on the "panel" with the
 * game's picture, pixel by pixel.
 *
 * The stand-in keeps the panel's memory twice: as the CPU sees it through the
 * cache, and as the panel sees it. A CPU write gets to the panel only when
 * the cache is written back, and a write of the PPA or the DMA to memory that
 * has such a write waiting is an error. The PPA does its jobs late, so a strip
 * that is filled again too early shows as a wrong picture. It has the colours
 * of the last ppa_blend_set_l8_clut(), and not what the table became later.
 *
 * Then the benchmark (tan_bench.c): every case must run and give the right
 * picture. Its times mean nothing here.
 */
#include "badge/badge.h"

/* The scan-out must give the picture back while the PPA still works. */
#include "../../host_sdl/ta_pres.h"
static void unlock_seen(void);
#define ta_frames_screen_unlock unlock_seen
#include "../tan_video.c"
#undef ta_frames_screen_unlock

#include <stdarg.h>
#include <stdio.h>
#include <sys/wait.h>
#include <unistd.h>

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
static int g_no_internal, g_no_copy;
static unsigned g_way_seen[WAYS];
/* The game's full-screen display, with calls like those in its code; without it the windowed frame. */
static int g_full;
static unsigned char g_surface[1024 * 768];

static int g_bench, g_bench_lines, g_bench_wrong;

/* The PPA. All its clients share one row of jobs, as in the driver. */
struct ppa_client_t {
    bool (*done)(ppa_client_handle_t client, ppa_event_data_t *event, void *user);
    int jobs;
    int most;
};
static struct {
    ppa_client_handle_t client;
    int turn;
    ppa_blend_oper_config_t blend;
    ppa_srm_oper_config_t srm;
} g_ppa_jobs[4];
static int g_ppa_count, g_ppa_clients;
static uint32_t g_ppa_table[256];
static int g_ppa_table_set;
static int g_ppa_absent, g_ppa_refuse_at, g_ppa_hang_at, g_ppa_calls;
static unsigned g_ppa_loads, g_ppa_part_rows, g_ppa_part_columns, g_ppa_after_unlock, g_ppa_late;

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
    return ESP_OK;
}

esp_err_t esp_async_memcpy(async_memcpy_handle_t mcp, void *dst, void *src, size_t n, async_memcpy_isr_cb_t cb, void *arg)
{
    size_t at = (size_t)((uint8_t *)dst - (uint8_t *)g_seen_by_cpu);

    (void)mcp;
    (void)arg;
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
    if (g_ppa_absent) {
        return ESP_FAIL;
    }
    *client = calloc(1, sizeof(**client));
    (*client)->most = (int)config->max_pending_trans_num;
    g_ppa_clients++;
    return ESP_OK;
}

esp_err_t ppa_unregister_client(ppa_client_handle_t client)
{
    check(client->jobs == 0, "the PPA has no job at the end");
    g_ppa_clients--;
    free(client);
    return ESP_OK;
}

esp_err_t ppa_client_register_event_callbacks(ppa_client_handle_t client, const ppa_event_callbacks_t *cbs)
{
    client->done = cbs->on_trans_done;
    return ESP_OK;
}

void ppa_blend_set_l8_clut(const uint32_t *clut)
{
    check(g_ppa_count == 0, "no job runs while the table changes");
    g_ppa_table_set = clut != NULL;
    if (clut != NULL) {
        memcpy(g_ppa_table, clut, sizeof(g_ppa_table));
        g_ppa_loads++;
    }
}

/* What the driver does to the cache for an output: it drops whole rows of the picture, rounded to whole lines. */
static void ppa_out(const ppa_out_pic_blk_config_t *out, uint32_t rows)
{
    const size_t row_bytes = (size_t)out->pic_w * 2;
    const size_t first = out->block_offset_y * row_bytes;
    const size_t bytes = rows * row_bytes;
    const uint8_t *at = (const uint8_t *)out->buffer + first;

    check((uintptr_t)out->buffer % 128 == 0 && out->buffer_size % 128 == 0 && row_bytes * out->pic_h <= out->buffer_size,
          "the PPA's output is in its buffer");
    check(first % 128 == 0 && bytes % 128 == 0, "the rows beside a job keep their cache lines");
    if (at >= (const uint8_t *)g_seen_by_cpu && at < (const uint8_t *)(g_seen_by_cpu + 2)) {
        const size_t panel = (size_t)(at - (const uint8_t *)g_seen_by_cpu);

        check(memcmp(at, (const uint8_t *)g_seen_by_panel + panel, bytes) == 0,
              "no CPU write waits in the cache where the PPA writes");
        check(g_bench || panel / sizeof(g_seen_by_cpu[0]) != (size_t)g_shown, "the PPA does not write what is on screen");
    }
}

static int ppa_room(ppa_client_handle_t client)
{
    check(client->jobs < client->most, "room for a job of the PPA");
    client->jobs++;
    g_ppa_jobs[g_ppa_count].client = client;
    return g_ppa_count++;
}

esp_err_t ppa_do_blend(ppa_client_handle_t client, const ppa_blend_oper_config_t *config)
{
    const ppa_in_pic_blk_config_t *in = &config->in_fg;
    int i;

    if (++g_ppa_calls == g_ppa_refuse_at) {
        return ESP_FAIL;
    }
    check(g_ppa_table_set, "the PPA has colours");
    check(in->buffer == config->in_bg.buffer && in->block_w == config->in_bg.block_w && in->block_h == config->in_bg.block_h
              && in->block_w <= in->pic_w && in->block_h <= in->pic_h && in->block_w > 0 && in->block_h > 0
              && config->out.block_offset_x + in->block_w <= config->out.pic_w
              && config->out.block_offset_y + in->block_h <= config->out.pic_h,
          "the PPA's block fits");
    /* As in the benchmark, which gave a right picture on the badge. */
    check(in->blend_cm == PPA_BLEND_COLOR_MODE_A8 && config->in_bg.blend_cm == PPA_BLEND_COLOR_MODE_A8
              && config->out.blend_cm == PPA_BLEND_COLOR_MODE_RGB565 && config->bg_alpha_update_mode == PPA_ALPHA_FIX_VALUE
              && config->bg_alpha_fix_val == 255 && config->fg_alpha_update_mode == PPA_ALPHA_FIX_VALUE
              && config->fg_alpha_fix_val == 255 && config->mode == PPA_TRANS_MODE_NON_BLOCKING,
          "the PPA's modes for 8-bit pixels with a table");
    check((uintptr_t)in->buffer % 128 == 0 && in->pic_w * in->pic_h % 128 == 0, "the PPA's input is whole cache lines");
    ppa_out(&config->out, in->block_h);
    g_ppa_part_rows += in->block_w < TAN_PANEL_WIDTH;
    g_ppa_part_columns += in->block_h % 32 != 0;
    i = ppa_room(client);
    g_ppa_jobs[i].turn = 0;
    g_ppa_jobs[i].blend = *config;
    return ESP_OK;
}

esp_err_t ppa_do_scale_rotate_mirror(ppa_client_handle_t client, const ppa_srm_oper_config_t *config)
{
    int i;

    check(config->rotation_angle == PPA_SRM_ROTATION_ANGLE_270, "a turn by the PPA");
    ppa_out(&config->out, config->out.pic_h);
    i = ppa_room(client);
    g_ppa_jobs[i].turn = 1;
    g_ppa_jobs[i].srm = *config;
    return ESP_OK;
}

static int ppa_hangs(void)
{
    return g_ppa_hang_at != 0 && g_ppa_calls >= g_ppa_hang_at;
}

static void ppa_do_one(void)
{
    const int turn = g_ppa_jobs[0].turn;
    const ppa_in_pic_blk_config_t *in = turn ? &g_ppa_jobs[0].srm.in : &g_ppa_jobs[0].blend.in_fg;
    const ppa_out_pic_blk_config_t *out = turn ? &g_ppa_jobs[0].srm.out : &g_ppa_jobs[0].blend.out;
    ppa_client_handle_t client = g_ppa_jobs[0].client;
    uint16_t *to = out->buffer;
    const int on_panel = (uint8_t *)to >= (uint8_t *)g_seen_by_cpu && (uint8_t *)to < (uint8_t *)(g_seen_by_cpu + 2);
    uint32_t x, y;

    for (y = 0; y < in->block_h; y++) {
        for (x = 0; x < in->block_w; x++) {
            uint16_t colour = turn ? ((const uint16_t *)in->buffer)[y * in->pic_w + x]
                : tan_rgb565(g_ppa_table[((const uint8_t *)in->buffer)[y * in->pic_w + x]]);
            size_t at = turn ? x * out->pic_w + out->pic_w - 1 - y
                : (out->block_offset_y + y) * out->pic_w + out->block_offset_x + x;

            to[at] = colour;
            if (on_panel) {
                ((uint16_t *)g_seen_by_panel)[(size_t)(to - (uint16_t *)g_seen_by_cpu) + at] = colour;
            }
        }
    }
    memmove(&g_ppa_jobs[0], &g_ppa_jobs[1], sizeof(g_ppa_jobs[0]) * 3);
    g_ppa_count--;
    client->jobs--;
    client->done(client, NULL, NULL);
}

static void unlock_seen(void)
{
    g_ppa_after_unlock += g_ppa_count > 0;
    ta_frames_screen_unlock();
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
    if (s->count == 0 && g_job_count > 0) {
        dma_do_one();
    } else if (s->count == 0 && g_ppa_count > 0 && !ppa_hangs()) {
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

    check(g_job_count == 0 && (g_ppa_count == 0 || ppa_hangs()), "the DMA and the PPA are done before the flip");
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
    /* As the scan task: again when the PPA failed. */
    for (i = 0; i < 2 && ta_frames_changed(); i++) {
        scan_out();
    }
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
            /* Some of the colours, as the game does too. */
            k = rand() % 256;
            host_palette_set(k, 1 + rand() % (256 - k), palette);
        } else {
            message_draw();
            ta_frames_touch();
        }
        /* Not after every change: the panel is slower than the game. */
        if (rand() % 3 != 0) {
            show();
        }
        if (g_ppa_hang_at != 0 && !g_ppa && i == steps - 100) {
            /* The PPA's answer comes very late: the strips and that panel buffer must still be left to it. */
            show();
            tan_ppa_close();
            while (g_ppa_count > 0) {
                ppa_do_one();
                g_ppa_late++;
            }
            compare();
        }
    }
}

/* One start of the app, in the state that the flags describe. */
static void run(const char *name, int steps)
{
    printf("-- %s\n", name);
    tan_ppa_close();
    check(g_ppa_clients == 0, "the PPA is given back");
    g_ppa = 0;
    free(g_copy);
    g_copy = NULL;
    g_copy_size = 0;
    g_ppa_calls = 0;
    g_ppa_loads = g_ppa_part_rows = g_ppa_part_columns = g_ppa_after_unlock = 0;
    g_shown = -1;
    memset(g_way_seen, 0, sizeof(g_way_seen));
    memset(&g_stats, 0, sizeof(g_stats));
    memset(&g_place, 0, sizeof(g_place));
    memset(g_todo, 0, sizeof(g_todo));
    memset(g_seen_by_cpu, 0x55, sizeof(g_seen_by_cpu));
    memset(g_seen_by_panel, 0x55, sizeof(g_seen_by_panel));
    check(panel_open(), "the panel opens");
    ppa_open();
    play(steps);
    printf("   pictures: %u with few rows, %u by the PPA, %u copied, %u direct; %d jobs, %u with a part of the rows, "
           "%u sets of colours\n",
           g_way_seen[WAY_FEW], g_way_seen[WAY_PPA], g_way_seen[WAY_COPY], g_way_seen[WAY_DIRECT], g_ppa_calls,
           g_ppa_part_rows, g_ppa_loads);
}

/*
 * The PPA stops in the first picture after a change from 800x480 to 640x480,
 * at job number `job` of it, while `back` is the back buffer. Both buffers
 * still have the old picture where the border must come.
 */
static void stop_after_resize(int back, int job)
{
    unsigned char palette[1024];
    pid_t child;
    int i, status = 1;

    /* In a process of its own: the PPA is lost for good after it. */
    fflush(stdout);
    child = fork();
    if (child == 0) {
        for (i = 0; i < 1024; i++) {
            palette[i] = (unsigned char)rand();
        }
        g_bad = 0;
        g_full = 1;
        run("the PPA stops after a change of size", 0);
        mode(800, 480);
        for (i = 0; i < 4 || g_back != back; i++) {
            full_picture(800, 480, 0, 480);
            show();
        }
        /* As mode(), but no picture comes between: that one would take the back buffer. */
        host_display_close();
        host_window_resize(640, 480);
        check(host_display_mode_set(640, 480, 0, palette) == HOST_DISPLAY_OK && g_back == back, "a mode");
        g_ppa_hang_at = g_ppa_calls + job;
        for (i = 0; i < 4; i++) {
            full_picture(640, 480, 0, 480);
            show();
            check(!g_ppa && g_ppa_count > 0 && g_place.width == 640, "the PPA stopped in the first picture");
        }
        while (g_ppa_count > 0) {
            ppa_do_one();
        }
        compare();
        fflush(stdout);
        _exit(g_bad != 0);
    }
    check(child > 0 && waitpid(child, &status, 0) == child && status == 0, "no answer after a change of size");
}

int main(void)
{
    g_full = 1;
    run("the default", 1500);
    check(g_way_seen[WAY_PPA] > 100 && g_way_seen[WAY_FEW] > 10 && g_way_seen[WAY_DIRECT] > 10
              && g_way_seen[WAY_COPY] == 0,
          "the PPA by default, and the direct way for other sizes");
    check(g_ppa_after_unlock == g_way_seen[WAY_PPA], "the picture is given back before the PPA's last job is done");
    check(g_ppa_part_rows > 20, "a change of some rows does not cost the whole height");
    check(g_ppa_loads > 10 && g_ppa_loads < g_way_seen[WAY_PPA], "the table is loaded only when the colours changed");
    check(g_copy == NULL, "no memory for a copy, also not while the size of the picture changes");
    g_check = 1;
    run("TA_CHECK=1", 800);
    check(g_checked_ways[WAY_PPA] > 10 && g_checked_ways[WAY_FEW] > 0 && g_wrong_pictures == 0,
          "the check looks at the pictures and finds nothing");
    {
        static uint8_t black[800 * 480];
        unsigned before;

        tan_place_for(&g_place, 800, 480);
        memset(g_colours, 0, sizeof(g_colours));
        memset(g_panel[0], 0, 800 * 480 * 2);
        g_panel[0][799 * 480 + 5] = 1;
        for (before = g_wrong_pictures; g_wrong_pictures == before && g_checked < 100000; g_checked++) {
            check_picture(g_panel[0], black, WAY_PPA);
        }
        check(g_wrong_pictures == before + 1, "the check finds one wrong pixel");
        memset(&g_place, 0, sizeof(g_place));
    }
    g_check = 0;
    g_always_direct = 1;
    run("TA_DIRECT=1", 1500);
    check(g_way_seen[WAY_DIRECT] > 100 && g_way_seen[WAY_FEW] > 10 && g_way_seen[WAY_COPY] == 0 && g_ppa_calls == 0,
          "always directly");
    check(g_copy == NULL, "no memory for a copy, also not while the size of the picture changes");
    g_always_direct = 0;
    g_always_copy = 1;
    run("TA_COPY=1", 1500);
    check(g_way_seen[WAY_COPY] > 100 && g_way_seen[WAY_DIRECT] == 0 && g_ppa_calls == 0, "always the copy");
    g_always_copy = 0;
    g_full = 0;
    run("windowed", 1500);
    check(g_way_seen[WAY_PPA] > 100 && g_way_seen[WAY_FEW] > 10 && g_way_seen[WAY_COPY] > 10
              && g_way_seen[WAY_DIRECT] == 0,
          "the copy where the game would wait and the PPA cannot help");
    check(g_ppa_part_columns > 0, "a change of some columns does not cost whole strips");
    check(g_copy != NULL, "the windowed frame of another size has a copy");
    g_full = 1;
    mode(640, 480);
    show();
    full_picture(640, 480, 0, 480);
    show();
    check(g_copy == NULL, "the memory of the copy is given back");
    g_always_direct = 1;
    g_full = 0;
    run("windowed, TA_DIRECT=1", 1500);
    check(g_way_seen[WAY_COPY] > 100 && g_way_seen[WAY_DIRECT] == 0, "the copy where the game would wait");
    g_full = 1;
    mode(640, 480);
    show();
    full_picture(640, 480, 0, 480);
    show();
    check(g_copy == NULL, "the full-screen display gives the memory of the copy back");
    g_always_direct = 0;
    g_ppa_absent = 1;
    run("no PPA", 300);
    check(g_way_seen[WAY_PPA] == 0 && g_way_seen[WAY_DIRECT] > 20 && !g_ppa, "directly without a PPA");
    g_ppa_absent = 0;
    g_no_internal = 1;
    run("no internal memory", 300);
    check(g_way_seen[WAY_PPA] == 0 && g_way_seen[WAY_DIRECT] > 20 && !g_ppa, "directly without memory for strips");
    g_no_copy = 1;
    g_full = 0;
    run("no memory at all", 300);
    check(g_way_seen[WAY_COPY] == 0 && g_way_seen[WAY_DIRECT] > 20, "directly without memory for a copy");
    g_no_internal = g_no_copy = 0;
    g_full = 1;
    g_ppa_refuse_at = 1000;
    run("the PPA refuses a job", 400);
    check(g_way_seen[WAY_PPA] > 5 && g_way_seen[WAY_DIRECT] > 20 && !g_ppa && g_ppa_calls == 1000, "it goes on directly");
    check(g_ppa_clients == 0 && g_panel[1] != NULL, "the PPA's memory is given back, and both panel buffers are used");
    g_ppa_refuse_at = 0;
    printf("-- the benchmark\n");
    g_bench = 1;
    g_bench_wrong = 0;
    memset(g_seen_by_cpu, 0, sizeof(g_seen_by_cpu));
    memset(g_seen_by_panel, 0, sizeof(g_seen_by_panel));
    g_job_count = 0;
    tan_bench();
    printf("   %d cases\n", g_bench_lines);
    check(g_bench_lines == 27 && g_bench_wrong == 0 && g_shown == 0, "every case of the benchmark is done and right");
    check(g_ppa_clients == 0, "the benchmark gives the PPA back");
    g_bench = 0;
    /* 640 columns are 20 jobs. */
    stop_after_resize(0, 1);
    stop_after_resize(1, 1);
    stop_after_resize(0, 20);
    stop_after_resize(1, 20);
    /* The last one: the PPA is lost for good after it. */
    g_ppa_hang_at = 777;
    run("the PPA stops", 400);
    check(g_way_seen[WAY_PPA] > 5 && g_way_seen[WAY_DIRECT] > 20 && !g_ppa && g_ppa_calls == 777, "it goes on directly");
    check(g_ppa_late > 0 && g_panel[1] == NULL, "one panel buffer is left to the PPA");
    check(!tan_ppa_open(), "the PPA is not used again");
    printf("%s\n", g_bad == 0 ? "VIDEO TEST OK" : "VIDEO TEST FAILED");
    return g_bad != 0;
}
