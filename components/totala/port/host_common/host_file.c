/* SPDX-License-Identifier: MIT */
/*
 * The host's files, folders and ini files. Every path goes through ta_path.
 * A file handle is a C stream, as in the Windows implementation.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "host.h"
#include "ta_port.h"
#include "ta_path.h"
#include "ta_sys.h"

/* ---- files ---- */

/* The badge reads its card through a window of its own: port/host_tanmatsu/tan_file.c. */
#ifndef ESP_PLATFORM

void *host_file_open_read(const char *path)
{
    char host[TA_PATH_MAX];
    struct stat st;
    FILE *f;

    /* The game tries every name on disk before its archives: most calls end here. */
    if (ta_path_read(path, host, sizeof host) != 0)
        return NULL;
    if (stat(host, &st) != 0 || S_ISDIR(st.st_mode))
        return NULL;
    f = fopen(host, "rb");
    /* The archive reader asks for whole blocks: let them go straight through. */
    if (f != NULL)
        setvbuf(f, NULL, _IONBF, 0);
    return f;
}

/* 1 when the game path names a folder of either root. */
static int is_folder(const char *path)
{
    char host[TA_PATH_MAX];
    struct stat st;

    return ta_path_read(path, host, sizeof host) == 0 && stat(host, &st) == 0 && S_ISDIR(st.st_mode);
}

void *host_file_create(const char *path, unsigned int flags)
{
    char host[TA_PATH_MAX];

    /* A new home file must not hide a folder of the data root. */
    if (is_folder(path) || ta_path_write(path, host, sizeof host, 0) != 0)
        return NULL;
    /* A text file's line ends need no change on this host. */
    return fopen(host, (flags & HOST_FILE_TEXT) ? "w" : "w+b");
}

void *host_file_open_append(const char *path)
{
    char host[TA_PATH_MAX];

    if (is_folder(path) || ta_path_write(path, host, sizeof host, 1) != 0)
        return NULL;
    return fopen(host, "a+b");
}

unsigned int host_file_read(void *file, void *buf, unsigned int size)
{
    if (file == NULL)
        return 0;
    return (unsigned int)fread(buf, 1, size, (FILE *)file);
}

unsigned int host_file_write(void *file, const void *buf, unsigned int size)
{
    if (file == NULL)
        return 0;
    return (unsigned int)fwrite(buf, 1, size, (FILE *)file);
}

int host_file_seek(void *file, int offset, int origin)
{
    int whence = origin == HOST_SEEK_CUR ? SEEK_CUR : origin == HOST_SEEK_END ? SEEK_END : SEEK_SET;

    if (file == NULL || (origin != HOST_SEEK_SET && origin != HOST_SEEK_CUR && origin != HOST_SEEK_END))
        return -1;
    if (fseek((FILE *)file, offset, whence) != 0)
        return -1;
    return (int)ftell((FILE *)file);
}

int host_file_size(void *file)
{
    FILE *f = file;
    long pos, size;

    if (f == NULL)
        return -1;
    /* By seeking, so that bytes still in the stream's buffer count. */
    pos = ftell(f);
    if (pos < 0 || fseek(f, 0, SEEK_END) != 0)
        return -1;
    size = ftell(f);
    if (fseek(f, pos, SEEK_SET) != 0)
        return -1;
    return (int)size;
}

int host_file_truncate(void *file, int size)
{
    FILE *f = file;

    if (f == NULL || size < 0 || fflush(f) != 0)
        return 0;
    return ftruncate(fileno(f), size) == 0;
}

void host_file_close(void *file)
{
    if (file != NULL)
        fclose((FILE *)file);
}

#endif /* ESP_PLATFORM */

/* ---- folders ---- */

static void fill_entry(struct host_dir_entry *entry, const struct ta_dir_entry *e)
{
    memset(entry, 0, sizeof *entry);
    strcpy(entry->name, e->name);
    /* The game tests a folder with attrib == 0x10: no other bit on a folder. */
    if (e->is_dir)
        entry->attrib = HOST_ATTR_DIRECTORY;
    else
        entry->attrib = HOST_ATTR_ARCHIVE | (e->read_only ? HOST_ATTR_READONLY : 0);
    entry->size = e->size;
    entry->time_write = e->mtime;
}

