/* SPDX-License-Identifier: MIT */
/*
 * Game paths to host paths: the implementation of ta_path.h.
 *
 * A game path is first made absolute: a drive letter and a list of parts,
 * with "." and ".." resolved. The first part must be TA. The other parts are
 * looked up one by one below a root: first with the game's own spelling,
 * then by reading the folder and comparing without regard to letter case.
 * Nothing is cached, so a file made a moment ago is found (the badge build
 * keeps the names directly below each root: TA_PATH_ROOT_NAMES).
 */
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "ta_port.h"
#include "ta_path.h"
#include "ta_sys.h"

/* Set to 0 where the host file system ignores letter case itself (FAT). */
#ifndef TA_PATH_FOLD_SCAN
#ifdef ESP_PLATFORM
#define TA_PATH_FOLD_SCAN 0
#else
#define TA_PATH_FOLD_SCAN 1
#endif
#endif

/*
 * Set to 1 to keep the names directly below each root in memory. The game
 * asks for every file on disk before it looks in its archives, and nearly
 * all of those files are in folders that are not there: such a question then
 * costs no read of the card. One list when the data root is the home root,
 * else one for each.
 */
#ifndef TA_PATH_ROOT_NAMES
#ifdef ESP_PLATFORM
#define TA_PATH_ROOT_NAMES 1
#else
#define TA_PATH_ROOT_NAMES 0
#endif
#endif

#define PART_MAX 48     /* parts in one path */
#define NAME_LEN 259    /* longest name of one part */

struct gpath {
    char drive;                 /* upper case */
    int n;
    char *part[PART_MAX];
    char buf[2 * TA_PATH_MAX];
};

static pthread_mutex_t g_cwd_lock = PTHREAD_MUTEX_INITIALIZER;
static char g_cwd[TA_PATH_MAX] = "C:\\TA";

/* ---- names ---- */

static int is_sep(char c)
{
    return c == '\\' || c == '/';
}

static int fold(unsigned char c)
{
    return c >= 'a' && c <= 'z' ? c - 32 : c;
}

static int name_eq(const char *a, const char *b)
{
    for (;; a++, b++) {
        if (fold((unsigned char)*a) != fold((unsigned char)*b))
            return 0;
        if (*a == '\0')
            return 1;
    }
}

static int has_wild(const char *s)
{
    return strpbrk(s, "*?") != NULL;
}

/*
 * The port has no movie decoder yet, and the game plays a movie whenever its
 * file exists: a decoder that cannot open the file is a fatal error there.
 * So the movie files are hidden from the game unless TA_MOVIES=1.
 * Remove this rule when a decoder exists.
 */
static int hidden_movie(const char *name)
{
    size_t len = strlen(name);

    return !ta_movies_enabled() && len >= 4 && name_eq(name + len - 4, ".zrb");
}

/* The order of a listing: bytes, with a to z counted as A to Z. */
static int name_cmp(const char *a, const char *b)
{
    const unsigned char *x = (const unsigned char *)a;
    const unsigned char *y = (const unsigned char *)b;

    for (;; x++, y++) {
        int cx = fold(*x), cy = fold(*y);
        if (cx != cy)
            return cx - cy;
        if (cx == 0)
            return strcmp(a, b);
    }
}

/* ---- find patterns ---- */

static int match_here(const unsigned char *p, const unsigned char *s)
{
    for (;;) {
        if (*p == '\0')
            return *s == '\0';
        if (*p == '*') {
            while (*p == '*')
                p++;
            if (*p == '\0')
                return 1;
            for (;; s++) {
                if (match_here(p, s))
                    return 1;
                if (*s == '\0')
                    return 0;
            }
        }
        if (*p == '?') {
            /* One character, or none at the end of the name or at a dot. */
            if (*s == '\0' || *s == '.') {
                while (*p == '?')
                    p++;
            } else {
                p++;
                s++;
            }
            continue;
        }
        if (*p == '.' && (p[1] == '*' || p[1] == '?') && *s == '\0') {
            /* "name.*" also matches "name". */
            p++;
            continue;
        }
        if (fold(*p) != fold(*s))
            return 0;
        p++;
        s++;
    }
}

