/* SPDX-License-Identifier: MIT */
/* The few names of ESP-IDF, the BSP and pax that tan_video.c, tan_ppa.c and tan_bench.c use, for test_video.c on the PC. */
#ifndef TEST_BADGE_H
#define TEST_BADGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL (-1)
#define IRAM_ATTR
#define DRAM_ATTR

typedef int BaseType_t;
typedef unsigned TickType_t;
typedef struct task *TaskHandle_t;
typedef struct semaphore *SemaphoreHandle_t;
#define pdTRUE 1
#define pdFALSE 0
#define pdPASS 1
#define pdMS_TO_TICKS(ms) ((TickType_t)(ms))

TaskHandle_t xTaskGetCurrentTaskHandle(void);
BaseType_t xTaskCreatePinnedToCore(void (*code)(void *), const char *name, unsigned stack, void *arg, int priority,
                                   TaskHandle_t *task, int core);
void vTaskDelay(TickType_t ticks);
void vTaskSuspend(TaskHandle_t task);
void vTaskDelete(TaskHandle_t task);
#define portMAX_DELAY ((TickType_t)-1)
uint32_t ulTaskNotifyTake(BaseType_t clear, TickType_t ticks);
void xTaskNotifyGive(TaskHandle_t task);
unsigned uxTaskGetStackHighWaterMark(TaskHandle_t task);
SemaphoreHandle_t xSemaphoreCreateCounting(unsigned most, unsigned first);
BaseType_t xSemaphoreTake(SemaphoreHandle_t s, TickType_t ticks);
BaseType_t xSemaphoreGive(SemaphoreHandle_t s);
BaseType_t xSemaphoreGiveFromISR(SemaphoreHandle_t s, BaseType_t *woken);
void vSemaphoreDelete(SemaphoreHandle_t s);

int64_t esp_timer_get_time(void);

#define MALLOC_CAP_INTERNAL 1u
#define MALLOC_CAP_DMA 2u
#define MALLOC_CAP_SPIRAM 4u
#define MALLOC_CAP_8BIT 8u
void *heap_caps_aligned_alloc(size_t alignment, size_t size, uint32_t caps);
void heap_caps_free(void *p);

#define ESP_CACHE_MSYNC_FLAG_DIR_C2M 1
#define ESP_CACHE_MSYNC_FLAG_INVALIDATE 2
esp_err_t esp_cache_msync(void *addr, size_t size, int flags);

typedef struct async_memcpy_context_t *async_memcpy_handle_t;
typedef struct {
    void *data;
} async_memcpy_event_t;
typedef bool (*async_memcpy_isr_cb_t)(async_memcpy_handle_t mcp, async_memcpy_event_t *event, void *arg);
typedef struct {
    uint32_t backlog;
    uint32_t weight;
    size_t dma_burst_size;
    uint32_t flags;
} async_memcpy_config_t;
esp_err_t esp_async_memcpy_install_gdma_axi(const async_memcpy_config_t *config, async_memcpy_handle_t *mcp);
esp_err_t esp_async_memcpy(async_memcpy_handle_t mcp, void *dst, void *src, size_t n, async_memcpy_isr_cb_t cb,
                           void *arg);

esp_err_t esp_async_memcpy_uninstall(async_memcpy_handle_t mcp);