void *host_dir_first(const char *pattern, struct host_dir_entry *entry)
{
    struct ta_dir_entry e;
    ta_dir *dir = ta_dir_open_dots(pattern);

    if (dir == NULL)
        return NULL;
    if (!ta_dir_next(dir, &e)) {
        ta_dir_close(dir);
        return NULL;
    }
    fill_entry(entry, &e);
    return dir;
}

int host_dir_next(void *dir, struct host_dir_entry *entry)
{
    struct ta_dir_entry e;

    if (dir == NULL || !ta_dir_next(dir, &e))
        return 0;
    fill_entry(entry, &e);
    return 1;
}

void host_dir_close(void *dir)
{
    ta_dir_close(dir);
}

int host_dir_create(const char *path)
{
    char host[TA_PATH_MAX];
    struct stat st;

    /* A folder of either root is there already. */
    if (ta_path_read(path, host, sizeof host) == 0)
        return stat(host, &st) == 0 && S_ISDIR(st.st_mode) ? 0 : -1;
    if (ta_path_write(path, host, sizeof host, 0) != 0)
        return -1;
    if (mkdir(host, 0777) == 0)
        return 0;
    return stat(host, &st) == 0 && S_ISDIR(st.st_mode) ? 0 : -1;
}

int host_dir_set_current(const char *path)
{
    return ta_path_chdir(path) == 0;
}

/* ---- names ---- */

unsigned int host_file_exe_path(char *buf, unsigned int size)
{
    static const char exe[] = "C:\\TA\\TotalA.exe";
    unsigned int len = sizeof exe - 1;

    if (buf == NULL || size == 0)
        return 0;
    if (len >= size) {
        /* GetModuleFileName cuts the name and answers the buffer's size. */
        memcpy(buf, exe, size - 1);
        buf[size - 1] = '\0';
        return size;
    }
    memcpy(buf, exe, len + 1);
    return len;
}

unsigned int host_file_full_path(const char *name, char *buf, unsigned int size)
{
    char full[2 * TA_PATH_MAX];
    size_t len, n;

    if (name == NULL || name[0] == '\0')
        return 0;
    ta_path_full(name, full, sizeof full - 1);
    len = strlen(full);
    if (len == 0)
        return 0;
    /* GetFullPathName keeps a separator at the end of the name. */
    n = strlen(name);
    if ((name[n - 1] == '\\' || name[n - 1] == '/') && full[len - 1] != '\\') {
        full[len++] = '\\';
        full[len] = '\0';
    }
    if (buf == NULL || len + 1 > size)
        return (unsigned int)len + 1;
    memcpy(buf, full, len + 1);
    return (unsigned int)len;
}

/* ---- ini files, as the Windows profile calls read them ---- */

