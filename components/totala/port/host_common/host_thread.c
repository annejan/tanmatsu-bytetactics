/* SPDX-License-Identifier: MIT */
/*
 * Threads, mutexes, events and the atomic exchange, on pthread. On the
 * badge the mutexes and events are FreeRTOS's own: ESP-IDF's condition
 * variables know only the wall clock.
 */
#include <errno.h>
#include <fenv.h>
#include <pthread.h>
#include <stdlib.h>
#include <time.h>

#include "host.h"
#include "ta_port.h"
#include "ta_sys.h"
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "esp_pthread.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "tan_main.h"
#endif

/*
 * The smallest stack a game thread gets. The game asks for 32 KiB for its
 * cursor thread and for "the default" (0) for its loader; Windows gives both
 * at least its default of 1 MiB of address space. On the badge a stack is
 * real memory (PSRAM) from the first byte.
 */
#ifndef TA_THREAD_STACK_MIN
#ifdef ESP_PLATFORM
#define TA_THREAD_STACK_MIN (48u << 10)
#else
#define TA_THREAD_STACK_MIN (1u << 20)
#endif
#endif
/* The stack of a thread that asks for the default. */
#ifndef TA_THREAD_STACK_DEFAULT
#ifdef ESP_PLATFORM
#define TA_THREAD_STACK_DEFAULT (192u << 10)
#else
#define TA_THREAD_STACK_DEFAULT TA_THREAD_STACK_MIN
#endif
#endif

/* ---- threads ---- */

struct thread_start {
    void (*entry)(void *);
    void *param;
    fenv_t fenv;
};

__attribute__((weak)) void ta_hook_thread_enter(void);
__attribute__((weak)) void ta_hook_thread_leave(void);

static void *thread_main(void *arg)
{
    struct thread_start start = *(struct thread_start *)arg;
    void *cookie;

    free(arg);
    /* The floating-point modes of the thread that started this one. */
    fesetenv(&start.fenv);
    cookie = ta_crash_thread_enter();
    if (ta_hook_thread_enter != NULL)
        ta_hook_thread_enter();
    start.entry(start.param);
    if (ta_hook_thread_leave != NULL)
        ta_hook_thread_leave();
    ta_crash_thread_leave(cookie);
#ifdef ESP_PLATFORM
    ta_log("thread %u ends, %u bytes of its stack never used", host_thread_id(),
           (unsigned)uxTaskGetStackHighWaterMark(NULL));
#endif
    return NULL;
}

int host_thread_start(void (*entry)(void *), unsigned int stack, void *param)
{
    struct thread_start *start;
    pthread_attr_t attr;
    pthread_t thread;
    size_t size = stack == 0 ? TA_THREAD_STACK_DEFAULT : stack > TA_THREAD_STACK_MIN ? stack : TA_THREAD_STACK_MIN;
    int err;

    if (entry == NULL)
        return 0;
    start = malloc(sizeof *start);
    if (start == NULL)
        return 0;
    start->entry = entry;
    start->param = param;
    fegetenv(&start->fenv);

    size = (size + 4095) & ~(size_t)4095;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&attr, size);
#ifdef ESP_PLATFORM
    {
        /* The settings belong to the calling thread: put back what it had. */
        esp_pthread_cfg_t before = esp_pthread_get_default_config();
        esp_pthread_cfg_t cfg = before;

        esp_pthread_get_cfg(&before);
        cfg.stack_size = size;
        cfg.stack_alloc_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
        cfg.prio = TAN_GAME_PRIORITY;
        cfg.pin_to_core = TAN_HELPER_CORE;
        cfg.thread_name = "ta-thread";
        esp_pthread_set_cfg(&cfg);
        err = pthread_create(&thread, &attr, thread_main, start);
        esp_pthread_set_cfg(&before);
    }
#else
    err = pthread_create(&thread, &attr, thread_main, start);
#endif
    pthread_attr_destroy(&attr);
    if (err != 0) {
        ta_log("thread: cannot start (error %d, stack %u)", err, (unsigned)size);
        free(start);
        return 0;
    }
    return 1;
}

