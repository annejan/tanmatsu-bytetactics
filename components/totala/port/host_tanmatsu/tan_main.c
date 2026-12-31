/* SPDX-License-Identifier: MIT */
/*
 * Starts the game on its own thread on the badge, watches it, and gives it a
 * way out: the end of the program and the power button go to the launcher.
 * The shape is that of tanmatsu-dethrace's port/dr_tanmatsu.c.
 */
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bsp/device.h"
#include "esp_heap_caps.h"
#include "esp_idf_version.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "esp_pthread.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "ta_port.h"
#include "ta_pres.h"
#include "ta_sys.h"
#include "tan_main.h"
#include "tpk_crashlog.h"
#include "tpk_sdlog.h"

static const char TAG[] = "ta-main";

/* How long the game gets to stop after the power button. */
#define LEAVE_TIMEOUT_MS 3000
#define HEARTBEAT_MS 5000
/* The largest free block costs a walk through the heap with interrupts off: only at every sixth line. */
#define LARGEST_EVERY 6

/* port/rt/main.c */
int ta_main(int argc, char **argv);

static tan_fatal_fn g_fatal;
static TaskHandle_t g_game_task;
static atomic_bool g_leaving;
static FILE *g_real_stdout, *g_real_stderr;

/* ---- options from the card ---- */

/*
 * The badge has no environment. The optional file ta.cfg has one NAME=value
 * on a line (TA_SCRIPT, TA_EXIT_AFTER_MS, TA_SHOT_DIR and the like); a line
 * that starts with # is a comment.
 */
static void read_options(void)
{
    static const char path[] = TAN_DIR "/ta.cfg";
    char line[256];
    FILE *f = fopen(path, "r");

    if (f == NULL)
        return;
    while (fgets(line, sizeof line, f) != NULL) {
        char *eq = strchr(line, '=');

        line[strcspn(line, "\r\n")] = '\0';
        if (line[0] == '#' || eq == NULL || eq == line)
            continue;
        *eq = '\0';
        if (setenv(line, eq + 1, 1) == 0)
            ESP_LOGI(TAG, "ta.cfg: %s=%s", line, eq + 1);
    }
    fclose(f);
}

/* ---- what the game prints ---- */

/* Text for stdout and stderr goes to the log, a line at a time. */
static int print_to_log(void *cookie, const char *text, int size)
{
    static char line[200];
    static size_t len;
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

    (void)cookie;
    pthread_mutex_lock(&lock);
    for (int i = 0; i < size; i++) {
        if (text[i] != '\n' && text[i] != '\r')
            line[len++] = text[i];
        if (len > 0 && (text[i] == '\n' || len == sizeof line - 1)) {
            line[len] = '\0';
            /* A warning reaches the card at once: such a line often comes before a stop. */
            ESP_LOGW("game", "%s", line);
            len = 0;
        }
    }
    pthread_mutex_unlock(&lock);
    return size;
}

static void prints_to_log(void)
{
#if !CONFIG_LOG_DEFAULT_LEVEL_NONE
    FILE *f = funopen(NULL, NULL, print_to_log, NULL, NULL);

    if (f == NULL)
        return;
    setvbuf(f, NULL, _IOLBF, 256);
    g_real_stdout = stdout;
    g_real_stderr = stderr;
    stdout = f;
    stderr = f;
#endif
}

static void prints_to_console(void)
{
    if (g_real_stdout != NULL) {
        fflush(stdout);
        stdout = g_real_stdout;
        stderr = g_real_stderr;
        g_real_stdout = NULL;
    }
}

/* ---- watching ---- */

