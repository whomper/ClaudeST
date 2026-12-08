/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * test_libm.c - third_party/libm's functions at points over their range,
 * each answer's 64 bits printed; built for the host (its C library's
 * answers) and for the 68030 with its 68881, the 68040, the 68060 and the
 * ColdFire (musl's here, freestanding, under qemu-m68k as a Linux program
 * on tests/coldfire's rt.S), the answers compared by compare.py (at most
 * 2 units in the last place apart).
 */
#include <math.h>

#ifdef ON_HOST
#include <stdio.h>
static void out(const char *s) { fputs(s, stdout); }
#else
long sys_write(long fd, const void *p, long n);
static void out(const char *s)
{
	long n = 0;
	while (s[n])
		n++;
	sys_write(1, s, n);
}
#endif

static void hex(const char *name, double x, double v)
{
	union { double d; unsigned long long u; } a, b;
	char s[80], *p = s;
	int i;
	a.d = x;
	b.d = v;
	while (*name)
		*p++ = *name++;
	*p++ = ' ';
	for (i = 60; i >= 0; i -= 4)
		*p++ = "0123456789abcdef"[(a.u >> i) & 15];
	*p++ = ' ';
	for (i = 60; i >= 0; i -= 4)
		*p++ = "0123456789abcdef"[(b.u >> i) & 15];
	*p++ = '\n';
	*p = 0;
	out(s);
}

typedef double (*F1)(double);

int main(void)
{
	static const struct {
		const char *n;
		F1 f;
		double lo, hi;
	} f1[] = {
		{ "sin", sin, -100, 100 },	{ "cos", cos, -100, 100 },	  { "tan", tan, -10, 10 },
		{ "asin", asin, -1, 1 },	{ "acos", acos, -1, 1 },	  { "atan", atan, -50, 50 },
		{ "sinh", sinh, -20, 20 },	{ "cosh", cosh, -20, 20 },	  { "tanh", tanh, -20, 20 },
		{ "exp", exp, -700, 700 },	{ "expm1", expm1, -5, 5 },	  { "log", log, 1e-9, 1e9 },
		{ "log10", log10, 1e-9, 1e9 }, { "floor", floor, -1e6, 1e6 }, { "ceil", ceil, -1e6, 1e6 },
		{ "fabs", fabs, -1e6, 1e6 },	{ "trunc", trunc, -1e6, 1e6 },	  { "round", round, -1e6, 1e6 },
		{ "rint", rint, -1e6, 1e6 },	{ "cbrt", cbrt, -1e6, 1e6 },
	};
	int i, k;
#ifdef FPU_DOUBLE
	__asm__ volatile("fmove.l %0,%%fpcr" : : "d"(0x80L));	/* (rounding to doubles: EWeb's js_fpu.h) */
#endif
	for (i = 0; i < (int)(sizeof(f1) / sizeof(f1[0])); i++)
		for (k = 0; k <= 400; k++) {
			double x = f1[i].lo + (f1[i].hi - f1[i].lo) * k / 400.0 + 1e-7 * k;
			hex(f1[i].n, x, f1[i].f(x));
		}
	for (k = 0; k <= 400; k++) {
		double x = -20 + 40.0 * k / 400, y = 0.1 + 3.0 * (k % 37) / 37;
		int e;
		hex("pow", x, pow(y, x));
		hex("atan2", x, atan2(x, y - 1.5));
		hex("fmod", x, fmod(x * 7.3, y));
		hex("scalbn", x, scalbn(x, k % 40 - 20));
		hex("frexp", x, frexp(x * 1234.5, &e) + e);
		hex("fabsf", x, (double)fabsf((float)x));
		hex("lrint", x, (double)lrint(x * 37.25));
		hex("hypot", x, hypot(x, y * 3));
		hex("rint.5", x, rint(k - 200 + 0.5));
	}
	return 0;
}
