/* SPDX-License-Identifier: MIT */
/*
 * Time. time_t is 32 bits, seconds since 1970-01-01 UTC. struct tm is the
 * nine ints of the C standard and nothing more. clock counts milliseconds
 * since the program started.
 */
#ifndef _INC_TIME
#define _INC_TIME

#include <_tacrt.h>

#pragma pack(push, 8)
#ifdef __cplusplus
extern "C" {
#endif

#define CLOCKS_PER_SEC 1000
#define CLK_TCK CLOCKS_PER_SEC

#ifndef _TM_DEFINED
#define _TM_DEFINED
struct tm {
    int tm_sec;
    int tm_min;
    int tm_hour;
    int tm_mday;
    int tm_mon;
    int tm_year;
    int tm_wday;
    int tm_yday;
    int tm_isdst;
};
#endif

time_t __cdecl time(time_t *out) _TACRT(time);
clock_t __cdecl clock(void) _TACRT(clock);
double __cdecl difftime(time_t later, time_t earlier) _TACRT(difftime);
time_t __cdecl mktime(struct tm *t) _TACRT(mktime);
/* The four below return the address of one buffer each. */
struct tm *__cdecl localtime(const time_t *t) _TACRT(localtime);
struct tm *__cdecl gmtime(const time_t *t) _TACRT(gmtime);
char *__cdecl asctime(const struct tm *t) _TACRT(asctime);
char *__cdecl ctime(const time_t *t) _TACRT(ctime);
size_t __cdecl strftime(char *buf, size_t size, const char *fmt, const struct tm *t) _TACRT(strftime);
/* "MM/DD/YY" and "HH:MM:SS" into a buffer of 9 bytes. */
char *__cdecl _strdate(char *buf) _TACRT(strdate);
char *__cdecl _strtime(char *buf) _TACRT(strtime);

#ifdef __cplusplus
}
#endif
#pragma pack(pop)

#endif