int ta_path_match(const char *pattern, const char *name)
{
    char pat[NAME_LEN + 1];
    size_t len = strlen(pattern);

    if (len == 0 || len > NAME_LEN)
        return 0;
    if (!has_wild(pattern))
        return name_eq(pattern, name);
    if (strcmp(pattern, "*.*") == 0)
        return 1;
    memcpy(pat, pattern, len + 1);
    if (pat[len - 1] == '.') {
        /* "*." matches the names that have no extension. */
        pat[len - 1] = '\0';
        if (strchr(name, '.') != NULL && strcmp(name, ".") != 0 && strcmp(name, "..") != 0)
            return 0;
    }
    return match_here((const unsigned char *)pat, (const unsigned char *)name);
}

/* ---- game paths ---- */

static int add_parts(struct gpath *gp, const char *s, size_t *used)
{
    for (;;) {
        const char *e;
        size_t len;

        while (is_sep(*s))
            s++;
        if (*s == '\0')
            return 0;
        for (e = s; *e != '\0' && !is_sep(*e); e++)
            ;
        len = (size_t)(e - s);
        if (len == 2 && s[0] == '.' && s[1] == '.') {
            if (gp->n > 0)
                gp->n--;
        } else if (!(len == 1 && s[0] == '.')) {
            if (gp->n >= PART_MAX || len > NAME_LEN || *used + len + 1 > sizeof gp->buf)
                return -1;
            memcpy(gp->buf + *used, s, len);
            gp->buf[*used + len] = '\0';
            gp->part[gp->n++] = gp->buf + *used;
            *used += len + 1;
        }
        s = e;
    }
}

/* Makes the absolute form of a game path. Returns 0, or -1 when it is too long. */
static int gp_parse(const char *path, struct gpath *gp)
{
    char cwd[TA_PATH_MAX];
    size_t used = 0;

    if (path == NULL)
        path = "";
    gp->n = 0;
    gp->drive = 'C';
    if (isalpha((unsigned char)path[0]) && path[1] == ':') {
        gp->drive = (char)toupper((unsigned char)path[0]);
        path += 2;
    }
    if (!is_sep(path[0]) && gp->drive == 'C') {
        ta_path_getcwd(cwd, sizeof cwd);
        if (add_parts(gp, cwd + 2, &used) != 0)
            return -1;
    }
    if (add_parts(gp, path, &used) != 0)
        return -1;
    /* Windows drops dots and spaces at the end of the last name. */
    if (gp->n > 0 && !has_wild(gp->part[gp->n - 1])) {
        char *last = gp->part[gp->n - 1];
        size_t len = strlen(last);

        while (len > 0 && (last[len - 1] == '.' || last[len - 1] == ' '))
            len--;
        last[len] = '\0';
        if (len == 0)
            gp->n--;
    }
    return 0;
}

static int gp_wild(const struct gpath *gp)
{
    for (int i = 0; i < gp->n; i++)
        if (has_wild(gp->part[i]))
            return 1;
    return 0;
}

/* 1 when the path is C:\TA or below it. */
static int gp_under_ta(const struct gpath *gp)
{
    return gp->drive == 'C' && gp->n >= 1 && name_eq(gp->part[0], "TA");
}

/* Writes "C:\A\B", or "C:\" for no parts. Returns the length, or -1 when it does not fit. */
static int gp_join(const struct gpath *gp, char *out, size_t size)
{
    size_t len = 3;

    if (size < 4)
        return -1;
    out[0] = gp->drive;
    out[1] = ':';
    out[2] = '\\';
    out[3] = '\0';
    for (int i = 0; i < gp->n; i++) {
        size_t n = strlen(gp->part[i]);

        if (len + n + 2 > size)
            return -1;
        if (i > 0)
            out[len++] = '\\';
        memcpy(out + len, gp->part[i], n + 1);
        len += n;
    }
    return (int)len;
}

/* ---- the names directly below the roots ---- */

#define HOME 0      /* the number of a root, as locate() answers it */
#define DATA 1      /* only when it is not the home root */

#if TA_PATH_ROOT_NAMES
struct names {
    char *text;                     /* each name ends in a zero */
    size_t len, cap;
    int state;                      /* 0 not read yet, 1 in use, -1 failed: every name may exist */
};

static pthread_mutex_t g_names_lock = PTHREAD_MUTEX_INITIALIZER;
static struct names g_names[2];     /* HOME and DATA */

static int names_has(const struct names *l, const char *name)
{
    for (size_t at = 0; at < l->len; at += strlen(l->text + at) + 1)
        if (name_eq(l->text + at, name))
            return 1;
    return 0;
}

