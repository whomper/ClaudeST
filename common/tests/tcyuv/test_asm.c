/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * test_asm.c - ui/tcyuv_s.S against tcyuv.c's C, byte for byte, under
 * QEMU (a 68060, a 68040, the ColdFire; and the 68000's C with the 68020's
 * assembly, as a program's 68000 build has them): each form tcyuv_s.S
 * makes (the Falcon's 5-6-5, 15 bits, 32 bits with alpha on top), rows of
 * every length from 1 to 300 (the C makes what's left past a multiple of
 * 4) on each of 4 lines (the dither's rows), from random Y, U and V over
 * all of 0 to 255 (past BT.601's own ranges: the clip's ends); the forms
 * in Intel's order and of 3 bytes are left to the C (run 0). A Linux
 * program with no C library (tests/coldfire's rt.S and libc.c).
 */
#include <stdint.h>
#include "rt.h"
#include "tcyuv.h"

/* tcyuv.c's CPU check: a 68020 or better here */
long get_cookie(long id)
{
	return id == 0x5F435055L ? 60 : 0;
}

static int fails, checks;
static void check(int ok, const char *what)
{
	checks++;
	if (!ok) {
		fails++;
		out("FAIL ");
		out(what);
		out("\n");
	}
}

static unsigned long seed = 12345;
static unsigned rnd(void)
{
	seed = seed * 1103515245UL + 12345UL;
	return (unsigned)(seed >> 16) & 0x7fff;
}

/* a vq_scrninfo answer (tests/tcyuv's): each colour's bits from its lowest place */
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
	int intel, run;		/* the run tcyuv_s.S takes: 2, 4, or 0 (the C's alone) */
} FORM;

static uint8_t y[300], u[150], v[150], a[300 * 4 + 8], c[300 * 4 + 8];

static void one(const FORM *fm, int falcon)
{
	static TC_FORM f;
	static TC_YUV t;
	static short info[272];
	int n, line, i, same = 1;
	if (falcon) {
		check(tc_form(&f, 16, 0), fm->name);	/* (tcpix's own Falcon, no VDI's answer) */
	} else {
		info_of(info, fm->planes, fm->at, fm->n, fm->intel);
		check(tc_form(&f, fm->planes, info), fm->name);
	}
	tc_yuv_init(&t, &f);
	check(t.run == fm->run, "the run chosen for the form");
	if (!t.run)
		return;
	for (n = 1; n <= 300 && same; n++)
		for (line = 0; line < 4 && same; line++) {
			for (i = 0; i < n; i++)
				y[i] = (uint8_t) rnd();
			for (i = 0; i < (n + 1) / 2; i++)
				u[i] = (uint8_t) rnd(), v[i] = (uint8_t) rnd();
			memset(a, 0x5a, sizeof a);
			memset(c, 0x5a, sizeof c);
			tc_yuv_row(&t, line, y, u, v, a, n);
			t.run = 0;
			tc_yuv_row(&t, line, y, u, v, c, n);
			t.run = (short) fm->run;
			same = !memcmp(a, c, sizeof a);	/* (the bytes after the row too: none written) */
			if (!same) {
				out("  first apart at length ");
				out_num((unsigned long) n);
				out(", line ");
				out_num((unsigned long) line);
				out("\n");
			}
		}
	out(same ? "ok   " : "FAIL ");
	out(fm->name);
	out(": tcyuv_s.S's rows the C's, lengths 1 to 300, 4 lines\n");
	check(same, fm->name);
}

int main(void)
{
	static const FORM forms[] = {
		{ "the Falcon's 5-6-5 (tcpix's own)", 16, { 0 }, { 0 }, 0, 2 },
		{ "16 bits, 5-6-5 from the VDI", 16, { 11, 5, 0, 0 }, { 5, 6, 5, 0 }, 0, 2 },
		{ "15 bits (a card's 5-5-5)", 15, { 10, 5, 0, 0 }, { 5, 5, 5, 0 }, 0, 2 },
		{ "32 bits, alpha on top", 32, { 16, 8, 0, 24 }, { 8, 8, 8, 8 }, 0, 4 },
		{ "32 bits, no alpha", 32, { 16, 8, 0, 0 }, { 8, 8, 8, 0 }, 0, 4 },
		{ "16 bits in Intel's order: the C's", 16, { 11, 5, 0, 0 }, { 5, 6, 5, 0 }, 1, 0 },
		{ "32 bits in Intel's order: the C's", 32, { 8, 16, 24, 0 }, { 8, 8, 8, 8 }, 1, 0 },
		{ "24 bits: the C's", 24, { 16, 8, 0, 0 }, { 8, 8, 8, 0 }, 0, 0 },
	};
	int i;
	for (i = 0; i < (int) (sizeof forms / sizeof forms[0]); i++)
		one(&forms[i], i == 0);
	out("tcyuv_s: ");
	out_num((unsigned long) checks);
	out(" checks, ");
	out_num((unsigned long) fails);
	out(" failed\n");
	return fails != 0;
}
