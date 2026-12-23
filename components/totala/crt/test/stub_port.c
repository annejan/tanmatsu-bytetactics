/* SPDX-License-Identifier: MIT */
/*
 * Test stand-ins for what the C runtime calls in the rest of the port:
 * ta_log, ta_rt_exit, the two roots and the path layer (ta_path.h).
 * Enough of the path layer for the tests, not a replacement for the real
 * one in port/host_common.
 */
#include <ctype.h>
#include <dirent.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "stub_port.h"
#include "../src/tacrt.h"
#include "../../port/host_common/ta_path.h"
#include "../../port/ta_port.h"

static char home_root[400], data_root[400];
static char game_cwd[TA_PATH_MAX] = "C:\\TA";

int stub_exit_code = -1;
int stub_log_lines;
jmp_buf stub_exit_jump;
int stub_exit_jump_set;

void stub_port_set_roots(const char *home, const char *data)
{
    snprintf(home_root, sizeof home_root, "%s", home);
    snprintf(data_root, sizeof data_root, "%s", data);
    strcpy(game_cwd, "C:\\TA");
}

void ta_log(const char *fmt, ...)
{
    va_list args;

    stub_log_lines++;
    va_start(args, fmt);
    fprintf(stderr, "[ta_log] ");
    vfprintf(stderr, fmt, args);
    fprintf(stderr, "\n");
    va_end(args);
}

/* The real one ends the process. A test may catch it with stub_exit_jump. */
void ta_rt_exit(int code)
{
    stub_exit_code = code;
    tacrt_run_exit_handlers();
    if (stub_exit_jump_set)
        longjmp(stub_exit_jump, 1);
    exit(code);
}

const char *ta_home_dir(void) { return home_root; }
const char *ta_data_dir(void) { return data_root; }

/* The absolute game path: "C:\TA\X\Y", '.' and '..' resolved. */
void ta_path_full(const char *game_path, char *out, size_t out_size)
{
    char joined[2 * TA_PATH_MAX], result[TA_PATH_MAX] = "C:";
    const char *p = game_path;
    char *part, *save = NULL;

    if (isalpha((unsigned char)p[0]) && p[1] == ':')
        p += 2;
    if (p[0] == '\\' || p[0] == '/')
        snprintf(joined, sizeof joined, "%s", p);
    else
        snprintf(joined, sizeof joined, "%s\\%s", game_cwd + 2, p);
    for (part = strtok_r(joined, "\\/", &save); part != NULL; part = strtok_r(NULL, "\\/", &save)) {
        if (strcmp(part, ".") == 0)
            continue;
        if (strcmp(part, "..") == 0) {
            char *cut = strrchr(result, '\\');
            if (cut != NULL)
                *cut = 0;
            continue;
        }
        strncat(result, "\\", sizeof result - strlen(result) - 1);
        strncat(result, part, sizeof result - strlen(result) - 1);
    }
    if (result[2] == 0)
        strcat(result, "\\");
    snprintf(out, out_size, "%s", result);
}

/* The part of a game path under C:\TA with '/' between names, or -1. */
static int relative(const char *game_path, char *rel, size_t rel_size)
{
    char full[TA_PATH_MAX];

    ta_path_full(game_path, full, sizeof full);
    if (strncasecmp(full, "C:\\TA", 5) != 0 || (full[5] != 0 && full[5] != '\\'))
        return -1;
    snprintf(rel, rel_size, "%s", full[5] ? full + 6 : "");
    for (char *c = rel; *c; c++)
        if (*c == '\\')
            *c = '/';
    return 0;
}

/*
 * Follows rel under root, matching names without regard to letter case.
 * out gets the host path as far as it exists, then the rest of rel as
 * given. Returns 1 when all of it exists.
 */
static int walk(const char *root, const char *rel, char *out, size_t out_size)
{
    char copy[TA_PATH_MAX], *part, *save = NULL;
    int exists = 1;
    struct stat st;

    snprintf(out, out_size, "%s", root);
    snprintf(copy, sizeof copy, "%s", rel);
    for (part = strtok_r(copy, "/", &save); part != NULL; part = strtok_r(NULL, "/", &save)) {
        char found[260] = "";

        if (exists) {
            DIR *d = opendir(out);
            struct dirent *e;

            while (d != NULL && (e = readdir(d)) != NULL) {
                if (strcasecmp(e->d_name, part) == 0) {
                    snprintf(found, sizeof found, "%s", e->d_name);
                    break;
                }
            }
            if (d != NULL)
                closedir(d);
            if (found[0] == 0)
                exists = 0;
        }
        strncat(out, "/", out_size - strlen(out) - 1);
        strncat(out, found[0] ? found : part, out_size - strlen(out) - 1);
    }
    return exists && stat(out, &st) == 0;
}

int ta_path_read(const char *game_path, char *out, size_t out_size)
{
    char rel[TA_PATH_MAX];

    if (relative(game_path, rel, sizeof rel) != 0)
        return -1;
    if (walk(home_root, rel, out, out_size))
        return 0;
    if (walk(data_root, rel, out, out_size))
        return 0;
    return -1;
}

