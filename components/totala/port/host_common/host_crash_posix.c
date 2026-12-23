/* SPDX-License-Identifier: MIT */
/*
 * What happens at a fault (Linux and glibc). The badge has its own file.
 *
 * The handler writes the signal, the fault address, the registers and the
 * call chain to stderr and to ta.log, with write() only. Then it runs the
 * cleanup that the game registered (it gives the display back) and ends the
 * process with code 3, as the game's own exception filter does.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <execinfo.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>

#include "host.h"
#include "ta_port.h"
#include "ta_sys.h"

#define CRASH_EXIT_CODE 3
#define CRASH_STACK_SIZE (128 * 1024)   /* the handler's own stack */
#define CRASH_FRAMES 48
#define CRASH_CLEANUP_SECONDS 5         /* then the process ends anyway */

static const int g_signals[] = {SIGSEGV, SIGBUS, SIGFPE, SIGILL};
static int g_installed;
static int g_crashing;
static _Thread_local int g_in_handler;
static int g_probe[2] = {-1, -1};

/* ---- output that is safe in a signal handler ---- */

struct line {
    char text[256];
    size_t len;
};

static void put_text(struct line *l, const char *s)
{
    while (*s != '\0' && l->len < sizeof l->text - 1)
        l->text[l->len++] = *s++;
}

static void put_padded(struct line *l, unsigned long v, unsigned base, int width, char pad)
{
    char digits[24];
    int n = 0;

    do {
        digits[n++] = "0123456789abcdef"[v % base];
        v /= base;
    } while (v != 0);
    while (n < width)
        digits[n++] = pad;
    while (n > 0 && l->len < sizeof l->text - 1)
        l->text[l->len++] = digits[--n];
}

static void put_number(struct line *l, unsigned long v)
{
    put_padded(l, v, 10, 1, '0');
}

static void put_hex(struct line *l, uintptr_t v)
{
    put_text(l, "0x");
    put_padded(l, v, 16, 8, '0');
}

static void write_fd(int fd, const char *text, size_t len)
{
    while (fd >= 0 && len > 0) {
        ssize_t n = write(fd, text, len);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return;
        text += n;
        len -= (size_t)n;
    }
}

static void line_start(struct line *l)
{
    unsigned ms = ta_time_since_init_ms();

    l->len = 0;
    put_text(l, "[");
    put_padded(l, ms / 1000, 10, 6, ' ');
    put_text(l, ".");
    put_padded(l, ms % 1000, 10, 3, '0');
    put_text(l, "] crash: ");
}

static void line_end(struct line *l)
{
    l->text[l->len++] = '\n';
    write_fd(2, l->text, l->len);
    write_fd(ta_log_fd(), l->text, l->len);
}

/* Reads memory through the kernel, so that a bad address is an error and not a fault. */
static int safe_read(uintptr_t addr, void *out, size_t size)
{
    ssize_t n;

    if (g_probe[0] < 0)
        return 0;
    do
        n = write(g_probe[1], (const void *)addr, size);
    while (n < 0 && errno == EINTR);
    if (n != (ssize_t)size) {
        char drop[16];
        if (n > 0 && read(g_probe[0], drop, (size_t)n) < 0)
            return 0;
        return 0;
    }
    return read(g_probe[0], out, size) == (ssize_t)size;
}

static void copy_file_to(const char *path, int fd)
{
    char buf[1024];
    int in = open(path, O_RDONLY);
    ssize_t n;

    if (in < 0 || fd < 0)
        return;
    while ((n = read(in, buf, sizeof buf)) > 0)
        write_fd(fd, buf, (size_t)n);
    close(in);
}

/* ---- the handler ---- */

static const char *signal_name(int sig)
{
    switch (sig) {
    case SIGSEGV:
        return "SIGSEGV (bad memory access)";
    case SIGBUS:
        return "SIGBUS (bad memory access)";
    case SIGFPE:
        return "SIGFPE (arithmetic error)";
    case SIGILL:
        return "SIGILL (bad instruction)";
    }
    return "signal";
}

static void on_alarm(int sig)
{
    (void)sig;
    _exit(CRASH_EXIT_CODE);
}

