/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * test_qrdraw.c - ui/qrdraw.c against a stand-in for gemui.h's fill that
 * records the rectangles: a hand-made code at scale 2 (the ground with its
 * quiet zone first, then each run of dark modules as one fill, in order),
 * the same on ST medium (modules twice as wide), a real code from qr.c
 * painted from the fills into pixels and compared with its modules (the
 * quiet zone white, no two fills in a row touching), and qr_scale_for.
 */
#include <stdio.h>
#include <string.h>
#include "gemui.h"
#include "qr.h"
#include "qrdraw.h"

short gl_hchar = 16;

#define MAXF 4000
static struct {
	GRECT r;
	short pen;
} fills[MAXF];
static int nfills;

void fill(GRECT *r, short color)
{
	if (nfills < MAXF) {
		fills[nfills].r = *r;
		fills[nfills].pen = color;
	}
	nfills++;
}

static int bad;

static void check(int ok, const char *what)
{
	if (!ok) {
		printf("FAIL %s\n", what);
		bad++;
	}
}

static int is(int i, short x, short y, short w, short h, short pen)
{
	return i < nfills && fills[i].r.x == x && fills[i].r.y == y && fills[i].r.w == w && fills[i].r.h == h &&
	       fills[i].pen == pen;
}

static void dark(unsigned char *m, int x, int y)
{
	m[y * QR_ROW + (x >> 3)] |= (unsigned char)(0x80 >> (x & 7));
}

/* a 21 x 21 "code": row 0 dark at 0-2, 5, 7-9 (across a byte) and 19-20; row 20 all dark */
static void handmade(unsigned char *m)
{
	int x;
	memset(m, 0, QR_BUF);
	dark(m, 0, 0), dark(m, 1, 0), dark(m, 2, 0), dark(m, 5, 0);
	dark(m, 7, 0), dark(m, 8, 0), dark(m, 9, 0), dark(m, 19, 0), dark(m, 20, 0);
	for (x = 0; x < 21; x++)
		dark(m, x, 20);
}

static unsigned char px[1000][200];

