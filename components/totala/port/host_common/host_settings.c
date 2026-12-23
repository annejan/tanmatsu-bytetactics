/* SPDX-License-Identifier: MIT */
/*
 * The game's settings: the registry of the original, kept here in the text
 * file <TA_HOME>/settings.ini. The file is read at the first use and written
 * again at each change. The first start makes 78 changes, and each write takes
 * long on an SD card: the badge writes once, 2 s after the last change and at
 * the end of the program (ta_settings_flush()).
 *
 *   [Total Annihilation]
 *   DisplayModeWidth=int:640
 *   PlayerName=str:Commander
 *   language=hex:454e474c49534800
 *
 * A value is a run of bytes with a type, as in the registry: a read copies
 * the bytes whatever type the caller names. A value typed by hand needs no
 * prefix: a whole number is an int, any other text a string.
 */
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "host.h"
#include "ta_port.h"
#include "ta_path.h"
#include "ta_sys.h"

struct setting {
    struct setting *next;
    char *section;
    char *name;
    int type;               /* HOST_SETTING_INT, _STRING or _BLOB */
    unsigned char *data;
    unsigned int size;
};

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static struct setting *g_first;
static int g_loaded;

/* ---- the list ---- */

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

static struct setting *find(const char *section, const char *name)
{
    for (struct setting *s = g_first; s != NULL; s = s->next)
        if (text_eq(s->section, section) && text_eq(s->name, name))
            return s;
    return NULL;
}

/* Sets a value. Returns 1 when the list changed, 0 when it did not, -1 for no memory. */
static int put(const char *section, const char *name, int type, const void *data, unsigned int size)
{
    struct setting *s = find(section, name);
    struct setting **end;
    unsigned char *copy;

    if (s != NULL && s->type == type && s->size == size && (size == 0 || memcmp(s->data, data, size) == 0))
        return 0;
    copy = malloc(size + 1);
    if (copy == NULL)
        return -1;
    if (size != 0)
        memcpy(copy, data, size);
    if (s == NULL) {
        s = calloc(1, sizeof *s);
        if (s != NULL) {
            s->section = strdup(section);
            s->name = strdup(name);
        }
        if (s == NULL || s->section == NULL || s->name == NULL) {
            if (s != NULL) {
                free(s->section);
                free(s->name);
                free(s);
            }
            free(copy);
            return -1;
        }
        for (end = &g_first; *end != NULL; end = &(*end)->next)
            ;
        *end = s;
    }
    free(s->data);
    s->data = copy;
    s->size = size;
    s->type = type;
    return 1;
}

/* ---- the file ---- */

static int hex_digit(int c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

/* A section or value name: the characters that the file's form needs are written as %XX. */
static void write_name(FILE *f, const char *name)
{
    size_t len = strlen(name);

    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)name[i];
        int edge_space = c == ' ' && (i == 0 || i == len - 1);

        if (c < 0x20 || c >= 0x7f || c == '%' || c == '=' || c == '[' || c == ']' || c == ';' || edge_space)
            fprintf(f, "%%%02X", c);
        else
            fputc(c, f);
    }
}

static void read_name(char *s)
{
    char *out = s;

    for (; *s != '\0'; s++) {
        if (s[0] == '%' && hex_digit(s[1]) >= 0 && hex_digit(s[2]) >= 0) {
            *out++ = (char)(hex_digit(s[1]) * 16 + hex_digit(s[2]));
            s += 2;
        } else {
            *out++ = *s;
        }
    }
    *out = '\0';
}

static void write_value(FILE *f, const struct setting *s)
{
    int is_text = s->type == HOST_SETTING_STRING && s->size > 0 && s->data[s->size - 1] == '\0' &&
                  strlen((const char *)s->data) == s->size - 1;

    if (s->type == HOST_SETTING_INT && s->size == 4) {
        int32_t v;
        memcpy(&v, s->data, 4);
        fprintf(f, "int:%ld", (long)v);
    } else if (is_text) {
        fputs("str:", f);
        for (unsigned int i = 0; i + 1 < s->size; i++) {
            unsigned char c = s->data[i];
            if (c == '\\')
                fputs("\\\\", f);
            else if (c == '\n')
                fputs("\\n", f);
            else if (c == '\r')
                fputs("\\r", f);
            else if (c == '\t')
                fputs("\\t", f);
            else if (c < 0x20 || c == 0x7f)
                fprintf(f, "\\x%02X", c);
            else
                fputc(c, f);
        }
    } else {
        /* Bytes with a type that the two forms above cannot hold. */
        fputs(s->type == HOST_SETTING_INT ? "hex-int:" : s->type == HOST_SETTING_STRING ? "hex-str:" : "hex:", f);
        for (unsigned int i = 0; i < s->size; i++)
            fprintf(f, "%02x", s->data[i]);
    }
}

