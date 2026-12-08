/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * scrfmt.c - a picture's pixels in a true colour screen's own format
 * (scrfmt.h).
 *
 * vq_scrninfo's words (NVDI's VDI; TOS's and EmuTOS's don't answer it):
 *   [0] 2 packed pixels, [1] 2 a true colour screen (no pens to set),
 *   [2] the planes, [8] [9] [10] the bits of red, green and blue,
 *   [14] bit 7: the pixel's bytes in Intel's order (a PC graphics card's
 *   16 bits), [16..] red's bit numbers in the pixel, its lowest first,
 *   [32..] green's, [48..] blue's (-1 a bit not there).
 * A pixel is then three table look-ups: each channel's 5 or 6 bits made 8
 * (the top bits again below) and its top bits put where the screen keeps
 * them, worked out once when the format is set.
 */
#include <string.h>
#include "scrfmt.h"

static unsigned long place(int v8, int nb, const short *pos)
{
	unsigned long t, px = 0;
	int i;
	if (nb <= 0)
		return 0;
	t = nb <= 8 ? (unsigned long)v8 >> (8 - nb) : ((unsigned long)v8 << (nb - 8)) | ((unsigned long)v8 >> (16 - nb));
	for (i = 0; i < nb && i < 16; i++)
		if ((t >> i) & 1)
			px |= 1UL << pos[i];
	return px;
}

static void tables(SCRFMT *f, const short *rp, const short *gp, const short *bp)
{
	int v;
	for (v = 0; v < 32; v++) {
		f->tr[v] = place(v << 3 | v >> 2, f->bits[0], rp);
		f->tb[v] = place(v << 3 | v >> 2, f->bits[2], bp);
	}
	for (v = 0; v < 64; v++)
		f->tg[v] = place(v << 2 | v >> 4, f->bits[1], gp);
}

/* the machine's own screen where the VDI doesn't say: the Falcon's 5-6-5;
   15 bits x R G B; 24 bits R G B; 32 bits x R G B (the FireBee's, a
   Raven's) */
static int fallback(SCRFMT *f, int planes)
{
	short rp[8], gp[8], bp[8];
	int i, r0, g0, b0, rb, gb, bb;
	switch (planes) {
	case 15: r0 = 10; g0 = 5; b0 = 0; rb = 5; gb = 5; bb = 5; f->bytes = 2; break;
	case 16: r0 = 11; g0 = 5; b0 = 0; rb = 5; gb = 6; bb = 5; f->bytes = 2; break;
	case 24: case 32: r0 = 16; g0 = 8; b0 = 0; rb = gb = bb = 8; f->bytes = (short)(planes / 8); break;
	default: return 0;
	}
	for (i = 0; i < 8; i++) {
		rp[i] = (short)(r0 + i);
		gp[i] = (short)(g0 + i);
		bp[i] = (short)(b0 + i);
	}
	f->bits[0] = (short)rb;
	f->bits[1] = (short)gb;
	f->bits[2] = (short)bb;
	f->swap = 0;
	f->from = "the machine's own";
	tables(f, rp, gp, bp);
	return 1;
}

static int from_vdi(SCRFMT *f, int planes, const short *in)
{
	int c, i, top = planes == 15 ? 16 : planes;
	if (in[0] != 2 || in[1] != 2 || in[2] != planes)
		return 0;
	for (c = 0; c < 3; c++) {
		if (in[8 + c] < 1 || in[8 + c] > 16)
			return 0;
		for (i = 0; i < in[8 + c]; i++)
			if (in[16 + 16 * c + i] < 0 || in[16 + 16 * c + i] >= top)
				return 0;
		f->bits[c] = in[8 + c];
	}
	f->bytes = (short)((top + 7) / 8);
	f->swap = (in[14] & 0x80) && f->bytes > 1;
	f->from = "the VDI's";
	tables(f, in + 16, in + 32, in + 48);
	return 1;
}

int scrfmt_set(SCRFMT *f, int planes, const short *info)
{
	static const unsigned short one = 1;
	memset(f, 0, sizeof(*f));
	f->planes = (short)planes;
	if (planes <= 8)
		return 0;
	if (!(info && from_vdi(f, planes, info)) && !fallback(f, planes))
		return 0;
	/* (the picture's own words as they are: the Falcon's 5-6-5 on a
	   machine whose words are big-endian, as an Atari's) */
	f->plain565 = f->bytes == 2 && !f->swap && !*(const unsigned char *)&one && f->tr[31] == 0xf800UL &&
		      f->tg[63] == 0x07e0UL && f->tb[31] == 0x001fUL && f->tr[1] == 0x0800UL && f->tg[1] == 0x0020UL &&
		      f->tb[1] == 0x0001UL;
	return 1;
}

void scrfmt_row(const SCRFMT *f, const unsigned short *src, int n, unsigned char *dst)
{
	int i;
	if (f->plain565) {
		memcpy(dst, src, (size_t)n * 2);
		return;
	}
	for (i = 0; i < n; i++) {
		unsigned short s = src[i];
		unsigned long px = f->tr[s >> 11] | f->tg[(s >> 5) & 63] | f->tb[s & 31];
		switch (f->bytes) {
		case 2:
			if (f->swap) {
				dst[0] = (unsigned char)px;
				dst[1] = (unsigned char)(px >> 8);
			} else {
				dst[0] = (unsigned char)(px >> 8);
				dst[1] = (unsigned char)px;
			}
			dst += 2;
			break;
		case 3:
			dst[0] = (unsigned char)(px >> 16);
			dst[1] = (unsigned char)(px >> 8);
			dst[2] = (unsigned char)px;
			dst += 3;
			break;
		default:
			if (f->swap) {
				dst[0] = (unsigned char)px;
				dst[1] = (unsigned char)(px >> 8);
				dst[2] = (unsigned char)(px >> 16);
				dst[3] = (unsigned char)(px >> 24);
			} else {
				dst[0] = (unsigned char)(px >> 24);
				dst[1] = (unsigned char)(px >> 16);
				dst[2] = (unsigned char)(px >> 8);
				dst[3] = (unsigned char)px;
			}
			dst += 4;
			break;
		}
	}
}
