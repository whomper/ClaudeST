/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * test_loadwin.c - ui/loadwin.c, a player's Performance window, on the
 * build machine against a stand-in AES, VDI and app drawing that record
 * what it draws: the layout of EPlay's rows (a Falcon's three, an STE's
 * two) and of EVideo's four in both views, the meters' colours by zone and
 * a green meter's, the patterns on a mono screen, the peak held, the bar,
 * and nothing drawn again when nothing changed; no more rows than
 * LW_MAX_ROWS, a second line only on a row that has one, the starting
 * footer, the rigs' height line, a long figure cut. make test
 */
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "gemui.h"
#include "click.h"
#include "loadwin.h"

static int fails, checks;

static void check(int ok, const char *what)
{
	checks++;
	if (!ok) {
		fails++;
		printf("FAIL %s\n", what);
	}
}

/* ---- the app's globals and its drawing, recorded ---- */

short vdi_h = 1, cw = 8, ch = 16, scr_w = 640, scr_h = 480, desk_x = 0, desk_y = 19, desk_w = 640, desk_h = 461, planes = 4;
short gl_wchar = 8, gl_hchar = 16;

typedef struct {
	short x, y, w, h, pen, pat;	/* pat: 0 the app's fill, else the VDI's interior*10+style */
} FILL;
static FILL fills[2000];
static int n_fill, n_text;
static short f_col, f_int, f_sty;
static char last_text[64];

static void rec(short x, short y, short w, short h, short pen, short pat)
{
	if (n_fill < 2000) {
		fills[n_fill].x = x, fills[n_fill].y = y, fills[n_fill].w = w, fills[n_fill].h = h;
		fills[n_fill].pen = pen, fills[n_fill].pat = pat;
	}
	n_fill++;
}

void fill(GRECT *r, short color) { rec(r->x, r->y, r->w, r->h, color, 0); }
void frame(GRECT *r, short color) { (void)r; (void)color; }
void hline(short x1, short x2, short y) { (void)x1; (void)x2; (void)y; }
void line_col(short x1, short y1, short x2, short y2, short color) { (void)x1; (void)y1; (void)x2; (void)y2; (void)color; }
void text_at(short x, short y, const char *s, long n, short cols, short flags)
{
	(void)x, (void)y, (void)cols, (void)flags;
	snprintf(last_text, sizeof(last_text), "%.*s", (int)n, s);
	n_text++;
}
void clip_on(GRECT *r) { (void)r; }
void clip_off(void) {}
void font_sys_push(void) {}
void font_sys_pop(void) {}
void *st_ram(long n) { (void)n; return 0; }
int rc_intersect(const GRECT *a, GRECT *b)
{
	short x1 = a->x > b->x ? a->x : b->x, y1 = a->y > b->y ? a->y : b->y;
	short x2 = a->x + a->w < b->x + b->w ? a->x + a->w : b->x + b->w;
	short y2 = a->y + a->h < b->y + b->h ? a->y + a->h : b->y + b->h;
	b->x = x1, b->y = y1, b->w = (short)(x2 - x1), b->h = (short)(y2 - y1);
	return x2 > x1 && y2 > y1;
}
static int n_forget;
static void forget(void) { n_forget++; }

/* ---- the VDI ---- */

void vswr_mode(short h, short m) { (void)h; (void)m; }
void vsf_color(short h, short c) { (void)h; f_col = c; }
void vsf_interior(short h, short s) { (void)h; f_int = s; }
void vsf_style(short h, short s) { (void)h; f_sty = s; }
void vsf_perimeter(short h, short on) { (void)h; (void)on; }
void vst_color(short h, short c) { (void)h; (void)c; }
void vst_effects(short h, short fx) { (void)h; (void)fx; }
void vst_height(short h, short height, short *a, short *b) { (void)h; (void)height; *a = *b = 0; }
void vr_recfl(short h, const short *p)
{
	(void)h;
	rec(p[0], p[1], (short)(p[2] - p[0] + 1), (short)(p[3] - p[1] + 1), f_col, (short)(f_int * 10 + (f_int == 2 ? f_sty : 0)));
}
void text_n(short h, short x, short y, const char *s, long n)
{
	(void)h, (void)x, (void)y;
	snprintf(last_text, sizeof(last_text), "%.*s", (int)n, s);
	n_text++;
}

/* ---- the AES ---- */

