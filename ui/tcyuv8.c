/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * tcyuv8.c - tcyuv8.h: tcyuv.c's sums, each colour's 8 bits made a level
 * with the dither's threshold, (v * 3 + threshold) >> 8 with the
 * threshold (Bayer's 0 to 15) * 16 + 8: 0 stays 0, 255 stays 3, and a
 * flat colour's 16 levels average to it.
 */
#include <string.h>
#include "tcyuv8.h"

static const uint8_t bayer[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };

#define L(x) ((x) * 1000 / 3)
#define CUBE(v) { L((63 - (v)) >> 4), L(((63 - (v)) >> 2) & 3), L((63 - (v)) & 3) }
#define C4(v) CUBE(v), CUBE(v + 1), CUBE(v + 2), CUBE(v + 3)
#define C16(v) C4(v), C4(v + 4), C4(v + 8), C4(v + 12)

/* [i]: 255 - (192 + i) = 63 - i is red's level times 16, green's times 4,
   blue's (each 0 to 3, 3 the brightest): 192 white, 255 black */
const short tc8_rgb[64][3] = { C16(0), C16(16), C16(32), C16(48) };

void tc8_init(TC_YUV8 *t)
{
	int k, c, v;
	static const int place[3] = { 16, 4, 1 };
	memset(t, 0, sizeof *t);
	tc_yuv_sums(&t->s);
	for (k = 0; k < 16; k++)
		for (c = 0; c < 3; c++)
			for (v = 0; v < 256; v++)
				t->lv[k][c][v] = (uint8_t) (((v * 3 + bayer[k] * 16 + 8) >> 8) * place[c]);
}

/* the cube of 6: [i] register 16 + i, i = red x 36 + green x 6 + blue */
#define L6(x) ((x) * 200)
#define S6(i) { L6((i) / 36), L6((i) / 6 % 6), L6((i) % 6) }
#define S6x6(i) S6(i), S6(i + 1), S6(i + 2), S6(i + 3), S6(i + 4), S6(i + 5)
#define S6x36(i) S6x6(i), S6x6(i + 6), S6x6(i + 12), S6x6(i + 18), S6x6(i + 24), S6x6(i + 30)
const short tc8_rgb6[216][3] = { S6x36(0), S6x36(36), S6x36(72), S6x36(108), S6x36(144), S6x36(180) };

void tc8_init6(TC_YUV8 *t)
{
	/* (tc8_row's pen is 255 - the three parts, a byte: each part here
	   base - level x place, a byte, the bases 80 + 80 + 79 = 239, so the
	   pen is 16 + red x 36 + green x 6 + blue; the level (v x 5 + the
	   dither's threshold) >> 8, 0 to 5, 255 staying 5) */
	int k, c, v;
	static const int place[3] = { 36, 6, 1 }, base[3] = { 80, 80, 79 };
	memset(t, 0, sizeof *t);
	tc_yuv_sums(&t->s);
	for (k = 0; k < 16; k++)
		for (c = 0; c < 3; c++)
			for (v = 0; v < 256; v++)
				t->lv[k][c][v] = (uint8_t) (base[c] - ((v * 5 + bayer[k] * 16 + 8) >> 8) * place[c]);
}

void tc8_row(const TC_YUV8 *t, int line, const uint8_t *y, const uint8_t *u, const uint8_t *v, uint8_t *dst, long n)
{
	const TC_YUV *s = &t->s;
	const uint8_t *clip = s->clip + 384;
	int row = (line & 3) * 4;
	long i;
	for (i = 0; i < n; i++) {
		int cu = u[i >> 1], cv = v[i >> 1], yy = s->y[y[i]], k = row + (int) (i & 3);
		int r = clip[(yy + s->rv[cv]) >> 6], g = clip[(yy - s->gu[cu] - s->gv[cv]) >> 6], b = clip[(yy + s->bu[cu]) >> 6];
		dst[i] = (uint8_t) (255 - (t->lv[k][0][r] + t->lv[k][1][g] + t->lv[k][2][b]));
	}
}

void tc8_planes(const uint8_t *pens, uint8_t *dst, long groups)
{
	long gi;
	int p, i;
	for (gi = 0; gi < groups; gi++, pens += 16, dst += 16)
		for (p = 0; p < 8; p++) {
			unsigned w = 0;
			for (i = 0; i < 16; i++)
				w |= (unsigned) ((pens[i] >> p) & 1) << (15 - i);
			dst[2 * p] = (uint8_t) (w >> 8);
			dst[2 * p + 1] = (uint8_t) w;
		}
}
