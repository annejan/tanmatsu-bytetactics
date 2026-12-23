/* SPDX-License-Identifier: MIT */
/*
 * Native tests of the C runtime: what the runtime vectors do not cover.
 * The heap header and _msize, files and folders through a stand-in path
 * layer over a temporary folder, the order of a folder search, formatted
 * text, the exit handlers, the control word.
 *
 * Usage: test_native <empty scratch folder>
 * Prints the number of checks that failed and returns 1 when any did.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "stub_port.h"
#include "../src/tacrt_int.h"

/* The functions as the game side calls them. */
size_t tacrt_msize(void *);
void *tacrt_expand(void *, size_t);
int tacrt_sprintf(char *, const char *, ...);
int tacrt_snprintf(char *, size_t, const char *, ...);
int tacrt_sscanf(const char *, const char *, ...);
FILE *tacrt_fopen(const char *, const char *);
int tacrt_fclose(FILE *);
size_t tacrt_fread(void *, size_t, size_t, FILE *);
size_t tacrt_fwrite(const void *, size_t, size_t, FILE *);
int tacrt_fseek(FILE *, long, int);
long tacrt_ftell(FILE *);
int tacrt_fprintf(FILE *, const char *, ...);
char *tacrt_fgets(char *, int, FILE *);
int tacrt_fscanf(FILE *, const char *, ...);
int tacrt_fileno(FILE *);
int tacrt_fcloseall(void);
long tacrt_filelength(int);
int tacrt_chsize(int, long);
int tacrt_remove(const char *);
int tacrt_rename(const char *, const char *);
int tacrt_access(const char *, int);
int tacrt_mkdir(const char *);
int tacrt_rmdir(const char *);
int tacrt_chdir(const char *);
char *tacrt_getcwd(char *, int);
char *tacrt_getdcwd(int, char *, int);
int tacrt_getdrive(void);
int tacrt_chdrive(int);
char *tacrt_fullpath(char *, const char *, size_t);
void tacrt_splitpath(const char *, char *, char *, char *, char *);
void tacrt_makepath(char *, const char *, const char *, const char *, const char *);
int tacrt_open(const char *, int, ...);
int tacrt_close(int);
int tacrt_read(int, void *, unsigned);
int tacrt_write(int, const void *, unsigned);
long tacrt_lseek(int, long, int);
int tacrt_eof(int);
long tacrt_strtol(const char *, char **, int);
unsigned long tacrt_strtoul(const char *, char **, int);
char *tacrt_ultoa(unsigned long, char *, int);
char *tacrt_i64toa(int64_t, char *, int);
void tacrt_qsort(void *, size_t, size_t, int (*)(const void *, const void *));
void *tacrt_bsearch(const void *, const void *, size_t, size_t, int (*)(const void *, const void *));
int tacrt_atexit(void (*)(void));
void tacrt_exit(int);
void tacrt__exit(int);
unsigned tacrt_control87(unsigned, unsigned);
unsigned tacrt_controlfp(unsigned, unsigned);
int32_t tacrt_time(int32_t *);
int32_t tacrt_clock(void);
char *tacrt_strupr(char *);
char *tacrt_strdup(const char *);
double tacrt_floor(double);
double tacrt_pow(double, double);
void *tacrt_signal(int, void *);
int tacrt_raise(int);

struct game_stat {
    uint32_t dev;
    uint16_t ino, mode;
    int16_t nlink, uid, gid, pad;
    uint32_t rdev;
    int32_t size, atime_s, mtime_s, ctime_s;
};
int tacrt_stat(const char *, struct game_stat *);

struct game_finddata {
    uint32_t attrib;
    int32_t time_create, time_access, time_write;
    uint32_t size;
    char name[260];
};
long tacrt_findfirst(const char *, struct game_finddata *);
int tacrt_findnext(long, struct game_finddata *);
int tacrt_findclose(long);

struct game_tm {
    int32_t sec, min, hour, mday, mon, year, wday, yday, isdst;
};
struct game_tm *tacrt_gmtime(const int32_t *);
struct game_tm *tacrt_localtime(const int32_t *);
int32_t tacrt_mktime(struct game_tm *);
char *tacrt_asctime(const struct game_tm *);