static GRECT win;		/* the window's work area: wind_calc and wind_open give it */
static short win_w, win_h, opened;
short wind_create(short kind, short x, short y, short w, short h) { (void)kind, (void)x, (void)y, (void)w, (void)h; return 3; }
short wind_open(short wh, short x, short y, short w, short h) { (void)wh; win.x = x, win.y = y, win.w = w, win.h = h; opened = 1; return 1; }
short wind_close(short wh) { (void)wh; opened = 0; return 1; }
short wind_delete(short wh) { (void)wh; return 1; }
short wind_calc(short type, short kind, short x, short y, short w, short h, short *ox, short *oy, short *ow, short *oh)
{
	(void)type, (void)kind;
	*ox = x, *oy = y, *ow = w, *oh = h;	/* (no border: the work area is the window) */
	win_w = w, win_h = h;
	return 1;
}
short wind_x8(short kind, short x, short y, short w, short h) { (void)kind, (void)y, (void)w, (void)h; return x; }
short wind_set(short wh, short what, short a, short b, short c, short d)
{
	(void)wh;
	if (what == WF_CURRXYWH)
		win.x = a, win.y = b, win.w = c, win.h = d;
	return 1;
}
short wind_set_str(short wh, short what, const char *s) { (void)wh, (void)what, (void)s; return 1; }
static int rect_done;
short wind_get(short wh, short what, short *a, short *b, short *c, short *d)
{
	(void)wh;
	if (what == WF_NEXTXYWH && rect_done) {
		*a = *b = *c = *d = 0;
		return 1;
	}
	rect_done = what == WF_FIRSTXYWH;
	*a = win.x, *b = win.y, *c = win.w, *d = win.h;
	return 1;
}
short wind_update(short m) { (void)m; return 1; }
short wind_find(short x, short y) { (void)x, (void)y; return 3; }
short graf_mouse(short m, void *f) { (void)m, (void)f; return 1; }
short alert(short def, const char *fmt, ...) { (void)def, (void)fmt; return 1; }
long nf_on;
static char nf_last[96];
static int n_nf;
void nf_debug(const char *s) { snprintf(nf_last, sizeof(nf_last), "%s", s); n_nf++; }
void vqt_attributes(short h, short *at) { (void)h; memset(at, 0, 10 * sizeof(short)); at[7] = 13; }
unsigned long tos_hz200(void)
{ static unsigned long t; return t += 200; }
int press_track(const GRECT *r, short x, short y, void (*idle)(void), void (*msg)(short *m), short *dx, short *dy)
{
	(void)r, (void)x, (void)y, (void)idle, (void)msg;
	*dx = *dy = 0;
	return PRESS_IN;
}

/* ---- the cases ---- */

static int small_on;
static int place(short *x, short *y) { *x = 120; *y = 230; return 1; }
static void set_place(short x, short y, int open) { (void)x, (void)y, (void)open; }
static int small_view(void) { return small_on; }
static void set_small(int on) { small_on = on; }

static const LW_ROW eplay_falcon[] = { { LW_METER, "68030", 0, 0, 0, 0 }, { LW_METER, "DSP", 0, 1, 0, 0 },
				       { LW_BAR, "Music ready", "Ready", 0, 0, 0 } };
static const LW_ROW eplay_ste[] = { { LW_METER, "68000", 0, 0, 0, 0 }, { LW_BAR, "Music ready", "Ready", 0, 0, 0 } };
static const LW_ROW evideo[] = { { LW_METER, "68030", 0, 0, 0, 0 }, { LW_METER, "Frames", 0, 1, 1, 0 },
				 { LW_BAR, "Video ready", "Ready", 0, 0, 0 }, { LW_BAR, "Kept", 0, 0, 0, 1 } };

static LW_DEF def_of(const LW_ROW *rows, int n, short lab)
{
	LW_DEF d;
	memset(&d, 0, sizeof(d));
	d.rows = rows, d.nrows = n, d.lab_cols = lab, d.forget = forget;
	d.place = place, d.set_place = set_place, d.small_view = small_view, d.set_small_view = set_small;
	return d;
}

/* the fills of one pen and pattern, n_from on, at y (-1: any) */
static int count(int from, short pen, short pat, short y)
{
	int i, n = 0;
	for (i = from; i < n_fill && i < 2000; i++)
		if (fills[i].pen == pen && fills[i].pat == pat && (y < 0 || fills[i].y == y))
			n++;
	return n;
}

