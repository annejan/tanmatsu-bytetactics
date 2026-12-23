/* SPDX-License-Identifier: MIT */
/*
 * Files and formatted text for the game: fopen and the functions on a
 * FILE, printf to a file, the scanf forms on a file.
 *
 * A FILE of the game is the platform's FILE: the game only holds the
 * pointer. Every name goes through the path layer (ta_path.h): a file
 * that is only read may come from the read-only data root, a file that is
 * written is always in the home root. Files are binary: no line end is
 * translated, whatever the mode says.
 */
#define _FILE_OFFSET_BITS 64

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "tacrt_int.h"
#include "../../port/host_common/ta_path.h"

/* The game's values for setvbuf. */
#define GAME_IOLBF 0x0040
#define GAME_IONBF 0x0004

/* ---- the list of files that the game has open, for _fcloseall ---- */

static FILE **open_files;
static int open_count, open_room;

static void remember(FILE *f)
{
    if (open_count == open_room) {
        int room = open_room ? open_room * 2 : 32;
        FILE **grown = realloc(open_files, (size_t)room * sizeof *grown);

        if (grown == NULL)
            return;
        open_files = grown;
        open_room = room;
    }
    open_files[open_count++] = f;
}

static void forget(FILE *f)
{
    for (int i = 0; i < open_count; i++) {
        if (open_files[i] == f) {
            open_files[i] = open_files[--open_count];
            return;
        }
    }
}

/* ---- opening and closing ---- */

FILE *tacrt_stdin(void) { return stdin; }
FILE *tacrt_stdout(void) { return stdout; }
FILE *tacrt_stderr(void) { return stderr; }

/*
 * The host path and the platform's mode for a game path and a game mode.
 * "r" reads from either root. "w" and "w+" make a new file in the home
 * root. "a", "a+" and "r+" change a file: one that is only in the data
 * root is copied to the home root first.
 */
static int translate(const char *name, const char *mode, char *host, size_t host_size, char clean[4])
{
    int plus = strchr(mode, '+') != NULL;
    int ok;

    switch (mode[0]) {
    case 'r':
        ok = ta_path_read(name, host, host_size) == 0;
        if (ok && plus)
            ok = ta_path_write(name, host, host_size, 1) == 0;
        break;
    case 'w':
        ok = ta_path_write(name, host, host_size, 0) == 0;
        break;
    case 'a':
        ok = ta_path_write(name, host, host_size, 1) == 0;
        break;
    default:
        *tacrt_errno() = TACRT_EINVAL;
        return 0;
    }
    if (!ok) {
        *tacrt_errno() = TACRT_ENOENT;
        return 0;
    }
    clean[0] = mode[0];
    clean[1] = plus ? '+' : 'b';
    clean[2] = plus ? 'b' : 0;
    clean[3] = 0;
    return 1;
}

FILE *tacrt_fopen(const char *name, const char *mode)
{
    char host[TA_PATH_MAX], clean[4];
    FILE *f;

    if (name == NULL || mode == NULL || !translate(name, mode, host, sizeof host, clean))
        return NULL;
    f = fopen(host, clean);
    if (f == NULL) {
        tacrt_set_errno_from_host(errno);
        return NULL;
    }
    remember(f);
    return f;
}

FILE *tacrt_freopen(const char *name, const char *mode, FILE *f)
{
    char host[TA_PATH_MAX], clean[4];
    FILE *again;

    if (name == NULL || mode == NULL || !translate(name, mode, host, sizeof host, clean))
        return NULL;
    forget(f);
    again = freopen(host, clean, f);
    if (again == NULL) {
        tacrt_set_errno_from_host(errno);
        return NULL;
    }
    if (again != stdin && again != stdout && again != stderr)
        remember(again);
    return again;
}

FILE *tacrt_tmpfile(void)
{
    FILE *f = tmpfile();

    if (f == NULL)
        tacrt_set_errno_from_host(errno);
    else
        remember(f);
    return f;
}

int tacrt_fclose(FILE *f)
{
    if (f == NULL)
        return EOF;
    forget(f);
    return fclose(f) == 0 ? 0 : EOF;
}

/* Returns the number of files closed. */
int tacrt_fcloseall(void)
{
    int closed = 0;

    while (open_count > 0) {
        fclose(open_files[--open_count]);
        closed++;
    }
    return closed;
}

int tacrt_fflush(FILE *f)
{
    return fflush(f) == 0 ? 0 : EOF;
}

/* Returns the number of files of the game, the three standard ones too. */
int tacrt_flushall(void)
{
    fflush(NULL);
    return open_count + 3;
}

/* ---- reading, writing, the position ---- */

size_t tacrt_fread(void *buf, size_t size, size_t count, FILE *f)
{
    return fread(buf, size, count, f);
}