static int checks, failures;

#define CHECK(cond) \
    do { \
        checks++; \
        if (!(cond)) { \
            failures++; \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        } \
    } while (0)

static int text_is(const char *fmt_result, const char *want)
{
    if (strcmp(fmt_result, want) != 0) {
        printf("  got \"%s\", want \"%s\"\n", fmt_result, want);
        return 0;
    }
    return 1;
}

/* ---- the heap ---- */

static void test_heap(void)
{
    static const size_t sizes[] = {0, 1, 3, 4, 7, 8, 9, 15, 16, 17, 100, 4113, 24582, 1 << 20};
    void *blocks[14];
    unsigned char *p;

    for (int i = 0; i < 14; i++) {
        blocks[i] = tacrt_malloc(sizes[i]);
        CHECK(blocks[i] != NULL);
        CHECK(((uintptr_t)blocks[i] & 7) == 0);
        CHECK(tacrt_msize(blocks[i]) == sizes[i]);
        memset(blocks[i], 0xC0 + i, sizes[i]);
    }
    for (int i = 0; i < 14; i++) {
        p = blocks[i];
        for (size_t k = 0; k < sizes[i]; k += 97)
            CHECK(p[k] == (unsigned char)(0xC0 + i));
        tacrt_free(blocks[i]);
    }
    tacrt_free(NULL);

    /* realloc keeps the bytes, the alignment and the exact size. */
    p = tacrt_malloc(10);
    memcpy(p, "0123456789", 10);
    for (size_t n = 11; n < 300000; n = n * 3 + 1) {
        p = tacrt_realloc(p, n);
        CHECK(p != NULL && ((uintptr_t)p & 7) == 0);
        CHECK(tacrt_msize(p) == n);
        CHECK(memcmp(p, "0123456789", 10) == 0);
    }
    p = tacrt_realloc(p, 5);
    CHECK(tacrt_msize(p) == 5 && memcmp(p, "01234", 5) == 0);
    CHECK(tacrt_expand(p, 6) == NULL);
    CHECK(tacrt_expand(p, 3) == p && tacrt_msize(p) == 3);
    CHECK(tacrt_realloc(p, 0) == NULL);
    p = tacrt_realloc(NULL, 12);
    CHECK(p != NULL && tacrt_msize(p) == 12);
    tacrt_free(p);

    p = tacrt_calloc(7, 9);
    CHECK(p != NULL && tacrt_msize(p) == 63);
    for (int i = 0; i < 63; i++)
        CHECK(p[i] == 0);
    tacrt_free(p);
    CHECK(tacrt_calloc(0x10000, 0x10000) == NULL);
    CHECK(tacrt_malloc(0xfffffff0u) == NULL);

    p = (unsigned char *)tacrt_strdup("copy me");
    CHECK(p != NULL && tacrt_msize(p) == 8 && strcmp((char *)p, "copy me") == 0);
    tacrt_free(p);
}

/* ---- formatted text ---- */

