/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * ui/statbar.c on the build machine, against a stand-in screen: the words
 * fitted and cut, the cells a change draws, the ribbon's pixels, and the
 * bar drawn in steps the same as the bar drawn whole, each pixel written
 * once a step. make test
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gemui.h"
#include "text.h"
#include "offdraw.h"
#include "progbar.h"
#include "theme.h"
#include "statbar.h"

/* ---- the stand-in screen: a pen per pixel, letters as 1000 + the
   character over their whole cell, the ribbon as RIB ---- */
#define SW 640
#define SH 160
#define RIB 900
static short pix[SH][SW];
static unsigned char wr[SH][SW];	/* writes to each pixel since wr was cleared */
static short clip[4] = { 0, 0, SW - 1, SH - 1 };
static int off_on, off_piece[4];
static int fails, checks;

short vdi_h = 7, cw = 8, ch = 16, scr_w = SW, scr_h = SH, desk_x, desk_y, desk_w, desk_h, planes = 1;
short gl_wchar = 8, gl_hchar = 16;
short pen[THEME_MAX];
int colour;
static int cpu_wins, pushed, updates, mouse_off;
static short fill_col, wmode = 2, fill_int = 1, fill_style, fill_per = 1;

static void put(int x, int y, short p)
{
	if (x < clip[0] || x > clip[2] || y < clip[1] || y > clip[3] || x < 0 || y < 0 || x >= SW || y >= SH)
		return;
	pix[y][x] = p;
	if (!off_on)
		wr[y][x]++;
}

static void paint(int x1, int y1, int x2, int y2, short p)
{
	int x, y;
	for (y = y1; y <= y2; y++)
		for (x = x1; x <= x2; x++)
			put(x, y, p);
}

/* the VDI and text.c as statbar.c calls them */
void text_clip(short h, const short *r)
{
	(void) h;
	memcpy(clip, r, sizeof clip);
}
void text_noclip(short h)
{
	(void) h;
	clip[0] = clip[1] = 0;
	clip[2] = SW - 1;
	clip[3] = SH - 1;
}
static void letters(short x, short y, const char *s, long n, int trans)
{
	long i;
	for (i = 0; i < n; i++)
		if (!trans || s[i] != ' ')
			paint(x + i * gl_wchar, y, x + (i + 1) * gl_wchar - 1, y + gl_hchar - 1, (short) (1000 + (unsigned char) s[i]));
}
void text_plain(short h, short x, short y, const char *s, long n)
{
	(void) h;
	if (wmode != 1 || (x & 7)) {
		printf("FAIL text_plain at %d, mode %d\n", x, wmode);
		fails++;
	}
	letters(x, y, s, n, 0);
}
void text_n(short h, short x, short y, const char *s, long n)
{
	(void) h;
	letters(x, y, s, n, wmode == 2);
}
void scr_fill(short h, const short *p, short pn)
{
	(void) h;
	paint(p[0], p[1], p[2], p[3], pn);
}
int scr_cpu_wins(void)
{
	return cpu_wins;
}
void vswr_mode(short h, short m) { (void) h; wmode = m; }
void vsf_interior(short h, short s) { (void) h; fill_int = s; }
void vsf_perimeter(short h, short on) { (void) h; fill_per = on; }
void vsf_color(short h, short c) { (void) h; fill_col = c; }
void vsf_style(short h, short s) { (void) h; fill_style = s; }
void vqf_attributes(short h, short *a)
{
	(void) h;
	a[0] = fill_int;
	a[1] = fill_col;
	a[2] = fill_style;
	a[3] = wmode;
	a[4] = fill_per;
}
void vr_recfl(short h, const short *p)
{
	(void) h;
	paint(p[0], p[1], p[2], p[3], fill_col);
}
void vst_effects(short h, short fx) { (void) h; (void) fx; }
void vst_color(short h, short c) { (void) h; (void) c; }
void progbar_fill(short h, short x, short y, short w, short hh, short from, short to)
{
	short a = (short) ((long) w * from / PB_FULL), b = (short) ((long) w * to / PB_FULL);
	(void) h;
	if (a < b)
		paint(x + a, y, x + b - 1, y + hh - 1, RIB);
}
/* the system font's form: here each glyph's every row is its own
   character's code, so a pixel put by the raster copy says which letter
   it is; 0 where text_plain wouldn't go into the screen (NVDI) */
