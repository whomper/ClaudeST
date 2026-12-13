/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * test_tcyuv8.c - ui/tcyuv8.c: the cube's table (pen 255 black, 192
 * white, 64 colours each another, its levels 0, 333, 667, 1000); every
 * pen tc8_row makes one of 192 to 255, its colour within one level of
 * BT.601 worked out in doubles, and a flat colour's 4x4 dither averaging
 * within half a level of it; black, white and grey where they belong;
 * tc8_planes's planes read back give the pens.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tcyuv8.h"

static int fails, checks;
static void check(int ok, const char *what)
{
	checks++;
	if (!ok) {
		fails++;
		printf("FAIL %s\n", what);
	} else
		printf("ok   %s\n", what);
}

static double ref(int c, int y, int u, int v)
{
	double yy = 255.0 / 219 * (y - 16), uu = u - 128, vv = v - 128;
	double x = c == 0 ? yy + 1.596 * vv : c == 1 ? yy - 0.392 * uu - 0.813 * vv : yy + 2.017 * uu;
	return x < 0 ? 0 : x > 255 ? 255 : x;
}

/* a pen's colour, 0-255 a colour, from the table */
static double col(int pen, int c)
{
	return tc8_rgb[pen - 192][c] * 255.0 / 1000;
}

int main(void)
{
	static TC_YUV8 t;
	static uint8_t y[256], u[128], v[128], pens[256], planes[256], back[256];
	int i, j, c, line, ok;
	/* the table */
	{
		int distinct = 1, levels = 1;
		for (i = 0; i < 64; i++) {
			for (j = 0; j < i; j++)
				if (!memcmp(tc8_rgb[i], tc8_rgb[j], sizeof tc8_rgb[i]))
					distinct = 0;
			for (c = 0; c < 3; c++)
				if (tc8_rgb[i][c] != 0 && tc8_rgb[i][c] != 333 && tc8_rgb[i][c] != 666 && tc8_rgb[i][c] != 1000)
					levels = 0;
		}
		check(distinct && levels, "the cube: 64 colours, each another, of the levels 0, 333, 666, 1000");
		check(!tc8_rgb[63][0] && !tc8_rgb[63][1] && !tc8_rgb[63][2], "pen 255 black (the VDI's pen 1, which can't be set)");
		check(tc8_rgb[0][0] == 1000 && tc8_rgb[0][1] == 1000 && tc8_rgb[0][2] == 1000, "pen 192 white");
	}
	tc8_init(&t);
	/* random rows: every pen 192-255, within a level of BT.601 */
	srand(5);
	ok = 1;
	for (line = 0; line < 64; line++) {
		for (i = 0; i < 256; i++)
			y[i] = (uint8_t) (16 + rand() % 220);
		for (i = 0; i < 128; i++)
			u[i] = (uint8_t) (16 + rand() % 225), v[i] = (uint8_t) (16 + rand() % 225);
		tc8_row(&t, line, y, u, v, pens, 256);
		for (i = 0; i < 256; i++) {
			if (pens[i] < 192)
				ok = 0;
			for (c = 0; c < 3 && pens[i] >= 192; c++)
				if (col(pens[i], c) < ref(c, y[i], u[i >> 1], v[i >> 1]) - 85.5 ||
				    col(pens[i], c) > ref(c, y[i], u[i >> 1], v[i >> 1]) + 85.5)
					ok = 0;
		}
	}
	check(ok, "random rows: every pen 192 to 255, each colour within a level of BT.601");
	/* flat colours: the 4x4's mean within half a level */
	ok = 1;
	for (j = 0; j < 60; j++) {
		int yy = 16 + (j * 53) % 220, uu = 60 + (j * 31) % 130, vv = 60 + (j * 17) % 130;
		double sum[3] = { 0, 0, 0 };
		memset(y, yy, sizeof y);
		memset(u, uu, sizeof u);
		memset(v, vv, sizeof v);
		for (line = 0; line < 4; line++) {
			tc8_row(&t, line, y, u, v, pens, 4);
			for (i = 0; i < 4; i++)
				for (c = 0; c < 3; c++)
					sum[c] += col(pens[i], c);
		}
		for (c = 0; c < 3; c++)
			if (sum[c] / 16 < ref(c, yy, uu, vv) - 43 || sum[c] / 16 > ref(c, yy, uu, vv) + 43)
				ok = 0;
	}
	check(ok, "60 flat colours: the 4x4 dither's mean within half a level");
	/* black, white, grey */
	{
		static const int ys[3] = { 16, 235, 126 };
		static const int want[3] = { 255, 192, -1 };
		for (j = 0; j < 3; j++) {
			int same = 1;
			memset(y, ys[j], sizeof y);
			memset(u, 128, sizeof u);
			memset(v, 128, sizeof v);
			for (line = 0; line < 4; line++) {
				tc8_row(&t, line, y, u, v, pens, 16);
				for (i = 0; i < 16; i++) {
					if (want[j] >= 0 && pens[i] != want[j])
						same = 0;
					if (want[j] < 0 && (tc8_rgb[pens[i] - 192][0] != tc8_rgb[pens[i] - 192][1] ||
							    tc8_rgb[pens[i] - 192][1] != tc8_rgb[pens[i] - 192][2]))
						same = 0;
				}
			}
			check(same, j == 0 ? "black: pen 255" : j == 1 ? "white: pen 192" : "mid grey: greys alone");
		}
	}
	/* the planes read back */
	ok = 1;
	for (j = 0; j < 50; j++) {
		for (i = 0; i < 256; i++)
			pens[i] = (uint8_t) rand();
		tc8_planes(pens, planes, 16);
		for (i = 0; i < 256; i++) {
			int g = i / 16, x = i % 16, p, val = 0;
			for (p = 0; p < 8; p++) {
				unsigned w = (unsigned) planes[g * 16 + 2 * p] << 8 | planes[g * 16 + 2 * p + 1];
				val |= (int) ((w >> (15 - x)) & 1) << p;
			}
			back[i] = (uint8_t) val;
		}
		if (memcmp(back, pens, 256))
			ok = 0;
	}
	check(ok, "tc8_planes: 8 interleaved planes that read back as the pens");
	/* the cube of 6 (tc8_init6): registers 16-231, within a level (51) of
	   BT.601, a flat colour's dither within half a level, black 16 and
	   white 231, the table's 216 colours each another */
	{
		int distinct = 1;
		for (i = 0; i < 216 && distinct; i++)
			for (j = 0; j < i; j++)
				if (!memcmp(tc8_rgb6[i], tc8_rgb6[j], sizeof tc8_rgb6[i]))
					distinct = 0;
		check(distinct && !tc8_rgb6[0][0] && tc8_rgb6[215][2] == 1000 && tc8_rgb6[7][1] == 200,
		      "the cube of 6: 216 colours each another, [0] black, [215] white, levels of 200");
	}
	tc8_init6(&t);
	ok = 1;
	srand(9);
	for (line = 0; line < 64; line++) {
		for (i = 0; i < 256; i++)
			y[i] = (uint8_t) (16 + rand() % 220);
		for (i = 0; i < 128; i++)
			u[i] = (uint8_t) (16 + rand() % 225), v[i] = (uint8_t) (16 + rand() % 225);
		tc8_row(&t, line, y, u, v, pens, 256);
		for (i = 0; i < 256; i++) {
			if (pens[i] < 16 || pens[i] > 231)
				ok = 0;
			for (c = 0; c < 3 && pens[i] >= 16 && pens[i] <= 231; c++) {
				double got = tc8_rgb6[pens[i] - 16][c] * 255.0 / 1000, want = ref(c, y[i], u[i >> 1], v[i >> 1]);
				if (got < want - 51.5 || got > want + 51.5)
					ok = 0;
			}
		}
	}
	check(ok, "the cube of 6: every pen 16 to 231, each colour within a level of BT.601");
	ok = 1;
	for (j = 0; j < 60; j++) {
		int yy = 16 + (j * 53) % 220, uu = 60 + (j * 31) % 130, vv = 60 + (j * 17) % 130;
		double sum[3] = { 0, 0, 0 };
		memset(y, yy, sizeof y);
		memset(u, uu, sizeof u);
		memset(v, vv, sizeof v);
		for (line = 0; line < 4; line++) {
			tc8_row(&t, line, y, u, v, pens, 4);
			for (i = 0; i < 4; i++)
				for (c = 0; c < 3; c++)
					sum[c] += tc8_rgb6[pens[i] - 16][c] * 255.0 / 1000;
		}
		for (c = 0; c < 3; c++)
			if (sum[c] / 16 < ref(c, yy, uu, vv) - 26 || sum[c] / 16 > ref(c, yy, uu, vv) + 26)
				ok = 0;
	}
	check(ok, "the cube of 6: 60 flat colours, the 4x4 dither's mean within half a level");
	memset(u, 128, sizeof u);
	memset(v, 128, sizeof v);
	memset(y, 16, sizeof y);
	tc8_row(&t, 1, y, u, v, pens, 16);
	ok = pens[0] == 16 && pens[15] == 16;
	memset(y, 235, sizeof y);
	tc8_row(&t, 2, y, u, v, pens, 16);
	check(ok && pens[3] == 231 && pens[9] == 231, "the cube of 6: black register 16, white 231");
	printf("tcyuv8: %d checks, %d failed\n", checks, fails);
	return fails != 0;
}
