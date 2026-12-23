/* SPDX-License-Identifier: MIT */
/*
 * Files by name and by handle for the game: remove, rename, _stat,
 * _access, the folder functions, the folder search, the _open family, and
 * the functions that take a path apart or put one together.
 *
 * Every name is a game path and goes through the path layer (ta_path.h).
 * The game's structs (_stat, _finddata_t) are declared here again with
 * members of fixed width; the platform's own structs never reach the game.
 */
#define _FILE_OFFSET_BITS 64

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "tacrt_int.h"
#include "../../port/host_common/ta_path.h"
#include "../../port/ta_port.h"

/* ---- mirrors of the game's structs ---- */

struct tacrt_stat {
    uint32_t dev;
    uint16_t ino;
    uint16_t mode;
    int16_t nlink;
    int16_t uid;
    int16_t gid;
    int16_t pad;
    uint32_t rdev;
    int32_t size;
    int32_t atime_s;
    int32_t mtime_s;
    int32_t ctime_s;
};

struct tacrt_finddata {
    uint32_t attrib;
    int32_t time_create;
    int32_t time_access;
    int32_t time_write;
    uint32_t size;
    char name[260];
};

_Static_assert(sizeof(struct tacrt_stat) == 36, "the game's struct _stat");
_Static_assert(offsetof(struct tacrt_stat, rdev) == 16, "the game's struct _stat");
_Static_assert(sizeof(struct tacrt_finddata) == 0x118, "the game's struct _finddata_t");

#define ATTR_RDONLY 0x01
#define ATTR_SUBDIR 0x10
#define ATTR_ARCH 0x20

/* The game's mode bits. */
#define GAME_IFDIR 0040000
#define GAME_IFCHR 0020000
#define GAME_IFREG 0100000

/* The game's flags for _open. */
#define GAME_O_ACCMODE 0x0003
#define GAME_O_APPEND 0x0008
#define GAME_O_CREAT 0x0100
#define GAME_O_TRUNC 0x0200
#define GAME_O_EXCL 0x0400
#define GAME_O_BINARY 0x8000

static int fail(int game_errno)
{
    *tacrt_errno() = game_errno;
    return -1;
}

static int fail_host(void)
{
    tacrt_set_errno_from_host(errno);
    return -1;
}

/* True when a host path lies in the home root, where the game may write. */
static int in_home(const char *host)
{
    const char *home = ta_home_dir();
    size_t n = strlen(home);

    return strncmp(host, home, n) == 0 && (host[n] == '/' || host[n] == 0);
}

/* ---- by name ---- */

/* A file of the read-only data root is not removed. */
int tacrt_remove(const char *name)
{
    char host[TA_PATH_MAX];

    if (ta_path_read(name, host, sizeof host) != 0)
        return fail(TACRT_ENOENT);
    if (!in_home(host))
        return fail(TACRT_EACCES);
    return unlink(host) == 0 ? 0 : fail_host();
}

/* Fails when the new name exists, as the 1997 runtime does. */
int tacrt_rename(const char *old_name, const char *new_name)
{
    char from[TA_PATH_MAX], to[TA_PATH_MAX];

    if (ta_path_read(old_name, from, sizeof from) != 0)
        return fail(TACRT_ENOENT);
    if (ta_path_read(new_name, to, sizeof to) == 0)
        return fail(TACRT_EEXIST);
    if (ta_path_write(old_name, from, sizeof from, 1) != 0
        || ta_path_write(new_name, to, sizeof to, 0) != 0)
        return fail(TACRT_EACCES);
    return rename(from, to) == 0 ? 0 : fail_host();
}

/* Mode 2 and 6 ask for writing: every file of the game can be written. */
int tacrt_access(const char *path, int mode)
{
    char host[TA_PATH_MAX];

    (void)mode;
    if (ta_path_read(path, host, sizeof host) != 0)
        return fail(TACRT_ENOENT);
    return 0;
}

int tacrt_chmod(const char *path, int mode)
{
    return tacrt_access(path, mode);
}

