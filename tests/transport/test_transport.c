/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * test_transport.c - ui/transport.c on the build machine: the layout and
 * what a click hits, at a VGA's cell (8 by 16) and a low resolution's
 * (8 by 8); the masks; the pens on 2, 16, 256 and 65536 colours and in
 * black and white; and the controls drawn by a stand-in VDI into memory,
 * a byte a pixel: which pen each button takes in each state, the clip, the
 * times and the attribute cache.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "transport.h"
#include "text.h"
#include "dialog.h"

short vdi_h = 1, cw = 8, ch = 16, planes = 4;

static int fails, checks;

static void check(int ok, const char *what)
{
	checks++;
	if (!ok) {
		fails++;
		printf("FAIL %s\n", what);
	}
}

/* ---- the stand-in VDI: a 640 by 480 screen, a byte a pixel ---- */

#define SW 640
#define SH 480
static unsigned char fb[SH][SW];
static short clip[4] = { 0, 0, SW - 1, SH - 1 };
static short f_col, l_col, t_col, t_fx, wr_mode;
static int n_vsf_color, n_vq_color, n_text;
static short pal[256][3];
static struct { short x, y, pen; char s[16]; } texts[16];

static void put(int x, int y, short pen)
{
	if (x >= clip[0] && x <= clip[2] && y >= clip[1] && y <= clip[3] && x >= 0 && y >= 0 && x < SW && y < SH)
		fb[y][x] = (unsigned char)pen;
}

void vswr_mode(short h, short mode) { (void)h; wr_mode = mode; }
void vsf_interior(short h, short style) { (void)h; (void)style; }
void vsf_style(short h, short idx) { (void)h; (void)idx; }
void vsf_color(short h, short color) { (void)h; f_col = color; n_vsf_color++; }
void vsf_perimeter(short h, short on) { (void)h; (void)on; }
void vsl_color(short h, short color) { (void)h; l_col = color; }
void vsl_type(short h, short type) { (void)h; (void)type; }
void vst_color(short h, short color) { (void)h; t_col = color; }
void vst_effects(short h, short fx) { (void)h; t_fx = fx; }

void vr_recfl(short h, const short *p)
{
	int x, y;
	(void)h;
	for (y = p[1]; y <= p[3]; y++)
		for (x = p[0]; x <= p[2]; x++)
			put(x, y, f_col);
}

void v_pline(short h, short n, const short *p)
{
	int x, y;
	(void)h;
	(void)n;
	for (y = p[1] < p[3] ? p[1] : p[3]; y <= (p[1] < p[3] ? p[3] : p[1]); y++)
		for (x = p[0] < p[2] ? p[0] : p[2]; x <= (p[0] < p[2] ? p[2] : p[0]); x++)
			put(x, y, l_col);
}

void vrt_cpyfm(short h, short mode, const short *p, MFDB *src, MFDB *dst, const short *colors)
{
	int x, y;
	const unsigned short *bits = src->fd_addr;
	(void)h;
	(void)dst;
	check(mode == 2, "a mask is drawn transparent");
	for (y = 0; y <= p[3] - p[1]; y++)
		for (x = 0; x <= p[2] - p[0]; x++) {
			int sx = p[0] + x, sy = p[1] + y;
			if (bits[sy * src->fd_wdwidth + (sx >> 4)] & (0x8000 >> (sx & 15)))
				put(p[4] + x, p[5] + y, colors[0]);
		}
}

void vs_color(short h, short i, const short *rgb) { (void)h; memcpy(pal[i], rgb, sizeof(pal[i])); }
void vq_color(short h, short i, short *rgb) { (void)h; memcpy(rgb, pal[i], sizeof(pal[i])); n_vq_color++; }

void text_clip(short h, const short *r) { (void)h; memcpy(clip, r, sizeof(clip)); }
void text_noclip(short h) { (void)h; clip[0] = clip[1] = 0; clip[2] = SW - 1; clip[3] = SH - 1; }

