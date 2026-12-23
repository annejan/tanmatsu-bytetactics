/* SPDX-License-Identifier: MIT */
/*
 * Runs the native C runtime against the fork's runtime vectors
 * (components/totala/btm/tests/runtime/vectors): results recorded from
 * the original program's runtime.
 *
 * Usage: test_vectors <vectors folder>
 * Prints one line per entry with the records that agree, and returns 1
 * when any record differs.
 *
 * Built for 32-bit x86 only: a va_list is made by hand for sprintf and
 * sscanf, which works where a va_list is a pointer to the arguments.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/tacrt_int.h"

int tacrt_atoi(const char *);
double tacrt_atof(const char *);
int tacrt_sscanf(const char *, const char *, ...);
double tacrt_hypot(double, double);
double tacrt_acos(double);
double tacrt_sqrt(double);
int tacrt_isalnum(int);
int tacrt_isdigit(int);
char *tacrt_itoa(int, char *, int);
void tacrt_srand(unsigned);
int tacrt_rand(void);
int tacrt_stricmp(const char *, const char *);
int tacrt_strnicmp(const char *, const char *, size_t);
char *tacrt_strlwr(char *);
char *tacrt_strtok(char *, const char *);

static const unsigned char *data, *at, *end;
static int total_entries, failed_entries;

static int load(const char *folder, const char *name)
{
    char path[1024];
    FILE *f;
    long size;

    snprintf(path, sizeof path, "%s/%s.bin", folder, name);
    f = fopen(path, "rb");
    if (f == NULL) {
        printf("%-14s MISSING %s\n", name, path);
        failed_entries++;
        return 0;
    }
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    free((void *)data);
    data = malloc((size_t)size + 1);
    if (fread((void *)data, 1, (size_t)size, f) != (size_t)size)
        size = 0;
    fclose(f);
    at = data;
    end = data + size;
    return 1;
}

static int32_t get_i32(void)
{
    int32_t v;

    memcpy(&v, at, 4);
    at += 4;
    return v;
}

static double get_f64(void)
{
    double v;

    memcpy(&v, at, 8);
    at += 8;
    return v;
}

static const unsigned char *get_bytes(size_t n)
{
    const unsigned char *p = at;

    at += n;
    return p;
}

/* A str field as a string with a 0 at its end; *length gets its size. */
static char *get_str(uint32_t *length)
{
    uint32_t n = (uint32_t)get_i32();
    char *s = malloc(n + 1);

    memcpy(s, at, n);
    s[n] = 0;
    at += n;
    if (length != NULL)
        *length = n;
    return s;
}

static void report(const char *name, int records, int good)
{
    total_entries++;
    if (good != records)
        failed_entries++;
    printf("%-14s %6d of %6d%s\n", name, good, records, good == records ? "" : "  FAIL");
}

static int sign(int v)
{
    return v < 0 ? -1 : v > 0;
}

static int same_double(double a, double b)
{
    return memcmp(&a, &b, 8) == 0;
}

typedef int (*int_fn)(int);

static void run_int_int(const char *folder, const char *name, int_fn fn)
{
    int records = 0, good = 0;

    if (!load(folder, name))
        return;
    while (at < end) {
        int in = get_i32(), want = get_i32();

        records++;
        good += fn(in) == want;
    }
    report(name, records, good);
}

typedef double (*double_fn)(double);

static void run_double(const char *folder, const char *name, double_fn fn)
{
    int records = 0, good = 0, shown = 0;

    if (!load(folder, name))
        return;
    while (at < end) {
        double in = get_f64(), want = get_f64(), got = fn(in);

        records++;
        if (same_double(got, want))
            good++;
        else if (shown++ < 3)
            printf("  %s(%.17g) = %.17g, want %.17g\n", name, in, got, want);
    }
    report(name, records, good);
}

/* strchr and strrchr: the offset of the match, or -1. */
static void run_find_char(const char *folder, const char *name, char *(*fn)(const char *, int))
{
    int records = 0, good = 0;

    if (!load(folder, name))
        return;
    while (at < end) {
        char *hay = get_str(NULL);
        int c = get_i32(), want = get_i32();
        char *found = fn(hay, c);

        records++;
        good += (found != NULL ? (int)(found - hay) : -1) == want;
        free(hay);
    }
    report(name, records, good);
}

static void run_compare(const char *folder, const char *name, int counted,
                        int (*plain)(const char *, const char *),
                        int (*with_count)(const char *, const char *, size_t))
{
    int records = 0, good = 0;

    if (!load(folder, name))
        return;
    while (at < end) {
        char *a = get_str(NULL), *b = get_str(NULL);
        int n = counted ? get_i32() : 0, want = get_i32();
        int got = counted ? with_count(a, b, (size_t)n) : plain(a, b);

        records++;
        good += sign(got) == want;
        free(a);
        free(b);
    }
    report(name, records, good);
}

