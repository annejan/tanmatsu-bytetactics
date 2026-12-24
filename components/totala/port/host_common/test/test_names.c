/* SPDX-License-Identifier: MIT */
/*
 * Compares the path layer with its lists of names (TA_PATH_ROOT_NAMES=1)
 * with the same source without them, through the functions that the game
 * calls: host_file.c and the C runtime's tacrt_io.c.
 *
 * run.sh links both ways into this program: every name of the one starts
 * with idx_, of the other with pln_. Each way works in folders of its own,
 * which start equal, and gets the same calls. The answers and the folders
 * must stay equal.
 *
 * With "fat" the functions below find names as the badge's card does:
 * without regard to letter case, without dots and spaces at the end of a
 * name, and by the short name (LONGNA~1). Both ways are then compiled with
 * TA_PATH_FOLD_SCAN=0, as for the badge.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "host.h"
#include "ta_path.h"

#define ROOM 1024

enum { IDX, PLN };
enum { TWO, INSIDE, ONE, LAYOUTS };     /* INSIDE: the settings folder is in the game's folder */
static const char *const g_layout_name[] = {"two folders", "one inside the other", "one folder"};

struct finddata {
    uint32_t attrib;
    int32_t time_create, time_access, time_write;
    uint32_t size;
    char name[260];
};

static int g_fat;
static char g_top[2][ROOM], g_data[2][ROOM], g_home[2][ROOM];
static int g_same, g_read_only;
/* Calls of the way with the lists. */
static int g_stats, g_opendirs, g_opens;
static size_t g_heap;
/* Faults, only for the way with the lists: reads of a folder and memory. */
static int g_fail_read = -1, g_fail_memory;

/* ---- the card ---- */

static int up(unsigned char c)
{
    /* Two letters of code page 437, as a sample. */
    if (c == 0x82)
        return 0x90;
    if (c == 0x84)
        return 0x8E;
    return c >= 'a' && c <= 'z' ? c - 32 : c;
}

static int same_n(const char *a, const char *b, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if (up((unsigned char)a[i]) != up((unsigned char)b[i]))
            return 0;
    return 1;
}

/* 1 when a name on the card answers to the name of length n that was asked for. */
static int answers(const char *disk, const char *name, size_t n)
{
    size_t len = strlen(disk);

    if (len == n && same_n(disk, name, n))
        return 1;
    return n == 8 && memcmp(name + 6, "~1", 2) == 0 && len > 8 && strchr(disk, '.') == NULL && same_n(disk, name, 6);
}

/* The path as the card spells it. A part that is not there keeps its spelling. */
static const char *spelled(int way, const char *path, char *out)
{
    size_t top = strlen(g_top[way]);
    const char *s;

    if (!g_fat || strncmp(path, g_top[way], top) != 0)
        return path;
    memcpy(out, path, top);
    out[top] = '\0';
    for (s = path + top; *s != '\0';) {
        size_t at = strlen(out), whole = strcspn(s + 1, "/"), n = whole;
        DIR *d = opendir(out);
        struct dirent *e;
        int found = 0;

        while (n > 0 && (s[n] == '.' || s[n] == ' '))
            n--;
        if (at + n + 2 > ROOM)
            abort();
        out[at] = '/';
        memcpy(out + at + 1, s + 1, n);
        out[at + 1 + n] = '\0';
        while (d != NULL && (e = readdir(d)) != NULL) {
            if (!answers(e->d_name, s + 1, n) || (found && strcmp(e->d_name, out + at + 1) > 0))
                continue;
            strcpy(out + at + 1, e->d_name);
            found = 1;
        }
        if (d != NULL)
            closedir(d);
        s += whole + 1;
    }
    return out;
}

/* ---- what the two ways call in place of the system ---- */