int main(void)
{
	static unsigned char m[QR_BUF];
	short w, h;
	int i, x, y, size;

	/* scale 2 on square pixels: (10, 20), 29 modules a side with the quiet zone */
	handmade(m);
	gl_hchar = 16;
	nfills = 0;
	qr_draw(m, 21, 10, 20, 2);
	check(nfills == 6, "hand-made: 6 fills");
	check(is(0, 10, 20, 58, 58, 0), "hand-made: the ground, quiet zone and all, in pen 0");
	check(is(1, 18, 28, 6, 2, 1), "hand-made: modules 0-2 of row 0 as one fill");
	check(is(2, 28, 28, 2, 2, 1), "hand-made: module 5 of row 0");
	check(is(3, 32, 28, 6, 2, 1), "hand-made: modules 7-9 (across a byte) as one fill");
	check(is(4, 56, 28, 4, 2, 1), "hand-made: modules 19-20, the row's end");
	check(is(5, 18, 68, 42, 2, 1), "hand-made: row 20, all dark, one fill");
	qr_extent(21, 2, &w, &h);
	check(w == 58 && h == 58, "qr_extent 21 at 2: 58 x 58");

	/* ST medium: twice as wide */
	gl_hchar = 8;
	nfills = 0;
	qr_draw(m, 21, 0, 0, 2);
	check(nfills == 6, "ST medium: 6 fills");
	check(is(0, 0, 0, 116, 58, 0), "ST medium: the ground 116 x 58");
	check(is(1, 16, 8, 12, 2, 1), "ST medium: modules 0-2 of row 0, 12 wide");
	check(is(5, 16, 48, 84, 2, 1), "ST medium: row 20");
	qr_extent(21, 2, &w, &h);
	check(w == 116 && h == 58, "qr_extent 21 at 2 on ST medium: 116 x 58");

	/* nothing drawn for a size or scale out of range */
	nfills = 0;
	qr_draw(m, 0, 0, 0, 2);
	qr_draw(m, QR_MAX_SIZE + 1, 0, 0, 2);
	qr_draw(m, 21, 0, 0, 0);
	check(nfills == 0, "no fill for a size or scale out of range");

	/* a real code, at scale 3 on both screens: the fills painted, the same as the modules */
	{
		static const char tok[] = "tg://login?token=AQAAAABnZXRfcXJfY29kZV9mb3JfdGhlX2F0YXJpX2ZhbWlseQ";
		int pass;
		check(qr_encode((const unsigned char *)tok, (int)strlen(tok), m, &size) == 0, "the token encoded");
		for (pass = 0; pass < 2; pass++) {
			short sc = 3, mw = pass ? 6 : 3, ox = 5, oy = 7;
			int runs = 0, dk = 0, lastrow = -1;
			gl_hchar = pass ? 8 : 16;
			nfills = 0;
			memset(px, 9, sizeof px);
			qr_draw(m, size, ox, oy, sc);
			check(nfills < MAXF, "fills recorded");
			check(fills[0].pen == 0 && fills[0].r.x == ox && fills[0].r.y == oy &&
			      fills[0].r.w == (size + 8) * mw && fills[0].r.h == (size + 8) * sc, "the ground first");
			for (i = 0; i < nfills && i < MAXF; i++) {
				GRECT *r = &fills[i].r;
				for (y = r->y; y < r->y + r->h; y++)
					for (x = r->x; x < r->x + r->w; x++)
						px[x][y] = (unsigned char)fills[i].pen;
				if (i) {
					check(fills[i].pen == 1 && r->h == sc, "a dark fill, a module high");
					/* merged: the next fill in the same row starts past a light module */
					if (i + 1 < nfills && fills[i + 1].r.y == r->y)
						check(fills[i + 1].r.x >= r->x + r->w + mw, "runs merged");
					check(r->y >= lastrow, "rows in order");
					lastrow = r->y;
					runs++;
				}
			}
			for (y = 0; y < (size + 8) * sc; y++)
				for (x = 0; x < (size + 8) * mw; x++) {
					int mx = x / mw - 4, my = y / sc - 4, want = qr_module(m, size, mx, my);
					if (px[ox + x][oy + y] != want) {
						check(0, "a pixel not its module's pen (or the quiet zone's)");
						y = 9999;
						break;
					}
				}
			/* nothing outside the ground */
			for (y = 0; y < 200 && dk == 0; y++)
				for (x = 0; x < 1000; x++)
					if (px[x][y] != 9 && (x < ox || y < oy || x >= ox + (size + 8) * mw || y >= oy + (size + 8) * sc))
						dk = 1;
			check(!dk, "nothing drawn outside the code's ground");
			printf("ok   a %d x %d code at scale 3%s: %d fills (the ground and %d runs)\n", size, size,
			       pass ? " on ST medium" : "", nfills, runs);
		}
	}

	/* qr_scale_for: 21 modules, 29 with the quiet zone */
	gl_hchar = 16;
	check(qr_scale_for(21, 640, 400) == 13, "21 in 640 x 400: 13");
	check(qr_scale_for(21, 29, 29) == 1, "21 in 29 x 29: 1");
	check(qr_scale_for(21, 28, 400) == 0, "21 in 28 wide: 0");
	check(qr_scale_for(57, 640, 400) == 6, "57 in 640 x 400: 6");
	gl_hchar = 8;
	check(qr_scale_for(21, 640, 200) == 6, "21 in 640 x 200 on ST medium: 6");
	check(qr_scale_for(21, 116, 400) == 2, "21 in 116 wide on ST medium: 2");
	check(qr_scale_for(57, 640, 180) == 2, "57 in 640 x 180 on ST medium: 2");
	check(qr_scale_for(0, 640, 400) == 0, "no code: 0");

	if (!bad)
		printf("ok   qr_draw: the ground and quiet zone in pen 0, each run of dark modules one fill in pen 1, "
		       "twice as wide on ST medium; qr_extent; qr_scale_for\n");
	return bad != 0;
}