static void fill_stat(const struct stat *in, struct tacrt_stat *out)
{
    memset(out, 0, sizeof *out);
    out->dev = 2;       /* drive C: */
    out->rdev = 2;
    out->nlink = 1;
    if (S_ISDIR(in->st_mode))
        out->mode = GAME_IFDIR | 0777;
    else if (S_ISCHR(in->st_mode))
        out->mode = GAME_IFCHR | 0666;
    else
        out->mode = GAME_IFREG | ((in->st_mode & 0200) ? 0666 : 0444);
    out->size = S_ISDIR(in->st_mode) ? 0 : (int32_t)in->st_size;
    out->atime_s = (int32_t)in->st_atime;
    out->mtime_s = (int32_t)in->st_mtime;
    out->ctime_s = (int32_t)in->st_ctime;
}

int tacrt_stat(const char *path, struct tacrt_stat *out)
{
    char host[TA_PATH_MAX];
    struct stat st;

    if (ta_path_read(path, host, sizeof host) != 0)
        return fail(TACRT_ENOENT);
    if (stat(host, &st) != 0)
        return fail_host();
    fill_stat(&st, out);
    return 0;
}

int tacrt_fstat(int fd, struct tacrt_stat *out)
{
    struct stat st;

    if (fstat(fd, &st) != 0)
        return fail(TACRT_EBADF);
    fill_stat(&st, out);
    return 0;
}

/* ---- folders and drives ---- */

int tacrt_chdir(const char *path)
{
    return ta_path_chdir(path) == 0 ? 0 : fail(TACRT_ENOENT);
}

int tacrt_mkdir(const char *path)
{
    char host[TA_PATH_MAX];

    if (ta_path_read(path, host, sizeof host) == 0)
        return fail(TACRT_EEXIST);
    if (ta_path_write(path, host, sizeof host, 0) != 0)
        return fail(TACRT_ENOENT);
    return mkdir(host, 0777) == 0 ? 0 : fail_host();
}

int tacrt_rmdir(const char *path)
{
    char host[TA_PATH_MAX];

    if (ta_path_read(path, host, sizeof host) != 0)
        return fail(TACRT_ENOENT);
    if (!in_home(host))
        return fail(TACRT_EACCES);
    return rmdir(host) == 0 ? 0 : fail_host();
}

/* With buf NULL the result comes from the game's malloc. */
char *tacrt_getcwd(char *buf, int size)
{
    char cwd[TA_PATH_MAX];
    size_t n;

    ta_path_getcwd(cwd, sizeof cwd);
    n = strlen(cwd) + 1;
    if (buf == NULL) {
        buf = tacrt_malloc(n > (size_t)(size > 0 ? size : 0) ? n : (size_t)size);
        if (buf == NULL)
            return NULL;
    } else if (size < 0 || n > (size_t)size) {
        *tacrt_errno() = TACRT_ERANGE;
        return NULL;
    }
    memcpy(buf, cwd, n);
    return buf;
}

/* Drive 0 is the current one; C: is 3 and the only one. */
char *tacrt_getdcwd(int drive, char *buf, int size)
{
    if (drive != 0 && drive != 3) {
        *tacrt_errno() = TACRT_EACCES;
        return NULL;
    }
    return tacrt_getcwd(buf, size);
}

int tacrt_getdrive(void)
{
    return 3;
}

int tacrt_chdrive(int drive)
{
    return drive == 3 ? 0 : fail(TACRT_EACCES);
}

/* ---- the folder search ---- */

static ta_dir **searches;
static int search_room;

static void fill_find(const struct ta_dir_entry *in, struct tacrt_finddata *out)
{
    size_t n = strlen(in->name);

    if (n >= sizeof out->name)
        n = sizeof out->name - 1;
    out->attrib = in->is_dir ? ATTR_SUBDIR : ATTR_ARCH;
    if (in->read_only)
        out->attrib |= ATTR_RDONLY;
    out->time_create = (int32_t)in->mtime;
    out->time_access = (int32_t)in->mtime;
    out->time_write = (int32_t)in->mtime;
    out->size = in->size;
    memcpy(out->name, in->name, n);
    out->name[n] = 0;
}