static void run_compare_bytes(const char *folder)
{
    int records = 0, good = 0;

    if (!load(folder, "compare_bytes"))
        return;
    while (at < end) {
        int a = get_i32(), ok = 1;
        const signed char *want[5];
        char sa[2] = {(char)a, 0};

        for (int k = 0; k < 5; k++)
            want[k] = (const signed char *)get_bytes(256);
        for (int b = 0; b < 256; b++) {
            char sb[2] = {(char)b, 0};

            ok &= sign(tacrt_stricmp(sa, sb)) == want[0][b];
            ok &= sign(tacrt_strnicmp(sa, sb, 1)) == want[1][b];
            ok &= sign(tacrt_strnicmp(sa, sb, 2)) == want[2][b];
            ok &= sign(strncmp(sa, sb, 1)) == want[3][b];
            ok &= sign(strncmp(sa, sb, 2)) == want[4][b];
        }
        records++;
        good += ok;
    }
    report("compare_bytes", records, good);
}

static void run_text_to_double(const char *folder)
{
    int records = 0, good = 0, shown = 0;

    if (!load(folder, "double_text"))
        return;
    while (at < end) {
        char *text = get_str(NULL);
        double want = get_f64(), got = tacrt_atof(text);

        records++;
        if (same_double(got, want))
            good++;
        else if (shown++ < 5)
            printf("  atof(\"%s\") = %.17g, want %.17g\n", text, got, want);
        free(text);
    }
    report("double_text", records, good);
}

static void run_text_to_float(const char *folder)
{
    int records = 0, good = 0, shown = 0;

    if (!load(folder, "float_text"))
        return;
    while (at < end) {
        char *text = get_str(NULL);
        uint32_t want = (uint32_t)get_i32(), got = 0x5a5a5a5a;
        float f = 0;

        if (tacrt_sscanf(text, "%f", &f) == 1)
            memcpy(&got, &f, 4);
        records++;
        if (got == want)
            good++;
        else if (shown++ < 5)
            printf("  sscanf(\"%s\", \"%%f\") = %08x, want %08x\n", text, got, want);
        free(text);
    }
    report("float_text", records, good);
}

static void run_hypot(const char *folder)
{
    int records = 0, good = 0, shown = 0;

    if (!load(folder, "hypot"))
        return;
    while (at < end) {
        double x = get_f64(), y = get_f64(), want = get_f64(), got = tacrt_hypot(x, y);

        records++;
        if (same_double(got, want))
            good++;
        else if (shown++ < 3)
            printf("  hypot(%.17g, %.17g) = %.17g, want %.17g\n", x, y, got, want);
    }
    report("hypot", records, good);
}

static void run_sqrt_float(const char *folder)
{
    int records = 0, good = 0;

    if (!load(folder, "sqrt_float"))
        return;
    while (at < end) {
        uint32_t in = (uint32_t)get_i32(), want = (uint32_t)get_i32(), got;
        float x, r;

        memcpy(&x, &in, 4);
        r = (float)tacrt_sqrt((double)x);
        memcpy(&got, &r, 4);
        records++;
        good += got == want;
    }
    report("sqrt_float", records, good);
}

static void run_itoa(const char *folder)
{
    int records = 0, good = 0;

    if (!load(folder, "itoa"))
        return;
    while (at < end) {
        int value = get_i32(), radix = get_i32();
        uint32_t n;
        char *want = get_str(&n), got[40];

        tacrt_itoa(value, got, radix);
        records++;
        good += strlen(got) == n && memcmp(got, want, n) == 0;
        free(want);
    }
    report("itoa", records, good);
}

static void run_memmove(const char *folder)
{
    int records = 0, good = 0;

    if (!load(folder, "memmove"))
        return;
    while (at < end) {
        int dst = get_i32(), src = get_i32(), n = get_i32(), want_ret = get_i32();
        const unsigned char *want = get_bytes(64);
        unsigned char buf[64];
        void *ret;

        for (int i = 0; i < 64; i++)
            buf[i] = (unsigned char)(37 * i + 11);
        ret = memmove(buf + dst, buf + src, (size_t)n);
        records++;
        good += (int)((unsigned char *)ret - buf) == want_ret && memcmp(buf, want, 64) == 0;
    }
    report("memmove", records, good);
}

