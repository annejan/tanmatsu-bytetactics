/* SPDX-License-Identifier: MIT */
/*
 * Where the game's thread spends its time, and what the other core does: a
 * sampling profiler for the debug build. tools/host/profile_report.py reads the file it writes.
 *
 * The way of sampling is that of tpk_profiler in the port kit (same author,
 * MIT): a task with a higher priority on the game's core wakes up, and the
 * game's saved registers then say where it was. Three things differ, because
 * this one runs in every debug build and for a whole session:
 *
 * - About 100 samples a second and not one at each tick, which is 1000 a
 *   second here. The time between two varies, so that it cannot march in step
 *   with the game's own sleeps.
 * - 128 KB and not 552 KB. When that is full, every second sample is dropped
 *   and the time between samples doubles: the file covers the whole session.
 * - The look for return addresses on the stack stops early and at the
 *   stack's end.
 *
 * A sample costs two task switches and some reads of the stack, an estimated
 * 10 to 20 us: 0.1 to 0.2% of the game's time. TA_PROFILE=0 in ta.cfg turns it off.
 *
 * The helper core has many tasks: the scan-out, the sound, the music, the
 * input, the log. There the tick interrupt takes the sample, of the task that
 * it interrupted: the interrupt's entry has put that task's registers on the
 * task's stack and noted where. The idle task counts as any other, so the
 * samples also say how busy that core is. 64 KB, thinned out in the same way,
 * by the game core's sampler. A task that wakes at a tick and is done before
 * the next one is seen too little: the tick comes before it. Interrupts are
 * not seen on either core, and on the game's core no task but the game's.
 */
#include "tan_main.h"

#include "sdkconfig.h"

#if !CONFIG_LOG_DEFAULT_LEVEL_NONE

#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_app_desc.h"
#include "esp_attr.h"
#include "esp_freertos_hooks.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/freertos_debug.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "riscv/rvruntime-frames.h"

#define SAMPLES 4096
#define HELPER_SAMPLES 2048
#define HELPER_STACK_WORDS 128
#define TASKS 24
#define TASK_NAME 16
#define FIRST_PERIOD_MS 10
#define CALLERS 4
/* Words of the stack to look through. */
#define STACK_WORDS 256
#define SAMPLER_PRIORITY 10

static const char TAG[] = "ta-profile";
static const char FILE_NOW[] = TAN_DIR "/profile.bin";
static const char FILE_BEFORE[] = TAN_DIR "/profile.old.bin";

/* The layout of both is also in tools/host/profile_report.py. */
struct head {
    char magic[8];
    uint32_t count;
    uint32_t sample_size;
    uint32_t period_ms;
    char elf[20];           /* the first characters of the ELF file's SHA-256, as in the log */
    /* The helper core. The file goes on with the names, the game's samples and these. */
    uint32_t helper_count;
    uint32_t helper_period_ms;
    uint32_t names;         /* of TASK_NAME bytes each */
};

struct sample {
    uint32_t ms;
    uint32_t pc;
    uint32_t ra;
    uint32_t state;         /* the game: eTaskState; the helper core: which name */
    uint32_t callers[CALLERS];
};

static struct sample *g_samples;
static unsigned g_count;
static unsigned g_period_ms = FIRST_PERIOD_MS;
static TaskHandle_t g_target;
static uint32_t g_stack_end;
static SemaphoreHandle_t g_stopped;
static atomic_int g_running;

/* The helper core's. Its tick interrupt writes them; the sampler does while g_helper_full is set. */
static struct sample *g_helper;
static unsigned g_helper_count;
static unsigned g_helper_period_ms = FIRST_PERIOD_MS;
static atomic_int g_helper_full;
static struct {
    TaskHandle_t task;
    char name[TASK_NAME];
} g_tasks[TASKS];           /* the last one is for all that found no place */
static unsigned g_task_count;

/* The code in flash and in internal RAM, from the linker script. Constant data
 * is in the same address range as the code in flash, so that range is no test. */
extern const char _instruction_reserved_start[], _instruction_reserved_end[], _iram_text_start[], _iram_text_end[];

/* ESP-IDF's, in esp_private/cache_utils.h of a component that this one does not name in its CMakeLists.txt. */
bool spi_flash_cache_enabled(void);

