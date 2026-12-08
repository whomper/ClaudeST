/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * test_scrfmt.c - src/scrfmt.c: 5-6-5 pixels in the true colour formats a
 * screen may keep, as NVDI's vq_scrninfo describes them and by the
 * defaults, against each format worked out here bit by bit.
 */
#include <stdio.h>
#include <string.h>
#include "scrfmt.h"

static int bad;

/* NVDI's answer: packed pixels, true colour, the bits' places from lo */
static void info(short *in, int planes, int swap, int rb, int r0, int gb, int g0, int bb, int b0)
{
	int i;
	memset(in, 0xff, 272 * sizeof(short));
	in[0] = 2;
	in[1] = 2;
	in[2] = (short)planes;
	in[8] = (short)rb;
	in[9] = (short)gb;
	in[10] = (short)bb;
	in[14] = swap ? 0x80 : 0;
	for (i = 0; i < rb; i++)
		in[16 + i] = (short)(r0 + i);
	for (i = 0; i < gb; i++)
		in[32 + i] = (short)(g0 + i);
	for (i = 0; i < bb; i++)
		in[48 + i] = (short)(b0 + i);
}

static void check(const char *name, int planes, const short *in, int bytes, int swap, int r0, int rb, int g0, int gb,
		  int b0, int bb)
{
	SCRFMT f;
	unsigned short src[4] = { 0xffff, 0x0000, 0xf800, 0x07e0 | 0x0010 };
	unsigned char out[16], want[16];
	int i, k;
	if (!scrfmt_set(&f, planes, in)) {
		printf("FAIL %s: not taken\n", name);
		bad++;
		return;
	}
	if (f.bytes != bytes) {
		printf("FAIL %s: %d bytes, not %d\n", name, f.bytes, bytes);
		bad++;
		return;
	}
	scrfmt_row(&f, src, 4, out);
	for (k = 0; k < 4; k++) {
		unsigned s = src[k], r = (s >> 11) & 31, g = (s >> 5) & 63, b = s & 31;
		unsigned r8 = r << 3 | r >> 2, g8 = g << 2 | g >> 4, b8 = b << 3 | b >> 2;
		unsigned long px = ((unsigned long)(r8 >> (8 - rb)) << r0) | ((unsigned long)(g8 >> (8 - gb)) << g0) |
				   ((unsigned long)(b8 >> (8 - bb)) << b0);
		for (i = 0; i < bytes; i++) {
			int sh = swap ? 8 * i : 8 * (bytes - 1 - i);
			want[k * bytes + i] = (unsigned char)(px >> sh);
		}
	}
	if (memcmp(out, want, (size_t)(4 * bytes))) {
		printf("FAIL %s:", name);
		for (i = 0; i < 4 * bytes; i++)
			printf(" %02x/%02x", out[i], want[i]);
		printf("\n");
		bad++;
	} else
		printf("ok   %s (%s)\n", name, f.from);
}

int main(void)
{
	short in[272];
	SCRFMT f;
	check("Falcon 16 bits, no VDI answer", 16, 0, 2, 0, 11, 5, 5, 6, 0, 5);
	check("24 bits R G B, no VDI answer", 24, 0, 3, 0, 16, 8, 8, 8, 0, 8);
	check("32 bits x R G B, no VDI answer", 32, 0, 4, 0, 16, 8, 8, 8, 0, 8);
	check("15 bits x R G B, no VDI answer", 15, 0, 2, 0, 10, 5, 5, 5, 0, 5);
	info(in, 16, 0, 5, 11, 6, 5, 5, 0);
	check("NVDI: Falcon 5-6-5", 16, in, 2, 0, 11, 5, 5, 6, 0, 5);
	info(in, 16, 1, 5, 11, 6, 5, 5, 0);
	check("NVDI: 5-6-5 in Intel's order", 16, in, 2, 1, 11, 5, 5, 6, 0, 5);
	info(in, 16, 0, 5, 10, 5, 5, 5, 0);
	check("NVDI: 15 bits in 16 planes", 16, in, 2, 0, 10, 5, 5, 5, 0, 5);
	info(in, 32, 0, 8, 8, 8, 16, 8, 24);
	check("NVDI: 32 bits B G R x", 32, in, 4, 0, 8, 8, 16, 8, 24, 8);
	info(in, 32, 1, 8, 16, 8, 8, 8, 0);
	check("NVDI: 32 bits in Intel's order", 32, in, 4, 1, 16, 8, 8, 8, 0, 8);
	info(in, 24, 0, 8, 0, 8, 8, 8, 16);
	check("NVDI: 24 bits B G R", 24, in, 3, 0, 0, 8, 8, 8, 16, 8);
	/* a bad answer: its defaults */
	info(in, 32, 0, 8, 40, 8, 8, 8, 0);
	check("NVDI's answer out of range: the default", 32, in, 4, 0, 16, 8, 8, 8, 0, 8);
	if (scrfmt_set(&f, 8, 0) || scrfmt_set(&f, 4, 0)) {
		printf("FAIL 8 or fewer planes taken for true colour\n");
		bad++;
	} else
		printf("ok   8 and 4 planes: not true colour\n");
	return bad != 0;
}