void text_n(short h, short x, short y, const char *s, long n)
{
	(void)h;
	if (n_text < 16) {
		texts[n_text].x = x;
		texts[n_text].y = y;
		texts[n_text].pen = t_col;
		snprintf(texts[n_text].s, sizeof(texts[n_text].s), "%.*s", (int)n, s);
	}
	n_text++;
}

/* (a 16-colour screen's: its own pens, apart from the bar's 1) */
short pen_nearest(short h, short npens, short r, short g, short b, int text)
{
	(void)h;
	(void)g;
	(void)b;
	(void)text;
	return (short)(2 + r % (npens - 2));
}

static int n_sys;
static void sysfont(void) { n_sys++; }

/* ---- helpers ---- */

static unsigned short pool[2048];

static void clear(void)
{
	memset(fb, 0, sizeof(fb));
	n_text = 0;
}

static long count(const GRECT *r, short pen)
{
	long n = 0;
	int x, y;
	for (y = r->y; y < r->y + r->h; y++)
		for (x = r->x; x < r->x + r->w; x++)
			n += fb[y][x] == pen;
	return n;
}

static long count_outside(const GRECT *r)
{
	long n = 0;
	int x, y;
	for (y = 0; y < SH; y++)
		for (x = 0; x < SW; x++)
			if (fb[y][x] && !(x >= r->x && x < r->x + r->w && y >= r->y && y < r->y + r->h))
				n++;
	return n;
}

static int is(const GRECT *r, short x, short y, short w, short h)
{
	return r->x == x && r->y == y && r->w == w && r->h == h;
}

static const char *find_text(const char *s, short *x, short *pen)
{
	int i;
	for (i = 0; i < n_text && i < 16; i++)
		if (!strcmp(texts[i].s, s)) {
			*x = texts[i].x;
			*pen = texts[i].pen;
			return texts[i].s;
		}
	return 0;
}

static void set_pens(void)
{
	tp_pen[TP_BAR] = 1;
	tp_pen[TP_TXT] = 2;
	tp_pen[TP_DIM] = 3;
	tp_pen[TP_ACC] = 4;
	tp_pen[TP_TRK] = 5;
	tp_pen[TP_ALT] = 6;
	tp_pen[TP_HDR] = 7;
}

/* ---- the cases ---- */

static const GRECT ctl = { 200, 100, 240, 60 }, vol = { 460, 100, 100, 60 }, all = { 200, 100, 360, 60 };

static void test_layout_vga(void)
{
	GRECT r;
	cw = 8;
	ch = 16;
	tp_init(pool, 2048, 0);
	tp_layout(&ctl, &vol);
	/* rad 13, bw 22, the middle at 320, the buttons' top at 106 */
	tp_area(TP_PLAY, &r);
	check(is(&r, 307, 106, 26, 26), "VGA: Play/Pause, 26 round, in the middle");
	tp_area(TP_BACK, &r);
	check(is(&r, 279, 108, 22, 22), "VGA: 10 s back, left of it");
	tp_area(TP_FWD, &r);
	check(is(&r, 339, 108, 22, 22), "VGA: 10 s forward, right of it");
	tp_area(TP_PREV, &r);
	check(is(&r, 251, 108, 22, 22), "VGA: Previous, a button further out");
	tp_area(TP_NEXT, &r);
	check(is(&r, 367, 108, 22, 22), "VGA: Next, a button further out");
	tp_area(-TPP_NAV, &r);
	check(is(&r, 251, 108, 138, 22), "VGA: the buttons' row, Previous to Next");
	tp_area(TP_VOL, &r);
	check(is(&r, 460, 141, 100, 10), "VGA: the speaker and the volume");
	tp_area(TP_POS, &r);
	check(is(&r, 200, 138, 240, 16), "VGA: the times and the position, a line");
	tp_area(TP_NONE, &r);
	check(is(&r, 200, 100, 240, 60), "VGA: the whole of the controls");

	check(tp_hit(320, 119) == TP_PLAY, "VGA: a click in Play/Pause");
	check(tp_hit(251, 108) == TP_PREV && tp_hit(272, 129) == TP_PREV, "VGA: Previous, corner to corner");
	check(tp_hit(273, 119) == TP_NONE, "VGA: between Previous and 10 s back, nothing");
	check(tp_hit(290, 119) == TP_BACK && tp_hit(350, 119) == TP_FWD && tp_hit(378, 119) == TP_NEXT,
	      "VGA: the other buttons");
	check(tp_hit(320, 145) == TP_POS && tp_hit(241, 145) == TP_POS, "VGA: the track, and a little either side");
	check(tp_hit(230, 145) == TP_NONE, "VGA: the elapsed time is not the track");
	check(tp_hit(500, 146) == TP_VOL && tp_hit(476, 139) == TP_VOL, "VGA: the volume, a little bigger than it looks");
	check(tp_hit(470, 146) == TP_NONE, "VGA: the speaker is not the volume");
	check(tp_pos_at(244) == 0 && tp_pos_at(320) == 500 && tp_pos_at(396) == 1000, "VGA: the track's 0 to 1000");
	check(tp_pos_at(100) == 0 && tp_pos_at(600) == 1000, "VGA: past the track's ends, its ends");
	check(tp_vol_at(478, 16) == 0 && tp_vol_at(519, 16) == 8 && tp_vol_at(560, 16) == 16, "VGA: the volume's 0 to 16");
	check(tp_vol_at(300, 16) == 0 && tp_vol_at(630, 16) == 16, "VGA: past the volume's ends, its ends");
}