static void test_format(void)
{
    char b[600];
    int n = 0;
    static const uint64_t inf_bits = 0x7ff0000000000000ULL, nan_bits = 0x7ff8000000000001ULL;
    static const uint64_t ind_bits = 0xfff8000000000000ULL;
    double inf, nan, ind;
    static const uint16_t wide[] = {'w', 'i', 'd', 'e', 0};

    memcpy(&inf, &inf_bits, 8);
    memcpy(&nan, &nan_bits, 8);
    memcpy(&ind, &ind_bits, 8);
    tacrt_sprintf(b, "%I64d %I64u %I64x", (int64_t)-1234567890123LL, (uint64_t)18446744073709551615ULL,
                  (uint64_t)0x123456789abcdefULL);
    CHECK(text_is(b, "-1234567890123 18446744073709551615 123456789abcdef"));
    tacrt_sprintf(b, "%d %I64d %d", 1, (int64_t)2, 3);
    CHECK(text_is(b, "1 2 3"));
    tacrt_sprintf(b, "%f|%.3f|%10.2f|%-10.2f|%+.1f", 3.14159265358979, -2.5, 1234.567, 1234.567, 0.05);
    CHECK(text_is(b, "3.141593|-2.500|   1234.57|1234.57   |+0.1"));
    tacrt_sprintf(b, "%e|%.2E|%.0e|%e", 123456.789, 0.000123456, 5.5, 0.0);
    CHECK(text_is(b, "1.234568e+005|1.23E-004|6e+000|0.000000e+000"));
    tacrt_sprintf(b, "%g|%g|%g|%g|%g|%G|%#g", 100000.0, 1000000.0, 0.0001, 0.00001, 123.456, 1e-10, 1.5);
    CHECK(text_is(b, "100000|1e+006|0.0001|1e-005|123.456|1E-010|1.50000"));
    tacrt_sprintf(b, "%.0f %.0f %.0f %.0f %.1f", 0.5, 1.5, 2.5, -0.5, 0.25);
    CHECK(text_is(b, "1 2 3 -1 0.3"));
    tacrt_sprintf(b, "%f %f %f %f %.3f %.2f %e", inf, -inf, ind, nan, inf, inf, inf);
    CHECK(text_is(b, "1.#INF00 -1.#INF00 -1.#IND00 1.#QNAN0 1.#IO 1.#J 1.#INF00e+000"));
    tacrt_sprintf(b, "%g %.1f %.0f", inf, -inf, inf);
    CHECK(text_is(b, "1.#INF -1.$ 1"));
    tacrt_sprintf(b, "%.20f", 0.1);
    CHECK(text_is(b, "0.10000000000000001000"));
    tacrt_sprintf(b, "%.1f", 1e22);
    CHECK(text_is(b, "10000000000000000000000.0"));
    tacrt_sprintf(b, "%f", 1.7976931348623157e308);
    CHECK(strlen(b) == 316 && strncmp(b, "17976931348623157000000", 23) == 0);
    tacrt_sprintf(b, "%g", 4.9406564584124654e-324);
    CHECK(text_is(b, "4.94066e-324"));
    tacrt_sprintf(b, "%p|%x|%X|%#x|%#o|%o|%u", (void *)0x12abcd, 0xbeefu, 0xbeefu, 255u, 8u, 8u, 4294967295u);
    CHECK(text_is(b, "0012ABCD|beef|BEEF|0xff|010|10|4294967295"));
    tacrt_sprintf(b, "%5s|%-5s|%.2s|%s|%c|%%|%5c|%-3c|", "ab", "ab", "abcdef", (char *)NULL, 'x', 'y', 'z');
    CHECK(text_is(b, "   ab|ab   |ab|(null)|x|%|    y|z  |"));
    tacrt_sprintf(b, "%*d|%-*d|%.*s|%0*x", 5, 42, 5, 42, 3, "abcdef", 6, 0xabc);
    CHECK(text_is(b, "   42|42   |abc|000abc"));
    tacrt_sprintf(b, "%hd %hu %ld %lu %li", 70000, 70000, -5L, 5UL, 7L);
    CHECK(text_is(b, "4464 4464 -5 5 7"));
    tacrt_sprintf(b, "%05d|%+05d|% d|%.3d|%5.3d|%-5d|", -42, 42, 42, 7, 7, 7);
    CHECK(text_is(b, "-0042|+0042| 42|007|  007|7    |"));
    tacrt_sprintf(b, "%ws|%ls|%S|%hs|%.2ws", wide, wide, wide, "narrow", wide);
    CHECK(text_is(b, "wide|wide|wide|narrow|wi"));
    tacrt_sprintf(b, "abc%nde", &n);
    CHECK(n == 3 && text_is(b, "abcde"));
    tacrt_sprintf(b, "%.0d|%.0x|%d", 0, 0, 0);
    CHECK(text_is(b, "||0"));

    /* _snprintf: no terminator when full, -1 when the text does not fit. */
    memset(b, '#', 16);
    CHECK(tacrt_snprintf(b, 8, "%s", "abc") == 3 && memcmp(b, "abc\0####", 8) == 0);
    memset(b, '#', 16);
    CHECK(tacrt_snprintf(b, 4, "%s", "abcd") == 4 && memcmp(b, "abcd####", 8) == 0);
    memset(b, '#', 16);
    CHECK(tacrt_snprintf(b, 4, "%s", "abcdef") == -1 && memcmp(b, "abcd####", 8) == 0);
    memset(b, '#', 16);
    CHECK(tacrt_snprintf(b, 0, "%d", 5) == -1 && b[0] == '#');
}

