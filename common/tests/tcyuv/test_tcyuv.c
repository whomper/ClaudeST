/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * test_tcyuv.c - ui/tcyuv.c: YUV 4:2:0 made each true-colour screen's form
 * (tcpix's: the Falcon's 5-6-5, 15 bits, 24, 32, 32 in Intel's order),
 * against BT.601 worked out in doubles: at 24 and 32 bits every pixel
 * within 1 of it; at 15 and 16 bits each pixel one of the two steps either
 * side of it, and the 4x4 dither's mean over a flat patch within half a
 * step; black, white and grey where they belong.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tcyuv.h"

static int fails, checks;

static void check(int ok, const char *what)
{
	checks++;
	if (!ok) {
		fails++;
		printf("FAIL %s\n", what);
	}
}

/* a vq_scrninfo answer (tcpix's test's): each colour's bits from its lowest place */
static void info_of(short *info, short planes, const short at[4], const short n[4], int intel)
{
	static const short base[4] = { 16, 32, 48, 64 };
	short c, j;
	memset(info, 0, 272 * sizeof *info);
	for (j = 16; j < 128; j++)
		info[j] = -1;
	info[0] = 2;
	info[1] = 2;
	info[2] = planes;
	info[14] = (short) (intel ? 0x80 : 0x02);
	for (c = 0; c < 4; c++) {
		info[8 + c] = n[c];
		for (j = 0; j < n[c]; j++)
			info[base[c] + j] = (short) (at[c] + j);
	}
}

typedef struct {
	const char *name;
	short planes, at[4], n[4];
	int intel;
} FORM;

static double ref(int c, int y, int u, int v)
{
	double yy = 255.0 / 219 * (y - 16), uu = u - 128, vv = v - 128;
	double x = c == 0 ? yy + 1.596 * vv : c == 1 ? yy - 0.392 * uu - 0.813 * vv : yy + 2.017 * uu;
	return x < 0 ? 0 : x > 255 ? 255 : x;
}

/* the pixel at p as a number, and each colour's bits of it */
static unsigned long pixel(const TC_FORM *f, const uint8_t *p)
{
	unsigned long v = 0;
	int k;
	for (k = 0; k < f->bytes; k++)
		v |= (unsigned long) p[f->intel ? k : f->bytes - 1 - k] << (8 * k);
	return v;
}

static int part(unsigned long px, const FORM *fm, int c)
{
	return (int) (px >> fm->at[c] & ((1UL << fm->n[c]) - 1));
}

static void one(const FORM *fm)
{
	TC_FORM f;
	static TC_YUV t;
	short info[272];
	uint8_t row[64 * 4], y[64], u[32], v[32];
	char what[160];
	int i, line, c, worst = 0, steps_ok = 1, mean_ok = 1;
	info_of(info, fm->planes, fm->at, fm->n, fm->intel);
	check(tc_form(&f, fm->planes, info), fm->name);
	tc_yuv_init(&t, &f);
	srand(7);
	/* random rows: each pixel near BT.601 (within 1 at 8 bits, one step either side below) */
	for (line = 0; line < 64; line++) {
		for (i = 0; i < 64; i++)
			y[i] = (uint8_t) (16 + rand() % 220);
		for (i = 0; i < 32; i++)
			u[i] = (uint8_t) (16 + rand() % 225), v[i] = (uint8_t) (16 + rand() % 225);
		tc_yuv_row(&t, line, y, u, v, row, 64);
		for (i = 0; i < 64; i++) {
			unsigned long px = pixel(&f, row + i * f.bytes);
			for (c = 0; c < 3; c++) {
				double want = ref(c, y[i], u[i >> 1], v[i >> 1]);
				int got = part(px, fm, c), bits = fm->n[c];
				if (bits >= 8) {
					int d = abs(got - (int) (want + 0.5));
					if (d > worst)
						worst = d;
				} else {
					double step = (double) (1 << (8 - bits));
					int lo = (int) (want / step) - 1, hi = (int) (want / step) + 1;
					if (got < lo || got > hi)
						steps_ok = 0;
				}
			}
		}
	}
	if (fm->n[0] >= 8) {
		snprintf(what, sizeof what, "%s: every pixel within 1 of BT.601 (the most apart %d)", fm->name, worst);
		check(worst <= 1, what);
	} else {
		snprintf(what, sizeof what, "%s: every pixel a step either side of BT.601 at most", fm->name);
		check(steps_ok, what);
		/* flat patches: the dither's 4x4 mean within half a step of the colour */
		for (c = 0; c < 40 && mean_ok; c++) {
			int yy = 16 + (c * 53) % 220, uu = 60 + (c * 31) % 130, vv = 60 + (c * 17) % 130, k;
			double sum[3] = { 0, 0, 0 };
			memset(y, yy, sizeof y);
			memset(u, uu, sizeof u);
			memset(v, vv, sizeof v);
			for (line = 0; line < 4; line++) {
				tc_yuv_row(&t, line, y, u, v, row, 4);
				for (i = 0; i < 4; i++)
					for (k = 0; k < 3; k++) {
						double step = (double) (1 << (8 - fm->n[k]));
						sum[k] += part(pixel(&f, row + i * f.bytes), fm, k) * step;
					}
			}
			for (k = 0; k < 3; k++) {
				double step = (double) (1 << (8 - fm->n[k])), want = ref(k, yy, uu, vv);
				if (want < 255 - step && (sum[k] / 16 < want - step || sum[k] / 16 > want + step / 2))
					mean_ok = 0;
			}
		}
		snprintf(what, sizeof what, "%s: the 4x4 dither's mean of 40 flat colours near BT.601", fm->name);
		check(mean_ok, what);
	}
	/* black, white, grey */
	{
		static const int ys[3] = { 16, 235, 126 };
		for (c = 0; c < 3; c++) {
			int k, ok = 1;
			memset(y, ys[c], sizeof y);
			memset(u, 128, sizeof u);
			memset(v, 128, sizeof v);
			tc_yuv_row(&t, 0, y, u, v, row, 1);
			for (k = 0; k < 3; k++) {
				int got = part(pixel(&f, row), fm, k), full = (1 << fm->n[k]) - 1;
				if (c == 0 && got != 0)
					ok = 0;
				if (c == 1 && got != full)
					ok = 0;
				if (c == 2 && abs(got - full / 2) > 1)
					ok = 0;
			}
			snprintf(what, sizeof what, "%s: %s", fm->name, c == 0 ? "black" : c == 1 ? "white" : "mid grey");
			check(ok, what);
		}
	}
	/* the alpha bits set where the form has them */
	if (fm->n[3]) {
		unsigned long px;
		tc_yuv_row(&t, 0, y, u, v, row, 1);
		px = pixel(&f, row);
		check((px >> fm->at[3] & ((1UL << fm->n[3]) - 1)) == (1UL << fm->n[3]) - 1, "the alpha bits set");
	}
}

int main(void)
{
	static const FORM forms[] = {
		{ "the Falcon's 5-6-5", 16, { 11, 5, 0, 0 }, { 5, 6, 5, 0 }, 0 },
		{ "15 bits (a card's 5-5-5)", 15, { 10, 5, 0, 0 }, { 5, 5, 5, 0 }, 0 },
		{ "16 bits in Intel's order", 16, { 11, 5, 0, 0 }, { 5, 6, 5, 0 }, 1 },
		{ "24 bits", 24, { 16, 8, 0, 0 }, { 8, 8, 8, 0 }, 0 },
		{ "32 bits, alpha on top", 32, { 16, 8, 0, 24 }, { 8, 8, 8, 8 }, 0 },
		{ "32 bits in Intel's order (BGRA)", 32, { 8, 16, 24, 0 }, { 8, 8, 8, 8 }, 1 },
	};
	int i;
	for (i = 0; i < (int) (sizeof forms / sizeof forms[0]); i++)
		one(&forms[i]);
	printf("tcyuv: %d checks, %d failed\n", checks, fails);
	return fails != 0;
}
