/* SPDX-License-Identifier: MIT */
/*
 * The files of host.h on the badge: file descriptors in place of C streams.
 *
 * The SD controller can only fill a buffer that is aligned to a cache line.
 * For any other buffer the driver copies through 2 KB at a time, and the C
 * library's streams read 1 byte or 512 bytes at a time. So a file that is
 * open for reading is read through one window of 64 KB: aligned, filled from
 * a file offset that is a multiple of 4096, shared by all files. The
 * archives are read as a small table and the block behind it, so a fill
 * reads on a little further than asked.
 *
 * Files that are written use the descriptor as it is.
 *
 * The game opens an archive for each file it takes from it and closes it
 * again: 194 times before the first menu. An open walks the archive's whole
 * cluster chain on the card. So a closed archive stays open here and waits
 * for its next use. The game never writes one.
 */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "host.h"
#include "ta_path.h"
#include "ta_port.h"
#include "ta_sys.h"
#include "tan_main.h"

#define WINDOW_SIZE 65536u
#define WINDOW_STEP 4096u       /* fills start at a multiple of this */
#define WINDOW_LEAST 16384u     /* a fill reads at least this much */

struct file {
    int fd;
    int writing;        /* opened for writing: the window is not used */
    unsigned pos;       /* reading only */
    unsigned size;      /* reading only */
    char *archive;      /* the absolute game path of an archive, else NULL */
};

/* The game has 30 archives. main/main.c mounts the card with room for 45 open files. */
#define KEPT_MAX 32

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned char *g_window;
static const struct file *g_window_file;    /* whose bytes the window has, or NULL */
static unsigned g_window_at, g_window_len;
static struct file *g_kept[KEPT_MAX];       /* the archives that wait; under g_lock */
static uint64_t g_bytes, g_us;
static unsigned g_from_card, g_from_window;

void tan_file_stats(uint64_t *bytes, uint64_t *us, unsigned *from_card, unsigned *from_window)
{
    pthread_mutex_lock(&g_lock);
    *bytes = g_bytes;
    *us = g_us;
    *from_card = g_from_card;
    *from_window = g_from_window;
    pthread_mutex_unlock(&g_lock);
}

static struct file *file_new(int fd, int writing)
{
    struct file *f;

    if (fd < 0)
        return NULL;
    f = calloc(1, sizeof *f);
    if (f == NULL) {
        close(fd);
        return NULL;
    }
    f->fd = fd;
    f->writing = writing;
    return f;
}

/* ---- archives that wait ---- */

static int is_archive(const char *path)
{
    static const char *const ends[] = {".hpi", ".ufo", ".ccx", ".gp3"};
    size_t len = strlen(path);

    for (size_t i = 0; len >= 4 && i < sizeof ends / sizeof ends[0]; i++)
        if (strcasecmp(path + len - 4, ends[i]) == 0)
            return 1;
    return 0;
}

/* Takes the waiting archive of this absolute path, or NULL. */
static struct file *kept_take(const char *full)
{
    struct file *f = NULL;

    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < KEPT_MAX && f == NULL; i++) {
        if (g_kept[i] != NULL && strcasecmp(g_kept[i]->archive, full) == 0) {
            f = g_kept[i];
            g_kept[i] = NULL;
            f->pos = 0;
        }
    }
    pthread_mutex_unlock(&g_lock);
    return f;
}

/* Keeps a closed archive. Returns 0 when one of its name waits already or there is no room. */
static int kept_put(struct file *f)
{
    int place = -1;

    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < KEPT_MAX; i++) {
        if (g_kept[i] == NULL) {
            if (place < 0)
                place = i;
        } else if (strcasecmp(g_kept[i]->archive, f->archive) == 0) {
            place = -1;
            break;
        }
    }
    if (place >= 0)
        g_kept[place] = f;
    pthread_mutex_unlock(&g_lock);
    return place >= 0;
}