static void test_scan(void)
{
    int a = 0, b = 0, n = 0;
    short h = 0;
    int64_t wide = 0;
    float f = 0;
    double d = 0;
    char word[32] = "", set[32] = "", c[4] = "###";

    CHECK(tacrt_sscanf("12 -34", "%d %d", &a, &b) == 2 && a == 12 && b == -34);
    CHECK(tacrt_sscanf("0x1F 077 99", "%i %i %i", &a, &b, &n) == 3 && a == 31 && b == 63 && n == 99);
    CHECK(tacrt_sscanf("ff", "%x", &a) == 1 && a == 255);
    CHECK(tacrt_sscanf("abc def", "%s %s", word, set) == 2 && !strcmp(word, "abc") && !strcmp(set, "def"));
    CHECK(tacrt_sscanf("key=value;", "%[^=]=%[^;]", word, set) == 2 && !strcmp(word, "key") && !strcmp(set, "value"));
    CHECK(tacrt_sscanf("abcdef", "%3s%2c", word, c) == 2 && !strcmp(word, "abc") && !memcmp(c, "de#", 3));
    CHECK(tacrt_sscanf("123456", "%2d%3d", &a, &b) == 2 && a == 12 && b == 345);
    CHECK(tacrt_sscanf("1 2 3", "%d %*d %d", &a, &b) == 2 && a == 1 && b == 3);
    CHECK(tacrt_sscanf("70000 1234567890123", "%hd %I64d", &h, &wide) == 2 && h == 4464 && wide == 1234567890123LL);
    CHECK(tacrt_sscanf("3.5 -2.25e2", "%f %lf", &f, &d) == 2 && f == 3.5f && d == -225.0);
    CHECK(tacrt_sscanf("", "%d", &a) == -1);
    CHECK(tacrt_sscanf("x", "%d", &a) == 0);
    CHECK(tacrt_sscanf("5%", "%d%%%n", &a, &n) == 1 && a == 5 && n == 2);
    CHECK(tacrt_sscanf("ab", "a%c", c) == 1 && c[0] == 'b');
}

/* ---- numbers, sorting ---- */

static int compare_int(const void *a, const void *b)
{
    int x = *(const int *)a, y = *(const int *)b;

    return x < y ? -1 : x > y;
}

static void test_numbers(void)
{
    char b[80], *end;
    int values[1000], key;
    uint32_t seed = 12345;

    CHECK(tacrt_strtol("  -123abc", &end, 10) == -123 && !strcmp(end, "abc"));
    CHECK(tacrt_strtol("0x7f", &end, 0) == 127 && *end == 0);
    CHECK(tacrt_strtol("077", &end, 0) == 63);
    CHECK(tacrt_strtol("99999999999", &end, 10) == 2147483647 && *tacrt_errno() == TACRT_ERANGE);
    CHECK(tacrt_strtol("-99999999999", &end, 10) == (long)-2147483647 - 1);
    CHECK(tacrt_strtoul("ffffffff", &end, 16) == 0xffffffffu && *end == 0);
    CHECK(tacrt_strtoul("zz", &end, 36) == 35 * 36 + 35);
    CHECK(tacrt_strtoul("xyz", &end, 10) == 0 && !strcmp(end, "xyz"));
    CHECK(tacrt_strtod("  1.5e3x", &end) == 1500.0 && !strcmp(end, "x"));
    CHECK(tacrt_strtod("1d2", &end) == 100.0 && *end == 0);
    CHECK(tacrt_strtod("abc", &end) == 0.0 && !strcmp(end, "abc"));
    CHECK(tacrt_strtod("1e", &end) == 1.0 && !strcmp(end, "e"));
    CHECK(text_is(tacrt_ultoa(4000000000u, b, 10), "4000000000"));
    CHECK(text_is(tacrt_i64toa(-9000000000LL, b, 10), "-9000000000"));
    CHECK(text_is(tacrt_strupr(strcpy(b, "MiXed \xe9 z")), "MIXED \xe9 Z"));
    CHECK(tacrt_floor(-1.5) == -2.0 && tacrt_pow(2.0, 10.0) == 1024.0);

    for (int round = 0; round < 4; round++) {
        int count = round == 0 ? 1000 : round == 1 ? 9 : round == 2 ? 2 : 257;

        for (int i = 0; i < count; i++) {
            seed = seed * 1103515245u + 12345u;
            values[i] = (int)((seed >> 8) % (round == 3 ? 5 : 100000));
        }
        tacrt_qsort(values, (size_t)count, sizeof values[0], compare_int);
        for (int i = 1; i < count; i++)
            CHECK(values[i - 1] <= values[i]);
        key = values[count / 2];
        CHECK(tacrt_bsearch(&key, values, (size_t)count, sizeof values[0], compare_int) != NULL);
        key = -5;
        CHECK(tacrt_bsearch(&key, values, (size_t)count, sizeof values[0], compare_int) == NULL);
    }
}

