/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * tcyuv.h - a video's pictures made a true-colour screen's form: YUV 4:2:0
 * as H.264 gives it (VDEC.OVL, src/vdec.h: BT.601, Y 16 to 235, U and V 16
 * to 240) straight into the pixels tcpix.h's TC_FORM describes (15, 16, 24
 * or 32 bits, either byte order), a row at a time, with no RGB picture
 * between (EVideo's Direct, decided 8 Dec 2026). Fifteen and sixteen bits
 * are dithered (an ordered 4x4, the family's: a picture's gradients don't
 * band); 24 and 32 bits take each colour's 8. tcpix.c's code is EWeb's as
 * it was: this is a file of its own beside it (tests/tcyuv). On a 68020 or
 * better and the ColdFire, the screens of 2 and 4 bytes a pixel in
 * Motorola's order are made by tcyuv_s.S, the same bytes (tests/tcyuv); a
 * program built with TC_NO_ASM has the C alone.
 */
#ifndef TCYUV_H
#define TCYUV_H

#include <stdint.h>
#include "tcpix.h"

typedef struct {
	const TC_FORM *f;
	int16_t y[256];		/* 255/219 (Y - 16), in 64ths, and half a 64th's step */
	int16_t rv[256];	/* 1.596 (V - 128), in 64ths */
	int16_t gu[256];	/* 0.392 (U - 128) */
	int16_t gv[256];	/* 0.813 (V - 128) */
	int16_t bu[256];	/* 2.017 (U - 128) */
	uint8_t clip[1024];	/* a sum in 64ths, >> 6, from -384: 0 to 255 */
	/* each colour's 8 bits, and up to 31 more from the dither, at the
	   screen's places (its top bits; past 255 as 255) */
	uint32_t r[288], g[288], b[288];
	uint8_t dr[16], dg[16], db[16];	/* the dither's add, by (row & 3) * 4 + (column & 3) */
	short run;		/* tcyuv_s.S's for this form: 2 or 4 (its bytes a pixel), 0 the C alone */
} TC_YUV;

/* the tables for the screen f (tc_form's, kept by the caller as long as t is) */
void tc_yuv_init(TC_YUV *t, const TC_FORM *f);
/* the sums' tables alone (y, rv, gu, gv, bu, clip): tcyuv8.c's, for the pens */
void tc_yuv_sums(TC_YUV *t);

/* n pixels of a picture's row (line: its number from the top, the
   dither's row) made the screen's form at dst; y the row's luma, u and v
   its chroma (n / 2 of each, rounded up: 4:2:0's, a pair of rows' each) */
void tc_yuv_row(const TC_YUV *t, int line, const uint8_t *y, const uint8_t *u, const uint8_t *v, uint8_t *dst, long n);

#endif
