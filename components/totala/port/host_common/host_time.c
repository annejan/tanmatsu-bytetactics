/* SPDX-License-Identifier: MIT */
/*
 * The host's clocks.
 *
 * host_time_ms() counts from the start of the program, not from the start of
 * the machine as on Windows. The game turns it into ticks with a 32-bit
 * product that overflows after 39 hours of clock time, so a small start
 * value is what it needs. It does not start at 0: a game value of 0 for
 * "no time yet" then stays apart from a real time.
 */
#include <pthread.h>
#include <sched.h>
#include <time.h>

#include "host.h"
#include "ta_sys.h"
#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "tan_main.h"
#endif

#ifndef TA_TIME_START_MS
#define TA_TIME_START_MS 1000u
#endif

static pthread_once_t g_once = PTHREAD_ONCE_INIT;
static struct timespec g_start;

static void time_start(void)
{
    clock_gettime(CLOCK_MONOTONIC, &g_start);
}

void ta_time_init(void)
{
    pthread_once(&g_once, time_start);
}

static unsigned long long since_start_ns(void)
{
    struct timespec now;

    pthread_once(&g_once, time_start);
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (unsigned long long)(now.tv_sec - g_start.tv_sec) * 1000000000ull + (unsigned long long)now.tv_nsec -
           (unsigned long long)g_start.tv_nsec;
}

unsigned ta_time_since_init_ms(void)
{
    return (unsigned)(since_start_ns() / 1000000ull);
}

unsigned ta_time_ms(void)
{
    return ta_time_since_init_ms() + TA_TIME_START_MS;
}

unsigned int host_time_ms(void)
{
#ifdef ESP_PLATFORM
    tan_progress();
#endif
    return ta_time_ms();
}

/* In nanoseconds. */
unsigned long long host_time_counter(void)
{
    struct timespec now;

    clock_gettime(CLOCK_MONOTONIC, &now);
    return (unsigned long long)now.tv_sec * 1000000000ull + (unsigned long long)now.tv_nsec;
}

unsigned int host_wall_seconds(void)
{
    return (unsigned int)time(NULL);
}

#ifdef ESP_PLATFORM
/*
 * The C library waits in a loop for times under a tick; this one always gives
 * the core away. Zero lets threads of the same priority run, and once in
 * 20 ms also those below, which a loop around host_sleep_ms(0) would starve.
 */
void host_sleep_ms(unsigned int ms)
{
    static _Thread_local TickType_t last;
    TickType_t start = xTaskGetTickCount();

    tan_progress();
    if (ms == 0 && start - last < pdMS_TO_TICKS(20)) {
        taskYIELD();
        return;
    }
    /* One tick more than asked: the first one is already under way. */
    vTaskDelay(ms == 0 ? 1 : pdMS_TO_TICKS(ms) + 1);
    last = xTaskGetTickCount();
}

/* ESP-IDF declares this one and has no body for it. ta_service.c sleeps with it. */
int nanosleep(const struct timespec *time, struct timespec *left)
{
    unsigned long long ns = (unsigned long long)time->tv_sec * 1000000000ull + (unsigned long long)time->tv_nsec;
    const unsigned long long tick_ns = 1000000000ull / configTICK_RATE_HZ;

    if (left != NULL)
        left->tv_sec = left->tv_nsec = 0;
    if (ns != 0)
        vTaskDelay((TickType_t)((ns + tick_ns - 1) / tick_ns) + 1);
    return 0;
}
#else
void host_sleep_ms(unsigned int ms)
{
    unsigned long long end;

    if (ms == 0) {
        sched_yield();
        return;
    }
    /* Sleep again while the clock says that the time is not over. */
    end = since_start_ns() + (unsigned long long)ms * 1000000ull;
    for (;;) {
        unsigned long long now = since_start_ns();
        struct timespec left;

        if (now >= end)
            return;
        left.tv_sec = (time_t)((end - now) / 1000000000ull);
        left.tv_nsec = (long)((end - now) % 1000000000ull);
        nanosleep(&left, NULL);
    }
}
#endif
