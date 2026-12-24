/* SPDX-License-Identifier: MIT */
/*
 * The PPA's driver ends a job in an interrupt on core 0 while the scan task
 * gives it the next one on core 1. This runs the driver's own functions
 * (ppa_jobs.inc, cut from ppa_core.c by run.sh) on two "cores" in every order.
 * Each job must be started, once, and never while another one runs.
 *
 * The cores change places before each lock and each semaphore. A piece under a
 * lock runs in one go: the other core would have to wait for that lock.
 */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/queue.h>
#include <ucontext.h>

/* ---- What the functions need --------------------------------------------- */

typedef int esp_err_t;
#define ESP_OK 0
typedef int BaseType_t;
typedef unsigned TickType_t;
typedef int portMUX_TYPE;
typedef struct semaphore {
    int count;
} *SemaphoreHandle_t;
typedef struct queue {
    int count;
} *QueueHandle_t;
#define pdTRUE 1
#define pdFALSE 0
#define portMAX_DELAY ((TickType_t)-1)

typedef enum { PPA_TRANS_MODE_BLOCKING, PPA_TRANS_MODE_NON_BLOCKING } ppa_trans_mode_t;
typedef struct ppa_client_t ppa_client_t;
typedef ppa_client_t *ppa_client_handle_t;
typedef struct {
    int unused;
} ppa_event_data_t;
typedef bool (*ppa_event_callback_t)(ppa_client_handle_t client, ppa_event_data_t *event, void *user);
typedef struct {
    portMUX_TYPE spinlock;
    SemaphoreHandle_t sem;
    STAILQ_HEAD(trans, ppa_trans_s) trans_stailq;
} ppa_engine_t;
struct ppa_client_t {
    uint32_t trans_cnt;
    portMUX_TYPE spinlock;
    ppa_event_callback_t done_cb;
    QueueHandle_t trans_elm_ptr_queue;
};
typedef struct {
    void *user_config;
} dma2d_trans_config_t;
typedef struct ppa_trans_s {
    STAILQ_ENTRY(ppa_trans_s) entry;
    dma2d_trans_config_t *trans_desc;
    SemaphoreHandle_t sem;
    ppa_client_t *client;
    void *user_data;
} ppa_trans_t;
typedef struct {
    ppa_engine_t *ppa_engine;
} ppa_dma2d_trans_on_picked_config_t;
typedef void *dma2d_channel_handle_t;
typedef struct {
    int unused;
} dma2d_event_data_t;

static int g_bad;
static int g_locked;
static ucontext_t g_main, g_core[2];
static int g_now;
static ppa_trans_t *g_running;      /* the job that the PPA works on */
static int g_started, g_ended;

static void check(int good, const char *what)
{
    if (!good && g_bad++ < 10) {
        printf("BAD: %s\n", what);
    }
}

/* The other core can come first here. */
static void step(void)
{
    if (g_locked == 0) {
        swapcontext(&g_core[g_now], &g_main);
    }
}

static void lock(portMUX_TYPE *mux)
{
    step();
    check(*mux == 0, "a lock is taken once");
    *mux = 1;
    g_locked++;
}

static void unlock(portMUX_TYPE *mux)
{
    *mux = 0;
    g_locked--;
}
#define portENTER_CRITICAL(mux) lock(mux)
#define portEXIT_CRITICAL(mux) unlock(mux)
#define portENTER_CRITICAL_ISR(mux) lock(mux)
#define portEXIT_CRITICAL_ISR(mux) unlock(mux)

static BaseType_t xSemaphoreTake(SemaphoreHandle_t s, TickType_t ticks)
{
    step();
    check(ticks == 0, "nothing waits in this test");
    if (s->count == 0) {
        return pdFALSE;
    }
    s->count = 0;
    return pdTRUE;
}

static BaseType_t xSemaphoreGive(SemaphoreHandle_t s)
{
    step();
    s->count = 1;
    return pdTRUE;
}

static BaseType_t xSemaphoreGiveFromISR(SemaphoreHandle_t s, BaseType_t *woken)
{
    *woken = pdFALSE;
    return xSemaphoreGive(s);
}

static BaseType_t xQueueSendFromISR(QueueHandle_t q, ppa_trans_t **trans, BaseType_t *woken)
{
    (void)trans;
    *woken = pdFALSE;
    step();
    q->count++;
    return pdTRUE;
}