static void test_layout_low(void)
{
	GRECT r;
	cw = 8;
	ch = 8;
	tp_init(pool, 2048, 0);
	tp_layout(&ctl, &vol);
	/* rad 7, bw 11, the 10 s buttons 18 wide for the "10" in flat pixels */
	tp_area(TP_PLAY, &r);
	check(is(&r, 313, 106, 14, 14), "low: Play/Pause, 14 round");
	tp_area(TP_BACK, &r);
	check(is(&r, 289, 108, 18, 11), "low: 10 s back, 18 wide");
	tp_area(TP_FWD, &r);
	check(is(&r, 333, 108, 18, 11), "low: 10 s forward, 18 wide");
	tp_area(TP_PREV, &r);
	check(is(&r, 272, 108, 11, 11) || (printf("  %d %d %d %d\n", r.x, r.y, r.w, r.h), 0), "low: Previous");
	cw = 8;
	ch = 16;
}

static void test_masks(void)
{
	TP_MASK m;
	int x, y, ok = 1, n = 0;
	tp_init(pool, 2048, 0);
	tp_layout(&ctl, &vol);
	check(tp_mask_disc(&m, 13) && m.w == 26 && m.h == 26 && m.wpl == 2, "a disc of 13: 26 by 26, 2 words a line");
	for (y = 0; y < 26; y++)
		for (x = 0; x < 26; x++) {
			int a = !!(m.bits[y * 2 + (x >> 4)] & (0x8000 >> (x & 15)));
			int b = !!(m.bits[y * 2 + ((25 - x) >> 4)] & (0x8000 >> ((25 - x) & 15)));
			int c = !!(m.bits[(25 - y) * 2 + (x >> 4)] & (0x8000 >> (x & 15)));
			ok &= a == b && a == c;
			n += a;
		}
	check(ok, "the disc: the same left and right, top and bottom");
	check(n == 500, "the disc: 500 pixels (its rows 6 to 24 wide)");
	check(!(m.bits[0] & 0x8000) && !(m.bits[13 * 2] & 0x8000) && (m.bits[13 * 2] & 0x4000),
	      "the disc: its corner clear, its side's middle a pixel in");
	/* every disc from 1 to 100 across as bar.c made it, a pixel at a
	   time with each row's square root counted up (the word-at-a-time
	   disc, 6 Dec 2026, must not change a pixel) */
	{
		static unsigned short big[2048], ref[1024];
		int r, same = 1;
		for (r = 1; r <= 50; r++) {
			short wpl = (short)((2 * r + 15) / 16), dy, dx, xx;
			tp_init(big, (long)(sizeof(big) / 2), 0);
			tp_layout(&ctl, &vol);	/* (the pool started again) */
			memset(ref, 0, sizeof(ref));
			if (!tp_mask_disc(&m, (short)r) || m.wpl != wpl) {
				same = 0;
				break;
			}
			for (dy = (short)-r; dy < r; dy++) {
				long yy = 2 * dy + 1, v = ((long)4 * r * r - yy * yy) / 4;
				for (dx = 0; (long)(dx + 1) * (dx + 1) <= v; dx++)
					;
				for (xx = (short)(r - dx); xx < r + dx; xx++)
					ref[(dy + r) * wpl + (xx >> 4)] |= (unsigned short)(0x8000 >> (xx & 15));
			}
			same &= !memcmp(m.bits, ref, (size_t)wpl * 2 * r * 2);
		}
		check(same, "the discs 2 to 100 across: bar.c's, pixel for pixel");
	}
	/* a pool too small: no mask, and drawing one draws nothing */
	tp_init(pool, 10, 0);
	check(!tp_mask_disc(&m, 13) && !m.bits, "a pool too small: no mask");
	clear();
	tp_begin(&ctl);
	tp_mask_draw(&m, 10, 10, 4);
	tp_end();
	check(count_outside(&(GRECT){ 0, 0, 0, 0 }) == 0, "a mask with no bits draws nothing");
	tp_init(0, 0, 0);
	tp_layout(&ctl, &vol);
	{
		TP_STATE s = { 0, 1, 1, 1, 1, TP_NONE, 0, 1000, 40000, 8, 16 };
		set_pens();
		clear();
		tp_begin(&ctl);
		tp_draw(TPP_ALL, &s);
		tp_end();
		check(1, "no pool at all: the controls drawn without their signs, no crash");
	}
}

