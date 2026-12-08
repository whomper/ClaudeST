/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * test_resamp.c - src/resamp.c against EPlay's cmp_put as it was (ui/play.c,
 * 1.70: its arithmetic copied below, the queue a buffer), the same bytes:
 * random sound, mono and stereo, at the rates the family meets, in pieces
 * of every size and with the line started again between them; and against
 * a sine: each output on the straight line between the two inputs its
 * place falls between (the place j * step), the count of outputs a
 * second's at the new rate.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "resamp.h"

static int fails, checks;
static void check(int ok, const char *what)
{
	checks++;
	if (!ok) {
		fails++;
		printf("FAIL %s\n", what);
	}
}

/* ---- EPlay's cmp_put (ui/play.c, 1.70), its queue a buffer ---- */
static unsigned long cmp_step, cmp_pos;	/* Q16: input samples an output sample */
static short cmp_prev[2];
static short *q;
static long q_w;
static void cmp_open(long rin, long out_rate)
{
	cmp_step = ((unsigned long)rin << 16) / (unsigned long)out_rate;
	cmp_pos = 65536UL;
	cmp_prev[0] = cmp_prev[1] = 0;
}
static void cmp_put(const short *cmp_pcm, int from, int ns, int ch)
{
	int i;
	for (i = from; i < from + ns; i++) {
		short l = cmp_pcm[i * ch], r = ch == 2 ? cmp_pcm[i * ch + 1] : l;
		while (cmp_pos < 65536UL) {
			long f = (long)(cmp_pos >> 1);	/* (Q15: the product stays in 32 bits) */
			short *o = q + 2 * q_w;
			o[0] = (short)(cmp_prev[0] + (((long)(l - cmp_prev[0]) * f) >> 15));
			o[1] = (short)(cmp_prev[1] + (((long)(r - cmp_prev[1]) * f) >> 15));
			q_w++;
			cmp_pos += cmp_step;
		}
		cmp_pos -= 65536UL;
		cmp_prev[0] = l;
		cmp_prev[1] = r;
	}
}

static unsigned long seed = 7;
static long rnd(long n)
{
	seed = seed * 1103515245UL + 12345UL;
	return (long)((seed >> 8) % (unsigned long)n);
}

/* random sound in random pieces, the line started again now and then */
static void same_as_eplay(long rin, long rout, int ch)
{
	long n = rin * 2, i, made = 0;
	short *in = malloc((size_t)(n * ch) * sizeof(short)), *out;
	RESAMP r;
	char what[100];
	long cap = n * (rout / rin + 2) + 64;	/* (stereo samples out, at most) */
	q = malloc((size_t)cap * 2 * sizeof(short));
	q_w = 0;
	out = malloc((size_t)cap * 2 * sizeof(short));
	for (i = 0; i < n * ch; i++)
		in[i] = (short)(rnd(65536) - 32768);
	cmp_open(rin, rout);
	rs_init(&r, rin, rout);
	for (i = 0; i < n;) {
		long k = 1 + rnd(2000);
		if (k > n - i)
			k = n - i;
		if (!rnd(10)) {
			cmp_pos = 65536UL;	/* (EPlay's jump) */
			rs_restart(&r);
		}
		cmp_put(in, (int)i, (int)k, ch);
		{
			long m = rs_run(&r, in + i * ch, k, ch, out + made * 2);
			check(m <= rs_most(&r, k), "within rs_most");
			made += m;
		}
		i += k;
	}
	snprintf(what, sizeof what, "%ld -> %ld Hz, %d channel%s: EPlay's bytes (%ld samples)", rin, rout, ch,
		 ch == 1 ? "" : "s", made);
	check(made == q_w && !memcmp(out, q, (size_t)made * 2 * sizeof(short)), what);
	if (made == q_w && !memcmp(out, q, (size_t)made * 2 * sizeof(short)))
		printf("ok   %s\n", what);
	free(in);
	free(out);
	free(q);
}

/* a sine: each output on the line between its two inputs, a second's count */
static void sine(long rin, long rout, int ch)
{
	long n = rin, i, made;
	short *in = malloc((size_t)(n * ch) * sizeof(short)), *out;
	RESAMP r;
	double worst = 0;
	int ok = 1;
	char what[100];
	for (i = 0; i < n; i++) {
		in[i * ch] = (short)lrint(20000 * sin(2 * M_PI * 1000 * i / rin));
		if (ch == 2)
			in[i * ch + 1] = (short)lrint(-12000 * sin(2 * M_PI * 1000 * i / rin));
	}
	rs_init(&r, rin, rout);
	out = malloc((size_t)rs_most(&r, n) * 2 * sizeof(short));
	made = rs_run(&r, in, n, ch, out);
	for (i = 0; i < made; i++) {
		double p = (double)i * r.step / 65536.0;	/* (the place in the input) */
		long a = (long)p, c;
		for (c = 0; c < 2; c++) {
			int cc = ch == 2 ? (int)c : 0;
			double x = in[a * ch + cc] + (p - a) * (in[(a + 1 < n ? a + 1 : a) * ch + cc] - in[a * ch + cc]);
			double d = fabs(out[i * 2 + c] - x);
			if (d > worst)
				worst = d;
		}
	}
	ok = worst <= 2;
	snprintf(what, sizeof what, "%ld -> %ld Hz, %d ch: a sine's outputs on its lines (the most apart %.1f)", rin, rout,
		 ch, worst);
	check(ok, what);
	snprintf(what, sizeof what, "%ld -> %ld Hz: %ld outputs for a second", rin, rout, made);
	check(labs(made - rout) <= rout / 20000 + 2, what);
	free(in);
	free(out);
}

int main(void)
{
	static const long rates[][2] = { { 44100, 49170 }, { 48000, 49170 }, { 44100, 24585 }, { 48000, 24585 },
					 { 22050, 49170 }, { 32000, 12292 }, { 44100, 44100 }, { 11025, 49170 } };
	int i, ch;
	for (i = 0; i < (int)(sizeof rates / sizeof rates[0]); i++)
		for (ch = 1; ch <= 2; ch++) {
			same_as_eplay(rates[i][0], rates[i][1], ch);
			sine(rates[i][0], rates[i][1], ch);
		}
	printf("resamp: %d checks, %d failed\n", checks, fails);
	return fails != 0;
}