static int have_form, blits;
static unsigned char form[16 * 256];
const unsigned char *text_sys_form(short height)
{
	return have_form && height == gl_hchar ? form : 0;
}
static unsigned char ram[512];
void *st_ram(long n)
{
	return n <= (long) sizeof ram ? ram : 0;
}
/* vrt_cpyfm: no clip (the VDI's raster copies take none) */
void vrt_cpyfm(short h, short mode, const short *p, MFDB *src, MFDB *dst, const short *col)
{
	int x, y;
	short keep[4];
	(void) h;
	blits++;
	if (mode != 1 || src->fd_nplanes != 1 || dst->fd_addr || p[2] - p[0] != p[6] - p[4] || p[3] - p[1] != p[7] - p[5] ||
	    p[2] >= src->fd_w || p[3] >= src->fd_h || src->fd_wdwidth * 2 * src->fd_h > (int) sizeof ram) {
		printf("FAIL vrt_cpyfm's arguments\n");
		fails++;
		return;
	}
	memcpy(keep, clip, sizeof keep);
	clip[0] = clip[1] = 0;
	clip[2] = SW - 1;
	clip[3] = SH - 1;
	for (y = 0; y <= p[3] - p[1]; y++)
		for (x = 0; x <= p[2] - p[0]; x++) {
			int sx = p[0] + x, sy = p[1] + y;
			unsigned char c = ((unsigned char *) src->fd_addr)[sy * src->fd_wdwidth * 2 + sx / 8];
			put(p[4] + x, p[5] + y, c ? (short) (1000 + c) : col[1]);
		}
	(void) col;
	memcpy(clip, keep, sizeof keep);
}
void font_sys_push(void) { pushed++; }
void font_sys_pop(void) { pushed--; }

/* offdraw: what is drawn between off_begin and off_end lands at once,
   the piece written once */
static int off_ok;
int off_begin(short h, short x, short y, short w, short hh)
{
	(void) h;
	if (!off_ok || hh > OFF_ROWS)
		return 0;
	off_on = 1;
	off_piece[0] = x;
	off_piece[1] = y;
	off_piece[2] = x + w - 1;
	off_piece[3] = y + hh - 1;
	clip[0] = x;
	clip[1] = y;
	clip[2] = x + w - 1;
	clip[3] = y + hh - 1;
	return 1;
}
void off_end(void)
{
	int x, y;
	off_on = 0;
	for (y = off_piece[1]; y <= off_piece[3]; y++)
		for (x = off_piece[0]; x <= off_piece[2]; x++)
			wr[y][x]++;
}

/* the window's rectangle list */
static GRECT rects[4];
static int nrects, at_rect, passes;
short wind_update(short m) { updates += m ? 1 : -1; return 1; }
short graf_mouse(short n, void *f) { (void) f; mouse_off += n == M_OFF ? 1 : n == M_ON ? -1 : 0; return 1; }
short wind_get(short h, short f, short *a, short *b, short *c, short *d)
{
	(void) h;
	if (f == WF_FIRSTXYWH)
		at_rect = 0, passes++;
	if (at_rect < nrects) {
		*a = rects[at_rect].x;
		*b = rects[at_rect].y;
		*c = rects[at_rect].w;
		*d = rects[at_rect].h;
		at_rect++;
	} else
		*a = *b = *c = *d = 0;
	return 1;
}

static void expect(int ok, const char *what)
{
	checks++;
	if (!ok) {
		printf("FAIL %s\n", what);
		fails++;
	}
}

static void screen_clear(void)
{
	memset(pix, 0x55, sizeof pix);	/* (no pen: what isn't drawn shows) */
	memset(wr, 0, sizeof wr);
}