/* The handle is the place in the table plus 1: never 0, never negative. */
long tacrt_findfirst(const char *pattern, struct tacrt_finddata *out)
{
    struct ta_dir_entry entry;
    ta_dir *dir = ta_dir_open(pattern);
    int slot;

    if (dir == NULL)
        return fail(TACRT_ENOENT);
    if (!ta_dir_next(dir, &entry)) {
        ta_dir_close(dir);
        return fail(TACRT_ENOENT);
    }
    for (slot = 0; slot < search_room && searches[slot] != NULL; slot++)
        ;
    if (slot == search_room) {
        int room = search_room ? search_room * 2 : 16;
        ta_dir **grown = realloc(searches, (size_t)room * sizeof *grown);

        if (grown == NULL) {
            ta_dir_close(dir);
            return fail(TACRT_ENOMEM);
        }
        memset(grown + search_room, 0, (size_t)(room - search_room) * sizeof *grown);
        searches = grown;
        search_room = room;
    }
    searches[slot] = dir;
    fill_find(&entry, out);
    return slot + 1;
}

int tacrt_findnext(long handle, struct tacrt_finddata *out)
{
    struct ta_dir_entry entry;

    if (handle < 1 || handle > search_room || searches[handle - 1] == NULL)
        return fail(TACRT_EINVAL);
    if (!ta_dir_next(searches[handle - 1], &entry))
        return fail(TACRT_ENOENT);
    fill_find(&entry, out);
    return 0;
}

int tacrt_findclose(long handle)
{
    if (handle < 1 || handle > search_room || searches[handle - 1] == NULL)
        return fail(TACRT_EINVAL);
    ta_dir_close(searches[handle - 1]);
    searches[handle - 1] = NULL;
    return 0;
}

/* ---- by handle: the handle is the platform's ---- */

int tacrt_open(const char *path, int flags, ...)
{
    char host[TA_PATH_MAX];
    int host_flags, fd;
    int access_mode = flags & GAME_O_ACCMODE;
    int exists = ta_path_read(path, host, sizeof host) == 0;

    if (access_mode == 0 && !(flags & (GAME_O_CREAT | GAME_O_TRUNC))) {
        if (!exists)
            return fail(TACRT_ENOENT);
        host_flags = O_RDONLY;
    } else {
        if (!exists && !(flags & GAME_O_CREAT))
            return fail(TACRT_ENOENT);
        if (exists && (flags & GAME_O_CREAT) && (flags & GAME_O_EXCL))
            return fail(TACRT_EEXIST);
        /* A file that will be cut to nothing needs no copy from the data root. */
        if (ta_path_write(path, host, sizeof host, (flags & GAME_O_TRUNC) ? 0 : 1) != 0)
            return fail(TACRT_EACCES);
        host_flags = access_mode == 0 ? O_RDONLY : access_mode == 1 ? O_WRONLY : O_RDWR;
        if (flags & GAME_O_APPEND)
            host_flags |= O_APPEND;
        if (flags & GAME_O_CREAT)
            host_flags |= O_CREAT;
        if (flags & GAME_O_TRUNC)
            host_flags |= O_TRUNC;
    }
    fd = open(host, host_flags, 0666);
    return fd >= 0 ? fd : fail_host();
}

int tacrt_creat(const char *path, int mode)
{
    (void)mode;
    return tacrt_open(path, GAME_O_CREAT | GAME_O_TRUNC | 2);
}

int tacrt_close(int fd)
{
    return close(fd) == 0 ? 0 : fail(TACRT_EBADF);
}

int tacrt_read(int fd, void *buf, unsigned count)
{
    int n = (int)read(fd, buf, count);

    return n >= 0 ? n : fail_host();
}

int tacrt_write(int fd, const void *buf, unsigned count)
{
    int n = (int)write(fd, buf, count);

    return n >= 0 ? n : fail_host();
}

long tacrt_lseek(int fd, long offset, int origin)
{
    int whence = origin == 0 ? SEEK_SET : origin == 1 ? SEEK_CUR : SEEK_END;
    off_t at;

    if (origin < 0 || origin > 2)
        return fail(TACRT_EINVAL);
    at = lseek(fd, offset, whence);
    return at >= 0 ? (long)at : fail_host();
}