static int is_code(uint32_t word)
{
    return (word & 1) == 0
        && ((word >= (uint32_t)_instruction_reserved_start && word < (uint32_t)_instruction_reserved_end)
            || (word >= (uint32_t)_iram_text_start && word < (uint32_t)_iram_text_end));
}

static void find_callers(struct sample *s, const uint32_t *word, const uint32_t *end)
{
    int found = 0;

    for (; word < end && found < CALLERS; word++) {
        if (is_code(*word))
            s->callers[found++] = *word;
    }
}

static void take_sample(struct sample *s)
{
    /* The first word of a task's control block is its stack pointer. The registers lie there while it does not run. */
    const uint32_t top = *(const uint32_t *)g_target;
    const RvExcFrame *frame = (const RvExcFrame *)top;
    const uint32_t *word = (const uint32_t *)(frame + 1);
    const uint32_t *end = word + STACK_WORDS;

    if (end > (const uint32_t *)g_stack_end)
        end = (const uint32_t *)g_stack_end;
    memset(s, 0, sizeof *s);
    s->ms = (uint32_t)(esp_timer_get_time() / 1000);
    s->pc = frame->mepc;
    s->ra = frame->ra;
    s->state = (uint32_t)eTaskGetState(g_target);
    find_callers(s, word, end);
}

/* The number of a task's name. A handle can come back with another name, after its first task ended. */
static unsigned task_number(TaskHandle_t task)
{
    const char *name = pcTaskGetName(task);
    unsigned i;

    for (i = 0; i < g_task_count; i++) {
        if (g_tasks[i].task == task && strncmp(g_tasks[i].name, name, TASK_NAME - 1) == 0)
            return i;
    }
    if (g_task_count == TASKS)
        return TASKS - 1;
    g_tasks[i].task = task;
    strlcpy(g_tasks[i].name, i == TASKS - 1 ? "(others)" : name, TASK_NAME);
    return g_task_count++;
}

/* In the tick interrupt of the helper core. */
static __attribute__((noinline)) void helper_sample(void)
{
    static uint32_t noise = 0x1b873593;
    static unsigned ticks = 1;
    TaskHandle_t task = xTaskGetCurrentTaskHandle();
    TaskSnapshot_t stack;
    struct sample *s;

    if (--ticks > 0)
        return;
    noise = noise * 1664525u + 1013904223u;
    ticks = pdMS_TO_TICKS(g_helper_period_ms - g_helper_period_ms / 5 + (noise >> 16) % (g_helper_period_ms / 5 * 2 + 1));
    if (task == NULL || vTaskGetSnapshot(task, &stack) != pdTRUE)
        return;
    s = &g_helper[g_helper_count];
    memset(s, 0, sizeof *s);
    s->ms = (uint32_t)(esp_timer_get_time() / 1000);
    s->state = task_number(task);
    {
        const RvExcFrame *frame = (const RvExcFrame *)stack.pxTopOfStack;
        const uint32_t *word = (const uint32_t *)(frame + 1);
        const uint32_t *end = word + HELPER_STACK_WORDS;

        if (end > (const uint32_t *)stack.pxEndOfStack)
            end = (const uint32_t *)stack.pxEndOfStack;
        s->pc = frame->mepc;
        s->ra = frame->ra;
        find_callers(s, word, end);
    }
    if (++g_helper_count == HELPER_SAMPLES)
        atomic_store(&g_helper_full, 1);
}

/* The tick comes also while the flash is written and the cache is off. */
static IRAM_ATTR void helper_tick(void)
{
    if (!atomic_load(&g_helper_full) && spi_flash_cache_enabled())
        helper_sample();
}

/* Drops every second sample. Not in the interrupt: it takes a while. */
static void helper_thin_out(void)
{
    for (unsigned i = 0; i < HELPER_SAMPLES / 2; i++)
        g_helper[i] = g_helper[i * 2];
    g_helper_count = HELPER_SAMPLES / 2;
    g_helper_period_ms *= 2;
    atomic_store(&g_helper_full, 0);
}