#define CARD(way, prefix)                                                                       \
    int prefix##stat(const char *path, struct stat *st)                                         \
    {                                                                                           \
        char real[ROOM];                                                                        \
        g_stats += way == IDX;                                                                  \
        return stat(spelled(way, path, real), st);                                              \
    }                                                                                           \
    int prefix##stat64(const char *path, struct stat64 *st)                                     \
    {                                                                                           \
        char real[ROOM];                                                                        \
        g_stats += way == IDX;                                                                  \
        return stat64(spelled(way, path, real), st);                                            \
    }                                                                                           \
    DIR *prefix##opendir(const char *path)                                                      \
    {                                                                                           \
        char real[ROOM];                                                                        \
        g_opendirs += way == IDX;                                                               \
        return opendir(spelled(way, path, real));                                               \
    }                                                                                           \
    static int prefix##open_any(const char *path, int flags, int mode)                          \
    {                                                                                           \
        char real[ROOM];                                                                        \
        g_opens += way == IDX;                                                                  \
        return open(spelled(way, path, real), flags, mode);                                     \
    }                                                                                           \
    int prefix##open(const char *path, int flags, ...)                                          \
    {                                                                                           \
        return prefix##open_any(path, flags, 0666);                                             \
    }                                                                                           \
    int prefix##open64(const char *path, int flags, ...)                                        \
    {                                                                                           \
        return prefix##open_any(path, flags, 0666);                                             \
    }                                                                                           \
    FILE *prefix##fopen(const char *path, const char *mode)                                     \
    {                                                                                           \
        char real[ROOM];                                                                        \
        g_opens += way == IDX;                                                                  \
        return fopen(spelled(way, path, real), mode);                                           \
    }                                                                                           \
    int prefix##mkdir(const char *path, mode_t mode)                                            \
    {                                                                                           \
        char real[ROOM];                                                                        \
        return mkdir(spelled(way, path, real), mode);                                           \
    }                                                                                           \
    int prefix##rmdir(const char *path)                                                         \
    {                                                                                           \
        char real[ROOM];                                                                        \
        return rmdir(spelled(way, path, real));                                                 \
    }                                                                                           \
    int prefix##unlink(const char *path)                                                        \
    {                                                                                           \
        char real[ROOM];                                                                        \
        return unlink(spelled(way, path, real));                                                \
    }                                                                                           \
    int prefix##rename(const char *from, const char *to)                                        \
    {                                                                                           \
        char a[ROOM], b[ROOM];                                                                  \
        return rename(spelled(way, from, a), spelled(way, to, b));                              \
    }                                                                                           \
    const char *prefix##ta_home_dir(void) { return g_home[way]; }                               \
    const char *prefix##ta_data_dir(void) { return g_data[way]; }                               \
    int prefix##ta_roots_same(void) { return g_same; }                                          \
    int prefix##ta_data_read_only(void) { return g_read_only; }                                 \
    int prefix##ta_movies_enabled(void) { return 0; }                                           \
    void prefix##ta_log(const char *fmt, ...) { (void)fmt; }                                    \
    void *prefix##tacrt_malloc(size_t n) { return malloc(n); }                                  \
    int *prefix##tacrt_errno(void) { static __thread int e; return &e; }                        \
    void prefix##tacrt_set_errno_from_host(int e) { *prefix##tacrt_errno() = 1000 + e; }        \
    int prefix##ta_path_read(const char *, char *, size_t);                                     \
    int prefix##ta_path_write(const char *, char *, size_t, int);                               \
    void prefix##ta_path_getcwd(char *, size_t);                                                \
    ta_dir *prefix##ta_dir_open(const char *);                                                  \
    ta_dir *prefix##ta_dir_open_dots(const char *);                                             \
    int prefix##ta_dir_next(ta_dir *, struct ta_dir_entry *);                                   \
    void prefix##ta_dir_close(ta_dir *);                                                        \
    void *prefix##host_file_open_read(const char *);                                            \
    void *prefix##host_file_create(const char *, unsigned);                                     \
    void *prefix##host_file_open_append(const char *);                                          \
    unsigned prefix##host_file_read(void *, void *, unsigned);                                  \
    unsigned prefix##host_file_write(void *, const void *, unsigned);                           \
    void prefix##host_file_close(void *);                                                       \
    int prefix##host_dir_create(const char *);                                                  \
    int prefix##host_dir_set_current(const char *);                                             \
    int prefix##tacrt_remove(const char *);                                                     \
    int prefix##tacrt_rename(const char *, const char *);                                       \
    int prefix##tacrt_mkdir(const char *);                                                      \
    int prefix##tacrt_rmdir(const char *);                                                      \
    int prefix##tacrt_access(const char *, int);                                                \
    int prefix##tacrt_open(const char *, int, ...);                                             \
    long prefix##tacrt_findfirst(const char *, struct finddata *);                              \
    int prefix##tacrt_findnext(long, struct finddata *);                                        \
    int prefix##tacrt_findclose(long)