static void names_add(struct names *l, const char *name)
{
    size_t n = strlen(name) + 1;

    if (l->len + n > l->cap) {
        size_t cap = l->cap * 2 + n + 1024;
        char *grown = realloc(l->text, cap);

        if (grown == NULL) {
            l->state = -1;
            return;
        }
        l->text = grown;
        l->cap = cap;
    }
    memcpy(l->text + l->len, name, n);
    l->len += n;
}

static void names_read(int root)
{
    struct names *l = &g_names[root];
    DIR *d = opendir(root == HOME ? ta_home_dir() : ta_data_dir());
    struct dirent *e = NULL;
    int error;

    l->state = d != NULL ? 1 : -1;
    if (d == NULL)
        return;
    errno = 0;
    while (l->state == 1 && (e = readdir(d)) != NULL)
        names_add(l, e->d_name);
    error = errno;
    closedir(d);
    if (ta_roots_same())
        return;
    if (l->state == 1 && error != 0) {
        /* Half a list would hide the files of the other half. */
        l->state = -1;
        ta_log("path: cannot read all names of the %s folder (error %d)", root == HOME ? "settings" : "game's", error);
    }
    /* host_settings.c makes these without ta_path_write(). */
    if (root == HOME && l->state == 1)
        names_add(l, "settings.ini");
    if (root == HOME && l->state == 1)
        names_add(l, "settings.ini.tmp");
}

/*
 * 1 for a name that FAT also finds under another spelling than a list has:
 * letters outside ASCII in the other case, a short name (GAMEDA~1), dots and
 * spaces at the end.
 */
static int other_spelling(const char *name)
{
    size_t n = strlen(name);

    if (n > 0 && (name[n - 1] == '.' || name[n - 1] == ' '))
        return 1;
    for (; *name != '\0'; name++)
        if ((unsigned char)*name >= 0x80 || *name == '~')
            return 1;
    return 0;
}

/*
 * 0 when the root's folder has no entry of this name. An entry that was
 * removed still counts as there: then the file system answers.
 */
static int root_may_have(int root, const char *name)
{
    struct names *l = &g_names[root];
    int may;

    pthread_mutex_lock(&g_names_lock);
    if (l->state == 0)
        names_read(root);
    may = l->state < 0 || names_has(l, name);
    pthread_mutex_unlock(&g_names_lock);
    return may || (!ta_roots_same() && other_spelling(name));
}

/* An entry of this name may be made in the home root now. */
static void home_will_have(const char *name)
{
    struct names *l = &g_names[HOME];
    char made[NAME_LEN + 1];
    size_t n = strlen(name);

    if (!ta_roots_same()) {
        /* FAT makes the entry without them. */
        while (n > 0 && (name[n - 1] == '.' || name[n - 1] == ' '))
            n--;
        memcpy(made, name, n);
        made[n] = '\0';
        name = made;
    }
    pthread_mutex_lock(&g_names_lock);
    if (l->state == 0)
        names_read(HOME);
    if (l->state == 1 && !names_has(l, name))
        names_add(l, name);
    pthread_mutex_unlock(&g_names_lock);
}
#else
#define root_may_have(root, name) 1
#define home_will_have(name) ((void)0)
#endif

/* ---- host folders ---- */

/* Finds name in a host folder without regard to letter case. */
static int find_name(const char *dir, const char *name, char *real)
{
#if TA_PATH_FOLD_SCAN
    DIR *d = opendir(dir);
    struct dirent *e;
    int found = 0;

    if (d == NULL)
        return -1;
    while ((e = readdir(d)) != NULL) {
        if (!name_eq(e->d_name, name) || strlen(e->d_name) > NAME_LEN)
            continue;
        /* Of two spellings the first in byte order, so the answer is stable. */
        if (!found || strcmp(e->d_name, real) < 0)
            strcpy(real, e->d_name);
        found = 1;
    }
    closedir(d);
    return found ? 0 : -1;
#else
    (void)dir;
    (void)name;
    (void)real;
    return -1;
#endif
}

/*
 * Walks count parts down from the host folder in out and appends the real
 * name of each. Returns how many it found; out then holds the folder plus
 * those parts and st describes the last one found. Returns -1 when out is
 * too small.
 */
static int walk(char *out, size_t size, char *const *part, int count, struct stat *st)
{
    char real[NAME_LEN + 1];
    struct stat t;
    int i;

    for (i = 0; i < count; i++) {
        size_t len = strlen(out);
        size_t n = strlen(part[i]);

        if (i > 0 && !S_ISDIR(st->st_mode))
            break;
        if (len + n + 2 > size)
            return -1;
        out[len] = '/';
        memcpy(out + len + 1, part[i], n + 1);
        if (stat(out, &t) != 0) {
            out[len] = '\0';
            if (find_name(out, part[i], real) != 0)
                break;
            if (len + strlen(real) + 2 > size)
                return -1;
            out[len] = '/';
            strcpy(out + len + 1, real);
            if (stat(out, &t) != 0) {
                out[len] = '\0';
                break;
            }
        }
        *st = t;
    }
    return i;
}

