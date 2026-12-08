/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * vdec_libc.c - what FFmpeg's decoders take of a C library beyond what
 * the program gives the overlay (common's libc: memory, strings, printf,
 * qsort, strtol) and libm/ (musl's): numbers read, 64-bit float
 * conversions the ColdFire's libgcc can't give, and stand-ins for the
 * parts FFmpeg reaches only in paths VDEC never takes (its log, a file's
 * dates, the environment).
 */
#include <stddef.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct aera_file FILE;
int errno;
FILE *stderr;

/* the log and the environment: none (av_log is quiet: vdec_open) */
int fprintf(FILE *f, const char *fmt, ...) { (void)f, (void)fmt; return 0; }
int vfprintf(FILE *f, const char *fmt, va_list ap) { (void)f, (void)fmt, (void)ap; return 0; }
int fputs(const char *s, FILE *f) { (void)s, (void)f; return 0; }
char *getenv(const char *name) { (void)name; return NULL; }
char *strerror(int e) { (void)e; return "error"; }
void abort(void)
{
	for (;;)
		;			/* (FFmpeg's av_assert0 only, never in a valid stream's path) */
}
/* a file's dates (mov's creation_time): not kept */
clock_t clock(void) { return 0; }
time_t time(time_t *t) { if (t) *t = 0; return 0; }
struct tm *gmtime_r(const time_t *t, struct tm *r) { (void)t; memset(r, 0, sizeof(*r)); r->tm_mday = 1; r->tm_year = 70; return r; }
struct tm *gmtime(const time_t *t) { static struct tm r; return gmtime_r(t, &r); }
struct tm *localtime_r(const time_t *t, struct tm *r) { return gmtime_r(t, r); }
struct tm *localtime(const time_t *t) { return gmtime(t); }
time_t mktime(struct tm *t) { (void)t; return 0; }
size_t strftime(char *s, size_t n, const char *fmt, const struct tm *t) { (void)fmt, (void)t; if (n) s[0] = 0; return 0; }
int sscanf(const char *s, const char *fmt, ...) { (void)s, (void)fmt; return 0; }

long long llabs(long long v) { return v < 0 ? -v : v; }
/* paths FFmpeg has for writing files: never taken */
FILE *fdopen(int fd, const char *mode) { (void)fd, (void)mode; return NULL; }
int mkdir(const char *path, int mode) { (void)path, (void)mode; return -1; }
/* logf (ffmath.h's ff_fast_powf) and ldexp (softfloat.h) on libm's doubles */
double log(double x);
double scalbn(double x, int e);
float logf(float x) { return (float)log(x); }
double ldexp(double x, int e) { return scalbn(x, e); }

void *bsearch(const void *key, const void *base, size_t n, size_t size, int (*cmp)(const void *, const void *))
{
	size_t lo = 0, hi = n;
	while (lo < hi) {
		size_t mid = lo + (hi - lo) / 2;
		const void *p = (const char *)base + mid * size;
		int c = cmp(key, p);
		if (!c)
			return (void *)p;
		if (c < 0)
			hi = mid;
		else
			lo = mid + 1;
	}
	return NULL;
}

static int digit(int c, int base)
{
	int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'z' ? c - 'a' + 10 : c >= 'A' && c <= 'Z' ? c - 'A' + 10 : 99;
	return v < base ? v : -1;
}

unsigned long long strtoull(const char *s, char **end, int base)
{
	const char *p = s;
	unsigned long long v = 0;
	int neg = 0, any = 0, d;
	while (*p == ' ' || (*p >= 9 && *p <= 13))
		p++;
	if (*p == '-' || *p == '+')
		neg = *p++ == '-';
	if ((!base || base == 16) && p[0] == '0' && (p[1] == 'x' || p[1] == 'X') && digit(p[2], 16) >= 0)
		p += 2, base = 16;
	else if (!base)
		base = p[0] == '0' ? 8 : 10;
	for (; (d = digit(*p, base)) >= 0; p++, any = 1)
		v = v * (unsigned)base + (unsigned)d;
	if (end)
		*end = (char *)(any ? p : s);
	return neg ? -v : v;
}

long long strtoll(const char *s, char **end, int base)
{
	return (long long)strtoull(s, end, base);
}

/* a decimal number with its fraction and exponent (FFmpeg's options'
   defaults are numbers already: only a value set from a string comes here) */
double strtod(const char *s, char **end)
{
	const char *p = s;
	double v = 0, scale = 1;
	int neg = 0, any = 0, e = 0, eneg = 0;
	while (*p == ' ' || (*p >= 9 && *p <= 13))
		p++;
	if (*p == '-' || *p == '+')
		neg = *p++ == '-';
	for (; *p >= '0' && *p <= '9'; p++, any = 1)
		v = v * 10 + (*p - '0');
	if (*p == '.')
		for (p++; *p >= '0' && *p <= '9'; p++, any = 1)
			v += (*p - '0') * (scale /= 10);
	if (any && (*p == 'e' || *p == 'E')) {
		const char *q = p + 1;
		if (*q == '-' || *q == '+')
			eneg = *q++ == '-';
		if (*q >= '0' && *q <= '9') {
			for (; *q >= '0' && *q <= '9'; q++)
				if (e < 400)
					e = e * 10 + (*q - '0');
			p = q;
			while (e--)
				v = eneg ? v / 10 : v * 10;
		}
	}
	if (end)
		*end = (char *)(any ? p : s);
	return neg ? -v : v;
}

/* sqrt in the FPU's own instruction (the 68060's, the ColdFire's); built with
   -fno-math-errno, or GCC's errno path for a negative calls sqrt again, and
   again, for ever */
double sqrt(double x) { return __builtin_sqrt(x); }
float sqrtf(float x) { return __builtin_sqrtf(x); }

/* the float to 64-bit and back GCC calls: libgcc's are 68020 code, which
   the ColdFire can't run (ll64.c's integer ones beside these) */
long long __fixdfdi(double x)
{
	unsigned long long u;
	int neg = x < 0;
	if (neg)
		x = -x;
	if (x >= 9223372036854775807.0)
		return neg ? (long long)0x8000000000000000ULL : 0x7fffffffffffffffLL;
	u = (unsigned long long)(unsigned long)(x / 4294967296.0) << 32;
	x -= (double)(unsigned long)(x / 4294967296.0) * 4294967296.0;
	u |= (unsigned long)x;
	return neg ? -(long long)u : (long long)u;
}
unsigned long long __fixunsdfdi(double x)
{
	unsigned long hi;
	if (x <= 0)
		return 0;
	if (x >= 18446744073709551615.0)
		return ~0ULL;
	hi = (unsigned long)(x / 4294967296.0);
	return (unsigned long long)hi << 32 | (unsigned long)(x - (double)hi * 4294967296.0);
}
double __floatundidf(unsigned long long u)
{
	return (double)(unsigned long)(u >> 32) * 4294967296.0 + (double)(unsigned long)u;
}
double __floatdidf(long long v)
{
	return v < 0 ? -__floatundidf(-(unsigned long long)v) : __floatundidf((unsigned long long)v);
}
float __floatdisf(long long v)
{
	return (float)__floatdidf(v);
}

#if defined(__mc68040__)
/* a long double made an int (musl's argument reduction): libgcc's is a
   call the 68040's build makes and the 68060's doesn't */
int __fixxfsi(long double x)
{
	double d = (double)x;
	return (int)d;
}
#endif
