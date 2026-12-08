/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * tcyuv.c - a video's pictures made a true-colour screen's form (tcyuv.h).
 *
 * BT.601 in 64ths: R = Y' + 1.596 V', G = Y' - 0.3918 U' - 0.813 V',
 * B = Y' + 2.0172 U', Y' = 255/219 (Y - 16), U' = U - 128, V' = V - 128;
 * each sum rounded and clipped to 0..255 through a table, then the screen's bits of it from
 * tcpix's own (f->r8 at 8 bits a colour; f->r, f->g, f->b, which take the
 * top 5 or 6, at 15 and 16), so every form tcpix knows is this one's too.
 * Where the screen keeps fewer than 8 bits of a colour, an ordered 4x4
 * dither adds up to one step of it before its top bits are taken.
 */
#include <stddef.h>
#include <string.h>
#include "tcyuv.h"

#if defined(__m68k__) && !defined(TC_NO_ASM)
#define TC_ASM 1
#include "tos.h"
/* tcyuv_s.S: n pixels, a multiple of 4, of a form of 2 or 4 bytes in Motorola's order */
void tc_yuv_run2(const TC_YUV *t, int line, const uint8_t *y, const uint8_t *u, const uint8_t *v, uint8_t *dst, long n);
void tc_yuv_run4(const TC_YUV *t, int line, const uint8_t *y, const uint8_t *u, const uint8_t *v, uint8_t *dst, long n);
/* (the places tcyuv_s.S takes the tables from) */
_Static_assert(offsetof(TC_YUV, y) == 4 && offsetof(TC_YUV, rv) == 516 && offsetof(TC_YUV, gu) == 1028 &&
	       offsetof(TC_YUV, gv) == 1540 && offsetof(TC_YUV, bu) == 2052 && offsetof(TC_YUV, clip) == 2564 &&
	       offsetof(TC_YUV, r) == 3588 && offsetof(TC_YUV, g) == 4740 && offsetof(TC_YUV, b) == 5892 &&
	       offsetof(TC_YUV, dr) == 7044 && offsetof(TC_YUV, dg) == 7060 && offsetof(TC_YUV, db) == 7076 &&
	       offsetof(TC_FORM, fill) == 524, "tcyuv_s.S's places");

/* a 68020 or better, or the ColdFire: tcyuv_s.S's instructions */
static int asm_cpu(void)
{
#ifdef __mcoldfire__
	return 1;
#else
	return get_cookie(0x5F435055L) >= 20;	/* '_CPU' */
#endif
}
#endif

/* the 4x4 ordered thresholds, 0 to 15 (Bayer's) */
static const uint8_t bayer[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };

/* k ten-thousandths of v, in 64ths, to the nearest (integers only: a
   68000's program has no FPU, and libgcc's soft doubles aren't for TOS) */
static int16_t q64(long k, int v)
{
	long x = k * v * 64;
	return (int16_t) (x < 0 ? -((-x + 5000) / 10000) : (x + 5000) / 10000);
}

void tc_yuv_sums(TC_YUV *t)
{
	int i;
	for (i = 0; i < 256; i++) {
		/* (Y's with half of a 64th's step: each sum >> 6 then rounds) */
		t->y[i] = (int16_t) (q64(11644, i - 16) + 32);
		t->rv[i] = q64(15960, i - 128);
		t->gu[i] = q64(3918, i - 128);
		t->gv[i] = q64(8130, i - 128);
		t->bu[i] = q64(20172, i - 128);
	}
	for (i = 0; i < 1024; i++)
		t->clip[i] = (uint8_t) (i < 384 ? 0 : i > 384 + 255 ? 255 : i - 384);
}