int ta_path_write(const char *game_path, char *out, size_t out_size, int copy_up)
{
    char rel[TA_PATH_MAX], data_path[TA_PATH_MAX];
    int in_home;

    if (relative(game_path, rel, sizeof rel) != 0)
        return -1;
    in_home = walk(home_root, rel, out, out_size);
    /* Make the parent folders. */
    for (char *slash = out + strlen(home_root) + 1; (slash = strchr(slash, '/')) != NULL; slash++) {
        *slash = 0;
        mkdir(out, 0777);
        *slash = '/';
    }
    if (!in_home && copy_up && walk(data_root, rel, data_path, sizeof data_path)) {
        FILE *from = fopen(data_path, "rb"), *to = fopen(out, "wb");
        char block[4096];
        size_t n;

        if (from == NULL || to == NULL)
            return -1;
        while ((n = fread(block, 1, sizeof block, from)) > 0)
            fwrite(block, 1, n, to);
        fclose(from);
        fclose(to);
    }
    return 0;
}

int ta_path_chdir(const char *game_path)
{
    char host[TA_PATH_MAX];

    if (ta_path_read(game_path, host, sizeof host) != 0)
        return -1;
    ta_path_full(game_path, game_cwd, sizeof game_cwd);
    return 0;
}

void ta_path_getcwd(char *out, size_t out_size)
{
    snprintf(out, out_size, "%s", game_cwd);
}

struct ta_dir {
    struct ta_dir_entry *entries;
    int count, next;
};

/* '*' and '?', without regard to letter case. */
static int wild(const char *pattern, const char *name)
{
    if (*pattern == 0)
        return *name == 0;
    if (*pattern == '*')
        return wild(pattern + 1, name) || (*name != 0 && wild(pattern, name + 1));
    if (*name == 0)
        return 0;
    if (*pattern != '?' && tolower((unsigned char)*pattern) != tolower((unsigned char)*name))
        return 0;
    return wild(pattern + 1, name + 1);
}

static int by_name(const void *a, const void *b)
{
    return strcasecmp(((const struct ta_dir_entry *)a)->name, ((const struct ta_dir_entry *)b)->name);
}

static void list_root(ta_dir *dir, const char *root, const char *rel, const char *leaf, int read_only)
{
    char host[TA_PATH_MAX], path[TA_PATH_MAX + 300];
    struct dirent *e;
    DIR *d;

    if (!walk(root, rel, host, sizeof host) || (d = opendir(host)) == NULL)
        return;
    while ((e = readdir(d)) != NULL) {
        struct ta_dir_entry *entry;
        struct stat st;
        int known = 0;

        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0)
            continue;
        if (strcmp(leaf, "*.*") != 0 && !wild(leaf, e->d_name))
            continue;
        for (int i = 0; i < dir->count; i++)
            known |= strcasecmp(dir->entries[i].name, e->d_name) == 0;
        if (known)
            continue;
        snprintf(path, sizeof path, "%s/%s", host, e->d_name);
        if (stat(path, &st) != 0)
            continue;
        dir->entries = realloc(dir->entries, (size_t)(dir->count + 1) * sizeof *dir->entries);
        entry = &dir->entries[dir->count++];
        memset(entry, 0, sizeof *entry);
        snprintf(entry->name, sizeof entry->name, "%s", e->d_name);
        entry->is_dir = S_ISDIR(st.st_mode);
        entry->size = entry->is_dir ? 0 : (unsigned)st.st_size;
        entry->mtime = (unsigned)st.st_mtime;
        entry->read_only = read_only;
    }
    closedir(d);
}

ta_dir *ta_dir_open(const char *pattern)
{
    char full[TA_PATH_MAX], rel[TA_PATH_MAX], host[TA_PATH_MAX];
    char *leaf;
    ta_dir *dir;

    ta_path_full(pattern, full, sizeof full);
    leaf = strrchr(full, '\\');
    if (leaf == NULL)
        return NULL;
    *leaf++ = 0;
    if (relative(full[2] ? full : "C:\\", rel, sizeof rel) != 0)
        return NULL;
    if (!walk(home_root, rel, host, sizeof host) && !walk(data_root, rel, host, sizeof host))
        return NULL;
    dir = calloc(1, sizeof *dir);
    list_root(dir, home_root, rel, leaf, 0);
    list_root(dir, data_root, rel, leaf, strcmp(home_root, data_root) != 0);
    if (dir->count > 0)
        qsort(dir->entries, (size_t)dir->count, sizeof *dir->entries, by_name);
    return dir;
}

int ta_dir_next(ta_dir *dir, struct ta_dir_entry *entry)
{
    if (dir->next >= dir->count)
        return 0;
    *entry = dir->entries[dir->next++];
    return 1;
}

void ta_dir_close(ta_dir *dir)
{
    free(dir->entries);
    free(dir);
}