static void test_pens(void)
{
	int i, ok;
	short was[TP_PENS][3];
	planes = 1;
	tp_colours(0);
	check(tp_mono && tp_pen[TP_BAR] == 1 && tp_pen[TP_TXT] == 0 && tp_pen[TP_ACC] == 0 && tp_pen[TP_HDR] == 1,
	      "2 colours: black and white");
	planes = 4;
	tp_colours(0);
	check(!tp_mono && tp_pen[TP_BAR] == 1 && tp_pen[TP_TXT] == 0, "16 colours: the bar black, its text white");
	check(tp_pen[TP_DIM] != tp_pen[TP_BAR] && tp_pen[TP_ACC] != tp_pen[TP_BAR] && tp_pen[TP_TRK] != tp_pen[TP_ACC],
	      "16 colours: dim, accent and track apart from the bar");
	tp_colours(TPC_MONO);
	check(tp_mono && tp_pen[TP_BAR] == 1 && tp_pen[TP_TXT] == 0, "16 colours with TPC_MONO: black and white");
	planes = 8;
	n_vq_color = 0;
	tp_colours(TPC_MONO);
	check(tp_mono && n_vq_color == 0, "256 colours with TPC_MONO: black and white, no palette read");
	/* a palette none of the standard ones: the nearest of its pens */
	for (i = 0; i < 256; i++)
		pal[i][0] = pal[i][1] = pal[i][2] = (short)(i * 1000 / 255);
	tp_colours(0);
	check(!tp_mono && n_vq_color >= 256, "256 colours: the screen's palette read");
	ok = 1;
	for (i = 0; i < TP_PENS; i++)
		ok &= tp_pen[i] >= 0 && tp_pen[i] < 256;
	check(ok && tp_pen[TP_BAR] != tp_pen[TP_TXT] && tp_pen[TP_ACC] != tp_pen[TP_BAR],
	      "256 colours: pens of the screen's, text and accent apart from the bar");
	/* TPC_PIC: none of the picture's pens 192-255; the standard palette
	   whose pens are up there (TOS 4's) searched instead */
	tp_colours(TPC_PIC);
	ok = 1;
	for (i = 0; i < TP_PENS; i++)
		ok &= tp_pen[i] >= 0 && tp_pen[i] < 192;
	check(ok && tp_pen[TP_BAR] != tp_pen[TP_TXT], "256 colours with TPC_PIC: pens below 192 only");
	{
		static const short tos4[7] = { 255, 0, 253, 80, 254, 250, 254 };
		static const short rgb[7][3] = { { 102, 102, 102 }, { 1000, 1000, 1000 }, { 702, 702, 702 },
						 { 200, 800, 1000 }, { 302, 302, 302 }, { 949, 949, 949 }, { 302, 302, 302 } };
		for (i = 0; i < 7; i++)
			memcpy(pal[tos4[i]], rgb[i], sizeof(rgb[i]));
		n_vq_color = 0;
		tp_colours(0);
		check(tp_pen[TP_BAR] == 255 && n_vq_color < 256, "256 colours, TOS 4's palette: its pens, no search");
		tp_colours(TPC_PIC);
		ok = n_vq_color >= 256;
		for (i = 0; i < TP_PENS; i++)
			ok &= tp_pen[i] < 192;
		check(ok, "256 colours, TOS 4's palette with TPC_PIC: searched, pens below 192");
	}
	tp_colours_back();
	planes = 16;
	for (i = 0; i < TP_PENS; i++) {
		pal[16 + i][0] = (short)(i * 10);
		pal[16 + i][1] = (short)(i * 20);
		pal[16 + i][2] = (short)(i * 30);
		memcpy(was[i], pal[16 + i], sizeof(was[i]));
	}
	tp_colours(0);
	check(tp_pen[TP_BAR] == 16 && tp_pen[TP_HDR] == 22, "65536 colours: the theme in pens 16 to 22");
	check(pal[16][0] == 114 && pal[16][1] == 133 && pal[16][2] == 188 && pal[19][0] == 247,
	      "65536 colours: the theme's colours set");
	tp_colours_back();
	ok = 1;
	for (i = 0; i < TP_PENS; i++)
		ok &= !memcmp(was[i], pal[16 + i], sizeof(was[i]));
	check(ok, "65536 colours: the pens given back as they were");
	planes = 4;
}