static void run_rand(const char *folder)
{
    int records = 0, good = 0;

    if (!load(folder, "rand"))
        return;
    while (at < end) {
        uint32_t seed = (uint32_t)get_i32();
        const unsigned char *want = get_bytes(40000);
        int ok = 1;

        tacrt_srand(seed);
        for (int i = 0; i < 10000; i++) {
            int32_t v;
            memcpy(&v, want + 4 * i, 4);
            ok &= tacrt_rand() == v;
        }
        records++;
        good += ok;
    }
    report("rand", records, good);
}

static void run_sprintf(const char *folder)
{
    int records = 0, good = 0, shown = 0;

    if (!load(folder, "sprintf"))
        return;
    while (at < end) {
        uint32_t kinds_n, args_n, want_n;
        char *fmt = get_str(NULL), *kinds = get_str(&kinds_n);
        unsigned char *args = (unsigned char *)get_str(&args_n);
        char *want = get_str(&want_n);
        int want_ret = get_i32(), ret;
        unsigned char frame[256], *fp = frame, *ap = args;
        char *strings[32], out[8192];
        int nstrings = 0;

        /* The arguments as they lie on the stack of a 32-bit x86 caller. */
        for (uint32_t i = 0; i < kinds_n; i++) {
            if (kinds[i] == 'i') {
                memcpy(fp, ap, 4);
                fp += 4;
                ap += 4;
            } else if (kinds[i] == 'f') {
                memcpy(fp, ap, 8);
                fp += 8;
                ap += 8;
            } else {
                uint32_t n;
                char *s;

                memcpy(&n, ap, 4);
                s = malloc(n + 1);
                memcpy(s, ap + 4, n);
                s[n] = 0;
                ap += 4 + n;
                strings[nstrings++] = s;
                memcpy(fp, &s, 4);
                fp += 4;
            }
        }
        memset(out, 0x55, sizeof out);
        ret = tacrt_vsprintf(out, fmt, (va_list)(void *)frame);
        records++;
        if (ret == want_ret && (uint32_t)ret == want_n && memcmp(out, want, want_n) == 0 && out[want_n] == 0)
            good++;
        else if (shown++ < 5)
            printf("  sprintf(\"%s\") = \"%.*s\" (%d), want \"%s\" (%d)\n", fmt, ret, out, ret, want, want_ret);
        while (nstrings > 0)
            free(strings[--nstrings]);
        free(fmt);
        free(kinds);
        free(args);
        free(want);
    }
    report("sprintf", records, good);
}

static void run_sscanf(const char *folder)
{
    int records = 0, good = 0, shown = 0;

    if (!load(folder, "sscanf"))
        return;
    while (at < end) {
        char *fmt = get_str(NULL), *text = get_str(NULL);
        int want_ret = get_i32(), ret, next_int = 0;
        const unsigned char *want_ints = get_bytes(16), *want_s = get_bytes(64);
        int32_t ints[4] = {0x5a5a5a5a, 0x5a5a5a5a, 0x5a5a5a5a, 0x5a5a5a5a};
        unsigned char s[64];
        void *frame[16];
        int nframe = 0;
        tacrt_source source = {(const unsigned char *)text, NULL};

        memset(s, 0xAA, sizeof s);
        /* One pointer per conversion, in the order of the format. */
        for (const char *p = fmt; *p; p++) {
            if (*p != '%')
                continue;
            p++;
            if (*p == '%')
                continue;
            if (*p == 's' || *p == '[') {
                frame[nframe++] = s;
                if (*p == '[') {
                    p++;
                    if (*p == '^')
                        p++;
                    if (*p == ']')
                        p++;
                    while (*p && *p != ']')
                        p++;
                }
            } else {
                frame[nframe++] = &ints[next_int < 4 ? next_int++ : 3];
            }
            if (*p == 0)
                break;
        }
        ret = tacrt_scan(&source, fmt, (va_list)(void *)frame);
        records++;
        if (ret == want_ret && memcmp(ints, want_ints, 16) == 0 && memcmp(s, want_s, 64) == 0)
            good++;
        else if (shown++ < 8)
            printf("  sscanf(\"%s\", \"%s\") = %d [%x %x %x %x], want %d [%x %x %x %x]\n", text, fmt, ret,
                   ints[0], ints[1], ints[2], ints[3], want_ret,
                   *(const int32_t *)(const void *)want_ints, *(const int32_t *)(const void *)(want_ints + 4),
                   *(const int32_t *)(const void *)(want_ints + 8), *(const int32_t *)(const void *)(want_ints + 12));
        free(fmt);
        free(text);
    }
    report("sscanf", records, good);
}