static void test_layout(void)
{
	LW_DEF d;
	small_on = 0;
	planes = 4;
	/* EPlay on a Falcon, as its loadwin.c laid it out: 23 columns of
	   label, 25 segments of 8, the figure 7 columns; rows 12, 47 (the
	   DSP's two lines), 89; the footer at 126 */
	d = def_of(eplay_falcon, 3, 23);
	lw_open(&d);
	check(win_w == 472 && win_h == 146, "EPlay on a Falcon: the window 472 x 146");
	lw_close();
	d = def_of(eplay_ste, 2, 13);
	lw_open(&d);
	check(win_w == 392 && win_h == 104, "EPlay on an STE: the window 392 x 104");
	lw_close();
	small_on = 1;
	d = def_of(eplay_falcon, 3, 23);
	lw_open(&d);
	check(win_w == 466 && win_h == 24, "EPlay on a Falcon, the small view: 466 x 24");
	lw_close();
	small_on = 0;
	d = def_of(evideo, 4, 13);
	lw_open(&d);
	check(win_w == 392 && win_h == 181, "EVideo's four rows: the window 392 x 181");
	lw_close();
	small_on = 1;
	d = def_of(evideo, 4, 13);
	lw_open(&d);
	check(win_w == 490 && win_h == 24, "EVideo's small view, Kept left out: 490 x 24");
	lw_close();
	small_on = 0;
}

static void test_meters(void)
{
	LW_DEF d = def_of(evideo, 4, 13);
	int from;
	short y0, y1;
	planes = 4;
	lw_open(&d);
	y0 = (short)(win.y + 12 + 1);		/* the CPU's segments' top */
	y1 = (short)(win.y + 12 + 25 + 10 + 1);	/* the frames' (the row with a second line: 2 ch high) */
	from = n_fill;
	lw_meter(0, 100, 0, 0);
	check(count(from, 3, 0, y0) == 15 && count(from, 6, 0, y0) == 6 && count(from, 2, 0, y0) == 4,
	      "a full meter: 15 green, 6 yellow, 4 red");
	check(!strcmp(last_text, "100 %"), "its figure: \"100 %\"");
	from = n_fill;
	lw_meter(1, 100, "12.5/s", "12.5");
	check(count(from, 3, 0, y1) == 25 && count(from, 2, 0, y1) == 0, "a green meter (more is better): 25 green, no red");
	check(!strcmp(last_text, "12.5/s"), "a figure the app gives: \"12.5/s\"");
	from = n_fill;
	lw_meter(0, 100, 0, 0);
	check(n_fill == from, "the same figures again: nothing drawn");
	from = n_fill;
	lw_meter(0, 40, 0, 0);
	/* 40 %: 10 lit; the most of the last 10 s, 100 %, held on the 25th:
	   the 11th to the 24th go grey */
	check(count(from, 9, 0, y0) == 14, "40 % after 100 %: 14 segments go grey, the 25th held");
	from = n_fill;
	lw_bar(2, 2400, 5000, "2.4 s", "2.4s", "5 s");
	check(count(from, 5, 0, -1) == 1, "the bar: one cyan fill");
	{
		int i, w = -1;
		for (i = from; i < n_fill; i++)
			if (fills[i].pen == 5)
				w = fills[i].w;
		check(w == 2400 * 200 / 5000, "the bar: 2.4 s of 5 s is 96 pixels");
	}
	lw_close();
}

static void test_mono(void)
{
	LW_DEF d = def_of(eplay_ste, 2, 13);
	int from;
	short y0;
	planes = 1;
	lw_open(&d);
	y0 = (short)(win.y + 12 + 1);
	from = n_fill;
	lw_meter(0, 100, 0, 0);
	/* lit: half (interior 2 style 4), three quarters (style 6), solid (interior 1) */
	check(count(from, 1, 24, y0) == 15 && count(from, 1, 26, y0) == 6 && count(from, 1, 10, y0) == 4,
	      "mono: 15 half, 6 three quarters, 4 solid");
	from = n_fill;
	lw_meter(0, 0, 0, 0);
	/* (0 % after 100 %: 24 unlit, white with a dot each; the 25th held lit, solid) */
	check(count(from, 0, 0, y0) == 24 && count(from, 1, 0, -1) == 24 && count(from, 1, 10, y0) == 1,
	      "mono, unlit: white with a dot each, the most held lit");
	from = n_fill;
	lw_bar(1, 1000, 2000, "1.0 s", "1.0s", "2 s");
	check(count(from, 1, 26, -1) == 1, "mono: the bar three quarters");
	lw_close();
	planes = 4;
}