static void on_fault(int sig, siginfo_t *info, void *context)
{
    struct line l;
    void *frames[CRASH_FRAMES];
    uintptr_t pc = 0, sp = 0, fp = 0;
    struct sigaction sa;
    sigset_t set;
    int count;

    /* A fault in this handler ends the process; another thread's fault waits. */
    if (g_in_handler)
        _exit(CRASH_EXIT_CODE);
    g_in_handler = 1;
    if (__atomic_exchange_n(&g_crashing, 1, __ATOMIC_SEQ_CST))
        for (;;)
            pause();

#if defined(__i386__)
    {
        const ucontext_t *uc = context;
        pc = (uintptr_t)uc->uc_mcontext.gregs[REG_EIP];
        sp = (uintptr_t)uc->uc_mcontext.gregs[REG_ESP];
        fp = (uintptr_t)uc->uc_mcontext.gregs[REG_EBP];
    }
#else
    (void)context;
#endif

    line_start(&l);
    put_text(&l, signal_name(sig));
    put_text(&l, ", code ");
    put_number(&l, (unsigned long)info->si_code);
    put_text(&l, ", fault address ");
    put_hex(&l, (uintptr_t)info->si_addr);
    put_text(&l, ", thread ");
    put_number(&l, host_thread_id());
    line_end(&l);

    line_start(&l);
    put_text(&l, "pc ");
    put_hex(&l, pc);
    put_text(&l, ", sp ");
    put_hex(&l, sp);
    put_text(&l, ", fp ");
    put_hex(&l, fp);
    line_end(&l);

    /* The chain of saved frame pointers: it also crosses the game's code. */
    line_start(&l);
    put_text(&l, "frames:");
    for (int i = 0; i < 16 && fp != 0; i++) {
        uintptr_t pair[2];

        if (!safe_read(fp, pair, sizeof pair))
            break;
        put_text(&l, " ");
        put_hex(&l, pair[1]);
        if (pair[0] <= fp)
            break;
        fp = pair[0];
    }
    line_end(&l);

    /* The C library's view of the same, with names where it has them. */
    line_start(&l);
    put_text(&l, "backtrace:");
    line_end(&l);
    count = backtrace(frames, CRASH_FRAMES);
    backtrace_symbols_fd(frames, count, 2);
    if (ta_log_fd() >= 0) {
        backtrace_symbols_fd(frames, count, ta_log_fd());
        /* The map of the process tells which module an address is in. */
        copy_file_to("/proc/self/maps", ta_log_fd());
    }

    /* The cleanup may hang on a lock that the fault left held. */
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_alarm;
    sigaction(SIGALRM, &sa, NULL);
    sigemptyset(&set);
    sigaddset(&set, SIGALRM);
    sigprocmask(SIG_UNBLOCK, &set, NULL);
    alarm(CRASH_CLEANUP_SECONDS);

    ta_crash_run_cleanup();
    ta_mem_report("crash");

    line_start(&l);
    put_text(&l, "exit ");
    put_number(&l, CRASH_EXIT_CODE);
    line_end(&l);
    _exit(CRASH_EXIT_CODE);
}

/* ---- set-up ---- */

void *ta_crash_thread_enter(void)
{
    stack_t ss;

    memset(&ss, 0, sizeof ss);
    ss.ss_sp = malloc(CRASH_STACK_SIZE);
    ss.ss_size = CRASH_STACK_SIZE;
    if (ss.ss_sp != NULL && sigaltstack(&ss, NULL) != 0) {
        free(ss.ss_sp);
        ss.ss_sp = NULL;
    }
    return ss.ss_sp;
}

void ta_crash_thread_leave(void *cookie)
{
    stack_t ss;

    if (cookie == NULL)
        return;
    memset(&ss, 0, sizeof ss);
    ss.ss_flags = SS_DISABLE;
    sigaltstack(&ss, NULL);
    free(cookie);
}

void host_crash_install(void)
{
    struct sigaction sa;
    void *warm[2];

    if (__atomic_exchange_n(&g_installed, 1, __ATOMIC_SEQ_CST))
        return;
    /* The first backtrace() loads a library: do that now, not in the handler. */
    backtrace(warm, 2);
    if (pipe(g_probe) != 0)
        g_probe[0] = g_probe[1] = -1;
    else {
        fcntl(g_probe[0], F_SETFD, FD_CLOEXEC);
        fcntl(g_probe[1], F_SETFD, FD_CLOEXEC);
    }
    ta_crash_thread_enter();    /* the calling thread's signal stack, kept */

    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = on_fault;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_NODEFER;
    sigemptyset(&sa.sa_mask);
    for (size_t i = 0; i < sizeof g_signals / sizeof g_signals[0]; i++)
        sigaction(g_signals[i], &sa, NULL);
}

/* ---- the debugger ---- */

static int debugger_attached(void)
{
    char buf[2048];
    int fd = open("/proc/self/status", O_RDONLY);
    ssize_t n;
    const char *p;

    if (fd < 0)
        return 0;
    n = read(fd, buf, sizeof buf - 1);
    close(fd);
    if (n <= 0)
        return 0;
    buf[n] = '\0';
    p = strstr(buf, "TracerPid:");
    return p != NULL && strtol(p + 10, NULL, 10) != 0;
}

/* Stops in a debugger when there is one. With none, a breakpoint would end the game. */
void ta_sys_debug_break(void)
{
    if (debugger_attached())
        raise(SIGTRAP);
    else
        ta_log("debug break (no debugger attached: ignored)");
}