static void file_free(struct file *f)
{
    pthread_mutex_lock(&g_lock);
    if (g_window_file == f)
        g_window_file = NULL;
    pthread_mutex_unlock(&g_lock);
    if (close(f->fd) != 0 && f->writing)
        ta_log("file: close failed, the file may be incomplete (error %d)", errno);
    free(f->archive);
    free(f);
}

/* Closes the archives that wait. Returns how many. */
static int kept_drop(void)
{
    int count = 0;

    for (int i = 0; i < KEPT_MAX; i++) {
        struct file *f;

        pthread_mutex_lock(&g_lock);
        f = g_kept[i];
        g_kept[i] = NULL;
        pthread_mutex_unlock(&g_lock);
        if (f != NULL) {
            file_free(f);
            count++;
        }
    }
    return count;
}

/* Opens a host file. When that fails and archives wait, those make room and it tries again. */
static int open_host(const char *host, int flags)
{
    int fd = open(host, flags, 0666);

    if (fd < 0 && (errno == ENFILE || errno == EMFILE || errno == ENOMEM) && kept_drop() != 0)
        fd = open(host, flags, 0666);
    return fd;
}

/* 1 when the game path names a folder. */
static int is_folder(const char *path)
{
    char host[TA_PATH_MAX];
    struct stat st;

    return ta_path_read(path, host, sizeof host) == 0 && stat(host, &st) == 0 && S_ISDIR(st.st_mode);
}

void *host_file_open_read(const char *path)
{
    char host[TA_PATH_MAX];
    char full[TA_PATH_MAX];
    struct stat st;
    struct file *f;
    const int archive = path != NULL && is_archive(path);
    int fd;

    if (archive) {
        ta_path_full(path, full, sizeof full);
        f = kept_take(full);
        if (f != NULL)
            return f;
    }
    /* The game tries every name on the card before its archives: most calls end here. */
    if (ta_path_read(path, host, sizeof host) != 0)
        return NULL;
    if (stat(host, &st) != 0 || S_ISDIR(st.st_mode))
        return NULL;
    fd = open_host(host, O_RDONLY);
    if (fd < 0)
        ta_log("file: cannot open %s (error %d)", host, errno);
    f = file_new(fd, 0);
    if (f != NULL) {
        f->size = (unsigned)st.st_size;
        /* Without memory for the name it is a file like any other. */
        if (archive)
            f->archive = strdup(full);
    }
    return f;
}

static void *open_write(const char *path, int flags, int copy_up)
{
    char host[TA_PATH_MAX];
    int fd;

    if (is_folder(path) || ta_path_write(path, host, sizeof host, copy_up) != 0)
        return NULL;
    if (is_archive(path))
        kept_drop();
    fd = open_host(host, flags | O_RDWR | O_CREAT);
    if (fd < 0)
        ta_log("file: cannot write %s (error %d)", host, errno);
    return file_new(fd, 1);
}

/* A text file's line ends need no change on this host. */
void *host_file_create(const char *path, unsigned int flags)
{
    (void)flags;
    return open_write(path, O_TRUNC, 0);
}

void *host_file_open_append(const char *path)
{
    return open_write(path, O_APPEND, 1);
}

/* Reads until size bytes are there, the file ends or the card fails. */
static unsigned read_all(int fd, unsigned char *buf, unsigned size)
{
    unsigned done = 0;

    while (done < size) {
        ssize_t n = read(fd, buf + done, size - done);

        if (n <= 0)
            break;
        done += (unsigned)n;
    }
    return done;
}

/* Fills the window with the bytes at pos and some behind them. Called with the lock held. */
static int window_fill(const struct file *f, unsigned pos, unsigned want)
{
    unsigned at = pos & ~(WINDOW_STEP - 1);
    unsigned len = (pos - at + want + WINDOW_STEP - 1) & ~(WINDOW_STEP - 1);
    int64_t start = esp_timer_get_time();

    if (len < WINDOW_LEAST)
        len = WINDOW_LEAST;
    if (len > WINDOW_SIZE)
        len = WINDOW_SIZE;
    if (len > f->size - at)
        len = f->size - at;
    g_window_file = NULL;
    g_window_len = 0;
    /* A second try: one failed command of the card is not the end of the game. */
    for (int attempt = 0; attempt < 2 && g_window_len < len; attempt++) {
        if (attempt != 0)
            ta_log("file: read of %u bytes at %u gave %u (error %d), trying again", len, at, g_window_len, errno);
        if (lseek(f->fd, (off_t)at, SEEK_SET) >= 0)
            g_window_len = read_all(f->fd, g_window, len);
    }
    g_window_file = f;
    g_window_at = at;
    g_bytes += g_window_len;
    g_us += (uint64_t)(esp_timer_get_time() - start);
    g_from_card++;
    return pos - at < g_window_len;
}

