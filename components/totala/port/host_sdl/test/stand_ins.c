/* SPDX-License-Identifier: MIT */
/*
 * Stand-ins for what the other writers own, for the tests of the
 * presentation layer only: ta_rt_exit (lead), and from SYS ta_log,
 * host_time_ms, host_sleep_ms, ta_time_ms and ta_data_dir.
 */
#include "../../../btm/interfaces/host.h"

#include "../../ta_port.h"

#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static pthread_mutex_t g_log_lock = PTHREAD_MUTEX_INITIALIZER;
static char g_log_text[65536];
static size_t g_log_used;

static unsigned now_ms(void)
{
    static struct timespec start;
    struct timespec now;

    clock_gettime(CLOCK_MONOTONIC, &now);
    if (start.tv_sec == 0) {
        start = now;
    }
    /* Never 0: the game takes 0 as "no time". */
    return (unsigned)((now.tv_sec - start.tv_sec) * 1000 + (now.tv_nsec - start.tv_nsec) / 1000000) + 1000u;
}

void ta_log(const char *fmt, ...)
{
    char line[1024];
    va_list args;
    size_t length;

    va_start(args, fmt);
    vsnprintf(line, sizeof(line), fmt, args);
    va_end(args);
    pthread_mutex_lock(&g_log_lock);
    fprintf(stderr, "[log %7u] %s\n", now_ms() - 1000u, line);
    length = strlen(line);
    if (g_log_used + length + 2 < sizeof(g_log_text)) {
        memcpy(g_log_text + g_log_used, line, length);
        g_log_used += length;
        g_log_text[g_log_used++] = '\n';
        g_log_text[g_log_used] = 0;
    }
    pthread_mutex_unlock(&g_log_lock);
}

/* For the tests: 1 when a logged line contains the text. */
int test_log_has(const char *text)
{
    int found;

    pthread_mutex_lock(&g_log_lock);
    found = strstr(g_log_text, text) != NULL;
    pthread_mutex_unlock(&g_log_lock);
    return found;
}

void ta_rt_exit(int code)
{
    fprintf(stderr, "[stand-in] ta_rt_exit(%d) at %u ms\n", code, now_ms() - 1000u);
    ta_pres_shutdown();
    fflush(NULL);
    _exit(code);
}

/* No folder: the music player finds no disc. */
const char *ta_data_dir(void)
{
    return "/nonexistent";
}

unsigned int host_time_ms(void)
{
    return now_ms();
}

unsigned ta_time_ms(void)
{
    return now_ms();
}

void host_sleep_ms(unsigned int ms)
{
    struct timespec nap = { (time_t)(ms / 1000u), (long)(ms % 1000u) * 1000000L };

    nanosleep(&nap, NULL);
}