static void whole_rects(void)
{
	nrects = 1;
	rects[0].x = rects[0].y = 0;
	rects[0].w = SW;
	rects[0].h = SH;
}

/* the bar drawn whole, from nothing, with these words and ribbon */
static short ref[SH][SW];
static void reference(const STATBAR *as, const char *words, long done, long whole)
{
	STATBAR b;
	GRECT all = { 0, 0, SW, SH };
	short keep[SH][SW];
	memcpy(keep, pix, sizeof pix);
	memset(&b, 0, sizeof b);
	statbar_place(&b, -1, as->r.x, as->r.y, as->r.w);
	statbar_text(&b, words);
	statbar_progress(&b, done, whole);
	b.win = 3;
	screen_clear();
	statbar_draw(&b, &all);
	memcpy(ref, pix, sizeof pix);
	memcpy(pix, keep, sizeof pix);
	memset(wr, 0, sizeof wr);
}

static int bar_same(const STATBAR *sb)
{
	int x, y;
	for (y = sb->r.y; y < sb->r.y + sb->r.h; y++)
		for (x = sb->r.x; x < sb->r.x + sb->r.w; x++)
			if (pix[y][x] != ref[y][x]) {
				printf("  differs at %d,%d: %d, whole %d\n", x, y, pix[y][x], ref[y][x]);
				return 0;
			}
	return 1;
}

static int max_writes(void)
{
	int x, y, m = 0;
	for (y = 0; y < SH; y++)
		for (x = 0; x < SW; x++)
			if (wr[y][x] > m)
				m = wr[y][x];
	return m;
}

/* the pixels written lie in the box x1..x2, y1..y2 (and every one of them
   when all) */
static int writes_in(int x1, int y1, int x2, int y2, int all)
{
	int x, y;
	for (y = 0; y < SH; y++)
		for (x = 0; x < SW; x++) {
			int in = x >= x1 && x <= x2 && y >= y1 && y <= y2;
			if (wr[y][x] && !in) {
				printf("  written outside at %d,%d\n", x, y);
				return 0;
			}
			if (all && in && !wr[y][x]) {
				printf("  not written at %d,%d\n", x, y);
				return 0;
			}
		}
	return 1;
}

static void test_fit(void)
{
	char o[SB_CELLS + 1];
	expect(statbar_fit("Online", o, 10) == 6 && !strcmp(o, "Online    "), "short words padded");
	expect(statbar_fit("Signed in", o, 9) == 9 && !strcmp(o, "Signed in"), "words that just fit");
	expect(statbar_fit("Making this Atari's key", o, 15) == 11 && !strcmp(o, "Making this... "),
	       "cut at a space: the space dropped before the dots, the cells filled");
	expect(statbar_fit("Connecting to Telegram...", o, 12) == 9 && !strcmp(o, "Connectin..."), "cut in a word");
	expect(statbar_fit("abcdef", o, 3) == 3 && !strcmp(o, "abc"), "too few cells for the dots");
	expect(statbar_fit("", o, 4) == 0 && !strcmp(o, "    "), "no words");
	expect(statbar_fit("abc", o, 0) == 0 && !o[0], "no cells");
}