/* The PPA's driver, with the names of its fields that are used. */
typedef struct ppa_client_t *ppa_client_handle_t;
typedef enum { PPA_OPERATION_SRM, PPA_OPERATION_BLEND } ppa_operation_t;
typedef struct {
    ppa_operation_t oper_type;
    uint32_t max_pending_trans_num;
} ppa_client_config_t;
typedef struct {
    int unused;
} ppa_event_data_t;
typedef struct {
    bool (*on_trans_done)(ppa_client_handle_t client, ppa_event_data_t *event, void *user);
} ppa_event_callbacks_t;
#define PPA_BLEND_COLOR_MODE_A8 1
#define PPA_BLEND_COLOR_MODE_RGB565 2
#define PPA_SRM_COLOR_MODE_RGB565 2
#define PPA_SRM_ROTATION_ANGLE_270 3
#define PPA_ALPHA_FIX_VALUE 1
#define PPA_TRANS_MODE_NON_BLOCKING 1
typedef struct {
    const void *buffer;
    uint32_t pic_w, pic_h, block_w, block_h, block_offset_x, block_offset_y;
    int blend_cm, srm_cm;
} ppa_in_pic_blk_config_t;
typedef struct {
    void *buffer;
    uint32_t buffer_size, pic_w, pic_h, block_offset_x, block_offset_y;
    int blend_cm, srm_cm;
} ppa_out_pic_blk_config_t;
typedef struct {
    ppa_in_pic_blk_config_t in_bg, in_fg;
    ppa_out_pic_blk_config_t out;
    int bg_alpha_update_mode, bg_alpha_fix_val, fg_alpha_update_mode, fg_alpha_fix_val, mode;
} ppa_blend_oper_config_t;
typedef struct {
    ppa_in_pic_blk_config_t in;
    ppa_out_pic_blk_config_t out;
    int rotation_angle;
    float scale_x, scale_y;
    int mode;
} ppa_srm_oper_config_t;
esp_err_t ppa_register_client(const ppa_client_config_t *config, ppa_client_handle_t *client);
esp_err_t ppa_unregister_client(ppa_client_handle_t client);
esp_err_t ppa_client_register_event_callbacks(ppa_client_handle_t client, const ppa_event_callbacks_t *cbs);
esp_err_t ppa_do_blend(ppa_client_handle_t client, const ppa_blend_oper_config_t *config);
esp_err_t ppa_do_scale_rotate_mirror(ppa_client_handle_t client, const ppa_srm_oper_config_t *config);
void ppa_blend_set_l8_clut(const uint32_t *clut);

typedef struct panel *esp_lcd_panel_handle_t;
esp_err_t esp_lcd_dpi_panel_get_frame_buffer(esp_lcd_panel_handle_t panel, uint32_t count, void **fb0, ...);

typedef enum { BSP_DISPLAY_COLOR_FORMAT_NONE, BSP_DISPLAY_COLOR_FORMAT_16_565RGB } bsp_display_color_format_t;
typedef enum { BSP_DISPLAY_ENDIAN_LITTLE, BSP_DISPLAY_ENDIAN_BIG } bsp_display_endianness_t;
#define BSP_DISPLAY_ROTATION_270 3
esp_err_t bsp_display_get_parameters(size_t *width, size_t *height, bsp_display_color_format_t *format,
                                     bsp_display_endianness_t *endian);
int bsp_display_get_default_rotation(void);
esp_err_t bsp_display_get_panel(esp_lcd_panel_handle_t *panel);
esp_err_t bsp_display_blit(size_t x0, size_t y0, size_t x1, size_t y1, const void *buffer);
esp_err_t bsp_display_wait(uint32_t ms);

void tpk_sdlog_flush(void);
bool tpk_panel_refresh_wait(uint32_t ms);
void tpk_panel_refresh_clear(void);

typedef struct {
    void *pixels;
} pax_buf_t;
#define PAX_BUF_16_565RGB 0
#define PAX_O_ROT_CW 0
#define pax_font_sky_mono 0
void pax_buf_init(pax_buf_t *buf, void *pixels, int width, int height, int type);
void pax_background(pax_buf_t *buf, uint32_t colour);
#define pax_buf_reversed(buf, on) ((void)(buf))
#define pax_buf_set_orientation(buf, o) ((void)(buf))
#define pax_simple_rect(buf, c, x, y, w, h) ((void)(buf))
#define pax_draw_text(buf, c, font, size, x, y, text) ((void)(buf), (void)(text))
#define pax_buf_destroy(buf) ((void)(buf))

#endif
