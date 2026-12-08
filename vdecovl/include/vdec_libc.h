/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/* vdec_libc.h, before everything of FFmpeg's (-include): what FFmpeg
   takes of a C library beyond common's (atari/include), given by
   vdec_libc.c and libm/ */
#ifndef VDEC_LIBC_H
#define VDEC_LIBC_H
#include <stddef.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#ifndef LLONG_MAX
#define LLONG_MAX 9223372036854775807LL
#define LLONG_MIN (-LLONG_MAX - 1LL)
#define ULLONG_MAX 18446744073709551615ULL
#endif
/* inttypes.h's printing forms (int32_t an int, int64_t a long long, as gcc has them for the m68k) */
#define PRId8 "d"
#define PRId16 "d"
#define PRIu16 "u"
#define PRId32 "d"
#define PRIu32 "u"
#define PRIx32 "x"
#define PRIX32 "X"
#define PRId64 "lld"
#define PRIi64 "lli"
#define PRIu8 "u"
#define PRIx8 "x"
#define PRIx16 "x"
#define PRIi32 "i"
#define PRIo64 "llo"
#define PRIu64 "llu"
#define PRIx64 "llx"
#define PRIX64 "llX"
#define SCNd64 "lld"
#define SCNu64 "llu"
#define SCNx64 "llx"
#define SCNi64 "lli"
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#define EOF (-1)
extern FILE *stderr;
int fprintf(FILE *f, const char *fmt, ...);
int vfprintf(FILE *f, const char *fmt, va_list ap);
int fputs(const char *s, FILE *f);
int sscanf(const char *s, const char *fmt, ...);
long long strtoll(const char *s, char **end, int base);
unsigned long long strtoull(const char *s, char **end, int base);
double strtod(const char *s, char **end);
char *getenv(const char *name);
void abort(void) __attribute__((noreturn));
int posix_memalign(void **p, size_t align, size_t n);
char *strerror(int e);
void *bsearch(const void *key, const void *base, size_t n, size_t size, int (*cmp)(const void *, const void *));
long long llabs(long long v);
FILE *fdopen(int fd, const char *mode);
int mkdir(const char *path, int mode);
/* the float and double functions FFmpeg calls that third_party/libm's
   math.h doesn't declare (vdec_libc.c's); each must be declared, or C
   calls it as an int one (a float's answer read from d0: wrong sound) */
float sqrtf(float x);
float logf(float x);
double ldexp(double x, int e);
/* (time_internal.h calls gmtime and localtime without time.h) */
#include <time.h>
struct tm *gmtime(const time_t *t);
struct tm *localtime(const time_t *t);
#endif