static void save(void)
{
    char path[TA_PATH_MAX + 32], tmp[TA_PATH_MAX + 32];
    const struct setting *s, *t;
    FILE *f;
    int ok;

    snprintf(path, sizeof path, "%s/settings.ini", ta_home_dir());
    snprintf(tmp, sizeof tmp, "%s/settings.ini.tmp", ta_home_dir());
    f = fopen(tmp, "w");
    if (f == NULL) {
        ta_log("settings: cannot write %s", tmp);
        return;
    }
    fputs("; Settings of the game (the registry of the Windows original).\n", f);
    fputs("; The game writes this file again at each change.\n", f);
    for (s = g_first; s != NULL; s = s->next) {
        /* Each section once, at its first value, with all its values. */
        for (t = g_first; t != s && !text_eq(t->section, s->section); t = t->next)
            ;
        if (t != s)
            continue;
        fputs("\n[", f);
        write_name(f, s->section);
        fputs("]\n", f);
        for (t = s; t != NULL; t = t->next) {
            if (!text_eq(t->section, s->section))
                continue;
            write_name(f, t->name);
            fputc('=', f);
            write_value(f, t);
            fputc('\n', f);
        }
    }
    ok = fflush(f) == 0 && !ferror(f);
    if (fclose(f) != 0)
        ok = 0;
    if (ok && rename(tmp, path) != 0) {
        /* Some file systems do not rename onto a file that exists. */
        remove(path);
        ok = rename(tmp, path) == 0;
    }
    if (!ok) {
        ta_log("settings: cannot write %s", path);
        remove(tmp);
    }
}

/* Reads one line of any length, without its line end. Returns NULL at the end of the file. */
static char *read_line(FILE *f, char **buf, size_t *cap)
{
    size_t len = 0;
    int c;

    for (;;) {
        if (len + 2 > *cap) {
            size_t n = *cap != 0 ? *cap * 2 : 256;
            char *p = realloc(*buf, n);
            if (p == NULL)
                return NULL;
            *buf = p;
            *cap = n;
        }
        c = fgetc(f);
        if (c == EOF || c == '\n')
            break;
        (*buf)[len++] = (char)c;
    }
    if (c == EOF && len == 0)
        return NULL;
    while (len > 0 && (*buf)[len - 1] == '\r')
        len--;
    (*buf)[len] = '\0';
    return *buf;
}

static unsigned int unhex(char *v)
{
    unsigned int n = 0;

    while (hex_digit(v[2 * n]) >= 0 && hex_digit(v[2 * n + 1]) >= 0) {
        v[n] = (char)(hex_digit(v[2 * n]) * 16 + hex_digit(v[2 * n + 1]));
        n++;
    }
    return n;
}

/* Turns the escapes of a str: value back. Returns the length with the zero at its end. */
static unsigned int unescape(char *v)
{
    char *out = v;

    for (char *s = v; *s != '\0'; s++) {
        if (*s != '\\' || s[1] == '\0') {
            *out++ = *s;
            continue;
        }
        s++;
        if (*s == 'n')
            *out++ = '\n';
        else if (*s == 'r')
            *out++ = '\r';
        else if (*s == 't')
            *out++ = '\t';
        else if (*s == 'x' && hex_digit(s[1]) >= 0 && hex_digit(s[2]) >= 0) {
            *out++ = (char)(hex_digit(s[1]) * 16 + hex_digit(s[2]));
            s += 2;
        } else
            *out++ = *s;
    }
    *out = '\0';
    return (unsigned int)(out - v) + 1;
}

static int is_whole_number(const char *v)
{
    if (*v == '-')
        v++;
    if (*v == '\0')
        return 0;
    for (; *v != '\0'; v++)
        if (*v < '0' || *v > '9')
            return 0;
    return 1;
}

static void load_value(const char *section, const char *name, char *v)
{
    int32_t number;

    if (strncmp(v, "int:", 4) == 0 || is_whole_number(v)) {
        number = (int32_t)strtol(v[0] == 'i' ? v + 4 : v, NULL, 10);
        put(section, name, HOST_SETTING_INT, &number, 4);
    } else if (strncmp(v, "str:", 4) == 0) {
        put(section, name, HOST_SETTING_STRING, v + 4, unescape(v + 4));
    } else if (strncmp(v, "hex:", 4) == 0) {
        put(section, name, HOST_SETTING_BLOB, v + 4, unhex(v + 4));
    } else if (strncmp(v, "hex-int:", 8) == 0) {
        put(section, name, HOST_SETTING_INT, v + 8, unhex(v + 8));
    } else if (strncmp(v, "hex-str:", 8) == 0) {
        put(section, name, HOST_SETTING_STRING, v + 8, unhex(v + 8));
    } else {
        put(section, name, HOST_SETTING_STRING, v, (unsigned int)strlen(v) + 1);
    }
}

