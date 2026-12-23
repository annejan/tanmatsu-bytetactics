/* SPDX-License-Identifier: MIT */
/*
 * Files and formatted text.
 *
 * FILE is opaque: the game holds pointers to it and never reads a member.
 * Every file name is a game path (backslashes, any letter case, relative
 * to C:\TA); the native side translates it. Files are always binary: a
 * mode without "b" reads and writes the same bytes.
 * printf and scanf follow the 1997 Microsoft runtime (I64, h, l, w sizes;
 * three exponent digits; _snprintf writes no terminator when full).
 */
#ifndef _INC_STDIO
#define _INC_STDIO

#include <_tacrt.h>

#pragma pack(push, 8)
#ifdef __cplusplus
extern "C" {
#endif

#ifndef _FILE_DEFINED
#define _FILE_DEFINED
struct _iobuf;
typedef struct _iobuf FILE;
#endif

#ifndef _FPOS_T_DEFINED
#define _FPOS_T_DEFINED
typedef __int64 fpos_t;
#endif

#define EOF (-1)
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#define _IOFBF 0x0000
#define _IOLBF 0x0040
#define _IONBF 0x0004
#define BUFSIZ 512
#define FILENAME_MAX 260
#define FOPEN_MAX 20
#define _NFILE 512
#define L_tmpnam 16
#define TMP_MAX 32767

FILE *__cdecl __tacrt_stdin(void) _TACRT(stdin);
FILE *__cdecl __tacrt_stdout(void) _TACRT(stdout);
FILE *__cdecl __tacrt_stderr(void) _TACRT(stderr);
#define stdin (__tacrt_stdin())
#define stdout (__tacrt_stdout())
#define stderr (__tacrt_stderr())

FILE *__cdecl fopen(const char *name, const char *mode) _TACRT(fopen);
FILE *__cdecl freopen(const char *name, const char *mode, FILE *f) _TACRT(freopen);
FILE *__cdecl tmpfile(void) _TACRT(tmpfile);
int __cdecl fclose(FILE *f) _TACRT(fclose);
int __cdecl _fcloseall(void) _TACRT(fcloseall);
int __cdecl fflush(FILE *f) _TACRT(fflush);
int __cdecl _flushall(void) _TACRT(flushall);
size_t __cdecl fread(void *buf, size_t size, size_t count, FILE *f) _TACRT(fread);
size_t __cdecl fwrite(const void *buf, size_t size, size_t count, FILE *f) _TACRT(fwrite);
int __cdecl fseek(FILE *f, long offset, int origin) _TACRT(fseek);
long __cdecl ftell(FILE *f) _TACRT(ftell);
void __cdecl rewind(FILE *f) _TACRT(rewind);
int __cdecl fgetpos(FILE *f, fpos_t *pos) _TACRT(fgetpos);
int __cdecl fsetpos(FILE *f, const fpos_t *pos) _TACRT(fsetpos);
int __cdecl feof(FILE *f) _TACRT(feof);
int __cdecl ferror(FILE *f) _TACRT(ferror);
void __cdecl clearerr(FILE *f) _TACRT(clearerr);
int __cdecl setvbuf(FILE *f, char *buf, int mode, size_t size) _TACRT(setvbuf);
void __cdecl setbuf(FILE *f, char *buf) _TACRT(setbuf);
int __cdecl _fileno(FILE *f) _TACRT(fileno);
int __cdecl fileno(FILE *f) _TACRT(fileno);

int __cdecl fgetc(FILE *f) _TACRT(fgetc);
int __cdecl getc(FILE *f) _TACRT(fgetc);
int __cdecl getchar(void) _TACRT(getchar);
int __cdecl ungetc(int c, FILE *f) _TACRT(ungetc);
char *__cdecl fgets(char *buf, int size, FILE *f) _TACRT(fgets);
int __cdecl fputc(int c, FILE *f) _TACRT(fputc);
int __cdecl putc(int c, FILE *f) _TACRT(fputc);
int __cdecl putchar(int c) _TACRT(putchar);
int __cdecl fputs(const char *s, FILE *f) _TACRT(fputs);
int __cdecl puts(const char *s) _TACRT(puts);
void __cdecl perror(const char *s) _TACRT(perror);

int __cdecl printf(const char *fmt, ...) _TACRT(printf);
int __cdecl fprintf(FILE *f, const char *fmt, ...) _TACRT(fprintf);
int __cdecl sprintf(char *buf, const char *fmt, ...) _TACRT(sprintf);
int __cdecl vprintf(const char *fmt, va_list args) _TACRT(vprintf);
int __cdecl vfprintf(FILE *f, const char *fmt, va_list args) _TACRT(vfprintf);
int __cdecl vsprintf(char *buf, const char *fmt, va_list args) _TACRT(vsprintf);
/* No terminator when the text fills the buffer; -1 when it does not fit. */
int __cdecl _snprintf(char *buf, size_t count, const char *fmt, ...) _TACRT(snprintf);
int __cdecl _vsnprintf(char *buf, size_t count, const char *fmt, va_list args) _TACRT(vsnprintf);

/*
 * A source file that the fork routes to its bit-exact library sees sscanf
 * as a macro (cmake/bitexact/route.h). The declaration then names that
 * library's function, which the game side defines itself.
 */
#ifdef sscanf
int __cdecl sscanf(const char *text, const char *fmt, ...);
#else
int __cdecl sscanf(const char *text, const char *fmt, ...) _TACRT(sscanf);
#endif
int __cdecl fscanf(FILE *f, const char *fmt, ...) _TACRT(fscanf);
int __cdecl scanf(const char *fmt, ...) _TACRT(scanf);

int __cdecl remove(const char *name) _TACRT(remove);
int __cdecl _unlink(const char *name) _TACRT(remove);
int __cdecl unlink(const char *name) _TACRT(remove);
/* Fails when the new name exists. */
int __cdecl rename(const char *old_name, const char *new_name) _TACRT(rename);

#ifdef __cplusplus
}
#endif
#pragma pack(pop)

#endif
