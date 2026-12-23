/* SPDX-License-Identifier: MIT */
/*
 * The start of the system layer: the two roots, the log and the command
 * line. Also the host functions that need no device: messages to the log,
 * the end of the program, the user's name, the fixed machine.
 */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "host.h"
#include "ta_port.h"
#include "ta_path.h"
#include "ta_sys.h"
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "esp_log.h"
#endif

/* The memory that the game is told about, when TA_MEM_MB does not say. */
#ifndef TA_MEM_MB_DEFAULT
#ifdef ESP_PLATFORM
#define TA_MEM_MB_DEFAULT 15
#else
#define TA_MEM_MB_DEFAULT 32
#endif
#endif

/* 1 when ta_log() writes a file of its own, <home root>/ta.log. */
#ifdef ESP_PLATFORM
#define TA_OWN_LOG 0
#else
#define TA_OWN_LOG 1
#endif

/* What the game sees as its own program file. */
#define TA_EXE_PATH "C:\\TA\\TotalA.exe"

/* ---- the roots ---- */

static char g_data_dir[TA_PATH_MAX];
static char g_home_dir[TA_PATH_MAX];
static int g_roots_same;
static int g_data_ro;
static int g_movies;
static pthread_once_t g_roots_once = PTHREAD_ONCE_INIT;

static void set_path(char *out, const char *a, const char *b)
{
    if (snprintf(out, TA_PATH_MAX, "%s%s", a, b) >= TA_PATH_MAX)
        out[0] = '\0';
}

/* Makes the path absolute and takes the slashes off its end. */
static void tidy_path(char *path)
{
    char cwd[TA_PATH_MAX];
    char full[TA_PATH_MAX];
    size_t len;

    if (path[0] != '/' && getcwd(cwd, sizeof cwd) != NULL &&
        snprintf(full, sizeof full, "%s/%s", cwd, path) < (int)sizeof full)
        strcpy(path, full);
    len = strlen(path);
    while (len > 1 && path[len - 1] == '/')
        path[--len] = '\0';
}

static void mkdir_all(const char *path)
{
    char part[TA_PATH_MAX];
    size_t len = strlen(path);

    if (len >= sizeof part)
        return;
    for (size_t i = 1; i <= len; i++) {
        if (path[i] != '/' && path[i] != '\0')
            continue;
        memcpy(part, path, i);
        part[i] = '\0';
        mkdir(part, 0777);
    }
}

static void roots_init(void)
{
    const char *home = getenv("HOME");
    const char *xdg = getenv("XDG_DATA_HOME");
    const char *v;
    struct stat a, b;

    if (home == NULL || home[0] == '\0')
        home = ".";

    v = getenv("TA_DATA_DIR");
    if (v != NULL && v[0] != '\0')
        set_path(g_data_dir, v, "");
    else
#ifdef TA_FIXED_DATA_DIR
        set_path(g_data_dir, TA_FIXED_DATA_DIR, "");
#else
        set_path(g_data_dir, home, "/.local/share/Steam/steamapps/common/Total Annihilation");
#endif

    v = getenv("TA_HOME");
    if (v != NULL && v[0] != '\0')
        set_path(g_home_dir, v, "");
    else
#ifdef TA_FIXED_HOME_DIR
        set_path(g_home_dir, TA_FIXED_HOME_DIR, "");
#else
    if (xdg != NULL && xdg[0] != '\0')
        set_path(g_home_dir, xdg, "/tanmatsu-ta");
    else
        set_path(g_home_dir, home, "/.local/share/tanmatsu-ta");
#endif

    tidy_path(g_data_dir);
    tidy_path(g_home_dir);
    mkdir_all(g_home_dir);

    g_roots_same = strcmp(g_data_dir, g_home_dir) == 0;
    if (!g_roots_same && stat(g_data_dir, &a) == 0 && stat(g_home_dir, &b) == 0)
        g_roots_same = a.st_ino != 0 && a.st_ino == b.st_ino && a.st_dev == b.st_dev;
    g_data_ro = !g_roots_same && access(g_data_dir, W_OK) != 0;
}

const char *ta_data_dir(void)
{
    pthread_once(&g_roots_once, roots_init);
    return g_data_dir;
}

const char *ta_home_dir(void)
{
    pthread_once(&g_roots_once, roots_init);
    return g_home_dir;
}

int ta_roots_same(void)
{
    pthread_once(&g_roots_once, roots_init);
    return g_roots_same;
}

int ta_data_read_only(void)
{
    pthread_once(&g_roots_once, roots_init);
    return g_data_ro;
}

int ta_movies_enabled(void)
{
    return g_movies;
}

/* ---- the log ---- */

static int g_log_fd = -1;

int ta_log_fd(void)
{
    return g_log_fd;
}