size_t tacrt_fwrite(const void *buf, size_t size, size_t count, FILE *f)
{
    return fwrite(buf, size, count, f);
}

int tacrt_fseek(FILE *f, long offset, int origin)
{
    int whence = origin == 0 ? SEEK_SET : origin == 1 ? SEEK_CUR : SEEK_END;

    if (origin < 0 || origin > 2) {
        *tacrt_errno() = TACRT_EINVAL;
        return -1;
    }
    return fseek(f, offset, whence) == 0 ? 0 : -1;
}

long tacrt_ftell(FILE *f)
{
    return ftell(f);
}

void tacrt_rewind(FILE *f)
{
    rewind(f);
}

int tacrt_fgetpos(FILE *f, int64_t *pos)
{
    long at = ftell(f);
    int64_t wide = at;

    if (at < 0)
        return -1;
    memcpy(pos, &wide, sizeof wide);
    return 0;
}

int tacrt_fsetpos(FILE *f, const int64_t *pos)
{
    int64_t wide;

    memcpy(&wide, pos, sizeof wide);
    return fseek(f, (long)wide, SEEK_SET) == 0 ? 0 : -1;
}

int tacrt_feof(FILE *f) { return feof(f) != 0; }
int tacrt_ferror(FILE *f) { return ferror(f) != 0; }
void tacrt_clearerr(FILE *f) { clearerr(f); }
int tacrt_fileno(FILE *f) { return fileno(f); }

int tacrt_setvbuf(FILE *f, char *buf, int mode, size_t size)
{
    int host_mode = (mode & GAME_IONBF) ? _IONBF : (mode & GAME_IOLBF) ? _IOLBF : _IOFBF;

    return setvbuf(f, buf, host_mode, size) == 0 ? 0 : -1;
}

/* The game's BUFSIZ is 512. */
void tacrt_setbuf(FILE *f, char *buf)
{
    setvbuf(f, buf, buf != NULL ? _IOFBF : _IONBF, 512);
}

int tacrt_fgetc(FILE *f) { return fgetc(f); }
int tacrt_getchar(void) { return fgetc(stdin); }
int tacrt_ungetc(int c, FILE *f) { return ungetc(c, f); }
char *tacrt_fgets(char *buf, int size, FILE *f) { return fgets(buf, size, f); }
int tacrt_fputc(int c, FILE *f) { return fputc(c, f); }
int tacrt_putchar(int c) { return fputc(c, stdout); }
int tacrt_fputs(const char *s, FILE *f) { return fputs(s, f) < 0 ? EOF : 0; }

int tacrt_puts(const char *s)
{
    if (fputs(s, stdout) < 0 || fputc('\n', stdout) < 0)
        return EOF;
    return 0;
}

void tacrt_perror(const char *s)
{
    if (s != NULL && s[0] != 0)
        fprintf(stderr, "%s: ", s);
    fprintf(stderr, "%s\n", tacrt_strerror(*tacrt_errno()));
}

/* ---- printf to a file ---- */

static void write_file(tacrt_sink *sink, const char *text, size_t length)
{
    if (fwrite(text, 1, length, sink->file) != length)
        sink->failed = 1;
}

int tacrt_vfprintf(FILE *f, const char *fmt, va_list args)
{
    tacrt_sink sink = {.write = write_file, .file = f};
    int count = tacrt_format(&sink, fmt, args);

    return sink.failed ? -1 : count;
}

int tacrt_vprintf(const char *fmt, va_list args)
{
    return tacrt_vfprintf(stdout, fmt, args);
}

int tacrt_fprintf(FILE *f, const char *fmt, ...)
{
    va_list args;
    int count;

    va_start(args, fmt);
    count = tacrt_vfprintf(f, fmt, args);
    va_end(args);
    return count;
}

int tacrt_printf(const char *fmt, ...)
{
    va_list args;
    int count;

    va_start(args, fmt);
    count = tacrt_vfprintf(stdout, fmt, args);
    va_end(args);
    return count;
}

/* ---- scanf from a file ---- */

int tacrt_fscanf(FILE *f, const char *fmt, ...)
{
    tacrt_source source = {NULL, f};
    va_list args;
    int result;

    va_start(args, fmt);
    result = tacrt_scan(&source, fmt, args);
    va_end(args);
    return result;
}

int tacrt_scanf(const char *fmt, ...)
{
    tacrt_source source = {NULL, stdin};
    va_list args;
    int result;

    va_start(args, fmt);
    result = tacrt_scan(&source, fmt, args);
    va_end(args);
    return result;
}

/* ---- the console of conio.h: there is none ---- */

int tacrt_kbhit(void) { return 0; }
int tacrt_getch(void) { return -1; }
int tacrt_putch(int c) { return fputc(c, stdout); }
int tacrt_cputs(const char *s) { return fputs(s, stdout) < 0 ? -1 : 0; }