CARD(IDX, idx_);
CARD(PLN, pln_);

struct dirent *idx_readdir(DIR *d)
{
    if (g_fail_read == 0) {
        errno = EIO;
        return NULL;
    }
    if (g_fail_read > 0)
        g_fail_read--;
    return readdir(d);
}

struct dirent *pln_readdir(DIR *d)
{
    return readdir(d);
}

void *idx_realloc(void *p, size_t n)
{
    if (g_fail_memory)
        return NULL;
    g_heap += n;
    return realloc(p, n);
}

void *pln_realloc(void *p, size_t n)
{
    return realloc(p, n);
}

struct way {
    int (*path_read)(const char *, char *, size_t);
    int (*path_write)(const char *, char *, size_t, int);
    void (*path_getcwd)(char *, size_t);
    ta_dir *(*dir_open)(const char *);
    ta_dir *(*dir_open_dots)(const char *);
    int (*dir_next)(ta_dir *, struct ta_dir_entry *);
    void (*dir_close)(ta_dir *);
    void *(*open_read)(const char *);
    void *(*create)(const char *, unsigned);
    void *(*append)(const char *);
    unsigned (*read)(void *, void *, unsigned);
    unsigned (*write)(void *, const void *, unsigned);
    void (*close)(void *);
    int (*dir_create)(const char *);
    int (*chdir)(const char *);
    int (*remove)(const char *);
    int (*rename)(const char *, const char *);
    int (*mkdir)(const char *);
    int (*rmdir)(const char *);
    int (*access)(const char *, int);
    int (*open)(const char *, int, ...);
    long (*findfirst)(const char *, struct finddata *);
    int (*findnext)(long, struct finddata *);
    int (*findclose)(long);
    int *(*error)(void);
    int (*card_rename)(const char *, const char *);
    FILE *(*card_fopen)(const char *, const char *);
};