/* ---- files ---- */

static char scratch[300];

static void make_host_file(const char *root, const char *name, const char *text)
{
    char path[700];
    FILE *f;

    snprintf(path, sizeof path, "%s/%s/%s", scratch, root, name);
    f = fopen(path, "wb");
    fputs(text, f);
    fclose(f);
}

static int host_exists(const char *root, const char *name)
{
    char path[700];
    struct stat st;

    snprintf(path, sizeof path, "%s/%s/%s", scratch, root, name);
    return stat(path, &st) == 0;
}

static void test_files(void)
{
    char home[400], data[400], path[700], line[64], b[300];
    char drive[4], dir[256], fname[256], ext[256];
    struct game_stat st;
    struct game_finddata fd;
    FILE *f;
    long handle;
    int n, fdn;
    static const char *const sorted[] = {"alpha.txt", "Beta.TXT", "CCC.txt", "delta.txt", "Echo.txt"};

    snprintf(home, sizeof home, "%s/home", scratch);
    snprintf(data, sizeof data, "%s/data", scratch);
    mkdir(home, 0777);
    mkdir(data, 0777);
    snprintf(path, sizeof path, "%s/Maps", data);
    mkdir(path, 0777);
    stub_port_set_roots(home, data);
    make_host_file("data", "ReadMe.TXT", "line one\r\nline two\n");
    make_host_file("data", "Maps/delta.txt", "d");
    make_host_file("data", "Maps/Beta.TXT", "bb");
    make_host_file("data", "Maps/alpha.txt", "data alpha");
    make_host_file("data", "Maps/Echo.txt", "eeeee");
    make_host_file("data", "Maps/other.dat", "x");

    /* Reading: any letter case, either slash, with or without the drive. */
    f = tacrt_fopen("readme.txt", "r");
    CHECK(f != NULL);
    if (f != NULL) {
        /* No line end is translated: the CR stays. */
        CHECK(tacrt_fgets(line, sizeof line, f) != NULL && !strcmp(line, "line one\r\n"));
        CHECK(tacrt_fseek(f, 0, 2) == 0 && tacrt_ftell(f) == 19);
        CHECK(tacrt_filelength(tacrt_fileno(f)) == 19);
        CHECK(tacrt_fclose(f) == 0);
    }
    f = tacrt_fopen("C:\\TA\\MAPS/ALPHA.TXT", "rb");
    CHECK(f != NULL);
    if (f != NULL) {
        CHECK(tacrt_fread(b, 1, sizeof b, f) == 10 && !memcmp(b, "data alpha", 10));
        tacrt_fclose(f);
    }
    CHECK(tacrt_fopen("nothere.txt", "rb") == NULL && *tacrt_errno() == TACRT_ENOENT);
    CHECK(tacrt_fopen("C:\\WINDOWS\\win.ini", "rb") == NULL);
    CHECK(tacrt_fopen("C:\\outside.txt", "wb") == NULL);

    /* Writing goes to the home root and makes the folders. */
    f = tacrt_fopen("SAVEGAME\\slot1.sav", "wb");
    CHECK(f != NULL);
    if (f != NULL) {
        CHECK(tacrt_fwrite("abcdef", 1, 6, f) == 6);
        CHECK(tacrt_fprintf(f, "%d-%s", 42, "x") == 4);
        CHECK(tacrt_ftell(f) == 10);
        CHECK(tacrt_fclose(f) == 0);
    }
    CHECK(host_exists("home", "SAVEGAME/slot1.sav") && !host_exists("data", "SAVEGAME"));
    f = tacrt_fopen("savegame/SLOT1.SAV", "r+b");
    CHECK(f != NULL);
    if (f != NULL) {
        CHECK(tacrt_fseek(f, 6, 0) == 0 && tacrt_fscanf(f, "%d-%s", &n, line) == 2 && n == 42 && !strcmp(line, "x"));
        /* _chsize on the handle of a FILE, as the save code does. */
        CHECK(tacrt_chsize(tacrt_fileno(f), 4) == 0 && tacrt_filelength(tacrt_fileno(f)) == 4);
        tacrt_fclose(f);
    }

    /* Appending to a file of the data root copies it to the home root. */
    f = tacrt_fopen("maps\\alpha.txt", "ab");
    CHECK(f != NULL);
    if (f != NULL) {
        tacrt_fwrite("+home", 1, 5, f);
        tacrt_fclose(f);
    }
    CHECK(host_exists("home", "maps/alpha.txt"));
    f = tacrt_fopen("MAPS\\ALPHA.TXT", "rb");
    CHECK(f != NULL && tacrt_fread(b, 1, sizeof b, f) == 15 && !memcmp(b, "data alpha+home", 15));
    if (f != NULL)
        tacrt_fclose(f);
    make_host_file("home", "maps/CCC.txt", "ccc");

    /* The folder search: sorted without regard to case, both roots merged. */
    handle = tacrt_findfirst("maps\\*.txt", &fd);
    CHECK(handle > 0);
    for (n = 0; handle > 0 && n < 5; n++) {
        CHECK(!strcmp(fd.name, sorted[n]));
        CHECK((fd.attrib & 0x10) == 0 && (fd.attrib & 0x20) != 0);
        /* Read-only marks an entry that is only in the data root. */
        CHECK(((fd.attrib & 0x01) != 0) == (n == 1 || n == 3 || n == 4));
        if (tacrt_findnext(handle, &fd) != 0) {
            n++;
            break;
        }
    }
    CHECK(n == 5);
    CHECK(handle > 0 && tacrt_findnext(handle, &fd) == -1 && *tacrt_errno() == TACRT_ENOENT);
    CHECK(tacrt_findclose(handle) == 0 && tacrt_findclose(handle) == -1);
    handle = tacrt_findfirst("*.*", &fd);
    CHECK(handle > 0 && !strcmp(fd.name, "maps") && (fd.attrib & 0x10) != 0 && fd.size == 0);
    CHECK(tacrt_findnext(handle, &fd) == 0 && !strcmp(fd.name, "ReadMe.TXT") && fd.size == 19);
    CHECK(tacrt_findnext(handle, &fd) == 0 && !strcmp(fd.name, "SAVEGAME"));
    CHECK(tacrt_findnext(handle, &fd) == -1);
    tacrt_findclose(handle);
    CHECK(tacrt_findfirst("maps\\*.xyz", &fd) == -1);
    CHECK(tacrt_findfirst("nofolder\\*.*", &fd) == -1);
    CHECK(tacrt_findfirst("maps\\ALPHA.TXT", &fd) > 0 && fd.size == 15 && !strcmp(fd.name, "alpha.txt"));

    /* _stat in the game's layout. */
    CHECK(tacrt_stat("readme.txt", &st) == 0 && st.size == 19 && (st.mode & 0170000) == 0100000 && st.dev == 2);
    CHECK(tacrt_stat("MAPS", &st) == 0 && (st.mode & 0170000) == 0040000 && st.nlink == 1);
    CHECK(tacrt_stat("nothere", &st) == -1);
    CHECK(tacrt_access("Readme.txt", 0) == 0 && tacrt_access("nothere", 0) == -1);

    /* remove and rename: only in the home root; rename refuses a taken name. */
    CHECK(tacrt_remove("readme.txt") == -1 && *tacrt_errno() == TACRT_EACCES && host_exists("data", "ReadMe.TXT"));
    CHECK(tacrt_rename("savegame\\slot1.sav", "maps\\ccc.txt") == -1 && *tacrt_errno() == TACRT_EEXIST);
    CHECK(tacrt_rename("savegame\\slot1.sav", "savegame\\slot2.sav") == 0);
    CHECK(host_exists("home", "SAVEGAME/slot2.sav") && !host_exists("home", "SAVEGAME/slot1.sav"));
    CHECK(tacrt_rename("nothere", "x") == -1 && *tacrt_errno() == TACRT_ENOENT);
    CHECK(tacrt_remove("SAVEGAME\\SLOT2.SAV") == 0 && !host_exists("home", "SAVEGAME/slot2.sav"));
    CHECK(tacrt_remove("SAVEGAME\\SLOT2.SAV") == -1 && *tacrt_errno() == TACRT_ENOENT);

    /* Folders and the one drive. */
    CHECK(tacrt_getdrive() == 3 && tacrt_chdrive(3) == 0 && tacrt_chdrive(1) == -1);
    CHECK(tacrt_getcwd(b, sizeof b) == b && !strcmp(b, "C:\\TA"));
    CHECK(tacrt_getcwd(b, 3) == NULL && *tacrt_errno() == TACRT_ERANGE);
    CHECK(tacrt_mkdir("maps") == -1 && *tacrt_errno() == TACRT_EEXIST);
    CHECK(tacrt_mkdir("shots") == 0 && host_exists("home", "shots"));
    CHECK(tacrt_chdir("SHOTS") == 0 && tacrt_getdcwd(0, b, sizeof b) == b && !strcmp(b, "C:\\TA\\SHOTS"));
    CHECK(tacrt_getdcwd(4, b, sizeof b) == NULL);
    f = tacrt_fopen("shot.bmp", "wb");
    CHECK(f != NULL && host_exists("home", "shots/shot.bmp"));
    CHECK(tacrt_fcloseall() == 1);
    CHECK(tacrt_fullpath(b, "..\\maps\\x.txt", sizeof b) == b && !strcmp(b, "C:\\TA\\maps\\x.txt"));
    CHECK(tacrt_chdir("nothere") == -1 && tacrt_chdir("..") == 0);
    CHECK(tacrt_rmdir("shots") == -1 && tacrt_remove("shots\\shot.bmp") == 0 && tacrt_rmdir("shots") == 0);
    CHECK(tacrt_rmdir("maps") == -1);

    /* The _open family: flags in the game's values. */
    fdn = tacrt_open("lowlevel.bin", 0x0100 | 0x0200 | 0x0002 | 0x8000, 0x180);
    CHECK(fdn >= 0);
    if (fdn >= 0) {
        CHECK(tacrt_write(fdn, "0123456789", 10) == 10 && tacrt_lseek(fdn, 2, 0) == 2);
        CHECK(tacrt_read(fdn, b, 4) == 4 && !memcmp(b, "2345", 4) && tacrt_eof(fdn) == 0);
        CHECK(tacrt_lseek(fdn, 0, 2) == 10 && tacrt_eof(fdn) == 1 && tacrt_close(fdn) == 0);
    }
    CHECK(tacrt_open("lowlevel.bin", 0x0100 | 0x0400 | 0x0001) == -1 && *tacrt_errno() == TACRT_EEXIST);
    CHECK(tacrt_open("nothere.bin", 0) == -1 && *tacrt_errno() == TACRT_ENOENT);
    fdn = tacrt_open("README.TXT", 0x8000);
    CHECK(fdn >= 0 && tacrt_filelength(fdn) == 19 && tacrt_close(fdn) == 0);

    /* Parts of a path. */
    tacrt_splitpath("C:\\TA\\maps/level.one.tnt", drive, dir, fname, ext);
    CHECK(!strcmp(drive, "C:") && !strcmp(dir, "\\TA\\maps/") && !strcmp(fname, "level.one") && !strcmp(ext, ".tnt"));
    tacrt_splitpath("name", drive, dir, fname, ext);
    CHECK(!drive[0] && !dir[0] && !strcmp(fname, "name") && !ext[0]);
    tacrt_splitpath("a.b\\c", NULL, dir, fname, ext);
    CHECK(!strcmp(dir, "a.b\\") && !strcmp(fname, "c") && !ext[0]);
    tacrt_makepath(b, "C", "\\TA\\maps", "level", "tnt");
    CHECK(text_is(b, "C:\\TA\\maps\\level.tnt"));
    tacrt_makepath(b, "", "dir\\", "f", ".e");
    CHECK(text_is(b, "dir\\f.e"));
}