/*
 * Finds a path below C:\TA in the home root, then in the data root. Returns
 * 0 for the home root, 1 for the data root, -1 when it is in neither.
 */
static int locate(const struct gpath *gp, char *out, size_t size, struct stat *st)
{
    int roots = ta_roots_same() ? 1 : 2;

    for (int r = HOME; r < roots; r++) {
        const char *root = r == HOME ? ta_home_dir() : ta_data_dir();

        if (strlen(root) >= size || (gp->n > 1 && !root_may_have(r, gp->part[1])))
            continue;
        strcpy(out, root);
        if (gp->n == 1) {
            if (stat(out, st) == 0)
                return r;
        } else if (walk(out, size, gp->part + 1, gp->n - 1, st) == gp->n - 1) {
            return r;
        }
    }
    return -1;
}

/* 1 when the data root has the first n parts of the path as something that is not a folder. */
static int data_has_file(const struct gpath *gp, int n)
{
    char host[TA_PATH_MAX];
    struct stat st;

    if (n < 2 || ta_roots_same() || strlen(ta_data_dir()) >= sizeof host)
        return 0;
    strcpy(host, ta_data_dir());
    return walk(host, sizeof host, gp->part + 1, n - 1, &st) == n - 1 && !S_ISDIR(st.st_mode);
}

static int copy_file(const char *from, const char *to)
{
    char tmp[TA_PATH_MAX + 8];
    char *buf;
    int in, out, ok = 1;
    ssize_t n;

    if (snprintf(tmp, sizeof tmp, "%s.tmp", to) >= (int)sizeof tmp)
        return -1;
    in = open(from, O_RDONLY);
    if (in < 0)
        return -1;
    out = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    buf = malloc(32768);
    if (out < 0 || buf == NULL)
        ok = 0;
    while (ok && (n = read(in, buf, 32768)) != 0) {
        if (n < 0 || write(out, buf, (size_t)n) != n)
            ok = 0;
    }
    free(buf);
    close(in);
    if (out >= 0 && close(out) != 0)
        ok = 0;
    if (ok && rename(tmp, to) != 0) {
        /* Some file systems do not rename onto a file that exists. */
        unlink(to);
        ok = rename(tmp, to) == 0;
    }
    if (!ok)
        unlink(tmp);
    return ok ? 0 : -1;
}

/* ---- the contract ---- */

int ta_path_read(const char *game_path, char *out, size_t out_size)
{
    struct gpath gp;
    struct stat st;
    char host[TA_PATH_MAX];

    if (game_path == NULL || game_path[0] == '\0')
        return -1;
    if (gp_parse(game_path, &gp) != 0 || gp_wild(&gp) || !gp_under_ta(&gp))
        return -1;
    if (hidden_movie(gp.part[gp.n - 1]))
        return -1;
    if (locate(&gp, host, sizeof host, &st) < 0 || strlen(host) >= out_size)
        return -1;
    strcpy(out, host);
    return 0;
}

int ta_path_write(const char *game_path, char *out, size_t out_size, int copy_up)
{
    struct gpath gp;
    struct stat st;
    char host[TA_PATH_MAX];
    char data[TA_PATH_MAX];
    const char *home = ta_home_dir();
    const char *name;
    int parents, found;
    size_t len;

    if (game_path == NULL || game_path[0] == '\0')
        return -1;
    if (gp_parse(game_path, &gp) != 0 || gp_wild(&gp) || !gp_under_ta(&gp))
        return -1;
    if (strlen(home) >= sizeof host)
        return -1;
    strcpy(host, home);
    if (gp.n > 1) {
        home_will_have(gp.part[1]);
        /* The folders above the last part: reuse what is there, make the rest. */
        parents = gp.n - 2;
        found = walk(host, sizeof host, gp.part + 1, parents, &st);
        if (found < 0 || (found > 0 && !S_ISDIR(st.st_mode)))
            return -1;
        for (int i = found; i < parents; i++) {
            /* A new folder must not hide a file of the data root. */
            if (data_has_file(&gp, 2 + i))
                return -1;
            len = strlen(host);
            if (len + strlen(gp.part[1 + i]) + 2 > sizeof host)
                return -1;
            host[len] = '/';
            strcpy(host + len + 1, gp.part[1 + i]);
            if (mkdir(host, 0777) != 0 && errno != EEXIST)
                return -1;
        }
        /* The last part: the home root's own, else a copy, else a new name. */
        found = walk(host, sizeof host, gp.part + gp.n - 1, 1, &st);
        if (found < 0)
            return -1;
        if (found == 0) {
            name = gp.part[gp.n - 1];
            len = strlen(host);
            if (copy_up && locate(&gp, data, sizeof data, &st) == DATA && S_ISREG(st.st_mode)) {
                name = strrchr(data, '/') + 1;
                if (len + strlen(name) + 2 > sizeof host)
                    return -1;
                host[len] = '/';
                strcpy(host + len + 1, name);
                if (copy_file(data, host) != 0)
                    return -1;
            } else {
                if (len + strlen(name) + 2 > sizeof host)
                    return -1;
                host[len] = '/';
                strcpy(host + len + 1, name);
            }
        }
    }
    if (strlen(host) >= out_size)
        return -1;
    strcpy(out, host);
    return 0;
}

