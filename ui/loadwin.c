/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * loadwin.c - a player's Performance window (loadwin.h): EPlay's loadwin.c
 * (3 Dec 2026 as the Load window, named again 4 Dec 2026), its rows the
 * app's, for EVideo's as for EPlay's (decided 6 Dec 2026). The drawing is
 * EPlay's, call for call, so EPlay's window stays as it was, pixel for
 * pixel: the meters of 25 segments (8 pixels each), the most of the last
 * 10 s held lit; a bar in cyan on its scale; one line a row (two with a
 * meter's grey second line); the grey footer under a grey rule; the small
 * view side by side, meters of 10 segments 6 pixels wide, bars 40. The
 * look once a second; only the segments, figures and lines that changed
 * are drawn again. Fewer than 16 colours give patterns: half, three
 * quarters, solid; an unlit segment white with a dot.
 */
#include <stdio.h>
#include <string.h>
#include "tos.h"
#include "gemui.h"
#include "text.h"
#include "click.h"
#include "alert.h"
#include "loadwin.h"

#define LKIND (NAME | CLOSER | MOVER)
#define SEGS_FULL 25
#define SEGS_LINE 10
#define PEAK_S 10		/* looks the most is held: 10 s on top (50 s behind) */

static const LW_DEF *def;
static int nrows;		/* def's, no more than LW_MAX_ROWS */
static short lw = -1;
static GRECT lw_work;
static unsigned long next_at;	/* (200 Hz: the next look) */
static unsigned long looked_at;	/* (200 Hz: the last look) */
/* a look each second while the window is on top, each 5 s while another
   is (decided 15 Dec 2026: its drawing the processor's only while it is
   looked at; a stock Falcon in 256 colours spent a tenth of its time on the
   window behind a playing video) */
#define LOOK_TOP 200
#define LOOK_BACK 1000

/* a meter's state as last drawn: lit segments, the held one (-1 none),
   its figure; and the last PEAK_S looks */
typedef struct {
	int lit, peak, pc, most;
	int hist[PEAK_S], hn;
	char fig[2][12];	/* its figure as the app gave it: regular, small ("" the default) */
} METER;
static METER met[LW_MAX_ROWS];

/* a bar's, as last drawn */
typedef struct {
	long value, max;
	int px;
	char fig[2][12], end[12];
} BAR;
static BAR bar[LW_MAX_ROWS];

static char sub[LW_MAX_ROWS][32], foot[64];
static int line;		/* the small view (a click switches) */

/* the layout, from the system font's cell (set at the open) */
static short mx, lab_w, seg_w, seg_h, foot_y, win_w, win_h, row_y[LW_MAX_ROWS];
static short segs, bar_w, tdy;	/* a meter's segments, a bar's width, the text above the meters (small view) */
static short lab_x[LW_MAX_ROWS], met_x[LW_MAX_ROWS], fig_x[LW_MAX_ROWS], fig_c[LW_MAX_ROWS];

/* s (0: "") into d of n, cut to fit: 1 when d changed (the look's figures
   compared first and copied only when they differ: no snprintf each second
   on an ST) */
static int put(char *d, size_t n, const char *s)
{
	size_t i;
	if (!s)
		s = "";
	for (i = 0; i + 1 < n && s[i] && d[i] == s[i]; i++)
		;
	if (i + 1 >= n || d[i] == s[i])
		return 0;
	for (; i + 1 < n && s[i]; i++)
		d[i] = s[i];
	d[i] = 0;
	return 1;
}

static int colour(void)
{
	return planes >= 4;
}

/* the VDI's standard pens */
#define C_WHITE 0
#define C_BLACK 1
#define C_RED 2
#define C_GREEN 3
#define C_CYAN 5
#define C_YELLOW 6
#define C_DGREY 9

static void forget(void)
{
	if (def && def->forget)
		def->forget();
}

static int zone(int k)
{
	int pc = (k + 1) * 100 / segs;
	return pc <= 60 ? 0 : pc <= 84 ? 1 : 2;
}

/* the row drawn in the view shown */
static int shown(int row)
{
	return !line || !def->rows[row].no_small;
}

static const char *label_of(int row)
{
	const LW_ROW *r = &def->rows[row];
	return line && r->small ? r->small : r->label;
}

/* the second lines (a meter's, the footer): the dark grey pen where there
   is one, not the VDI's light effect (a proper grey, not greyed out);
   black on a mono or four-colour screen */
static void grey_text(short x, short y, const char *s, short cols)
{
	long n = (long)strlen(s);
	short a, b;
	if (n > cols)
		n = cols;
	if (n <= 0)
		return;
	if (!colour()) {
		text_at(x, y, s, n, cols, 0);
		return;
	}
	font_sys_push();
	vst_height(vdi_h, ch >= 16 ? 13 : 6, &a, &b);	/* (the window's height: after a scale's small figures) */
	vswr_mode(vdi_h, 2);
	vst_effects(vdi_h, 0);
	vst_color(vdi_h, C_DGREY);
	text_n(vdi_h, x, y, s, n);
	forget();
}

/* a scale's figures, in the system font's small size (height 4, as the
   badges'), then the window's height again */
static void small_text(short x, short y, const char *s, short cols)
{
	long n = (long)strlen(s);
	short a, b;
	if (n > cols)
		n = cols;
	if (n <= 0)
		return;
	if (!(cw & 7))
		x = (short)((x + 3) & ~7);	/* (text on a byte, as text_at puts it) */
	font_sys_push();
	vswr_mode(vdi_h, 2);
	vst_height(vdi_h, 4, &a, &b);
	vst_color(vdi_h, C_BLACK);
	vst_effects(vdi_h, 0);
	text_n(vdi_h, x, y, s, n);
	vst_height(vdi_h, ch >= 16 ? 13 : 6, &a, &b);
	forget();
}

static void pat_fill(GRECT *r, int density)
{
	/* (two colours or four: half, three quarters, solid; the VDI's
	   pattern fills, its attributes put back for the app after) */
	short p[4];
	if (r->w <= 0 || r->h <= 0)
		return;
	p[0] = r->x;
	p[1] = r->y;
	p[2] = (short)(r->x + r->w - 1);
	p[3] = (short)(r->y + r->h - 1);
	vswr_mode(vdi_h, 1);
	vsf_color(vdi_h, C_BLACK);
	vsf_perimeter(vdi_h, 0);
	if (density >= 3)
		vsf_interior(vdi_h, 1);
	else {
		vsf_interior(vdi_h, 2);
		vsf_style(vdi_h, density == 1 ? 4 : 6);	/* (the sparser ones too near an unlit segment's dot: an STE) */
	}
	vr_recfl(vdi_h, p);
	forget();
}

static short meter_y(int row)
{
	return (short)(lw_work.y + row_y[row]);
}

static void seg_rect(int row, int k, GRECT *r)
{
	r->x = (short)(lw_work.x + met_x[row] + k * seg_w + 1);
	r->y = (short)(meter_y(row) + 1);
	r->w = (short)(seg_w - 2);
	r->h = (short)(seg_h - 2);
}

static void draw_seg(int row, int k, int on)
{
	GRECT r;
	int z = def->rows[row].green ? 0 : zone(k);
	seg_rect(row, k, &r);
	if (colour()) {
		static const short lit_c[3] = { C_GREEN, C_YELLOW, C_RED };
		fill(&r, on ? lit_c[z] : C_DGREY);	/* (the darker pens too near the lit ones: Hatari's Falcon) */
	} else if (on) {
		pat_fill(&r, 1 + z);
	} else {
		fill(&r, C_WHITE);
		r.x = (short)(r.x + r.w / 2);
		r.y = (short)(r.y + r.h / 2);
		r.w = r.h = 1;
		fill(&r, C_BLACK);
	}
}

static void meter_box(int row)
{
	GRECT r;
	r.x = (short)(lw_work.x + met_x[row] - 1);
	r.y = (short)(meter_y(row) - 1);
	r.w = (short)(segs * seg_w + 2);
	r.h = (short)(seg_h + 2);
	frame(&r, C_BLACK);
	r.x++;
	r.y++;
	r.w = (short)(r.w - 2);
	r.h = (short)(r.h - 2);
	fill(&r, colour() ? C_BLACK : C_WHITE);
}

static void scale(int row, int pc_marks)
{
	short y = (short)(meter_y(row) + seg_h + 1), x0 = (short)(lw_work.x + met_x[row]), w = (short)(segs * seg_w);
	int t;
	for (t = 0; t <= 4; t++) {
		short x = (short)(x0 + t * w / 4 - (t == 4));
		line_col(x, y, x, (short)(y + 2), C_BLACK);
	}
	if (pc_marks) {
		small_text(x0, (short)(y + 3), "0", 1);
		small_text((short)(x0 + w / 2 - 6), (short)(y + 3), "50", 2);
		small_text((short)(x0 + w - 18), (short)(y + 3), "100", 3);
	}
}

/* a figure's white ground: its columns and 4 pixels either side, as an
   app's text_at may put the text on a byte (x + 3 rounded down: up to 4
   to the left, 3 to the right); the VDI's text drawn transparent, the
   last figure's edge stayed beside the new one where the ground didn't
   reach (the one-line view, 7 Dec 2026: its figures 2 pixels off a byte).
   The gaps beside a figure are wider: 5 to the meter, 2 cells after */
static void fig_ground(const GRECT *t)
{
	GRECT r = *t;
	r.x = (short)(r.x - 4);
	r.w = (short)(r.w + 8);
	fill(&r, C_WHITE);
}

static void figure(int row)
{
	const METER *m = &met[row];
	char b[16];
	GRECT r;
	r.x = (short)(lw_work.x + fig_x[row]);
	r.y = (short)(meter_y(row) - tdy);
	r.w = (short)(fig_c[row] * cw);
	r.h = ch;
	fig_ground(&r);
	if (m->pc < 0) {
		text_at(r.x, r.y, "  -", 3, 3, TX_BOLD);
		return;
	}
	if (m->fig[line][0]) {
		text_at(r.x, r.y, m->fig[line], (long)strlen(m->fig[line]), fig_c[row], TX_BOLD);
		return;
	}
	snprintf(b, sizeof(b), line ? "%3d%%" : "%3d %%", m->pc);	/* (drawn only when it changed) */
	text_at(r.x, r.y, b, (long)strlen(b), fig_c[row], TX_BOLD);
}

static void label(int row)
{
	const char *l = label_of(row);
	int has_sub = def->rows[row].kind == LW_METER && def->rows[row].sub;
	GRECT r;
	r.x = (short)(lw_work.x + lab_x[row]);
	r.y = (short)(meter_y(row) - tdy);
	r.w = (short)(line ? (short)strlen(l) * cw : lab_w - cw);
	r.h = (short)(has_sub && !line ? 2 * ch : ch);
	fill(&r, C_WHITE);
	text_at(r.x, r.y, l, (long)strlen(l), (short)(r.w / cw), TX_BOLD);
	if (has_sub && !line)
		grey_text(r.x, (short)(r.y + ch), sub[row], (short)(r.w / cw));
}

static void bar_draw(int row)
{
	BAR *b = &bar[row];
	GRECT r;
	short w = bar_w;
	int px = b->max > 0 && b->value > 0 ? (int)((b->value > b->max ? b->max : b->value) * w / b->max) : 0;
	r.x = (short)(lw_work.x + met_x[row] - 1);
	r.y = (short)(meter_y(row) - 1);
	r.w = (short)(w + 2);
	r.h = (short)(seg_h + 2);
	frame(&r, C_BLACK);
	r.x++;
	r.y++;
	r.h = (short)(seg_h);
	r.w = (short)px;
	if (colour())
		fill(&r, C_CYAN);
	else
		pat_fill(&r, 2);
	r.x = (short)(r.x + px);
	r.w = (short)(w - px);
	fill(&r, C_WHITE);
	b->px = px;
}

static void bar_text(int row)
{
	const BAR *b = &bar[row];
	GRECT r;
	r.x = (short)(lw_work.x + fig_x[row]);
	r.y = (short)(meter_y(row) - tdy);
	r.w = (short)(fig_c[row] * cw);
	r.h = ch;
	fig_ground(&r);
	{
		const char *f = b->value < 0 ? "  -" : b->fig[line];
		text_at(r.x, r.y, f, (long)strlen(f), fig_c[row], TX_BOLD);
	}
	if (b->max > 0 && b->end[0] && !line) {
		short y = (short)(meter_y(row) + seg_h + 4), x0 = (short)(lw_work.x + met_x[row]);
		GRECT s;
		s.x = (short)(x0 + bar_w - 6 * 6);
		s.y = y;
		s.w = 6 * 6;
		s.h = 8;
		fill(&s, C_WHITE);
		small_text((short)(x0 + bar_w - 6 * (short)strlen(b->end)), y, b->end, 6);
		small_text(x0, y, "0", 1);
	}
}

static void footer(void)
{
	GRECT r;
	r.x = (short)(lw_work.x + 1);
	r.y = (short)(lw_work.y + foot_y);
	r.w = (short)(lw_work.w - 2);
	r.h = ch;
	fill(&r, C_WHITE);
	grey_text((short)(lw_work.x + mx), r.y, foot, (short)((lw_work.w - 2 * mx) / cw));
}

/* everything, within the clip */
static void draw_all(void)
{
	int row, k;
	fill(&lw_work, C_WHITE);
	for (row = 0; row < nrows; row++) {
		if (!shown(row))
			continue;
		label(row);
		if (def->rows[row].kind == LW_METER) {
			meter_box(row);
			for (k = 0; k < segs; k++)
				draw_seg(row, k, k < met[row].lit || k == met[row].peak);
			if (!line)
				scale(row, 1);
			figure(row);
		} else {
			bar_draw(row);
			bar_text(row);
		}
	}
	if (line)
		return;
	for (row = 0; row < nrows; row++)
		if (def->rows[row].kind == LW_BAR)
			scale(row, 0);
	line_col((short)(lw_work.x + 1), (short)(lw_work.y + foot_y - 4), (short)(lw_work.x + lw_work.w - 2), (short)(lw_work.y + foot_y - 4),
		 C_DGREY);
	footer();
}

/* b cut to a: 0 when nothing is left (the AES's rc_intersect, kept here:
   gemui.h doesn't ask it of the app) */
static int cut(const GRECT *a, GRECT *b)
{
	short x1 = a->x > b->x ? a->x : b->x, y1 = a->y > b->y ? a->y : b->y;
	short x2 = a->x + a->w < b->x + b->w ? (short)(a->x + a->w) : (short)(b->x + b->w);
	short y2 = a->y + a->h < b->y + b->h ? (short)(a->y + a->h) : (short)(b->y + b->h);
	b->x = x1;
	b->y = y1;
	b->w = (short)(x2 - x1);
	b->h = (short)(y2 - y1);
	return x2 > x1 && y2 > y1;
}

/* the drawing fn once for each of the window's rectangles over area */
static void each(const GRECT *area, void (*fn)(void *), void *arg)
{
	GRECT r;
	if (lw <= 0)
		return;
	wind_update(BEG_UPDATE);
	graf_mouse(M_OFF, 0);
	forget();
	wind_get(lw, WF_FIRSTXYWH, &r.x, &r.y, &r.w, &r.h);
	while (r.w && r.h) {
		GRECT c = r;
		if (cut(area, &c) && cut(&lw_work, &c)) {
			clip_on(&c);
			fn(arg);
		}
		wind_get(lw, WF_NEXTXYWH, &r.x, &r.y, &r.w, &r.h);
	}
	clip_off();
	forget();
	graf_mouse(M_ON, 0);
	wind_update(END_UPDATE);
}

static void draw_all_fn(void *a)
{
	(void)a;
	draw_all();
}

/* a meter's changes: the segments that differ, its figure */
typedef struct {
	int row, lo, hi, opk, npk;
} SEGCHG;

static void seg_fn(void *a)
{
	const SEGCHG *c = a;
	const METER *m = &met[c->row];
	int k;
	for (k = c->lo; k < c->hi; k++)
		draw_seg(c->row, k, k < m->lit || k == m->peak);
	if (c->opk >= 0 && (c->opk < c->lo || c->opk >= c->hi))
		draw_seg(c->row, c->opk, c->opk < m->lit || c->opk == m->peak);
	if (c->npk >= 0 && (c->npk < c->lo || c->npk >= c->hi))
		draw_seg(c->row, c->npk, 1);
	figure(c->row);
}

/* its segments lit and held, from its figure and its most */
static void meter_segs(METER *m)
{
	int pc = m->pc, lit, pk;
	lit = pc > 0 ? (pc * segs + 50) / 100 : 0;
	if (pc > 0 && !lit)
		lit = 1;		/* (some load: a segment) */
	pk = pc >= 0 && m->most > pc ? (m->most * segs + 50) / 100 - 1 : -1;
	if (pk >= segs)
		pk = segs - 1;
	if (pk >= 0 && pk < lit)
		pk = -1;
	m->lit = lit;
	m->peak = pk;
}

void lw_meter(int row, int pc, const char *figure_text, const char *small_figure)
{
	METER *m;
	int lit, pk, i, most = 0, olit, opk, opc, omost, figs;
	if (row < 0 || !def || row >= nrows)
		return;
	m = &met[row];
	olit = m->lit, opk = m->peak, opc = m->pc, omost = m->most;
	figs = put(m->fig[0], sizeof(m->fig[0]), figure_text);
	figs |= put(m->fig[1], sizeof(m->fig[1]), small_figure);
	if (pc >= 0) {
		m->hist[m->hn++ % PEAK_S] = pc;
		for (i = 0; i < PEAK_S && i < m->hn; i++)
			if (m->hist[i] > most)
				most = m->hist[i];
	} else
		m->hn = 0;
	m->pc = pc;
	m->most = most;
	meter_segs(m);
	lit = m->lit;
	pk = m->peak;
	if (lw > 0 && shown(row) && (lit != olit || pk != opk || pc != opc || most != omost || figs)) {
		SEGCHG c;
		GRECT a;
		c.row = row;
		c.lo = olit < lit ? olit : lit;
		c.hi = olit < lit ? lit : olit;
		c.opk = opk;
		c.npk = pk;
		a.x = lw_work.x;
		a.y = (short)(meter_y(row) - tdy);
		a.w = lw_work.w;
		a.h = (short)((ch > seg_h ? ch : seg_h) + tdy);	/* (the figure's line too: ch 16, seg_h 14) */
		each(&a, seg_fn, &c);
	}
}

static void bar_fn(void *a)
{
	int row = (int)(long)a;
	bar_draw(row);
	bar_text(row);
}

void lw_bar(int row, long value, long max, const char *figure_text, const char *small_figure, const char *scale_end)
{
	BAR *b;
	int changed;
	if (row < 0 || !def || row >= nrows)
		return;
	b = &bar[row];
	changed = value != b->value || max != b->max;
	changed |= put(b->fig[0], sizeof(b->fig[0]), figure_text);
	changed |= put(b->fig[1], sizeof(b->fig[1]), small_figure);
	changed |= put(b->end, sizeof(b->end), scale_end);
	b->value = value;
	b->max = max;
	if (lw > 0 && shown(row) && changed) {
		GRECT a;
		a.x = lw_work.x;
		a.y = (short)(meter_y(row) - 1 - tdy);
		a.w = lw_work.w;
		a.h = (short)(seg_h + 12 + tdy);	/* (the bar and its scale's figures; small view, its figure) */
		each(&a, bar_fn, (void *)(long)row);
	}
}

static void sub_fn(void *a)
{
	label((int)(long)a);
}

void lw_sub(int row, const char *text)
{
	if (row < 0 || !def || row >= nrows || def->rows[row].kind != LW_METER || !def->rows[row].sub)
		return;			/* (a row with no second line: nothing to draw) */
	if (put(sub[row], sizeof(sub[row]), text) && lw > 0 && !line) {
		GRECT a;
		a.x = lw_work.x;
		a.y = meter_y(row);
		a.w = lab_w;
		a.h = (short)(2 * ch);
		each(&a, sub_fn, (void *)(long)row);
	}
}

static void foot_fn(void *a)
{
	(void)a;
	footer();
}

void lw_foot(const char *text)
{
	if (put(foot, sizeof(foot), text) && lw > 0 && !line) {
		GRECT a;
		a.x = lw_work.x;
		a.y = (short)(lw_work.y + foot_y);
		a.w = lw_work.w;
		a.h = ch;
		each(&a, foot_fn, 0);
	}
}

long lw_scale_ms(long seen, long cap)
{
	static const long steps[] = { 1000, 2000, 5000, 10000, 20000, 30000, 60000, 120000, 300000, 600000 };
	long s = 0;
	int i;
	if (cap <= 0)
		return cap;
	for (i = 0; i < (int)(sizeof(steps) / sizeof(steps[0])); i++)
		if (steps[i] >= seen) {
			s = steps[i];
			break;
		}
	if (!s)
		s = (seen + 599999) / 600000 * 600000;
	return s < cap ? s : cap;
}

static void lw_layout(void)
{
	short y, r, h, x;
	mx = cw;
	if (line) {
		/* side by side: the label, a meter of 10 segments 6 wide (a bar
		   40 wide), the figure */
		segs = SEGS_LINE;
		seg_w = 6;
		seg_h = ch >= 14 ? (short)(ch - 3) : 8;
		tdy = (short)((ch - seg_h) / 2);
		bar_w = 40;
		x = mx;
		for (r = 0; r < nrows; r++) {
			int is_bar = def->rows[r].kind == LW_BAR;
			const char *l = label_of(r);
			if (def->rows[r].no_small)
				continue;
			row_y[r] = (short)(4 + tdy);
			lab_x[r] = x;
			x = (short)(x + ((short)strlen(l) + 1) * cw);
			met_x[r] = x;
			x = (short)(x + (is_bar ? bar_w : segs * seg_w) + 6);
			fig_x[r] = x;
			fig_c[r] = (short)(is_bar ? 6 : 4);	/* ("123.4s", "100%") */
			x = (short)(x + fig_c[r] * cw + 2 * cw);
		}
		win_w = (short)(x - cw);
		win_h = (short)(ch + 8);
		foot_y = win_h;
		return;
	}
	segs = SEGS_FULL;
	tdy = 0;
	lab_w = (short)(def->lab_cols * cw);
	seg_w = 8;
	seg_h = ch >= 14 ? (short)(ch - 2) : 10;
	bar_w = (short)(segs * seg_w);
	y = (short)(ch / 2 + 4);
	for (r = 0; r < nrows; r++) {
		/* a meter (a bar), its scale's ticks and figures under it; a
		   meter with a second line two lines of text, the others one */
		row_y[r] = y;
		lab_x[r] = mx;
		met_x[r] = (short)(mx + lab_w);
		fig_x[r] = (short)(mx + lab_w + segs * seg_w + 2 * cw);
		fig_c[r] = 7;		/* ("100 %", "123.4 s") */
		h = (short)(seg_h + 11);
		if (def->rows[r].kind == LW_METER && def->rows[r].sub && h < 2 * ch)
			h = (short)(2 * ch);
		y = (short)(y + h + ch / 2 + 2);
	}
	foot_y = (short)(y + 2);
	win_w = (short)(fig_x[0] + fig_c[0] * cw + mx);
	win_h = (short)(foot_y + ch + 4);
}

int lw_is_open(void)
{
	return lw > 0;
}

int lw_small(void)
{
	return line;
}

static void say_window(short x, short y, short bw, short bh)
{
	char l[80];
	if (!def->nf)
		return;
	snprintf(l, sizeof(l), "%s window %d %d %d %d %s\n", def->nf, x, y, bw, bh, line ? "line" : "full");
	nf_debug(l);		/* (the rigs') */
}

int lw_open(const LW_DEF *d)
{
	short x, y, bw, bh;
	int r;
	if (lw > 0) {
		wind_set(lw, WF_TOP, 0, 0, 0, 0);
		return 1;
	}
	def = d;
	nrows = d->nrows < 0 ? 0 : d->nrows > LW_MAX_ROWS ? LW_MAX_ROWS : d->nrows;
	line = def->small_view ? def->small_view() : 0;
	lw_layout();
	wind_calc(0, LKIND, 0, 0, win_w, win_h, &x, &y, &bw, &bh);
	x = (short)(desk_x + (desk_w - bw) / 2);
	y = (short)(desk_y + desk_h - bh);
	{
		short sx, sy;
		if (def->place && def->place(&sx, &sy) && sx >= desk_x && sy >= desk_y && sx + bw <= desk_x + desk_w &&
		    sy + bh <= desk_y + desk_h) {
			x = sx;
			y = sy;
		}
	}
	lw = wind_create(LKIND, desk_x, desk_y, desk_w, desk_h);	/* (the most: the desk, for either view) */
	if (lw <= 0) {
		lw = -1;
		alert(1, "[3][No window is left for the Performance|window: close one, then try again.][ OK ]");
		return 0;
	}
	wind_set_str(lw, WF_NAME, " Performance ");
	x = wind_x8(LKIND, x, y, bw, bh);
	wind_open(lw, x, y, bw, bh);
	wind_get(lw, WF_WORKXYWH, &lw_work.x, &lw_work.y, &lw_work.w, &lw_work.h);
	memset(met, 0, sizeof(met));
	memset(bar, 0, sizeof(bar));
	for (r = 0; r < LW_MAX_ROWS; r++) {
		met[r].pc = -1;
		met[r].peak = -1;
		bar[r].value = bar[r].max = -1;
		sub[r][0] = 0;
	}
	foot[0] = 0;
	put(foot, sizeof(foot), def->foot);	/* (until the first look) */
	if (def->watch)
		def->watch(1);
	next_at = looked_at = 0;
	if (def->set_place)
		def->set_place(x, y, 1);
	say_window(x, y, bw, bh);
	return 1;
}

/* the other view: its place kept (inside the desk), drawn whole */
static void set_line(int l)
{
	short x, y, w, h, bw, bh, d;
	int r;
	line = l;
	lw_layout();
	for (r = 0; r < nrows; r++)
		meter_segs(&met[r]);
	wind_get(lw, WF_CURRXYWH, &x, &y, &w, &h);
	wind_calc(0, LKIND, 0, 0, win_w, win_h, &d, &d, &bw, &bh);
	if (x + bw > desk_x + desk_w)
		x = (short)(desk_x + desk_w - bw);
	if (y + bh > desk_y + desk_h)
		y = (short)(desk_y + desk_h - bh);
	if (x < desk_x)
		x = desk_x;
	if (y < desk_y)
		y = desk_y;
	x = wind_x8(LKIND, x, y, bw, bh);
	wind_set(lw, WF_CURRXYWH, x, y, bw, bh);
	wind_get(lw, WF_WORKXYWH, &lw_work.x, &lw_work.y, &lw_work.w, &lw_work.h);
	if (def->set_place)
		def->set_place(x, y, 1);
	if (def->set_small_view)
		def->set_small_view(line);
	each(&lw_work, draw_all_fn, 0);
	say_window(x, y, bw, bh);
}

/* a click in it: let go over it, the other view */
int lw_button(const AEVENT *ev, void (*idle)(void), void (*msg)(short *m))
{
	short dx, dy;
	GRECT r;
	if (lw <= 0 || wind_find(ev->mx, ev->my) != lw)
		return 0;
	if (!(ev->mbutton & 1) || ev->mx < lw_work.x || ev->my < lw_work.y || ev->mx >= lw_work.x + lw_work.w ||
	    ev->my >= lw_work.y + lw_work.h)
		return 1;
	r = lw_work;
	if (press_track(&r, ev->mx, ev->my, idle, msg, &dx, &dy) == PRESS_IN && lw > 0)
		set_line(!line);
	return 1;
}

static void keep_place(int open)
{
	short x, y, w, h;
	if (lw <= 0)
		return;
	wind_get(lw, WF_CURRXYWH, &x, &y, &w, &h);
	if (def->set_place)
		def->set_place(x, y, open);
}

void lw_quitting(void)
{
	keep_place(1);
}

void lw_close(void)
{
	keep_place(0);
	if (lw > 0) {
		wind_close(lw);
		wind_delete(lw);
	}
	lw = -1;
	if (def && def->watch)
		def->watch(0);
}

int lw_message(short *msg)
{
	if (lw <= 0 || msg[3] != lw)
		return 0;
	switch (msg[0]) {
	case WM_REDRAW: {
		GRECT a;
		a.x = msg[4];
		a.y = msg[5];
		a.w = msg[6];
		a.h = msg[7];
		each(&a, draw_all_fn, 0);
		break;
	}
	case WM_TOPPED:
		wind_set(lw, WF_TOP, 0, 0, 0, 0);
		next_at = 0;	/* (on top again: a look at once, not after the back's wait) */
		break;
	case WM_BOTTOMED:
		wind_set(lw, WF_BOTTOM, 0, 0, 0, 0);
		break;
	case WM_CLOSED:
		lw_close();
		break;
	case WM_MOVED:
		msg[4] = wind_x8(LKIND, msg[4], msg[5], msg[6], msg[7]);
		wind_set(lw, WF_CURRXYWH, msg[4], msg[5], msg[6], msg[7]);
		wind_get(lw, WF_WORKXYWH, &lw_work.x, &lw_work.y, &lw_work.w, &lw_work.h);
		break;
	default:
		return 0;
	}
	return 1;
}

/* each turn: a look each second while the window is on top, each
   LOOK_BACK while another window is (asked once a second: one wind_get) */
void lw_step(void)
{
	unsigned long now;
	short top, d;
	if (lw <= 0 || !def->look)
		return;
	now = tos_hz200();
	if (next_at && (long)(now - next_at) < 0)
		return;
	next_at = now + LOOK_TOP;
	if (looked_at && now - looked_at < LOOK_BACK && wind_get(0, WF_TOP, &top, &d, &d, &d) && top != lw)
		return;
	looked_at = now;
	def->look();
	if (def->nf && nf_on) {
		/* (the rigs (NATFEATS=1 only): the text height the window leaves for the others,
		   which take it as set; EPlay's 4 Dec 2026) */
		short at[10];
		char d[64];
		vqt_attributes(vdi_h, at);
		snprintf(d, sizeof(d), "%s height %d of %d\n", def->nf, at[7], ch >= 16 ? 13 : 6);
		nf_debug(d);
	}
}