unsigned int host_thread_id(void)
{
    static unsigned int next_id;
    static _Thread_local unsigned int id;

    if (id == 0)
        id = __atomic_add_fetch(&next_id, 1, __ATOMIC_SEQ_CST);
    return id;
}

#ifdef ESP_PLATFORM
/*
 * The game's lock words are in PSRAM, and every change of them comes through
 * here. A lock in internal RAM does not depend on what an atomic instruction
 * does to an address in PSRAM.
 */
int host_atomic_exchange(int *target, int value)
{
    static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
    int before;

    portENTER_CRITICAL(&lock);
    before = *(volatile int *)target;
    *(volatile int *)target = value;
    portEXIT_CRITICAL(&lock);
    return before;
}
#else
int host_atomic_exchange(int *target, int value)
{
    return __atomic_exchange_n(target, value, __ATOMIC_SEQ_CST);
}
#endif

/* The PC's scheduler needs no help. */
void host_thread_set_priority(int level)
{
#ifdef ESP_PLATFORM
    if (level >= -2 && level <= 2)
        vTaskPrioritySet(NULL, (UBaseType_t)(TAN_GAME_PRIORITY + level));
#else
    (void)level;
#endif
}

#ifdef ESP_PLATFORM

/* ---- mutexes on the badge ---- */

void *host_mutex_create(void)
{
    return xSemaphoreCreateRecursiveMutex();
}

void host_mutex_lock(void *mutex)
{
    if (mutex != NULL)
        xSemaphoreTakeRecursive(mutex, portMAX_DELAY);
}

void host_mutex_unlock(void *mutex)
{
    if (mutex != NULL)
        xSemaphoreGiveRecursive(mutex);
}

void host_mutex_destroy(void *mutex)
{
    if (mutex != NULL)
        vSemaphoreDelete(mutex);
}

/* ---- events on the badge ---- */

/*
 * An event that resets itself lets one waiting thread go: a binary
 * semaphore. One that is reset by hand lets all go: an event group.
 */
struct event {
    SemaphoreHandle_t once;
    EventGroupHandle_t all;
};

#define EVENT_BIT 1

void *host_event_create(int manual_reset, int signalled)
{
    struct event *ev = calloc(1, sizeof *ev);

    if (ev == NULL)
        return NULL;
    if (manual_reset)
        ev->all = xEventGroupCreate();
    else
        ev->once = xSemaphoreCreateBinary();
    if (ev->all == NULL && ev->once == NULL) {
        free(ev);
        return NULL;
    }
    if (signalled)
        host_event_set(ev);
    return ev;
}

void host_event_set(void *event)
{
    struct event *ev = event;

    if (ev == NULL)
        return;
    if (ev->all != NULL)
        xEventGroupSetBits(ev->all, EVENT_BIT);
    else
        xSemaphoreGive(ev->once);   /* fails when it is signalled already: fine */
}

void host_event_reset(void *event)
{
    struct event *ev = event;

    if (ev == NULL)
        return;
    if (ev->all != NULL)
        xEventGroupClearBits(ev->all, EVENT_BIT);
    else
        xSemaphoreTake(ev->once, 0);
}

int host_event_wait(void *event, unsigned int timeout_ms)
{
    struct event *ev = event;
    TickType_t ticks;

    if (ev == NULL) {
        /* Windows fails at once. A short sleep keeps a caller's retry loop cool. */
        host_sleep_ms(1);
        return 0;
    }
    ticks = timeout_ms == HOST_WAIT_FOREVER ? portMAX_DELAY : timeout_ms == 0 ? 0 : pdMS_TO_TICKS(timeout_ms) + 1;
    if (ev->all != NULL)
        return (xEventGroupWaitBits(ev->all, EVENT_BIT, pdFALSE, pdTRUE, ticks) & EVENT_BIT) != 0;
    return xSemaphoreTake(ev->once, ticks) == pdTRUE;
}

void host_event_destroy(void *event)
{
    struct event *ev = event;

    if (ev == NULL)
        return;
    if (ev->all != NULL)
        vEventGroupDelete(ev->all);
    if (ev->once != NULL)
        vSemaphoreDelete(ev->once);
    free(ev);
}