void tc_yuv_init(TC_YUV *t, const TC_FORM *f)
{
	int i, c, kept[3];
	memset(t, 0, sizeof *t);
	t->f = f;
	tc_yuv_sums(t);
	for (c = 0; c < 3; c++)
		kept[c] = f->bits[c] < 8 ? f->bits[c] : 8;
	for (i = 0; i < 288; i++) {
		int v = i > 255 ? 255 : i;
#ifndef TC_NO_DEEP
		if (f->deep) {
			t->r[i] = f->r8[v];
			t->g[i] = f->g8[v];
			t->b[i] = f->b8[v];
			continue;
		}
#endif
		/* (tcpix's 5-6-5 tables take a 5 or 6-bit value and keep its top bits) */
		t->r[i] = f->r[v >> 3];
		t->g[i] = f->g[v >> 2];
		t->b[i] = f->b[v >> 3];
	}
	for (i = 0; i < 16; i++) {
		/* up to one step of what the screen keeps: (step - 1) * threshold / 15 */
		t->dr[i] = (uint8_t) (((1 << (8 - kept[0])) - 1) * bayer[i] / 15);
		t->dg[i] = (uint8_t) (((1 << (8 - kept[1])) - 1) * bayer[i] / 15);
		t->db[i] = (uint8_t) (((1 << (8 - kept[2])) - 1) * bayer[i] / 15);
	}
#ifndef TC_NO_DEEP
	if (f->deep)
		for (i = 0; i < 16; i++)
			t->dr[i] = t->dg[i] = t->db[i] = 0;
#endif
#ifdef TC_ASM
	if (!f->intel && ((f->bytes == 2 && !f->fill) || f->bytes == 4) && asm_cpu())
		t->run = f->bytes;
#endif
}

static void put(const TC_FORM *f, uint8_t *dst, uint32_t px)
{
	switch (f->bytes) {
	case 2:
		if (f->intel) {
			dst[0] = (uint8_t) px;
			dst[1] = (uint8_t) (px >> 8);
		} else {
			dst[0] = (uint8_t) (px >> 8);
			dst[1] = (uint8_t) px;
		}
		break;
	case 3:
		if (f->intel) {
			dst[0] = (uint8_t) px;
			dst[1] = (uint8_t) (px >> 8);
			dst[2] = (uint8_t) (px >> 16);
		} else {
			dst[0] = (uint8_t) (px >> 16);
			dst[1] = (uint8_t) (px >> 8);
			dst[2] = (uint8_t) px;
		}
		break;
	default:
		if (f->intel) {
			dst[0] = (uint8_t) px;
			dst[1] = (uint8_t) (px >> 8);
			dst[2] = (uint8_t) (px >> 16);
			dst[3] = (uint8_t) (px >> 24);
		} else {
			dst[0] = (uint8_t) (px >> 24);
			dst[1] = (uint8_t) (px >> 16);
			dst[2] = (uint8_t) (px >> 8);
			dst[3] = (uint8_t) px;
		}
		break;
	}
}

void tc_yuv_row(const TC_YUV *t, int line, const uint8_t *y, const uint8_t *u, const uint8_t *v, uint8_t *dst, long n)
{
	const TC_FORM *f = t->f;
	const uint8_t *dr = t->dr + (line & 3) * 4, *dg = t->dg + (line & 3) * 4, *db = t->db + (line & 3) * 4;
	const uint8_t *clip = t->clip + 384;
	int bytes = f->bytes;
	long i = 0;
#ifdef TC_ASM
	if (t->run && n >= 4) {
		/* (four at a time in tcyuv_s.S, the rest here) */
		i = n & ~3L;
		(t->run == 2 ? tc_yuv_run2 : tc_yuv_run4)(t, line, y, u, v, dst, i);
		dst += i * bytes;
	}
#endif
	for (; i < n; i++) {
		int cu = u[i >> 1], cv = v[i >> 1], yy = t->y[y[i]], k = (int) (i & 3);
		int r = clip[(yy + t->rv[cv]) >> 6], g = clip[(yy - t->gu[cu] - t->gv[cv]) >> 6], b = clip[(yy + t->bu[cu]) >> 6];
		put(f, dst, t->r[r + dr[k]] | t->g[g + dg[k]] | t->b[b + db[k]] | f->fill);
		dst += bytes;
	}
}
