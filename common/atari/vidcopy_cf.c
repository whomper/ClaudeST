/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * vidcopy_cf.c - vid_frame and vid_frame6 (vidcopy.h) for the ColdFire,
 * whose instruction set vidcopy.S's 68000 code doesn't assemble for
 * (dbra, word arithmetic on data registers, a word index): the same
 * frames, the same bytes on the screen, in C. Built for the 68000 too it
 * is empty: there vidcopy.S is the code, and under __mcoldfire__ that
 * file is empty in turn (mkfirebee.py builds a program's FireBee edition
 * from the same rules). Each run's data starts on an even byte and the
 * screen's rows are even, so a long at a time (the ColdFire's moves don't
 * need long alignment), a word for the odd one out.
 */
#ifdef __mcoldfire__
#include "vidcopy.h"

typedef unsigned short u16;
typedef unsigned long u32;

static void copy(const unsigned char *src, unsigned char *dst, u32 bytes)
{
	const u32 *s = (const u32 *)src;
	u32 *d = (u32 *)dst;
	u32 n = bytes >> 2;
	while (n--)
		*d++ = *s++;
	if (bytes & 2)
		*(u16 *)d = *(const u16 *)s;
}

const unsigned char *vid_frame(const unsigned char *src, unsigned char *row, long stride, long upr, long shift)
{
	u32 runs = *(const u16 *)src, x = 0;
	src += 2;
	while (runs--) {
		u32 n, bytes;
		x += *(const u16 *)src;
		while (x >= (u32)upr) {		/* past the row's end: the next rows */
			x -= (u32)upr;
			row += stride;
		}
		n = ((const u16 *)src)[1];
		src += 4;
		bytes = n << shift;
		copy(src, row + (x << shift), bytes);
		src += bytes;
		x += n;
	}
	return src;
}

const unsigned char *vid_frame6(const unsigned char *src, unsigned char *row, long stride, long upr)
{
	u32 runs = *(const u16 *)src, x = 0;
	src += 2;
	while (runs--) {
		u32 n;
		u32 *d;
		const u32 *s;
		x += *(const u16 *)src;
		while (x >= (u32)upr) {
			x -= (u32)upr;
			row += stride;
		}
		n = ((const u16 *)src)[1];
		src += 4;
		d = (u32 *)(row + (x << 4));
		s = (const u32 *)src;
		x += n;
		while (n--) {			/* six planes, then planes 6 and 7 all ones */
			d[0] = s[0];
			d[1] = s[1];
			d[2] = s[2];
			d[3] = 0xffffffffUL;
			d += 4;
			s += 3;
		}
		src = (const unsigned char *)s;
	}
	return src;
}
/* a codebook frame (vidcopy.h): each group a u16, the book's or its bytes */
const unsigned char *vid_frame_q(const unsigned char *src, unsigned char *row, long stride, long upr, long shift,
                                 unsigned char *book)
{
	u32 runs = *(const u16 *)src, x = 0, nl = 1UL << (shift - 2);
	src += 2;
	while (runs--) {
		u32 n, k;
		u32 *d;
		x += *(const u16 *)src;
		while (x >= (u32)upr) {
			x -= (u32)upr;
			row += stride;
		}
		n = ((const u16 *)src)[1];
		src += 4;
		d = (u32 *)(row + (x << shift));
		x += n;
		while (n--) {
			u32 e = *(const u16 *)src;
			src += 2;
			if (e & 0x8000) {
				u32 *b = (u32 *)(book + ((e & 0x7fff) << shift));
				const u32 *s = (const u32 *)src;
				for (k = 0; k < nl; k++)
					d[k] = b[k] = s[k];
				src += nl << 2;
			} else {
				const u32 *b = (const u32 *)(book + (e << shift));
				for (k = 0; k < nl; k++)
					d[k] = b[k];
			}
			d += nl;
		}
	}
	return src;
}

const unsigned char *vid_frame_q6(const unsigned char *src, unsigned char *row, long stride, long upr,
                                  unsigned char *book)
{
	u32 runs = *(const u16 *)src, x = 0;
	src += 2;
	while (runs--) {
		u32 n;
		u32 *d;
		x += *(const u16 *)src;
		while (x >= (u32)upr) {
			x -= (u32)upr;
			row += stride;
		}
		n = ((const u16 *)src)[1];
		src += 4;
		d = (u32 *)(row + (x << 4));
		x += n;
		while (n--) {
			u32 e = *(const u16 *)src;
			src += 2;
			if (e & 0x8000) {
				u32 *b = (u32 *)(book + ((e & 0x7fff) << 4));
				const u32 *s = (const u32 *)src;
				d[0] = b[0] = s[0];
				d[1] = b[1] = s[1];
				d[2] = b[2] = s[2];
				d[3] = b[3] = 0xffffffffUL;
				src += 12;
			} else {
				const u32 *b = (const u32 *)(book + (e << 4));
				d[0] = b[0];
				d[1] = b[1];
				d[2] = b[2];
				d[3] = b[3];
			}
			d += 4;
		}
	}
	return src;
}
#endif