#ifdef ESP_PLATFORM
/*
 * To the log on the card (tpk_sdlog, started in main/main.c). It cuts a line
 * at 256 bytes, so a longer text becomes several lines.
 */
void ta_log(const char *fmt, ...)
{
    char line[1024];
    int len;
    va_list ap;

    va_start(ap, fmt);
    len = vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    if (len < 0)
        return;
    if (len > (int)sizeof line - 1)
        len = (int)sizeof line - 1;
    while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
        len--;
    for (int i = 0; i < len; i++)
        if (line[i] == '\n' || line[i] == '\r')
            line[i] = ' ';
    for (int at = 0; at < len; at += 200)
        ESP_LOGI("ta", "%.*s", len - at < 200 ? len - at : 200, line + at);
}
#else
static void write_all(int fd, const char *text, size_t len)
{
    while (len > 0) {
        ssize_t n = write(fd, text, len);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return;
        text += n;
        len -= (size_t)n;
    }
}

void ta_log(const char *fmt, ...)
{
    char line[1024];
    unsigned ms = ta_time_since_init_ms();
    int head = snprintf(line, sizeof line, "[%6u.%03u] ", ms / 1000, ms % 1000);
    int room = (int)sizeof line - head - 1;
    int len;
    va_list ap;

    va_start(ap, fmt);
    len = vsnprintf(line + head, (size_t)room, fmt, ap);
    va_end(ap);
    if (len < 0)
        len = 0;
    if (len > room - 1)
        len = room - 1;
    len += head;
    while (len > head && (line[len - 1] == '\n' || line[len - 1] == '\r'))
        len--;
    for (int i = head; i < len; i++)
        if (line[i] == '\n' || line[i] == '\r')
            line[i] = ' ';
    line[len++] = '\n';
    write_all(2, line, (size_t)len);
    if (g_log_fd >= 0)
        write_all(g_log_fd, line, (size_t)len);
}
#endif

/* Each piece of text between line ends is one log line. */
void host_log(const char *text)
{
    char line[900];

    if (text == NULL)
        return;
    while (*text != '\0') {
        size_t len = strcspn(text, "\r\n");
        if (len > 0) {
            size_t n = len < sizeof line - 1 ? len : sizeof line - 1;
            memcpy(line, text, n);
            line[n] = '\0';
            ta_log("%s", line);
        }
        text += len;
        while (*text == '\r' || *text == '\n')
            text++;
    }
}

/* ---- the command line ---- */

/* Used when the game asks before ta_sys_init() ran. */
static char g_default_cmdline[] = TA_EXE_PATH " -modules=native";
static char *g_cmdline = g_default_cmdline;

static int is_modules_option(const char *arg)
{
    return (arg[0] == '-' || arg[0] == '/') && strncasecmp(arg + 1, "modules=", 8) == 0;
}

static void build_cmdline(int argc, char **argv)
{
    size_t size = sizeof g_default_cmdline;
    int has_modules = 0;
    char *line, *p;

    for (int i = 1; i < argc; i++)
        size += strlen(argv[i]) + 3;
    line = malloc(size);
    if (line == NULL)
        return;
    p = line + sprintf(line, "%s", TA_EXE_PATH);
    for (int i = 1; i < argc; i++) {
        const char *arg = argv[i];
        int quote = arg[0] == '\0' || strpbrk(arg, " \t") != NULL;

        has_modules |= is_modules_option(arg);
        p += sprintf(p, quote ? " \"%s\"" : " %s", arg);
    }
    if (!has_modules)
        strcpy(p, " -modules=native");
    g_cmdline = line;
}

const char *host_command_line(void)
{
    return g_cmdline;
}

char *ta_sys_cmdline_tail(void)
{
    char *p = g_cmdline + strlen(TA_EXE_PATH);

    while (*p == ' ')
        p++;
    return p;
}

/* ---- start and end ---- */

void ta_sys_init(int argc, char **argv)
{
    static int done;
    char path[TA_PATH_MAX + 16];
    const char *v;
    struct stat st;

    if (done)
        return;
    done = 1;
    ta_time_init();
    pthread_once(&g_roots_once, roots_init);

#ifdef ESP_PLATFORM
    (void)path;
#else
    snprintf(path, sizeof path, "%s/ta.log", g_home_dir);
    g_log_fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
#endif

    build_cmdline(argc, argv);
    v = getenv("TA_MOVIES");
    g_movies = v != NULL && strcmp(v, "1") == 0;

    ta_log("sys: data root %s%s", g_data_dir,
           stat(g_data_dir, &st) != 0 ? " (MISSING)" : g_roots_same ? " (also the home root)" : "");
    ta_log("sys: home root %s%s", g_home_dir, TA_OWN_LOG && g_log_fd < 0 ? " (cannot write ta.log)" : "");
    ta_log("sys: command line \"%s\"", g_cmdline);
}

