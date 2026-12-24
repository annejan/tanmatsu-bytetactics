/* SPDX-License-Identifier: MIT */
/*
 * A library for LD_PRELOAD that plays the badge's card for the PC program:
 * it finds names without regard to letter case, as FAT does, and writes one
 * line for each call below the two roots to TA_CARD_LOG:
 *
 *   <ms since the start> <call> <result> <path>
 *
 * With it a ta_path.c that was compiled with TA_PATH_FOLD_SCAN=0, as for the
 * badge, runs on the PC with the badge's calls. See card_calls.sh.
 */
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#define PATH_ROOM 1024

static int g_log = -1;
static const char *g_root[2];
static struct timespec g_start;

static int (*real_stat)(const char *, struct stat *);
static int (*real_stat64)(const char *, struct stat64 *);
static DIR *(*real_opendir)(const char *);
static int (*real_open64)(const char *, int, ...);
static FILE *(*real_fopen)(const char *, const char *);
static int (*real_mkdir)(const char *, mode_t);
static int (*real_unlink)(const char *);
static int (*real_rmdir)(const char *);
static int (*real_rename)(const char *, const char *);

__attribute__((constructor)) static void start(void)
{
    const char *log = getenv("TA_CARD_LOG");

    real_stat = dlsym(RTLD_NEXT, "stat");
    real_stat64 = dlsym(RTLD_NEXT, "stat64");
    real_opendir = dlsym(RTLD_NEXT, "opendir");
    real_open64 = dlsym(RTLD_NEXT, "open64");
    real_fopen = dlsym(RTLD_NEXT, "fopen");
    real_mkdir = dlsym(RTLD_NEXT, "mkdir");
    real_unlink = dlsym(RTLD_NEXT, "unlink");
    real_rmdir = dlsym(RTLD_NEXT, "rmdir");
    real_rename = dlsym(RTLD_NEXT, "rename");
    clock_gettime(CLOCK_MONOTONIC, &g_start);
    g_root[0] = getenv("TA_HOME");
    g_root[1] = getenv("TA_DATA_DIR");
    if (log != NULL)
        g_log = (int)syscall(SYS_open, log, O_WRONLY | O_CREAT | O_TRUNC | O_APPEND, 0666);
}

/* The length of the root that the path is in, or 0. */
static size_t on_card(const char *path)
{
    size_t best = 0;

    for (int i = 0; path != NULL && i < 2; i++) {
        size_t n = g_root[i] != NULL ? strlen(g_root[i]) : 0;

        if (n > best && strncmp(path, g_root[i], n) == 0 && (path[n] == '/' || path[n] == '\0'))
            best = n;
    }
    return best;
}

/* The path as it is spelled on disk. A part that is not there keeps its spelling. */
static const char *spelled(const char *path, char *out)
{
    size_t root = on_card(path);
    const char *s;

    if (root == 0 || strlen(path) >= PATH_ROOM)
        return path;
    memcpy(out, path, root);
    out[root] = '\0';
    for (s = path + root; *s != '\0';) {
        size_t at = strlen(out), n = strcspn(s + 1, "/");
        DIR *d = real_opendir(out);
        struct dirent *e;

        out[at] = '/';
        memcpy(out + at + 1, s + 1, n);
        out[at + 1 + n] = '\0';
        while (d != NULL && (e = readdir(d)) != NULL) {
            if (strlen(e->d_name) == n && strncasecmp(e->d_name, s + 1, n) == 0) {
                memcpy(out + at + 1, e->d_name, n);
                break;
            }
        }
        if (d != NULL)
            closedir(d);
        s += n + 1;
    }
    return out;
}

static void note(const char *call, const char *path, int ok)
{
    char line[PATH_ROOM + 64];
    struct timespec t;
    int saved = errno, n;

    if (g_log < 0 || on_card(path) == 0)
        return;
    clock_gettime(CLOCK_MONOTONIC, &t);
    n = snprintf(line, sizeof line, "%ld %s %s %s\n",
                 (t.tv_sec - g_start.tv_sec) * 1000 + (t.tv_nsec - g_start.tv_nsec) / 1000000, call,
                 ok ? "yes" : "no", path);
    if (n > 0 && n < (int)sizeof line && write(g_log, line, (size_t)n) != n)
        _exit(99);
    errno = saved;
}

int stat(const char *path, struct stat *st)
{
    char real[PATH_ROOM];
    int r = real_stat(spelled(path, real), st);

    note("stat", path, r == 0);
    return r;
}

/* components/totala/crt is compiled with 64-bit file offsets. */
int stat64(const char *path, struct stat64 *st)
{
    char real[PATH_ROOM];
    int r = real_stat64(spelled(path, real), st);

    note("stat", path, r == 0);
    return r;
}

DIR *opendir(const char *path)
{
    char real[PATH_ROOM];
    DIR *d = real_opendir(spelled(path, real));

    note("opendir", path, d != NULL);
    return d;
}

static int open_any(const char *path, int flags, int mode)
{
    char real[PATH_ROOM];
    int fd = real_open64(spelled(path, real), flags, mode);

    note("open", path, fd >= 0);
    return fd;
}

int open(const char *path, int flags, ...)
{
    va_list ap;
    int mode = 0;

    if (flags & O_CREAT) {
        va_start(ap, flags);
        mode = va_arg(ap, int);
        va_end(ap);
    }
    return open_any(path, flags, mode);
}

int open64(const char *path, int flags, ...)
{
    va_list ap;
    int mode = 0;

    if (flags & O_CREAT) {
        va_start(ap, flags);
        mode = va_arg(ap, int);
        va_end(ap);
    }
    return open_any(path, flags, mode);
}

FILE *fopen(const char *path, const char *mode)
{
    char real[PATH_ROOM];
    FILE *f = real_fopen(spelled(path, real), mode);

    note("open", path, f != NULL);
    return f;
}

int mkdir(const char *path, mode_t mode)
{
    char real[PATH_ROOM];
    int r = real_mkdir(spelled(path, real), mode);

    note("mkdir", path, r == 0);
    return r;
}

int unlink(const char *path)
{
    char real[PATH_ROOM];
    int r = real_unlink(spelled(path, real));

    note("unlink", path, r == 0);
    return r;
}

int rmdir(const char *path)
{
    char real[PATH_ROOM];
    int r = real_rmdir(spelled(path, real));

    note("rmdir", path, r == 0);
    return r;
}

int rename(const char *from, const char *to)
{
    char a[PATH_ROOM], b[PATH_ROOM];
    int r = real_rename(spelled(from, a), spelled(to, b));

    note("rename", from, r == 0);
    return r;
}