static void test_bar(short hchar, int nplanes, int cpu, int off, int formed)
{
	STATBAR sb;
	GRECT all = { 0, 0, SW, SH };
	char name[96];
	short g, ty, by, rr, x0;
	int i, once;

	gl_hchar = hchar;
	planes = (short) nplanes;
	pen[P_PANEL] = nplanes >= 4 ? 8 : 0;
	cpu_wins = cpu;
	off_ok = off;
	have_form = formed;
	blits = 0;
	g = statbar_ground();
	once = g && !off && !formed ? 2 : 1;	/* (on a colour on the screen: its ground, then the letters) */
	snprintf(name, sizeof name, "(8x%d, %d planes%s%s%s)", hchar, nplanes, cpu ? ", CPU fills" : "", off ? ", off the screen" : "",
		 formed ? ", raster copies" : "");
	expect(g == (nplanes >= 4 ? 8 : 0), "the ground: P_PANEL with 16 colours, else white");
	expect(statbar_height() == hchar + (hchar >= 16 ? 7 : 5), "the height: a line, the words, the ribbon");

	memset(&sb, 0, sizeof sb);
	statbar_place(&sb, 3, 13, 120, 400);
	statbar_text(&sb, "Starting...");	/* (before its first draw: kept) */
	whole_rects();
	screen_clear();
	statbar_draw(&sb, &all);
	ty = sb.r.y + 2;
	by = sb.r.y + sb.r.h - (hchar >= 16 ? 3 : 2);
	rr = hchar >= 16 ? 3 : 2;
	x0 = (13 + 8 + 7) & ~7;
	printf("%s\n", name);
	expect(sb.ncells == (13 + 400 - 8 - x0) / 8, "the cells: a cell in, a cell's margin at the right");
	expect(pix[sb.r.y][13] == 1 && pix[sb.r.y][412] == 1, "the line along its top");
	expect(pix[sb.r.y][12] == 0x5555 && pix[sb.r.y][413] == 0x5555, "nothing outside the bar");
	expect(pix[ty][x0] == 1000 + 'S' && pix[ty + hchar - 1][x0 + 8 * 10 + 7] == 1000 + '.', "the words, from a cell in, on a byte");
	expect(pix[ty][x0 - 1] == g && pix[ty + 1][13] == g && pix[sb.r.y + sb.r.h - 1][200] == g, "the ground round them");
	expect(pushed == 0 && fill_int == 1 && wmode == 2 && fill_per == 1, "the font and the fill as they were");
	reference(&sb, "Starting...", 0, 0);
	expect(bar_same(&sb), "drawn whole, as the reference");

	/* the words changed: only the cells that differ, each pixel once */
	statbar_text(&sb, "Sending the photo: 12 KB of 30 KB");
	reference(&sb, "Sending the photo: 12 KB of 30 KB", 0, 0);
	screen_clear();
	memcpy(pix, ref, sizeof pix);
	memset(wr, 0, sizeof wr);
	statbar_text(&sb, "Sending the photo: 13 KB of 30 KB");
	expect(max_writes() == once, "a change: each pixel written once");
	expect(writes_in(x0 + 20 * 8, ty, x0 + 21 * 8 - 1, ty + hchar - 1, 1), "a change: the one cell that changed");
	reference(&sb, "Sending the photo: 13 KB of 30 KB", 0, 0);
	expect(bar_same(&sb), "a change: as drawn whole");
	expect(updates == 0 && mouse_off == 0 && pushed == 0, "wind_update, the mouse and the font given back");

	memset(wr, 0, sizeof wr);
	statbar_text(&sb, "Sending the photo: 13 KB of 30 KB");
	expect(max_writes() == 0, "the same words draw nothing");

	/* the ribbon: its new part, each pixel once */
	for (i = 0; i < 3; i++) {
		static const long step[3][2] = { { 0, 300 }, { 300, 600 }, { 600, 200 } };
		long a = step[i][0], b = step[i][1];
		short xa = (short) (14 + (long) 398 * (a * PB_FULL / 1000) / PB_FULL);
		short xb = (short) (14 + (long) 398 * (b * PB_FULL / 1000) / PB_FULL);
		memset(wr, 0, sizeof wr);
		statbar_progress(&sb, b, 1000);
		expect(max_writes() == 1, "the ribbon: each pixel written once");
		if (b > a)
			expect(writes_in(xa, by, xb - 1, by + rr - 1, 1), "the ribbon grew: its new part alone");
		else
			expect(writes_in(xb, by, xa - 1, by + rr - 1, 1), "the ribbon shrank: the part it lost alone");
		reference(&sb, "Sending the photo: 13 KB of 30 KB", b, 1000);
		expect(bar_same(&sb), "the ribbon as drawn whole");
	}
	expect(pix[by][13] == g && pix[by][412] == g, "the ribbon inside the bar's edges");

	/* the words and the ribbon at once: one pass */
	memset(wr, 0, sizeof wr);
	passes = 0;
	statbar_show(&sb, "Sending the photo: 25 KB of 30 KB", 250, 300);
	expect(passes == 1, "statbar_show: one pass through the rectangles");
	expect(max_writes() == once, "statbar_show: each pixel once");
	reference(&sb, "Sending the photo: 25 KB of 30 KB", 250, 300);
	expect(bar_same(&sb), "statbar_show: as drawn whole");
	statbar_show(&sb, "Sending the photo: 13 KB of 30 KB", 200, 1000);	/* (as the steps below expect) */

	/* two rectangles (another window over part of it): each drawn in its
	   own, nothing outside them */
	nrects = 2;
	rects[0].x = 0;
	rects[0].y = 0;
	rects[0].w = 100;
	rects[0].h = SH;
	rects[1].x = 300;
	rects[1].y = 0;
	rects[1].w = SW - 300;
	rects[1].h = SH;
	memset(wr, 0, sizeof wr);
	statbar_text(&sb, "Signed in");
	{
		int x, y, ok = 1;
		for (y = 0; y < SH; y++)
			for (x = 100; x < 300; x++)
				if (wr[y][x])
					ok = 0;
		expect(ok, "covered: nothing drawn between the rectangles");
		expect(max_writes() == once, "covered: each pixel once");
		reference(&sb, "Signed in", 200, 1000);
		ok = 1;
		for (y = sb.r.y; y < sb.r.y + sb.r.h; y++)
			for (x = sb.r.x; x < sb.r.x + sb.r.w; x++)
				if ((x < 100 || x >= 300) && pix[y][x] != ref[y][x])
					ok = 0;
		expect(ok, "covered: the visible parts as drawn whole");
	}
	whole_rects();

	/* cleared: no words, no ribbon */
	memcpy(pix, ref, sizeof pix);
	statbar_place(&sb, 3, 13, 120, 400);
	statbar_text(&sb, "Checking your password... 40%");
	statbar_progress(&sb, 40, 100);
	screen_clear();
	statbar_draw(&sb, &all);
	statbar_clear(&sb);
	reference(&sb, "", 0, 0);
	expect(bar_same(&sb), "cleared: as an empty bar drawn whole");

	/* a narrower window: words cut with the dots */
	statbar_place(&sb, 3, 0, 120, 120);
	statbar_text(&sb, "Making this Atari's key with Telegram (once)...");
	screen_clear();
	statbar_draw(&sb, &all);
	expect(sb.ncells == 13 && !memcmp(sb.shown, "Making thi...", 13), "cut to the bar's width with the dots");

	/* a window not placed draws nothing */
	statbar_place(&sb, -1, 0, 120, 120);
	memset(wr, 0, sizeof wr);
	statbar_text(&sb, "Online");
	statbar_progress(&sb, 1, 2);
	statbar_draw(&sb, &all);
	expect(max_writes() == 0, "no window: nothing drawn");
	expect(formed && g ? blits > 0 : blits == 0, "the letters by raster copy on a colour where the form is had");
}

int main(void)
{
	int k, r;
	test_fit();
	for (k = 0; k < 256; k++)
		for (r = 0; r < 16; r++)
			form[r * 256 + k] = (unsigned char) k;
	test_bar(16, 1, 0, 0, 1);	/* mono, the VDI's fills */
	test_bar(16, 1, 1, 0, 1);	/* mono on an ST: the CPU's */
	test_bar(8, 1, 1, 0, 1);	/* the 8x8 font */
	test_bar(16, 4, 0, 1, 1);	/* 16 colours on TOS's own: raster copies */
	test_bar(8, 8, 0, 1, 1);	/* 256 colours, 8x8 */
	test_bar(16, 4, 0, 1, 0);	/* 16 colours, no form: off the screen */
	test_bar(16, 4, 0, 0, 0);	/* 16 colours, NVDI: on the screen */
	if (fails) {
		printf("statbar: %d of %d checks failed\n", fails, checks);
		return 1;
	}
	printf("statbar: %d checks passed\n", checks);
	return 0;
}