static void test_draw(void)
{
	GRECT r, play, prev, next, back, track;
	short x, pen;
	TP_STATE s = { 0, 1, 0, 1, 1, TP_NONE, 0, 10000, 40000, 8, 16 };
	cw = 8;
	ch = 16;
	tp_init(pool, 2048, sysfont);
	tp_layout(&ctl, &vol);
	set_pens();
	tp_area(TP_PLAY, &play);
	tp_area(TP_PREV, &prev);
	tp_area(TP_NEXT, &next);
	tp_area(TP_BACK, &back);
	track = (GRECT){ 244, 144, 152, 4 };

	/* paused at 0:10 of 0:40, the first file: Previous dim */
	clear();
	tp_skip_drawn = -1;
	tp_begin(&all);
	tp_draw(TPP_ALL, &s);
	tp_end();
	check(count(&play, 4) > 80 && count(&play, 4) + count(&play, 1) == 26 * 26, "paused: Play in the accent on the bar");
	r = (GRECT){ 316, 106, 1, 26 };
	x = (short)count(&r, 4);
	r.x = 324;
	check(x > 2 * count(&r, 4) && count(&r, 4) > 0, "paused: Play's triangle points right");
	check(count(&prev, 3) > 20 && count(&prev, 2) == 0, "the first file: Previous dim");
	check(count(&next, 2) > 20 && count(&next, 3) == 0, "a next file: Next bright");
	check(count(&back, 2) > 20 && tp_skip_drawn == 1, "a length: the 10 s buttons bright, and said so");
	check(find_text("0:10", &x, &pen) && pen == 3 && (x & 7) == 0 && x + 4 * 8 <= 244 - 4,
	      "the time played, dim, on a character's place, left of the track");
	check(find_text("0:40", &x, &pen) && pen == 3 && x >= 396 + 4, "the length, dim, right of the track");
	check(n_sys >= 2, "the system font asked for before the times");
	r = (GRECT){ 244, 144, 38, 4 };
	check(count(&r, 4) == 38 * 4, "the position: a quarter of the track in the accent");
	r = (GRECT){ 282, 145, 114, 2 };
	check(count(&r, 5) == 114 * 2, "the rest of the track in its own pen");
	r = (GRECT){ 478, 144, 41, 4 };
	check(count(&r, 4) == 41 * 4, "the volume at 8 of 16: half of it in the accent");
	r = (GRECT){ 460, 136, 18, 20 };
	check(count(&r, 2) > 10, "the speaker in the text's pen");
	check(count_outside(&all) == 0, "nothing drawn outside the controls and the volume");

	/* playing, the second file: Pause's two bars */
	s.playing = 1;
	s.can_prev = 1;
	clear();
	tp_begin(&ctl);
	tp_draw(TPP_PLAY | TPP_NAV, &s);
	tp_end();
	check(count(&play, 4) == 2 * 4 * 14, "playing: Pause's two bars, 4 by 14");
	check(count(&prev, 2) > 20, "a previous file: Previous bright");
	s.held = TP_PLAY;
	clear();
	tp_begin(&ctl);
	tp_draw(TPP_PLAY, &s);
	tp_end();
	check(count(&play, 2) == 2 * 4 * 14 && count(&play, 4) == 0, "held: Play/Pause white");
	s.held = TP_NEXT;
	clear();
	tp_begin(&ctl);
	tp_draw(TPP_NAV, &s);
	tp_end();
	check(count(&next, 4) > 20 && count(&next, 2) == 0, "held: Next in the accent");
	s.held = TP_NONE;

	/* a clip round Play/Pause alone: nothing else drawn, the 10 s
	   buttons not said to be drawn */
	clear();
	tp_skip_drawn = -1;
	tp_begin(&play);
	tp_draw(TPP_ALL, &s);
	tp_end();
	check(count_outside(&play) == 0 && count(&play, 1) > 0, "a clip: only what is in it");
	check(tp_skip_drawn == -1, "a clip without the 10 s buttons: tp_skip_drawn as it was");

	/* no length: the 10 s buttons dim */
	s.can_skip = 0;
	clear();
	tp_begin(&ctl);
	tp_draw(TPP_NAV, &s);
	tp_end();
	check(count(&back, 3) > 20 && count(&back, 2) == 0 && tp_skip_drawn == 0, "no length: the 10 s buttons dim");

	/* a stream: the time since it began and "Live" */
	s.live = 1;
	s.at_ms = 125000;
	clear();
	tp_begin(&ctl);
	tp_draw(TPP_TIME, &s);
	tp_end();
	check(find_text("2:05", &x, &pen) && find_text("Live", &x, &pen), "a stream: 2:05 and Live");
	check(count(&track, 4) == 0, "a stream: no position");
	s.live = 0;

	/* no volume at all: drawn, nothing divided by it */
	s.vol = 0;
	s.vol_max = 0;
	clear();
	tp_begin(&all);
	tp_draw(TPP_VOL, &s);
	tp_end();
	check(1, "a volume out of 0: no crash");
	s.vol_max = 16;

	/* the attribute cache: a pen set once while it holds */
	n_vsf_color = 0;
	tp_begin(&ctl);
	tp_box(0, 0, 4, 4, 9, 0);
	tp_box(4, 0, 4, 4, 9, 0);
	tp_box(8, 0, 4, 4, 8, 0);
	check(n_vsf_color == 2, "a fill pen set once while it holds");
	tp_forget();
	tp_box(0, 0, 4, 4, 8, 0);
	check(n_vsf_color == 3, "tp_forget: the pen set again");
	tp_end();
	check(wr_mode == 2, "tp_begin: transparent writing");
}

int main(void)
{
	test_layout_vga();
	test_layout_low();
	test_masks();
	test_pens();
	test_draw();
	printf("%s: %d of %d checks\n", fails ? "FAIL" : "ok", checks - fails, checks);
	return fails != 0;
}