#else

/* ---- mutexes ---- */

void *host_mutex_create(void)
{
    pthread_mutex_t *mutex = malloc(sizeof *mutex);
    pthread_mutexattr_t attr;

    if (mutex == NULL)
        return NULL;
    pthread_mutexattr_init(&attr);
    pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(mutex, &attr);
    pthread_mutexattr_destroy(&attr);
    return mutex;
}

void host_mutex_lock(void *mutex)
{
    if (mutex != NULL)
        pthread_mutex_lock(mutex);
}

void host_mutex_unlock(void *mutex)
{
    if (mutex != NULL)
        pthread_mutex_unlock(mutex);
}

void host_mutex_destroy(void *mutex)
{
    if (mutex == NULL)
        return;
    pthread_mutex_destroy(mutex);
    free(mutex);
}

/* ---- events ---- */

struct event {
    pthread_mutex_t lock;
    pthread_cond_t cond;
    clockid_t clock;    /* the clock of a timed wait */
    int manual;
    int signalled;
};

void *host_event_create(int manual_reset, int signalled)
{
    struct event *ev = malloc(sizeof *ev);
    pthread_condattr_t attr;

    if (ev == NULL)
        return NULL;
    pthread_mutex_init(&ev->lock, NULL);
    pthread_condattr_init(&attr);
    /* A clock that a change of the date does not move, where there is one. */
    ev->clock = CLOCK_REALTIME;
#ifndef TA_NO_COND_CLOCK
    if (pthread_condattr_setclock(&attr, CLOCK_MONOTONIC) == 0)
        ev->clock = CLOCK_MONOTONIC;
#endif
    pthread_cond_init(&ev->cond, &attr);
    pthread_condattr_destroy(&attr);
    ev->manual = manual_reset != 0;
    ev->signalled = signalled != 0;
    return ev;
}

void host_event_set(void *event)
{
    struct event *ev = event;

    if (ev == NULL)
        return;
    pthread_mutex_lock(&ev->lock);
    ev->signalled = 1;
    if (ev->manual)
        pthread_cond_broadcast(&ev->cond);
    else
        pthread_cond_signal(&ev->cond);
    pthread_mutex_unlock(&ev->lock);
}

void host_event_reset(void *event)
{
    struct event *ev = event;

    if (ev == NULL)
        return;
    pthread_mutex_lock(&ev->lock);
    ev->signalled = 0;
    pthread_mutex_unlock(&ev->lock);
}

int host_event_wait(void *event, unsigned int timeout_ms)
{
    struct event *ev = event;
    struct timespec end;
    int got;

    if (ev == NULL) {
        /* Windows fails at once. A short sleep keeps a caller's retry loop cool. */
        host_sleep_ms(1);
        return 0;
    }
    if (timeout_ms != HOST_WAIT_FOREVER && timeout_ms != 0) {
        clock_gettime(ev->clock, &end);
        end.tv_sec += (time_t)(timeout_ms / 1000);
        end.tv_nsec += (long)(timeout_ms % 1000) * 1000000L;
        if (end.tv_nsec >= 1000000000L) {
            end.tv_sec++;
            end.tv_nsec -= 1000000000L;
        }
    }
    pthread_mutex_lock(&ev->lock);
    while (!ev->signalled) {
        if (timeout_ms == 0)
            break;
        if (timeout_ms == HOST_WAIT_FOREVER)
            pthread_cond_wait(&ev->cond, &ev->lock);
        else if (pthread_cond_timedwait(&ev->cond, &ev->lock, &end) == ETIMEDOUT)
            break;
    }
    got = ev->signalled;
    if (got && !ev->manual)
        ev->signalled = 0;
    pthread_mutex_unlock(&ev->lock);
    return got;
}

void host_event_destroy(void *event)
{
    struct event *ev = event;

    if (ev == NULL)
        return;
    pthread_cond_destroy(&ev->cond);
    pthread_mutex_destroy(&ev->lock);
    free(ev);
}

#endif /* ESP_PLATFORM */