static char *trim(char *s)
{
    char *end;

    while (*s == ' ' || *s == '\t')
        s++;
    end = s + strlen(s);
    while (end > s && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r' || end[-1] == '\n'))
        end--;
    *end = '\0';
    return s;
}

static int text_eq(const char *a, const char *b)
{
    for (;; a++, b++) {
        int x = *a >= 'a' && *a <= 'z' ? *a - 32 : *a;
        int y = *b >= 'a' && *b <= 'z' ? *b - 32 : *b;
        if (x != y)
            return 0;
        if (x == 0)
            return 1;
    }
}

/* Adds one name to a list of names that each end in a zero. */
static void list_add(char *buf, unsigned int size, unsigned int *used, int *cut, const char *name)
{
    size_t len = strlen(name);

    if (*cut || size < 2)
        return;
    if (*used + len + 2 > size) {
        /* Windows fills the buffer, ends it with two zeros and answers size - 2. */
        size_t fit = size - 2 - *used;
        memcpy(buf + *used, name, fit);
        *used = size - 2;
        *cut = 1;
        return;
    }
    memcpy(buf + *used, name, len + 1);
    *used += (unsigned int)len + 1;
}

/*
 * Reads one value into value and returns 1, or returns 0 when the file, the
 * section or the key is missing. With key NULL it lists the section's keys,
 * with section NULL the file's sections, into list.
 */
static int ini_get(const char *path, const char *section, const char *key, char *value, size_t value_size,
                   char *list, unsigned int list_size, unsigned int *list_used)
{
    char host[TA_PATH_MAX];
    char line[1024];
    FILE *f;
    int in_section = 0, found = 0, cut = 0;

    /* A bare name means the Windows folder there, which this port has not. */
    if (path == NULL || strpbrk(path, "\\/:") == NULL)
        return 0;
    if (ta_path_read(path, host, sizeof host) != 0)
        return 0;
    f = fopen(host, "r");
    if (f == NULL)
        return 0;
    while (!found && fgets(line, sizeof line, f) != NULL) {
        char *s = trim(line);
        char *eq;

        if (*s == ';' || *s == '\0')
            continue;
        if (*s == '[') {
            char *end = strrchr(s, ']');
            if (end == NULL)
                continue;
            *end = '\0';
            if (section == NULL)
                list_add(list, list_size, list_used, &cut, s + 1);
            else
                in_section = text_eq(s + 1, section);
            continue;
        }
        if (!in_section || section == NULL)
            continue;
        eq = strchr(s, '=');
        if (eq != NULL)
            *eq = '\0';
        s = trim(s);
        if (key == NULL) {
            list_add(list, list_size, list_used, &cut, s);
        } else if (eq != NULL && text_eq(s, key)) {
            char *v = trim(eq + 1);
            size_t len = strlen(v);

            /* One pair of quotes around the value is not part of it. */
            if (len >= 2 && (v[0] == '"' || v[0] == '\'') && v[len - 1] == v[0]) {
                v[len - 1] = '\0';
                v++;
            }
            snprintf(value, value_size, "%s", v);
            found = 1;
        }
    }
    fclose(f);
    return found;
}

/* The number at the start of the text, as RtlCharToInteger with base 0 reads it. */
static int ini_number(const char *s)
{
    unsigned int value = 0, base = 10;
    int negative = 0;

    while (*s != '\0' && (unsigned char)*s <= ' ')
        s++;
    if (*s == '+' || *s == '-')
        negative = *s++ == '-';
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'o' || s[1] == 'b')) {
        base = s[1] == 'x' ? 16 : s[1] == 'o' ? 8 : 2;
        s += 2;
    }
    for (;; s++) {
        unsigned int digit;

        if (*s >= '0' && *s <= '9')
            digit = (unsigned int)(*s - '0');
        else if (*s >= 'a' && *s <= 'f')
            digit = (unsigned int)(*s - 'a') + 10;
        else if (*s >= 'A' && *s <= 'F')
            digit = (unsigned int)(*s - 'A') + 10;
        else
            break;
        if (digit >= base)
            break;
        value = value * base + digit;
    }
    return (int)(negative ? 0u - value : value);
}

int host_file_config_int(const char *path, const char *section, const char *key, int fallback)
{
    char value[64];

    if (section == NULL || key == NULL)
        return fallback;
    if (!ini_get(path, section, key, value, sizeof value, NULL, 0, NULL))
        return fallback;
    return ini_number(value);
}

unsigned int host_file_config_string(const char *path, const char *section, const char *key, const char *fallback,
                                     char *buf, unsigned int size)
{
    char value[1024];
    unsigned int used = 0;
    size_t len;

    if (buf == NULL || size == 0)
        return 0;
    if (section == NULL || key == NULL) {
        /* A list of names: each ends in a zero, the list in one more. */
        ini_get(path, section, NULL, NULL, 0, buf, size, &used);
        if (used == 0) {
            buf[0] = '\0';
            if (size > 1)
                buf[1] = '\0';
            return 0;
        }
        buf[used] = '\0';
        if (used + 1 < size)
            buf[used + 1] = '\0';
        return used;
    }
    if (!ini_get(path, section, key, value, sizeof value, NULL, 0, NULL)) {
        /* The fallback loses the blanks at its end. */
        snprintf(value, sizeof value, "%s", fallback != NULL ? fallback : "");
        len = strlen(value);
        while (len > 0 && value[len - 1] == ' ')
            value[--len] = '\0';
    }
    len = strlen(value);
    if (len > size - 1)
        len = size - 1;
    memcpy(buf, value, len);
    buf[len] = '\0';
    return (unsigned int)len;
}