unsigned int host_file_read(void *file, void *buf, unsigned int size)
{
    struct file *f = file;
    unsigned done = 0;

    if (f == NULL || size == 0)
        return 0;
    tan_progress();
    if (f->writing)
        return read_all(f->fd, buf, size);
    if (f->pos >= f->size)
        return 0;
    if (size > f->size - f->pos)
        size = f->size - f->pos;
    pthread_mutex_lock(&g_lock);
    if (g_window == NULL)
        g_window = heap_caps_aligned_alloc(128, WINDOW_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA);
    while (done < size && g_window != NULL) {
        unsigned skip, n;

        if (g_window_file != f || f->pos < g_window_at || f->pos - g_window_at >= g_window_len) {
            if (!window_fill(f, f->pos, size - done))
                break;
        } else {
            g_from_window++;
        }
        skip = f->pos - g_window_at;
        n = g_window_len - skip;
        if (n > size - done)
            n = size - done;
        memcpy((char *)buf + done, g_window + skip, n);
        done += n;
        f->pos += n;
    }
    pthread_mutex_unlock(&g_lock);
    if (done < size)
        ta_log("file: %u of %u bytes read", done, size);
    return done;
}

/* What the window holds may be of the file that changes now. */
static void window_drop(void)
{
    pthread_mutex_lock(&g_lock);
    g_window_file = NULL;
    pthread_mutex_unlock(&g_lock);
}

unsigned int host_file_write(void *file, const void *buf, unsigned int size)
{
    struct file *f = file;
    unsigned done = 0;

    if (f == NULL || !f->writing)
        return 0;
    window_drop();
    while (done < size) {
        ssize_t n = write(f->fd, (const char *)buf + done, size - done);

        if (n <= 0) {
            ta_log("file: write failed (error %d)", errno);
            break;
        }
        done += (unsigned)n;
    }
    return done;
}

int host_file_seek(void *file, int offset, int origin)
{
    struct file *f = file;
    int64_t to;

    if (f == NULL || (origin != HOST_SEEK_SET && origin != HOST_SEEK_CUR && origin != HOST_SEEK_END))
        return -1;
    if (f->writing)
        return (int)lseek(f->fd, offset,
                          origin == HOST_SEEK_CUR ? SEEK_CUR : origin == HOST_SEEK_END ? SEEK_END : SEEK_SET);
    to = offset;
    if (origin == HOST_SEEK_CUR)
        to += f->pos;
    else if (origin == HOST_SEEK_END)
        to += f->size;
    if (to < 0 || to > INT32_MAX)
        return -1;
    f->pos = (unsigned)to;
    return (int)to;
}

int host_file_size(void *file)
{
    struct file *f = file;
    off_t pos, size;

    if (f == NULL)
        return -1;
    if (!f->writing)
        return (int)f->size;
    pos = lseek(f->fd, 0, SEEK_CUR);
    size = lseek(f->fd, 0, SEEK_END);
    if (pos < 0 || size < 0 || lseek(f->fd, pos, SEEK_SET) < 0)
        return -1;
    return (int)size;
}

int host_file_truncate(void *file, int size)
{
    struct file *f = file;

    if (f == NULL || !f->writing || size < 0)
        return 0;
    window_drop();
    return ftruncate(f->fd, size) == 0;
}

void host_file_close(void *file)
{
    struct file *f = file;

    if (f == NULL || (f->archive != NULL && kept_put(f)))
        return;
    file_free(f);
}