static void sampler(void *unused)
{
    uint32_t noise = 0x2545f491;

    (void)unused;
    while (atomic_load(&g_running)) {
        /* A period of 10 is a wait of 8 to 12. */
        noise = noise * 1664525u + 1013904223u;
        vTaskDelay(pdMS_TO_TICKS(g_period_ms - g_period_ms / 5 + (noise >> 16) % (g_period_ms / 5 * 2 + 1)));
        if (!atomic_load(&g_running))
            break;
        if (g_count == SAMPLES) {
            for (unsigned i = 0; i < SAMPLES / 2; i++)
                g_samples[i] = g_samples[i * 2];
            g_count = SAMPLES / 2;
            g_period_ms *= 2;
        }
        take_sample(&g_samples[g_count++]);
        if (atomic_load(&g_helper_full))
            helper_thin_out();
    }
    xSemaphoreGive(g_stopped);
    vTaskDelete(NULL);
}

void tan_profile_start(int core)
{
    const char *value = getenv("TA_PROFILE");

    if (value != NULL && strcmp(value, "0") == 0)
        return;
    g_target = xTaskGetCurrentTaskHandle();
    g_stack_end = (uint32_t)xTaskGetStackStart(g_target) + TAN_GAME_STACK_SIZE;
    g_samples = heap_caps_malloc(SAMPLES * sizeof(struct sample), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    g_stopped = xSemaphoreCreateBinary();
    if (g_samples == NULL || g_stopped == NULL)
        return;
    atomic_store(&g_running, 1);
    if (xTaskCreatePinnedToCore(sampler, "ta-profile", 2560, NULL, SAMPLER_PRIORITY, NULL, core) != pdPASS) {
        atomic_store(&g_running, 0);
        return;
    }
    g_helper = heap_caps_malloc(HELPER_SAMPLES * sizeof(struct sample), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (g_helper != NULL && esp_register_freertos_tick_hook_for_cpu(helper_tick, TAN_HELPER_CORE) != ESP_OK)
        ESP_LOGW(TAG, "no samples of core %d", TAN_HELPER_CORE);
    ESP_LOGI(TAG, "on: %u KB, for %s", (unsigned)((SAMPLES + HELPER_SAMPLES) * sizeof(struct sample) / 1024), FILE_NOW);
}

void tan_profile_write(void)
{
    struct head head = {.magic = "TAPROF2", .sample_size = sizeof(struct sample)};
    FILE *f;
    int good;

    if (!atomic_exchange(&g_running, 0))
        return;
    if (xSemaphoreTake(g_stopped, pdMS_TO_TICKS(500 + g_period_ms * 2)) != pdTRUE) {
        ESP_LOGW(TAG, "the sampler does not stop: no profile");
        return;
    }
    if (g_helper != NULL) {
        esp_deregister_freertos_tick_hook_for_cpu(helper_tick, TAN_HELPER_CORE);
        /* The last one may still be at work. */
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    head.helper_count = g_helper_count;
    head.helper_period_ms = g_helper_period_ms;
    head.names = g_task_count;
    head.count = g_count;
    head.period_ms = g_period_ms;
    esp_app_get_elf_sha256(head.elf, sizeof head.elf);
    remove(FILE_BEFORE);
    rename(FILE_NOW, FILE_BEFORE);
    f = fopen(FILE_NOW, "wb");
    if (f == NULL) {
        ESP_LOGW(TAG, "cannot write %s", FILE_NOW);
        return;
    }
    good = fwrite(&head, sizeof head, 1, f) == 1;
    for (unsigned i = 0; i < g_task_count; i++)
        good = fwrite(g_tasks[i].name, TASK_NAME, 1, f) == 1 && good;
    good = good && fwrite(g_samples, sizeof(struct sample), g_count, f) == g_count
        && fwrite(g_helper, sizeof(struct sample), g_helper_count, f) == g_helper_count;
    good = fclose(f) == 0 && good;
    ESP_LOGI(TAG, "%u samples of the game, one in about %u ms, %u of core %d, one in about %u ms%s", g_count, g_period_ms,
             g_helper_count, TAN_HELPER_CORE, g_helper_period_ms, good ? "" : ": NOT all written");
}

#else

void tan_profile_start(int core)
{
    (void)core;
}

void tan_profile_write(void)
{
}

#endif