long tacrt_tell(int fd)
{
    return tacrt_lseek(fd, 0, 1);
}

long tacrt_filelength(int fd)
{
    struct stat st;

    if (fstat(fd, &st) != 0)
        return fail(TACRT_EBADF);
    return (long)st.st_size;
}

int tacrt_eof(int fd)
{
    long at = tacrt_lseek(fd, 0, 1), length = tacrt_filelength(fd);

    if (at < 0 || length < 0)
        return -1;
    return at >= length;
}

/* Cuts the file or extends it with zeros. */
int tacrt_chsize(int fd, long size)
{
    return ftruncate(fd, size) == 0 ? 0 : fail_host();
}

int tacrt_commit(int fd)
{
    return fsync(fd) == 0 ? 0 : fail_host();
}

int tacrt_isatty(int fd)
{
    return isatty(fd) ? 0x40 : 0;
}

/* Files are always binary; the old mode was binary too. */
int tacrt_setmode(int fd, int mode)
{
    (void)fd;
    (void)mode;
    return GAME_O_BINARY;
}

/* ---- parts of a path ---- */

static void copy_part(char *dst, const char *from, size_t length, size_t max)
{
    if (dst == NULL)
        return;
    if (length > max)
        length = max;
    memcpy(dst, from, length);
    dst[length] = 0;
}

/*
 * "C:\dir\sub\name.ext" gives "C:", "\dir\sub\", "name", ".ext". Either
 * slash ends a folder. The parts hold at most 2, 255, 255 and 255 bytes.
 */
void tacrt_splitpath(const char *path, char *drive, char *dir, char *fname, char *ext)
{
    const char *p = path, *last_slash = NULL, *dot = NULL, *end;

    if (p[0] != 0 && p[1] == ':') {
        copy_part(drive, p, 2, 2);
        p += 2;
    } else {
        copy_part(drive, p, 0, 2);
    }
    for (end = p; *end; end++) {
        if (*end == '/' || *end == '\\')
            last_slash = end + 1;
        else if (*end == '.')
            dot = end;
    }
    if (last_slash != NULL) {
        copy_part(dir, p, (size_t)(last_slash - p), 255);
        p = last_slash;
    } else {
        copy_part(dir, p, 0, 255);
    }
    if (dot != NULL && dot >= p) {
        copy_part(fname, p, (size_t)(dot - p), 255);
        copy_part(ext, dot, (size_t)(end - dot), 255);
    } else {
        copy_part(fname, p, (size_t)(end - p), 255);
        copy_part(ext, end, 0, 255);
    }
}

/* The reverse: adds the ':' , the '\' after the folder and the '.'. */
void tacrt_makepath(char *path, const char *drive, const char *dir, const char *fname, const char *ext)
{
    char *p = path;

    if (drive != NULL && drive[0] != 0) {
        *p++ = drive[0];
        *p++ = ':';
    }
    if (dir != NULL && dir[0] != 0) {
        size_t n = strlen(dir);

        memcpy(p, dir, n);
        p += n;
        if (p[-1] != '/' && p[-1] != '\\')
            *p++ = '\\';
    }
    if (fname != NULL) {
        size_t n = strlen(fname);

        memcpy(p, fname, n);
        p += n;
    }
    if (ext != NULL && ext[0] != 0) {
        size_t n = strlen(ext);

        if (ext[0] != '.')
            *p++ = '.';
        memcpy(p, ext, n);
        p += n;
    }
    *p = 0;
}

/* With buf NULL the result comes from the game's malloc. */
char *tacrt_fullpath(char *buf, const char *path, size_t size)
{
    char full[TA_PATH_MAX];
    size_t n;

    ta_path_full(path != NULL && path[0] != 0 ? path : ".", full, sizeof full);
    n = strlen(full) + 1;
    if (buf == NULL) {
        buf = tacrt_malloc(n > 260 ? n : 260);
        if (buf == NULL)
            return NULL;
    } else if (n > size) {
        *tacrt_errno() = TACRT_ERANGE;
        return NULL;
    }
    memcpy(buf, full, n);
    return buf;
}
