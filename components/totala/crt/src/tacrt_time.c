/* SPDX-License-Identifier: MIT */
/*
 * Time for the game. Its time_t is 32 bits and its struct tm is nine
 * 32-bit ints; both are copied to and from the platform's own types here.
 * clock counts milliseconds since tacrt_init.
 */
#include <string.h>
#include <time.h>

#include "tacrt_int.h"

/* The mirror of the game's struct tm. */
struct tacrt_tm {
    int32_t sec, min, hour, mday, mon, year, wday, yday, isdst;
};

_Static_assert(sizeof(struct tacrt_tm) == 36, "nine ints");

static void to_game(const struct tm *in, struct tacrt_tm *out)
{
    out->sec = in->tm_sec;
    out->min = in->tm_min;
    out->hour = in->tm_hour;
    out->mday = in->tm_mday;
    out->mon = in->tm_mon;
    out->year = in->tm_year;
    out->wday = in->tm_wday;
    out->yday = in->tm_yday;
    out->isdst = in->tm_isdst;
}

static void to_host(const struct tacrt_tm *in, struct tm *out)
{
    memset(out, 0, sizeof *out);
    out->tm_sec = in->sec;
    out->tm_min = in->min;
    out->tm_hour = in->hour;
    out->tm_mday = in->mday;
    out->tm_mon = in->mon;
    out->tm_year = in->year;
    out->tm_wday = in->wday;
    out->tm_yday = in->yday;
    out->tm_isdst = in->isdst;
}

int32_t tacrt_time(int32_t *out)
{
    int32_t now = (int32_t)time(NULL);

    if (out != NULL)
        *out = now;
    return now;
}

static struct timespec clock_start;

void tacrt_clock_init(void)
{
    clock_gettime(CLOCK_MONOTONIC, &clock_start);
}

int32_t tacrt_clock(void)
{
    struct timespec now;

    clock_gettime(CLOCK_MONOTONIC, &now);
    return (int32_t)((int64_t)(now.tv_sec - clock_start.tv_sec) * 1000
                     + (now.tv_nsec - clock_start.tv_nsec) / 1000000);
}

double tacrt_difftime(int32_t later, int32_t earlier)
{
    return (double)later - (double)earlier;
}

/* One buffer for localtime and gmtime, as in the 1997 runtime. */
static struct tacrt_tm tm_buffer;

struct tacrt_tm *tacrt_localtime(const int32_t *t)
{
    time_t host = *t;
    struct tm parts;

    if (*t < 0 || localtime_r(&host, &parts) == NULL)
        return NULL;
    to_game(&parts, &tm_buffer);
    return &tm_buffer;
}

struct tacrt_tm *tacrt_gmtime(const int32_t *t)
{
    time_t host = *t;
    struct tm parts;

    if (*t < 0 || gmtime_r(&host, &parts) == NULL)
        return NULL;
    to_game(&parts, &tm_buffer);
    return &tm_buffer;
}

int32_t tacrt_mktime(struct tacrt_tm *t)
{
    struct tm parts;
    time_t host;

    to_host(t, &parts);
    host = mktime(&parts);
    if (host == (time_t)-1)
        return -1;
    to_game(&parts, t);
    return (int32_t)host;
}

/* "Wed Jan 02 02:03:55 1980\n": 26 bytes with the 0. */
char *tacrt_asctime(const struct tacrt_tm *t)
{
    static const char days[] = "SunMonTueWedThuFriSat";
    static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    static char text[26];
    int wday = (t->wday >= 0 && t->wday < 7) ? t->wday : 0;
    int mon = (t->mon >= 0 && t->mon < 12) ? t->mon : 0;
    int year = t->year + 1900;
    char *p = text;

    memcpy(p, days + wday * 3, 3);
    p += 3;
    *p++ = ' ';
    memcpy(p, months + mon * 3, 3);
    p += 3;
    *p++ = ' ';
    *p++ = (char)('0' + t->mday / 10 % 10);
    *p++ = (char)('0' + t->mday % 10);
    *p++ = ' ';
    *p++ = (char)('0' + t->hour / 10 % 10);
    *p++ = (char)('0' + t->hour % 10);
    *p++ = ':';
    *p++ = (char)('0' + t->min / 10 % 10);
    *p++ = (char)('0' + t->min % 10);
    *p++ = ':';
    *p++ = (char)('0' + t->sec / 10 % 10);
    *p++ = (char)('0' + t->sec % 10);
    *p++ = ' ';
    *p++ = (char)('0' + year / 1000 % 10);
    *p++ = (char)('0' + year / 100 % 10);
    *p++ = (char)('0' + year / 10 % 10);
    *p++ = (char)('0' + year % 10);
    *p++ = '\n';
    *p = 0;
    return text;
}

char *tacrt_ctime(const int32_t *t)
{
    struct tacrt_tm *parts = tacrt_localtime(t);

    return parts != NULL ? tacrt_asctime(parts) : NULL;
}

size_t tacrt_strftime(char *buf, size_t size, const char *fmt, const struct tacrt_tm *t)
{
    struct tm parts;

    to_host(t, &parts);
    return strftime(buf, size, fmt, &parts);
}

static void two_digits(char *p, int v)
{
    p[0] = (char)('0' + v / 10 % 10);
    p[1] = (char)('0' + v % 10);
}

/* "MM/DD/YY" */
char *tacrt_strdate(char *buf)
{
    int32_t now = tacrt_time(NULL);
    struct tacrt_tm *t = tacrt_localtime(&now);

    if (t == NULL)
        return NULL;
    two_digits(buf, t->mon + 1);
    buf[2] = '/';
    two_digits(buf + 3, t->mday);
    buf[5] = '/';
    two_digits(buf + 6, t->year % 100);
    buf[8] = 0;
    return buf;
}

/* "HH:MM:SS" */
char *tacrt_strtime(char *buf)
{
    int32_t now = tacrt_time(NULL);
    struct tacrt_tm *t = tacrt_localtime(&now);

    if (t == NULL)
        return NULL;
    two_digits(buf, t->hour);
    buf[2] = ':';
    two_digits(buf + 3, t->min);
    buf[5] = ':';
    two_digits(buf + 6, t->sec);
    buf[8] = 0;
    return buf;
}