/* ---- time, control word, leaving ---- */

static void test_time_and_control(void)
{
    int32_t t = 86400 * 365 + 3723, now;
    struct game_tm *parts = tacrt_gmtime(&t), copy;

    CHECK(parts != NULL && parts->year == 71 && parts->mon == 0 && parts->mday == 1 && parts->hour == 1
          && parts->min == 2 && parts->sec == 3 && parts->wday == 5 && parts->yday == 0);
    CHECK(text_is(tacrt_asctime(parts), "Fri Jan 01 01:02:03 1971\n"));
    now = tacrt_time(NULL);
    CHECK(now > 1700000000);
    parts = tacrt_localtime(&now);
    CHECK(parts != NULL);
    if (parts != NULL) {
        copy = *parts;
        CHECK(tacrt_mktime(&copy) == now);
    }
    CHECK(tacrt_clock() >= 0);

    CHECK(tacrt_control87(0, 0) == 0x9001f);
    CHECK(tacrt_controlfp(0, 0x18) == 0x90007 && tacrt_control87(0, 0) == 0x90007);
    CHECK(tacrt_controlfp(0x18, 0x18) == 0x9001f);
    CHECK(tacrt_controlfp(0, 0x80000) == 0x9001f);
    CHECK(tacrt_control87(0x300, 0x300) == 0x9031f && tacrt_control87(0, 0x300) == 0x9001f);
    CHECK(tacrt_control87(0, 0x30000) == 0x8001f && tacrt_control87(0x10000, 0x30000) == 0x9001f);
#if defined(__i386__)
    {
        /* The CPU itself: 53-bit precision, nearest, all masked. */
        unsigned short cw;
        volatile double third = 1.0, three = 3.0;

        __asm__ volatile("fnstcw %0" : "=m"(cw));
        CHECK((cw & 0x0f3f) == 0x023f);
        third = third / three;
        CHECK(third == 0x1.5555555555555p-2);
    }
#endif
}