static esp_err_t ppa_dma2d_enqueue(ppa_trans_t *trans)
{
    step();
    check(g_running == NULL, "one job at a time");
    g_running = trans;
    g_started++;
    return ESP_OK;
}

bool ppa_recycle_transaction(ppa_client_handle_t ppa_client, ppa_trans_t *trans_elm);
#include "ppa_jobs.inc"

/* ---- The test ------------------------------------------------------------ */

/* More choices than one order needs. */
#define CHOICES 16

static struct semaphore g_engine_sem, g_trans_sem[2];
static struct queue g_queue;
static ppa_engine_t g_engine = { .sem = &g_engine_sem };
static ppa_client_t g_client;
static ppa_dma2d_trans_on_picked_config_t g_picked = { &g_engine };
static dma2d_trans_config_t g_desc = { &g_picked };
static ppa_trans_t g_trans[2];
static int g_finished[2];

static bool job_done(ppa_client_handle_t client, ppa_event_data_t *event, void *user)
{
    (void)client, (void)event, (void)user;
    g_ended++;
    return false;
}

/* The PPA is done with its job: the 2D-DMA's channels are free, then comes the driver's callback. */
static void end_job(void)
{
    ppa_trans_t *trans = g_running;

    g_running = NULL;
    ppa_transaction_done_cb(NULL, NULL, trans);
}

static void core0(void)
{
    end_job();
    g_finished[0] = 1;
}

static void core1(void)
{
    check(ppa_do_operation(&g_client, &g_engine, &g_trans[1], PPA_TRANS_MODE_NON_BLOCKING) == ESP_OK, "a job is taken");
    g_finished[1] = 1;
}

static void run(int core, void (*code)(void))
{
    static _Alignas(16) char stack[2][256 * 1024];

    getcontext(&g_core[core]);
    g_core[core].uc_stack.ss_sp = stack[core];
    g_core[core].uc_stack.ss_size = sizeof(stack[core]);
    g_core[core].uc_link = &g_main;
    makecontext(&g_core[core], code, 0);
    g_finished[core] = 0;
}

static void go_on(int core)
{
    g_now = core;
    swapcontext(&g_main, &g_core[core]);
}

/* Job 0 ends on core 0 while core 1 gives job 1. Each bit of `order` says which core goes on. */
static void one_order(unsigned order)
{
    int i, choices = 0;

    memset(g_trans, 0, sizeof(g_trans));
    memset(g_trans_sem, 0, sizeof(g_trans_sem));
    memset(&g_client, 0, sizeof(g_client));
    g_client.done_cb = job_done;
    g_client.trans_elm_ptr_queue = &g_queue;
    g_queue.count = 0;
    STAILQ_INIT(&g_engine.trans_stailq);
    for (i = 0; i < 2; i++) {
        g_trans[i].trans_desc = &g_desc;
        g_trans[i].sem = &g_trans_sem[i];
        g_trans[i].client = &g_client;
    }
    STAILQ_INSERT_TAIL(&g_engine.trans_stailq, &g_trans[0], entry);
    g_client.trans_cnt = 1;
    g_engine_sem.count = 0;
    g_running = &g_trans[0];
    g_started = 1;
    g_ended = 0;
    run(0, core0);
    run(1, core1);
    while (!g_finished[0] && !g_finished[1]) {
        go_on(order >> choices++ & 1);
        check(choices <= CHOICES, "every order is tried");
    }
    while (!g_finished[0] || !g_finished[1]) {
        go_on(g_finished[0]);
    }
    check(g_started == 2 && g_running == &g_trans[1], "the new job is started");
    if (g_running != NULL) {
        run(0, core0);
        while (!g_finished[0]) {
            go_on(0);
        }
    }
    check(g_ended == 2 && g_running == NULL && g_client.trans_cnt == 0 && g_queue.count == 2, "both jobs are ended");
    check(STAILQ_EMPTY(&g_engine.trans_stailq) && g_engine_sem.count == 1, "the engine is free after them");
}

int main(void)
{
    unsigned order;

    for (order = 0; order < 1u << CHOICES; order++) {
        one_order(order);
    }
    printf("%s\n", g_bad == 0 ? "PPA TEST OK" : "PPA TEST FAILED");
    return g_bad != 0;
}