static void test_small(void)
{
	LW_DEF d = def_of(evideo, 4, 13);
	AEVENT ev;
	small_on = 0;
	lw_open(&d);
	check(!lw_small(), "opened in the regular view");
	memset(&ev, 0, sizeof(ev));
	ev.mx = (short)(win.x + 10), ev.my = (short)(win.y + 10), ev.mbutton = 1;
	check(lw_button(&ev, 0, 0) && lw_small() && small_on, "a click: the small view, and the INF told");
	check(win.w == 490 && win.h == 24, "the small view's size");
	lw_button(&ev, 0, 0);
	check(!lw_small() && !small_on && win.w == 392, "a click again: the regular view");
	lw_close();
}

static const LW_ROW six[] = { { LW_METER, "68030", 0, 0, 0, 0 }, { LW_METER, "Frames", 0, 1, 1, 0 },
			      { LW_BAR, "Video ready", "Ready", 0, 0, 0 }, { LW_BAR, "Kept", 0, 0, 0, 1 },
			      { LW_METER, "Fifth", 0, 1, 0, 0 }, { LW_BAR, "Sixth", 0, 0, 0, 0 } };

static void test_edges(void)
{
	LW_DEF d;
	int from;
	short msg[8];
	small_on = 0;
	planes = 4;
	/* more rows than LW_MAX_ROWS: the first four, nothing past them */
	d = def_of(six, 6, 13);
	lw_open(&d);
	check(win_w == 392 && win_h == 181, "six rows given: the first four laid out (392 x 181)");
	from = n_fill;
	lw_meter(4, 50, 0, 0);
	lw_sub(4, "past the end");
	lw_bar(5, 1, 2, "x", "x", "2 s");
	check(n_fill == from, "rows past LW_MAX_ROWS: nothing drawn, nothing written");
	/* a second line on a row without one: nothing */
	from = n_fill;
	lw_sub(0, "not mine");
	check(n_fill == from, "lw_sub on a row with no second line: nothing drawn");
	from = n_fill;
	lw_sub(1, "of 12.5; 0 late");
	check(n_fill > from, "lw_sub on the frames' row: drawn");
	from = n_fill;
	lw_sub(1, "of 12.5; 0 late");
	check(n_fill == from, "the same second line again: nothing drawn");
	/* a figure past 11 characters: cut, and the same again not drawn */
	lw_meter(0, 50, "123456789012345", 0);
	from = n_fill;
	lw_meter(0, 50, "123456789012345", 0);
	check(n_fill == from, "a long figure given again: nothing drawn");
	lw_close();
	/* the starting footer, before the first look */
	d = def_of(evideo, 4, 13);
	d.foot = "Nothing plays.";
	lw_open(&d);
	msg[0] = WM_REDRAW, msg[3] = 3, msg[4] = win.x, msg[5] = win.y, msg[6] = win.w, msg[7] = win.h;
	lw_message(msg);
	check(!strcmp(last_text, "Nothing plays."), "the footer before the first look: the one lw_open was given");
	lw_close();
}

static int looks;
static void look(void) { looks++; }

static void test_nf(void)
{
	LW_DEF d = def_of(evideo, 4, 13);
	d.look = look;
	d.nf = "EVIDEO load";
	nf_on = 0;
	lw_open(&d);
	n_nf = 0;		/* (the open's window line: nf_debug itself does nothing then) */
	lw_step();
	check(looks == 1 && n_nf == 0, "without NatFeats: the look, no rig lines");
	lw_close();
	nf_on = 1;
	lw_open(&d);
	check(!strncmp(nf_last, "EVIDEO load window ", 19), "the open: \"EVIDEO load window ...\"");
	lw_step();
	check(!strcmp(nf_last, "EVIDEO load height 13 of 13\n"), "after a look: \"EVIDEO load height 13 of 13\"");
	lw_close();
	nf_on = 0;
}

int main(void)
{
	test_layout();
	test_meters();
	test_mono();
	test_small();
	test_edges();
	test_nf();
	printf("%s: %d of %d checks\n", fails ? "FAILED" : "ok", checks - fails, checks);
	return fails ? 1 : 0;
}