/* Logs a failed allocation, at most 5 lines a second. */
static void alloc_failed(size_t size, uint32_t caps, const char *function)
{
    static int64_t window_us;
    static int lines;
    const int64_t now = esp_timer_get_time();

    if (now - window_us > 1000000) {
        window_us = now;
        lines = 0;
    }
    if (++lines > 5)
        return;
    ESP_LOGW(TAG, "allocation of %u bytes (caps 0x%x) failed in %s; internal %u free, PSRAM %u free", (unsigned)size,
             (unsigned)caps, function != NULL ? function : "?", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
}

#if !CONFIG_LOG_DEFAULT_LEVEL_NONE
static void heartbeat_task(void *arg)
{
    unsigned beat = 0, last_presents = 0, last_calls = 0, last_fixed = tan_float_fixed();
    uint64_t last_bytes = 0, last_us = 0;

    (void)arg;
    for (;;) {
        unsigned presents, calls, from_card, from_window;
        uint64_t bytes, us;
        char largest[48] = "";

        vTaskDelay(pdMS_TO_TICKS(HEARTBEAT_MS));
        presents = ta_frames_presents();
        calls = ta_frames_calls();
        tan_file_stats(&bytes, &us, &from_card, &from_window);
        if (beat++ % LARGEST_EVERY == 0)
            snprintf(largest, sizeof largest, " (largest block %u)",
                     (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
        ESP_LOGI(TAG,
                 "alive %u s: %u frames shown, %u drawn; PSRAM %u free%s, least %u; internal %u free, least %u; "
                 "game stack %u left",
                 (unsigned)(esp_timer_get_time() / 1000000), presents - last_presents, calls - last_calls,
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM), largest,
                 (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM),
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                 (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
                 g_game_task != NULL ? (unsigned)uxTaskGetStackHighWaterMark(g_game_task) : 0u);
        if (tan_float_fixed() != last_fixed)
            ESP_LOGI(TAG, "%u misaligned float loads and stores done by the trap handler",
                     tan_float_fixed() - last_fixed);
        last_fixed = tan_float_fixed();
        if (bytes != last_bytes)
            ESP_LOGI(TAG, "card: %u KB in %u ms; %u reads so far, %u answered from the window",
                     (unsigned)((bytes - last_bytes) >> 10), (unsigned)((us - last_us) / 1000), from_card, from_window);
        last_presents = presents;
        last_calls = calls;
        last_bytes = bytes;
        last_us = us;
        tpk_sdlog_sync();
    }
}
#endif

void tan_progress(void)
{
    if (xTaskGetCurrentTaskHandle() != g_game_task)
        return;
    tpk_crashlog_progress();
    ta_settings_flush(0);
    if (atomic_load(&g_leaving)) {
        ESP_LOGI(TAG, "power button: the game stops here");
        ta_pres_shutdown();
        ta_sys_shutdown();
        tan_exit(0);
    }
}

/* ---- the end ---- */

void tan_exit(int code)
{
    static atomic_flag ending = ATOMIC_FLAG_INIT;
    static TaskHandle_t ender;

    /* The game that stops and the power button can both get here. */
    if (atomic_flag_test_and_set(&ending) && xTaskGetCurrentTaskHandle() != ender) {
        for (;;)
            vTaskDelay(portMAX_DELAY);
    }
    ender = xTaskGetCurrentTaskHandle();
    tpk_crashlog_pause(true);
    ta_settings_flush(1);
    prints_to_console();
    ESP_LOGI(TAG, "the end, code %d", code);
    /* The log first: it is on the card when this write fails. */
    tpk_sdlog_flush();
    tan_profile_write();
    tpk_sdlog_flush();
    if (code != 0 && g_fatal != NULL) {
        tan_fatal_fn fatal = g_fatal;

        g_fatal = NULL;
        fatal("The game stopped.\n\nThe reason is in " TAN_FOLDER "/log.txt\non the SD card.");
    }
    tpk_sdlog_stop();
    bsp_device_restart_to_launcher();
    for (;;)
        vTaskDelay(portMAX_DELAY);
}

static TaskHandle_t g_leave_task;

static void leave_task(void *arg)
{
    (void)arg;
    if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(LEAVE_TIMEOUT_MS)) == 0)
        ESP_LOGW(TAG, "the game did not stop in %d ms", LEAVE_TIMEOUT_MS);
    tan_video_quiet();
    tan_exit(0);
}

void tan_leave(void)
{
    if (atomic_exchange(&g_leaving, true)) {
        if (g_leave_task != NULL)
            xTaskNotifyGive(g_leave_task);
        return;
    }
    ESP_LOGI(TAG, "power button: asking the game to stop");
    if (xTaskCreatePinnedToCore(leave_task, "ta-leave", 6144, NULL, 10, &g_leave_task, TAN_HELPER_CORE) != pdPASS)
        g_leave_task = NULL;
}

/* ---- the start ---- */

static void *game_thread(void *arg)
{
    static char *argv[] = {"totala", NULL};
    esp_pthread_cfg_t cfg = esp_pthread_get_default_config();

    (void)arg;
    g_game_task = xTaskGetCurrentTaskHandle();
    /* For the threads that the native side starts from here (ta_service.c); host_thread_start() sets its own. */
    cfg.stack_size = 24 * 1024;
    cfg.stack_alloc_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
    cfg.prio = TAN_GAME_PRIORITY - 1;
    cfg.pin_to_core = TAN_HELPER_CORE;
    cfg.thread_name = "ta-service";
    esp_pthread_set_cfg(&cfg);
    tan_profile_start(TAN_GAME_CORE);
    ta_main(1, argv);
    return NULL;
}

void tan_start(tan_fatal_fn fatal)
{
    esp_pthread_cfg_t cfg = esp_pthread_get_default_config();
    pthread_attr_t attr;
    pthread_t thread;
    int err;

    g_fatal = fatal;
#if !CONFIG_LOG_DEFAULT_LEVEL_NONE && ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(6, 1, 0)
    /* ESP-IDF v6.1 starts the lowest size of the pool that it adds after the start at 0, so the heartbeat's least
       free internal RAM would read 64 KB too low. Count from here (port-kit/components/tpk_heartbeat). */
    heap_caps_monitor_local_minimum_free_size_start();
#endif
#if CONFIG_PM_ENABLE
    /* The sdkconfig turns on frequency scaling. The game wants full speed. */
    static esp_pm_lock_handle_t pm_lock;
    if (esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "totala", &pm_lock) == ESP_OK)
        esp_pm_lock_acquire(pm_lock);
#endif
    heap_caps_register_failed_alloc_callback(alloc_failed);
    prints_to_log();
    read_options();
    tan_float_test();
    {
        const char *bench = getenv("TA_BENCH");

        /* Before the simulation block takes its 14 MB. */
        if (bench != NULL && *bench != '\0' && strcmp(bench, "0") != 0)
            tan_bench();
    }
    tan_mem_init();
    ta_mem_report("start");

    /* A pthread and not a bare task: the event queue asks for pthread_self(). */
    cfg.stack_size = TAN_GAME_STACK_SIZE;
    cfg.stack_alloc_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
    cfg.prio = TAN_GAME_PRIORITY;
    cfg.pin_to_core = TAN_GAME_CORE;
    cfg.thread_name = "ta-game";
    esp_pthread_set_cfg(&cfg);
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&attr, TAN_GAME_STACK_SIZE);
    err = pthread_create(&thread, &attr, game_thread, NULL);
    if (err != 0) {
        ESP_LOGE(TAG, "cannot start the game's thread (error %d)", err);
        tan_exit(1);
    }
#if !CONFIG_LOG_DEFAULT_LEVEL_NONE
    xTaskCreatePinnedToCore(heartbeat_task, "ta-heartbeat", 6144, NULL, TAN_GAME_PRIORITY + 1, NULL, TAN_HELPER_CORE);
#endif
    tpk_crashlog_watch();
}