int ta_path_chdir(const char *game_path)
{
    struct gpath gp;
    struct stat st;
    char host[TA_PATH_MAX];
    char full[TA_PATH_MAX];

    if (game_path == NULL || game_path[0] == '\0')
        return -1;
    if (gp_parse(game_path, &gp) != 0 || gp_wild(&gp) || gp.drive != 'C')
        return -1;
    if (gp.n > 0) {
        if (!gp_under_ta(&gp))
            return -1;
        if (locate(&gp, host, sizeof host, &st) < 0 || !S_ISDIR(st.st_mode))
            return -1;
    }
    if (gp_join(&gp, full, sizeof full) < 0)
        return -1;
    pthread_mutex_lock(&g_cwd_lock);
    strcpy(g_cwd, full);
    pthread_mutex_unlock(&g_cwd_lock);
    return 0;
}

void ta_path_getcwd(char *out, size_t out_size)
{
    if (out_size == 0)
        return;
    pthread_mutex_lock(&g_cwd_lock);
    snprintf(out, out_size, "%s", g_cwd);
    pthread_mutex_unlock(&g_cwd_lock);
}

void ta_path_full(const char *game_path, char *out, size_t out_size)
{
    struct gpath gp;

    if (out_size == 0)
        return;
    if (gp_parse(game_path, &gp) != 0 || gp_join(&gp, out, out_size) < 0)
        out[0] = '\0';
}

/* ---- listings ---- */

struct ta_dir {
    struct ta_dir_entry *e;
    int count;
    int cap;
    int next;
};

static int dir_add(ta_dir *d, const char *name, const struct stat *st, int read_only)
{
    struct ta_dir_entry *e;

    if (d->count == d->cap) {
        int cap = d->cap != 0 ? d->cap * 2 : 64;
        e = realloc(d->e, (size_t)cap * sizeof *e);
        if (e == NULL)
            return -1;
        d->e = e;
        d->cap = cap;
    }
    e = &d->e[d->count++];
    memset(e, 0, sizeof *e);
    strcpy(e->name, name);
    e->is_dir = S_ISDIR(st->st_mode) ? 1 : 0;
    e->size = e->is_dir ? 0 : (unsigned)st->st_size;
    e->mtime = (unsigned)st->st_mtime;
    e->read_only = read_only;
    return 0;
}

/* Adds the matching entries of one host folder. kept: entries of the home root that win. */
static void dir_scan(ta_dir *d, const char *host, const char *pattern, int kept, int read_only)
{
    char path[TA_PATH_MAX + NAME_LEN + 2];
    DIR *dp = opendir(host);
    struct dirent *de;
    struct stat st;

    if (dp == NULL)
        return;
    while ((de = readdir(dp)) != NULL) {
        const char *name = de->d_name;
        int shadowed = 0;

        if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0 || strlen(name) > NAME_LEN)
            continue;
        if (!ta_path_match(pattern, name) || hidden_movie(name))
            continue;
        for (int i = 0; i < kept && !shadowed; i++)
            shadowed = name_eq(d->e[i].name, name);
        if (shadowed)
            continue;
        snprintf(path, sizeof path, "%s/%s", host, name);
        if (stat(path, &st) == 0)
            dir_add(d, name, &st, read_only);
    }
    closedir(dp);
}