static void run_span(const char *folder, const char *name, int is_strstr)
{
    int records = 0, good = 0;

    if (!load(folder, name))
        return;
    while (at < end) {
        char *a = get_str(NULL), *b = get_str(NULL);
        int want = get_i32(), got;

        if (is_strstr) {
            char *found = strstr(a, b);
            got = found != NULL ? (int)(found - a) : -1;
        } else {
            got = (int)strcspn(a, b);
        }
        records++;
        good += got == want;
        free(a);
        free(b);
    }
    report(name, records, good);
}

static void run_strlwr(const char *folder)
{
    int records = 0, good = 0;

    if (!load(folder, "strlwr"))
        return;
    while (at < end) {
        uint32_t n, m;
        char *s = get_str(&n), *want = get_str(&m);

        tacrt_strlwr(s);
        records++;
        good += n == m && memcmp(s, want, n) == 0;
        free(s);
        free(want);
    }
    report("strlwr", records, good);
}

static void run_strncpy(const char *folder)
{
    int records = 0, good = 0;

    if (!load(folder, "strncpy"))
        return;
    while (at < end) {
        char *src = get_str(NULL);
        int n = get_i32();
        const unsigned char *want = get_bytes(24);
        char dst[24];

        memset(dst, 0xAA, sizeof dst);
        strncpy(dst, src, (size_t)n);
        records++;
        good += memcmp(dst, want, 24) == 0;
        free(src);
    }
    report("strncpy", records, good);
}

static void run_strtok(const char *folder)
{
    int records = 0, good = 0;

    if (!load(folder, "strtok"))
        return;
    while (at < end) {
        uint32_t n;
        char *s = get_str(&n), *delims = get_str(NULL), *delims2 = get_str(NULL);
        int want_count = get_i32(), count = 0;
        const unsigned char *want_toks = get_bytes(192), *want_buf = get_bytes(48);
        int32_t toks[48];
        char buf[48], *tok;

        memset(buf, 0xAA, sizeof buf);
        memcpy(buf, s, n + 1);
        memset(toks, 0, sizeof toks);
        for (tok = tacrt_strtok(buf, delims); tok != NULL && count < 22; tok = tacrt_strtok(NULL, delims2)) {
            toks[2 * count] = (int32_t)(tok - buf);
            toks[2 * count + 1] = (int32_t)strlen(tok);
            count++;
        }
        toks[2 * count] = tok == NULL ? -1 : -2;
        tok = tacrt_strtok(NULL, delims2);
        toks[2 * count + 2] = tok == NULL ? -1 : (int32_t)(tok - buf);
        records++;
        good += count == want_count && memcmp(toks, want_toks, 192) == 0 && memcmp(buf, want_buf, 48) == 0;
        free(s);
        free(delims);
        free(delims2);
    }
    report("strtok", records, good);
}

static int atoi_good, atoi_records;

static void run_atoi(const char *folder)
{
    if (!load(folder, "atoi"))
        return;
    while (at < end) {
        char *text = get_str(NULL);
        int want = get_i32();

        atoi_records++;
        atoi_good += tacrt_atoi(text) == want;
        free(text);
    }
    report("atoi", atoi_records, atoi_good);
}

int main(int argc, char **argv)
{
    const char *folder = argc > 1 ? argv[1] : "components/totala/btm/tests/runtime/vectors";

    tacrt_init();
    run_double(folder, "acos", tacrt_acos);
    run_atoi(folder);
    run_compare_bytes(folder);
    run_text_to_double(folder);
    run_text_to_float(folder);
    run_hypot(folder);
    run_int_int(folder, "isalnum", tacrt_isalnum);
    run_int_int(folder, "isdigit", tacrt_isdigit);
    run_int_int(folder, "isspace", tacrt_isspace);
    run_itoa(folder);
    run_memmove(folder);
    run_rand(folder);
    run_sprintf(folder);
    run_double(folder, "sqrt", tacrt_sqrt);
    run_sqrt_float(folder);
    run_sscanf(folder);
    run_find_char(folder, "strchr", strchr);
    run_compare(folder, "strcmpi", 0, tacrt_stricmp, NULL);
    run_span(folder, "strcspn", 0);
    run_strlwr(folder);
    run_compare(folder, "strncmp", 1, NULL, strncmp);
    run_strncpy(folder);
    run_compare(folder, "strnicmp", 1, NULL, tacrt_strnicmp);
    run_find_char(folder, "strrchr", strrchr);
    run_span(folder, "strstr", 1);
    run_strtok(folder);
    run_int_int(folder, "tolower", tacrt_tolower);
    run_int_int(folder, "toupper", tacrt_toupper);
    printf("entries: %d, failing: %d\n", total_entries, failed_entries);
    return failed_entries != 0;
}
