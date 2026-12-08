/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/* time.h for VDEC.OVL: the types FFmpeg's headers name; no clock is read */
#ifndef VDEC_TIME_H
#define VDEC_TIME_H
#include <stddef.h>
typedef long time_t;
typedef long clock_t;
struct tm { int tm_sec, tm_min, tm_hour, tm_mday, tm_mon, tm_year, tm_wday, tm_yday, tm_isdst; long tm_gmtoff; const char *tm_zone; };
struct timespec { time_t tv_sec; long tv_nsec; };
time_t time(time_t *t);
struct tm *gmtime_r(const time_t *t, struct tm *r);
struct tm *localtime_r(const time_t *t, struct tm *r);
time_t mktime(struct tm *t);
size_t strftime(char *s, size_t n, const char *fmt, const struct tm *t);
#define CLOCKS_PER_SEC 1000000L
clock_t clock(void);
#endif
