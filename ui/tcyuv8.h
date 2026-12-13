/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * tcyuv8.h - a video's pictures in the family's 64 picture pens (192-255,
 * picpens.h; the guidelines 5.2) on a 256-colour screen: YUV 4:2:0 as
 * tcyuv.h takes it, through the same BT.601 sums, each colour dithered
 * (the family's ordered 4x4) to one of 4 levels, the pen the cube's
 * colour of the three (EVideo's Direct on f6 and c8 screens, decided 8
 * Dec 2026). Pen 255 is black: TOS's VDI shows hardware register 255 as
 * its pen 1 and it can't be set (DESIGN.md 3.5), so the cube runs from
 * white in 192 to black in 255. A row of pens is a card's packed 8 bits
 * (c8) as it is, or is made a Falcon's 8 interleaved planes (f6) by
 * tc8_planes. tests/tcyuv8.
 */
#ifndef TCYUV8_H
#define TCYUV8_H

#include <stdint.h>
#include "tcyuv.h"

/* the cube's 64 colours, VDI's 0-1000, for picpens_take(vdi, 64, tc8_rgb):
   [i] is pen 192 + i; its levels 0, 333, 666, 1000; [63] black */
extern const short tc8_rgb[64][3];

typedef struct {
	TC_YUV s;		/* tcyuv's sums (tc_yuv_sums: its y, rv, gu, gv, bu, clip) */
	/* each colour's part of 255 - pen, by the dither's (row & 3) * 4 +
	   (column & 3) and the colour's 8 bits: its level (0 to 3) at its
	   place, red's times 16, green's times 4, blue's as it is */
	uint8_t lv[16][3][256];
} TC_YUV8;

void tc8_init(TC_YUV8 *t);

/* the same, for a picture holding the screen's registers 16 to 231 (its
   colours set by the hardware's index while the program is on top,
   GEM's 0-15 and 255 left as they are: EVideo's 256 colours, decided 10
   Dec 2026): a cube of 6 levels a colour, 216 colours, tc8_row's pen 16
   + red's level x 36 + green's x 6 + blue's. tc8_row and tc8_planes
   unchanged (its tables' parts wrap a byte to it) */
void tc8_init6(TC_YUV8 *t);
/* the cube of 6's colours, VDI's 0-1000: [i] is register 16 + i; its
   levels 0, 200, 400, 600, 800, 1000; [0] black, [215] white */
extern const short tc8_rgb6[216][3];

/* n pixels of a picture's row (line: its number from the top, the
   dither's row) made pens (192 to 255; tc8_init6's 16 to 231) at dst, a byte each; y, u and v as
   tc_yuv_row's */
void tc8_row(const TC_YUV8 *t, int line, const uint8_t *y, const uint8_t *u, const uint8_t *v, uint8_t *dst, long n);

/* groups x 16 pens made a Falcon's 8 interleaved planes: each 16 a group
   of 8 words, plane 0 first, the leftmost pixel in each word's top bit */
void tc8_planes(const uint8_t *pens, uint8_t *dst, long groups);

#endif