#define WAY(p)                                                                                              \
    {p##ta_path_read, p##ta_path_write, p##ta_path_getcwd, p##ta_dir_open, p##ta_dir_open_dots,             \
     p##ta_dir_next, p##ta_dir_close, p##host_file_open_read, p##host_file_create, p##host_file_open_append, \
     p##host_file_read, p##host_file_write, p##host_file_close, p##host_dir_create, p##host_dir_set_current, \
     p##tacrt_remove, p##tacrt_rename, p##tacrt_mkdir, p##tacrt_rmdir, p##tacrt_access, p##tacrt_open,       \
     p##tacrt_findfirst, p##tacrt_findnext, p##tacrt_findclose, p##tacrt_errno, p##rename, p##fopen}

static const struct way g_way[2] = {WAY(idx_), WAY(pln_)};

/* ---- random numbers and names ---- */

static uint32_t g_rand = 1;

static unsigned rnd(unsigned n)
{
    g_rand ^= g_rand << 13;
    g_rand ^= g_rand >> 17;
    g_rand ^= g_rand << 5;
    return g_rand % n;
}

/* Few names, so that they meet: in both roots, in both cases, as a file here and a folder there. */
static const char *const g_parts[] = {
    "units", "Units", "UNITS", "guis", "Guis", "a.txt", "A.TXT", "b.txt", "savegame", "SaveGame", "x", "X",
    "settings.ini", "Settings.INI", "settings.ini.tmp", "intro.zrb", "new one", "New One", "longfolder",
    "LongFolder", "longfo~1", "LONGFO~1", "x.", "units ", "a.txt.", "caf\x82", "CAF\x90", "test", "none", "None2",
};
#define PARTS (sizeof g_parts / sizeof g_parts[0])

static int second_spelling(const char *part)
{
    char end = part[strlen(part) - 1];

    return end == '.' || end == ' ' || strpbrk(part, "~\x82\x90") != NULL;
}

static void random_path(char *out, size_t size, int wild)
{
    static const char *const starts[] = {"C:\\TA\\", "c:/ta/", "", "", "\\TA\\", ".\\", "..\\TA\\", "C:\\TA\\units\\..\\"};
    static const char *const wilds[] = {"*.*", "*", "*.txt", "u*", "?", "S*.*", "*.", "n*"};
    int depth = 1 + (int)rnd(10) / 5 + (int)rnd(10) / 9;
    size_t len = (size_t)snprintf(out, size, "%s", starts[rnd(sizeof starts / sizeof starts[0])]);

    if (rnd(60) == 0) {
        snprintf(out, size, "%s", rnd(2) ? "C:\\TA" : "C:\\");
        return;
    }
    for (int i = 0; i < depth; i++) {
        const char *part = g_parts[rnd(PARTS)];

        /*
         * With one folder the list has never known a second spelling of a
         * name, and the game has no such names: it stays like that.
         */
        while (g_fat && g_same && second_spelling(part))
            part = g_parts[rnd(PARTS)];
        if (wild && i == depth - 1)
            part = wilds[rnd(sizeof wilds / sizeof wilds[0])];
        len += (size_t)snprintf(out + len, size - len, "%s%s", i > 0 ? (rnd(4) ? "\\" : "/") : "", part);
    }
}

/* ---- the folders ---- */

static void put(int way, const char *root, const char *rel, const char *text)
{
    char path[ROOM * 2], real[ROOM];
    FILE *f;

    for (const char *p = strchr(rel, '/'); p != NULL; p = strchr(p + 1, '/')) {
        snprintf(path, sizeof path, "%s/%.*s", root, (int)(p - rel), rel);
        mkdir(spelled(way, path, real), 0777);
    }
    snprintf(path, sizeof path, "%s/%s", root, rel);
    if (rel[strlen(rel) - 1] == '/')
        return;
    f = fopen(spelled(way, path, real), "w");
    if (f != NULL) {
        fputs(text, f);
        fclose(f);
    }
}

static void put_both(int home, const char *rel, const char *text)
{
    for (int way = 0; way < 2; way++)
        put(way, home ? g_home[way] : g_data[way], rel, text);
}

static void make_roots(const char *base, int layout)
{
    for (int way = 0; way < 2; way++) {
        snprintf(g_top[way], ROOM, "%.900s/%s", base, way == IDX ? "idx" : "pln");
        snprintf(g_data[way], ROOM, "%.900s/game", g_top[way]);
        if (layout == TWO)
            snprintf(g_home[way], ROOM, "%.900s/set", g_top[way]);
        else
            snprintf(g_home[way], ROOM, "%.900s%s", g_data[way], layout == INSIDE ? "/test" : "");
        mkdir(g_top[way], 0777);
        mkdir(g_data[way], 0777);
        mkdir(g_home[way], 0777);
    }
    g_same = layout == ONE;
}

static void random_folders(void)
{
    for (int i = 0, n = 4 + (int)rnd(14); i < n; i++) {
        char rel[128], text[16];
        size_t len = 0;

        for (int d = 0, depth = 1 + (int)rnd(3); d < depth; d++)
            len += (size_t)snprintf(rel + len, sizeof rel - len, "%s%s", d ? "/" : "", g_parts[rnd(PARTS)]);
        if (rnd(4) == 0)
            snprintf(rel + len, sizeof rel - len, "/");
        snprintf(text, sizeof text, "%u", rnd(100000));
        put_both((int)rnd(2), rel, text);
    }
}

/* A line for each entry below the folder, in a fixed order: the path, and a file's bytes. */
static size_t describe(const char *top, const char *rel, char *out, size_t size)
{
    char path[ROOM * 2], sub[ROOM * 2];
    struct dirent **list;
    size_t len = 0;
    int n;

    snprintf(path, sizeof path, "%s%s", top, rel);
    n = scandir(path, &list, NULL, alphasort);
    for (int i = 0; i < n; i++) {
        const char *name = list[i]->d_name;
        struct stat st;

        if (strcmp(name, ".") != 0 && strcmp(name, "..") != 0) {
            snprintf(sub, sizeof sub, "%s/%s", rel, name);
            snprintf(path, sizeof path, "%s%s", top, sub);
            if (stat(path, &st) != 0)
                abort();
            len += (size_t)snprintf(out + len, size - len, "%s%s ", sub, S_ISDIR(st.st_mode) ? "/" : "");
            if (S_ISREG(st.st_mode)) {
                int fd = open(path, O_RDONLY);
                ssize_t got = read(fd, out + len, size - len - 2);

                len += got > 0 ? (size_t)got : 0;
                close(fd);
            }
            len += (size_t)snprintf(out + len, size - len, "\n");
            if (len + ROOM * 3 > size)
                abort();
            if (S_ISDIR(st.st_mode))
                len += describe(top, sub, out + len, size - len);
        }
        free(list[i]);
    }
    if (n >= 0)
        free(list);
    out[len] = '\0';
    return len;
}

/* ---- the calls, each with its answer as text ---- */

struct call {
    int op;
    char a[256], b[256];
    char text[16];
};

enum {
    OP_READ, OP_ACCESS, OP_PATH, OP_CREATE, OP_APPEND, OP_WRITE_PATH, OP_COPY_UP, OP_OPEN, OP_MKDIR, OP_DIR_CREATE,
    OP_REMOVE, OP_RMDIR, OP_RENAME, OP_CHDIR, OP_LIST, OP_LIST_DOTS, OP_FIND, OP_SETTINGS, OPS
};

/* The path without the folder that differs between the two ways. */
static const char *inside(int way, const char *host)
{
    size_t n = strlen(g_top[way]);

    return strncmp(host, g_top[way], n) == 0 ? host + n : host;
}

static void run_call(int way, const struct call *c, char *out, size_t size)
{
    static const int open_flags[] = {0, 1, 2, 0x100, 0x101, 0x102, 0x302, 0x502, 0x10A, 0x202};
    const struct way *w = &g_way[way];
    char host[TA_PATH_MAX], buf[64];
    struct ta_dir_entry e;
    struct finddata fd;
    size_t len = 0;
    ta_dir *d;
    void *f;
    long h;
    int r;

    *w->error() = 0;
    out[0] = '\0';
    switch (c->op) {
    case OP_READ:
        f = w->open_read(c->a);
        r = f != NULL ? (int)w->read(f, buf, sizeof buf - 1) : -1;
        snprintf(out, size, "%d %.*s", r, r > 0 ? r : 0, buf);
        w->close(f);
        break;
    case OP_ACCESS:
        r = w->access(c->a, 0);
        snprintf(out, size, "%d %d", r, *w->error());
        break;
    case OP_PATH:
        r = w->path_read(c->a, host, sizeof host);
        snprintf(out, size, "%d %s", r, r == 0 ? inside(way, host) : "");
        break;
    case OP_CREATE:
    case OP_APPEND:
        f = c->op == OP_CREATE ? w->create(c->a, 0) : w->append(c->a);
        r = f != NULL ? (int)w->write(f, c->text, (unsigned)strlen(c->text)) : -1;
        w->close(f);
        snprintf(out, size, "%d", r);
        break;
    case OP_WRITE_PATH:
    case OP_COPY_UP:
        r = w->path_write(c->a, host, sizeof host, c->op == OP_COPY_UP);
        snprintf(out, size, "%d %s", r, r == 0 ? inside(way, host) : "");
        break;
    case OP_OPEN:
        r = w->open(c->a, open_flags[(unsigned char)c->text[0] % (sizeof open_flags / sizeof open_flags[0])]);
        snprintf(out, size, "%s %d", r >= 0 ? "open" : "no", *w->error());
        if (r >= 0) {
            ssize_t n = write(r, c->text, strlen(c->text));

            snprintf(out + strlen(out), size - strlen(out), " %d", (int)n);
            close(r);
        }
        break;
    case OP_MKDIR:
        r = w->mkdir(c->a);
        snprintf(out, size, "%d %d", r, *w->error());
        break;
    case OP_DIR_CREATE:
        snprintf(out, size, "%d", w->dir_create(c->a));
        break;
    case OP_REMOVE:
        r = w->remove(c->a);
        snprintf(out, size, "%d %d", r, *w->error());
        break;
    case OP_RMDIR:
        r = w->rmdir(c->a);
        snprintf(out, size, "%d %d", r, *w->error());
        break;
    case OP_RENAME:
        r = w->rename(c->a, c->b);
        snprintf(out, size, "%d %d", r, *w->error());
        break;
    case OP_CHDIR:
        r = w->chdir(c->a);
        w->path_getcwd(host, sizeof host);
        snprintf(out, size, "%d %s", r, host);
        break;
    case OP_LIST:
    case OP_LIST_DOTS:
        d = c->op == OP_LIST ? w->dir_open(c->a) : w->dir_open_dots(c->a);
        len = (size_t)snprintf(out, size, "%s", d != NULL ? "list" : "none");
        while (d != NULL && w->dir_next(d, &e) && len + 300 < size)
            len += (size_t)snprintf(out + len, size - len, "|%s %u %d %d", e.name, e.size, e.is_dir, e.read_only);
        w->dir_close(d);
        break;
    case OP_FIND:
        h = w->findfirst(c->a, &fd);
        len = (size_t)snprintf(out, size, "%ld %d", h, *w->error());
        while (h > 0 && len + 300 < size) {
            len += (size_t)snprintf(out + len, size - len, "|%s %u %u", fd.name, fd.size, fd.attrib);
            if (w->findnext(h, &fd) != 0)
                break;
        }
        if (h > 0)
            w->findclose(h);
        break;
    case OP_SETTINGS: {
        /* As host_settings.c saves them: not through the path layer. */
        char path[ROOM * 2], tmp[ROOM * 2];

        snprintf(path, sizeof path, "%s/settings.ini", g_home[way]);
        snprintf(tmp, sizeof tmp, "%s/settings.ini.tmp", g_home[way]);
        f = w->card_fopen(tmp, "w");
        if (f != NULL) {
            fputs(c->text, f);
            fclose(f);
            if (c->text[0] % 4 != 0)
                w->card_rename(tmp, path);
        }
        break;
    }
    }
}

static const char *const g_op_name[OPS] = {
    "read", "access", "path", "create", "append", "write path", "copy up", "open", "mkdir", "dir create",
    "remove", "rmdir", "rename", "chdir", "list", "list with dots", "find", "settings",
};

static void random_call(struct call *c)
{
    /* Questions are most of what the game asks. */
    c->op = rnd(3) == 0 ? (int)rnd(3) : (int)rnd(OPS);
    /* With one folder the list does not know this file until the next start; the game never asks for it. */
    if (c->op == OP_SETTINGS && g_same)
        c->op = OP_READ;
    random_path(c->a, sizeof c->a, c->op == OP_LIST || c->op == OP_LIST_DOTS || c->op == OP_FIND ? rnd(4) != 0 : 0);
    random_path(c->b, sizeof c->b, 0);
    snprintf(c->text, sizeof c->text, "%u", rnd(100000));
}

/* ---- one round, in a process of its own, because the lists live as long as the process ---- */

static int compare_folders(unsigned seed, int step)
{
    static char a[1 << 18], b[1 << 18];

    describe(g_top[IDX], "", a, sizeof a);
    describe(g_top[PLN], "", b, sizeof b);
    if (strcmp(a, b) == 0)
        return 0;
    printf("FAIL seed %u call %d: the folders differ\n-- with the lists:\n%s-- without:\n%s", seed, step, a, b);
    return 1;
}

static int random_round(const char *base, unsigned seed, int calls)
{
    static char a[1 << 16], b[1 << 16];
    struct call c;
    int layout, fault;

    g_rand = seed * 2654435761u + 1;
    if (g_rand == 0)
        g_rand = 1;
    for (int i = 0; i < 8; i++)
        rnd(2);
    layout = (int)rnd(LAYOUTS);
    g_read_only = layout != ONE && rnd(2);
    make_roots(base, layout);
    random_folders();
    /* Sometimes a list cannot be read, or not all of it. With one folder only memory can fail here. */
    fault = (int)rnd(8);
    if (g_fat && fault < 2) {
        if (fault == 0 && layout != ONE)
            g_fail_read = (int)rnd(6);
        else
            g_fail_memory = 1;
        run_call(IDX, &(struct call){.op = OP_PATH, .a = "C:\\TA\\nothing\\here"}, a, sizeof a);
        g_fail_read = -1;
        g_fail_memory = 0;
    }
    for (int i = 0; i < calls; i++) {
        random_call(&c);
        run_call(IDX, &c, a, sizeof a);
        run_call(PLN, &c, b, sizeof b);
        if (strcmp(a, b) != 0) {
            printf("FAIL seed %u call %d (%s): %s(\"%s\", \"%s\", %s)\n  with the lists: %s\n  without:        %s\n", seed, i,
                   g_layout_name[layout], g_op_name[c.op], c.a, c.op == OP_RENAME ? c.b : "", c.text, a, b);
            return 1;
        }
        if (c.op > OP_PATH && compare_folders(seed, i) != 0) {
            printf("  after %s(\"%s\", \"%s\", %s), %s\n", g_op_name[c.op], c.a, c.op == OP_RENAME ? c.b : "", c.text,
                   g_layout_name[layout]);
            return 1;
        }
    }
    return 0;
}

/* ---- how many calls ---- */

static int g_bad;

static void expect(int got, int want, const char *what)
{
    if (got != want) {
        printf("FAIL %s: %d, not %d\n", what, got, want);
        g_bad = 1;
    }
}

static int count_round(const char *base, unsigned layout, int unused)
{
    const struct way *w = &g_way[IDX];
    const int roots = layout == ONE ? 1 : 2;
    char name[64], host[TA_PATH_MAX];
    void *f;

    (void)unused;
    make_roots(base, (int)layout);
    put_both(0, "totala1.hpi", "one");
    put_both(0, "camps/c1.txt", "camp");
    put_both(1, "SaveGame/s1.sav", "save");
    for (int i = 0; i < 1000; i++) {
        snprintf(name, sizeof name, "C:\\TA\\guis%s\\file%d.gui", i % 2 ? "-english" : "", i);
        expect(w->path_read(name, host, sizeof host), -1, "a file in no folder");
    }
    expect(g_stats, 0, "stat calls for 1000 files in folders that are not there");
    expect(g_opendirs, roots, "folders read for them");
    expect(g_opens, 0, "files opened for them");
    expect((int)g_heap < 1100 * roots, 1, "heap for the lists below 1100 bytes each");

    g_stats = 0;
    expect(w->path_read("C:\\TA\\TOTALA1.HPI", host, sizeof host), 0, "a file of the game's folder");
    expect(g_stats, 1, "stat calls for it");
    g_stats = 0;
    expect(w->path_read("savegame\\S1.sav", host, sizeof host), 0, "a file of the settings folder");
    expect(g_stats, 2, "stat calls for it");

    /* New names, made while the program runs. */
    f = w->create("C:\\TA\\made\\now.txt", 0);
    expect(f != NULL && w->write(f, "x", 1) == 1, 1, "a new file in a new folder");
    w->close(f);
    expect(w->path_read("made\\NOW.TXT", host, sizeof host), 0, "the new file");
    expect(w->remove("made\\now.txt"), 0, "its removal");
    expect(w->path_read("made\\NOW.TXT", host, sizeof host), -1, "the removed file");
    expect(g_opendirs, roots, "folders read at the end");
    printf("%s: 1000 questions, 0 stat calls, %d folder reads, %u bytes of heap\n", g_layout_name[layout], g_opendirs,
           (unsigned)g_heap);
    return g_bad;
}

/* ---- several threads ---- */

static int g_thread_bad;

static void *thread_main(void *arg)
{
    const struct way *w = &g_way[IDX];
    const int me = (int)(intptr_t)arg;
    char name[64], other[64], host[TA_PATH_MAX];

    for (int i = 0; i < 150; i++) {
        void *f;

        snprintf(name, sizeof name, "C:\\TA\\t%d_%d%s", me, i, i % 2 ? "\\file.txt" : ".txt");
        snprintf(other, sizeof other, "T%d_%d%s", me, i, i % 2 ? "\\FILE.TXT" : ".TXT");
        if (w->path_read(name, host, sizeof host) == 0)
            __atomic_store_n(&g_thread_bad, 1, __ATOMIC_RELAXED);
        f = w->create(name, 0);
        w->close(f);
        if (f == NULL || w->path_read(other, host, sizeof host) != 0
            || w->path_read("C:\\TA\\CAMPS\\c1.txt", host, sizeof host) != 0)
            __atomic_store_n(&g_thread_bad, 1, __ATOMIC_RELAXED);
    }
    return NULL;
}

static int thread_round(const char *base, unsigned layout, int unused)
{
    pthread_t t[4];

    (void)unused;
    make_roots(base, (int)layout);
    put_both(0, "camps/c1.txt", "camp");
    for (int i = 0; i < 4; i++)
        if (pthread_create(&t[i], NULL, thread_main, (void *)(intptr_t)i) != 0)
            return 1;
    for (int i = 0; i < 4; i++)
        pthread_join(t[i], NULL);
    if (g_thread_bad)
        printf("FAIL threads, %s\n", g_layout_name[layout]);
    return g_thread_bad;
}

/* ---- start ---- */

static int in_child(int (*round)(const char *, unsigned, int), const char *tmp, unsigned n, int calls)
{
    char base[ROOM], command[ROOM + 16];
    int status = 0;
    pid_t pid;

    snprintf(base, sizeof base, "%.900s/r%u", tmp, n);
    mkdir(base, 0777);
    fflush(stdout);
    pid = fork();
    if (pid == 0) {
        int bad = round(base, n, calls);

        fflush(stdout);
        _exit(bad);
    }
    if (pid < 0 || waitpid(pid, &status, 0) != pid)
        return 1;
    if (!WIFEXITED(status))
        printf("FAIL round %u: signal %d\n", n, WTERMSIG(status));
    snprintf(command, sizeof command, "rm -rf '%s'", base);
    if (system(command) != 0)
        return 1;
    return !WIFEXITED(status) || WEXITSTATUS(status) != 0;
}

int main(int argc, char **argv)
{
    unsigned first, rounds;
    int calls, bad = 0;

    if (argc != 6) {
        printf("usage: test_names fat|fold <empty folder> <first seed> <rounds> <calls>\n");
        return 2;
    }
    g_fat = strcmp(argv[1], "fat") == 0;
    first = (unsigned)atoi(argv[3]);
    rounds = (unsigned)atoi(argv[4]);
    calls = atoi(argv[5]);
    if (g_fat)
        for (unsigned layout = 0; layout < LAYOUTS; layout++)
            bad += in_child(count_round, argv[2], layout, 0);
    for (unsigned layout = 0; layout < LAYOUTS; layout++)
        bad += in_child(thread_round, argv[2], layout, 0);
    for (unsigned i = 0; i < rounds && bad < 3; i++)
        bad += in_child(random_round, argv[2], first + i, calls);
    printf("names %s: %u rounds of %d calls from seed %u, %d failed\n", argv[1], rounds, calls, first, bad);
    return bad != 0;
}