static int order[8], order_count, signal_seen;

static void handler_a(void) { order[order_count++] = 1; }
static void handler_b(void) { order[order_count++] = 2; }
static void handler_c(void) { order[order_count++] = 3; }
static void on_signal(int sig) { signal_seen = sig; }

static void test_exit(void)
{
    CHECK(tacrt_signal(22, (void *)on_signal) == NULL);
    CHECK(tacrt_raise(22) == 0 && signal_seen == 22);
    CHECK(tacrt_signal(99, NULL) == (void *)-1);

    CHECK(tacrt_atexit(handler_a) == 0 && tacrt_atexit(handler_b) == 0 && tacrt_atexit(handler_c) == 0);
    stub_exit_jump_set = 1;
    if (setjmp(stub_exit_jump) == 0)
        tacrt_exit(7);
    CHECK(stub_exit_code == 7 && order_count == 3 && order[0] == 3 && order[1] == 2 && order[2] == 1);
    /* Only once. */
    tacrt_run_exit_handlers();
    CHECK(order_count == 3);
    if (setjmp(stub_exit_jump) == 0)
        tacrt__exit(9);
    CHECK(stub_exit_code == 9 && order_count == 3);
    stub_exit_jump_set = 0;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: test_native <empty scratch folder>\n");
        return 2;
    }
    snprintf(scratch, sizeof scratch, "%s", argv[1]);
    tacrt_init();
    tacrt_init();
    test_heap();
    test_format();
    test_scan();
    test_numbers();
    test_files();
    test_time_and_control();
    test_exit();
    printf("native checks: %d, failing: %d\n", checks, failures);
    return failures != 0;
}