static int entry_cmp(const void *a, const void *b)
{
    return name_cmp(((const struct ta_dir_entry *)a)->name, ((const struct ta_dir_entry *)b)->name);
}

static ta_dir *dir_open(const char *pattern, int dots)
{
    struct gpath gp;
    struct stat st, folder;
    char host[TA_PATH_MAX];
    char leaf[NAME_LEN + 1];
    const char *p, *last;
    ta_dir *d;
    int found = 0, roots, kept;

    if (pattern == NULL)
        return NULL;
    last = pattern;
    for (p = pattern; *p != '\0'; p++)
        if (is_sep(*p) || (p == pattern + 1 && *p == ':' && isalpha((unsigned char)pattern[0])))
            last = p + 1;
    if (*last == '\0' || strlen(last) > NAME_LEN)
        return NULL;

    if (has_wild(last)) {
        /* The folder is what stands before the pattern. */
        size_t n = (size_t)(last - pattern);
        char *dir = malloc(n + 1);
        int bad;

        if (dir == NULL)
            return NULL;
        memcpy(dir, pattern, n);
        dir[n] = '\0';
        bad = gp_parse(dir, &gp) != 0 || gp_wild(&gp);
        free(dir);
        if (bad)
            return NULL;
        strcpy(leaf, last);
    } else {
        /* One name: list its folder for that name. */
        if (gp_parse(pattern, &gp) != 0 || gp_wild(&gp) || gp.n == 0)
            return NULL;
        strcpy(leaf, gp.part[--gp.n]);
    }
    if (gp.drive != 'C' || (gp.n > 0 && !gp_under_ta(&gp)))
        return NULL;

    d = calloc(1, sizeof *d);
    if (d == NULL)
        return NULL;
    memset(&folder, 0, sizeof folder);
    folder.st_mode = S_IFDIR;

    if (gp.n == 0) {
        /* The drive's root holds the game folder and nothing else. */
        if (stat(ta_home_dir(), &st) != 0)
            st = folder;
        if (ta_path_match(leaf, "TA"))
            dir_add(d, "TA", &st, 0);
        dots = 0;
    } else {
        roots = ta_roots_same() ? 1 : 2;
        for (int r = HOME; r < roots; r++) {
            const char *root = r == HOME ? ta_home_dir() : ta_data_dir();

            if (strlen(root) >= sizeof host)
                continue;
            if (roots == 2 && gp.n > 1 && !root_may_have(r, gp.part[1]))
                continue;
            strcpy(host, root);
            if (gp.n == 1 ? stat(host, &st) != 0 : walk(host, sizeof host, gp.part + 1, gp.n - 1, &st) != gp.n - 1)
                continue;
            if (!S_ISDIR(st.st_mode))
                continue;
            if (!found)
                folder = st;
            found = 1;
            kept = r == HOME ? 0 : d->count;
            dir_scan(d, host, leaf, kept, r == DATA && ta_data_read_only());
        }
        if (!found) {
            free(d->e);
            free(d);
            return NULL;
        }
    }
    if (dots) {
        if (ta_path_match(leaf, "."))
            dir_add(d, ".", &folder, 0);
        if (ta_path_match(leaf, ".."))
            dir_add(d, "..", &folder, 0);
    }
    if (d->count > 1)
        qsort(d->e, (size_t)d->count, sizeof *d->e, entry_cmp);
    return d;
}

ta_dir *ta_dir_open(const char *pattern)
{
    return dir_open(pattern, 0);
}

ta_dir *ta_dir_open_dots(const char *pattern)
{
    return dir_open(pattern, 1);
}

int ta_dir_next(ta_dir *dir, struct ta_dir_entry *entry)
{
    if (dir == NULL || dir->next >= dir->count)
        return 0;
    *entry = dir->e[dir->next++];
    return 1;
}

void ta_dir_close(ta_dir *dir)
{
    if (dir == NULL)
        return;
    free(dir->e);
    free(dir);
}

int ta_file_replace(const char *from, const char *to)
{
    char old_name[TA_PATH_MAX], new_name[TA_PATH_MAX];

    if (ta_path_write(from, old_name, sizeof old_name, 0) != 0 || ta_path_write(to, new_name, sizeof new_name, 0) != 0)
        return 0;
    if (rename(old_name, new_name) == 0)
        return 1;
    /* Some file systems do not rename onto a file that exists. */
    unlink(new_name);
    if (rename(old_name, new_name) == 0)
        return 1;
    ta_log("file: cannot rename %s to %s (error %d)", old_name, new_name, errno);
    return 0;
}