#ifdef ESP_PLATFORM
/* What models and scripts of later units, pictures and saved games may still need. */
#define HEAP_KEEP_BYTES (1536u << 10)

int ta_memory_low(void)
{
    return heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) < HEAP_KEEP_BYTES;
}
#else
int ta_memory_low(void)
{
    return 0;
}
#endif

void ta_sys_shutdown(void)
{
    static int done;

    if (__atomic_exchange_n(&done, 1, __ATOMIC_SEQ_CST))
        return;
    ta_mem_report("exit");
}

void host_exit(int code)
{
    ta_sys_shutdown();
    ta_rt_exit(code);
}

void host_fatal(void *owner, const char *title, const char *text)
{
    ta_log("fatal: %s: %s", title != NULL ? title : "", text != NULL ? text : "(no text)");
    if (text != NULL)
        host_message(owner, title, text, HOST_MESSAGE_ERROR | HOST_MESSAGE_SYSTEM_MODAL);
    ta_sys_shutdown();
    ta_rt_exit(1);
}

/* ---- crash report from the game's own handlers ---- */

static void (*g_crash_cleanup)(void);

void host_crash_set_cleanup(void (*cleanup)(void))
{
    g_crash_cleanup = cleanup;
}

void ta_crash_run_cleanup(void)
{
    void (*cleanup)(void) = g_crash_cleanup;

    if (cleanup != NULL)
        cleanup();
}

/*
 * The exception record is the game side's own and is not read here. The
 * report names the handler; the signal handler of host_crash_install() has
 * the details of a real fault.
 */
void host_crash_report(void *exception, const char *handler)
{
    char text[256];
    void *file;
    int len;

    if (handler == NULL)
        handler = "(no name)";
    ta_log("crash report: caught by \"%s\", exception record %p", handler, exception);
    file = host_file_open_append("C:\\TA\\ErrorLog.txt");
    if (file != NULL) {
        len = snprintf(text, sizeof text, "Exception caught by \"%.150s\" at time %u. Details are in ta.log.\r\n",
                       handler, host_wall_seconds());
        host_file_write(file, text, (unsigned)len);
        host_file_close(file);
    }
    ta_crash_run_cleanup();
}

/* ---- a machine with no helper library, no other instance ---- */

int host_debug_helper(int value)
{
    static const char text[] = "Couldn't find library 'debughelper.dll'\n";

    host_log(text);
    host_message(NULL, "Cavedog", text, HOST_MESSAGE_PLAIN);
    return value;
}

void host_debug_break(void)
{
    ta_sys_debug_break();
}

void *host_lib_open(const char *path)
{
    ta_log("lib: \"%s\" not found (this port loads no libraries)", path != NULL ? path : "");
    return NULL;
}

void *host_lib_symbol(void *lib, const char *name)
{
    (void)lib;
    (void)name;
    return NULL;
}

void host_lib_close(void *lib)
{
    (void)lib;
}

int host_instance_running(const char *name)
{
    (void)name;
    return 0;
}

unsigned int host_user_name(char *buf, unsigned int size)
{
    static const char *const vars[] = {"TA_USER", "USER", "LOGNAME"};
    const char *name = NULL;
    size_t len;

    for (size_t i = 0; i < sizeof vars / sizeof vars[0] && name == NULL; i++) {
        name = getenv(vars[i]);
        if (name != NULL && name[0] == '\0')
            name = NULL;
    }
    if (name == NULL)
        name = "Player";
    len = strlen(name);
    if (buf == NULL || len + 1 > size)
        return 0;
    memcpy(buf, name, len + 1);
    return (unsigned int)len + 1;
}

/* A fixed machine, so that the PC sizes its caches as the badge will. */
void host_memory_status(struct host_memory *status)
{
    const char *v = getenv("TA_MEM_MB");
    unsigned long mb = v != NULL ? strtoul(v, NULL, 10) : 0;

    if (mb == 0)
        mb = TA_MEM_MB_DEFAULT;
    if (mb > 2047)
        mb = 2047;      /* the game reads the total as a signed int */
    status->total = (unsigned int)mb << 20;
    status->available = status->total / 4 * 3;
}

/* The window is not ours: the presentation layer may give the text. */
__attribute__((weak)) unsigned ta_hook_clipboard_text(char *buf, unsigned size);

unsigned int host_clipboard_text_get(void *owner, char *buf, unsigned int size)
{
    (void)owner;
    if (ta_hook_clipboard_text != NULL && buf != NULL && size != 0)
        return ta_hook_clipboard_text(buf, size);
    return 0;
}