/* A value with no prefix was typed by hand: the blanks around it do not count. */
static char *hand_value(char *v)
{
    static const char *const prefixes[] = {"int:", "str:", "hex:", "hex-int:", "hex-str:"};
    char *end;

    for (size_t i = 0; i < sizeof prefixes / sizeof prefixes[0]; i++)
        if (strncmp(v, prefixes[i], strlen(prefixes[i])) == 0)
            return v;
    while (*v == ' ' || *v == '\t')
        v++;
    for (end = v + strlen(v); end > v && (end[-1] == ' ' || end[-1] == '\t'); end--)
        end[-1] = '\0';
    return v;
}

static void load(void)
{
    char path[TA_PATH_MAX + 32];
    char *line = NULL, *section = NULL;
    size_t cap = 0;
    FILE *f;

    g_loaded = 1;
    snprintf(path, sizeof path, "%s/settings.ini", ta_home_dir());
    f = fopen(path, "r");
    if (f == NULL)
        return;
    while (read_line(f, &line, &cap) != NULL) {
        char *s = line, *eq, *end;

        while (*s == ' ' || *s == '\t')
            s++;
        if (*s == ';' || *s == '#' || *s == '\0')
            continue;
        if (*s == '[') {
            end = strrchr(s, ']');
            if (end == NULL)
                continue;
            *end = '\0';
            read_name(s + 1);
            free(section);
            section = strdup(s + 1);
            continue;
        }
        eq = strchr(s, '=');
        if (eq == NULL || section == NULL)
            continue;
        *eq = '\0';
        for (end = eq; end > s && (end[-1] == ' ' || end[-1] == '\t'); end--)
            end[-1] = '\0';
        read_name(s);
        load_value(section, s, hand_value(eq + 1));
    }
    free(section);
    free(line);
    fclose(f);
}

#ifdef ESP_PLATFORM
#define SETTLE_MS 2000u

static atomic_bool g_unsaved;
static unsigned g_changed_ms;

/* Called with the lock held. */
static void changed(void)
{
    g_changed_ms = ta_time_since_init_ms();
    atomic_store(&g_unsaved, true);
}

void ta_settings_flush(int now)
{
    if (!atomic_load_explicit(&g_unsaved, memory_order_relaxed))
        return;
    /* At the end of the program a stopped thread can hold the lock: then its change is lost. */
    if (pthread_mutex_trylock(&g_lock) != 0)
        return;
    if (now || ta_time_since_init_ms() - g_changed_ms >= SETTLE_MS) {
        atomic_store(&g_unsaved, false);
        save();
    }
    pthread_mutex_unlock(&g_lock);
}
#else
static void changed(void)
{
    save();
}
#endif

/* ---- the host functions ---- */

int host_setting_get(int scope, const char *section, const char *name, int type, void *buf, unsigned int *size)
{
    const struct setting *s;
    unsigned int four = 4;
    int result = 0;

    /*
     * The machine's own settings (the shell's CD autoplay command) are
     * those of Windows: this port has none and says so.
     */
    if (scope != HOST_SCOPE_GAME)
        return HOST_SETTING_NO_ACCESS;
    if (section == NULL)
        return 0;
    if (name == NULL)
        name = "";
    if (type == HOST_SETTING_INT)
        size = &four;   /* the caller's buffer is one int, whatever it passed as size */
    else if (size == NULL)
        return 0;

    pthread_mutex_lock(&g_lock);
    if (!g_loaded)
        load();
    s = find(section, name);
    if (s != NULL) {
        /* A value that does not fit is not copied, and still counts as read. */
        if (buf != NULL && s->size <= *size && s->size != 0)
            memcpy(buf, s->data, s->size);
        *size = s->size;
        result = 1;
    }
    pthread_mutex_unlock(&g_lock);
    return result;
}

int host_setting_set(int scope, const char *section, const char *name, int type, const void *buf, unsigned int size)
{
    if (scope != HOST_SCOPE_GAME)
        return HOST_SETTING_NO_ACCESS;
    if (section == NULL || buf == NULL)
        return 1;
    if (name == NULL)
        name = "";
    if (type == HOST_SETTING_INT)
        size = 4;
    else if (type == HOST_SETTING_STRING)
        size = (unsigned int)strlen(buf) + 1;
    else
        type = HOST_SETTING_BLOB;

    pthread_mutex_lock(&g_lock);
    if (!g_loaded)
        load();
    if (put(section, name, type, buf, size) == 1)
        changed();
    pthread_mutex_unlock(&g_lock);
    return 1;
}
