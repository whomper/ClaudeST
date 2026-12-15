/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * The family's progress bar (progbar.h; the guidelines 5.9).
 */
#include "gemui.h"
#include "progbar.h"
#include <stdlib.h>

static short npen = 1, pen[PB_SHADES];

/* the blue's ends, in the VDI's 0 to 1000 */
static const short dark[3] = { 0, 40, 330 };
static const short light[3] = { 620, 800, 1000 };

static long dist(const short *a, const short *b)
{
	/* the differences are within -1000..1000: 16 bits by 16, the 68000's
	   own muls, not libgcc's 32-bit multiply */
	short dr = (short) (a[0] - b[0]), dg = (short) (a[1] - b[1]), db = (short) (a[2] - b[2]);
	return 3 * ((long) dr * dr) + 4 * ((long) dg * dg) + 2 * ((long) db * db);	/* (pen_nearest's weights) */
}

/* the 256-colour search's state (progbar_pens on its stack; progbar_pens_step
   in a block it allocates at its first call and frees at its end, so that an
   app that never steps keeps no more than these two pointers) */
typedef struct {
	short want[PB_SHADES][3], cand[256], nc, g_rgb[3];
	long bd[PB_SHADES];
} SEARCH;
typedef struct {
	SEARCH s;
	short asked, matched;		/* pens asked so far; candidates matched (-1: none yet) */
	short pal[256][3];		/* pens 0 to asked - 1, read here instead of the VDI again */
} STEP;
static STEP *step;
static const short (*given)[3];	/* the app's palette (progbar_pens_from) */

static void color(short h, short p, short *rgb)
{
	const short *c = given ? given[p] : step && p < step->asked ? step->pal[p] : 0;
	if (!c) {
		vq_color(h, p, rgb);
		return;
	}
	rgb[0] = c[0];
	rgb[1] = c[1];
	rgb[2] = c[2];
}

/* black: the darkest of the first n pens */
static short black_pen(short h, short n)
{
	/* pen 1, GEM's black, unless another is darker: EmuTOS in ST high
	   answers both pens 1000,1000,1000, and the first of a tie was pen 0,
	   white on white (EPDF's bar not shown, 3 Nov 2026) */
	short p, best = 1, rgb[3];
	long bl;
	color(h, 1, rgb);
	bl = 299L * rgb[0] + 587L * rgb[1] + 114L * rgb[2];
	for (p = 0; p < n; p++) {
		long l;
		if (p == 1)
			continue;
		color(h, p, rgb);
		l = 299L * rgb[0] + 587L * rgb[1] + 114L * rgb[2];
		if (l < bl) {
			bl = l;
			best = p;
		}
	}
	return best;
}

/* the 256-colour search (progbar_pens), in parts that progbar_pens_step
   can spread over an app's idle turns: the blue pens (cand) taken as the
   palette is asked, then the nearest to each of the ramp's steps, then
   the picks in order, all in a SEARCH */

/* pen p, of colour rgb, is a blue the bar can use on the ground (g_rgb) */
static int blue(const SEARCH *q, const short *rgb, short p, short ground)
{
	short mx = rgb[2], mn = rgb[0] < rgb[1] ? rgb[0] : rgb[1];
	if (p == ground)
		return 0;
	/* blue is the strongest and the colour is not a grey: 250 of 1000 */
	if (rgb[0] > mx || rgb[1] > mx || mx - mn < 250)
		return 0;
	/* hue 195 to 250 degrees: 240 + 60 * (r - g) / (b - min) */
	if (60L * (rgb[0] - rgb[1]) < -45L * (mx - mn) || 60L * (rgb[0] - rgb[1]) > 10L * (mx - mn))
		return 0;
	/* not a violet: red under green, but in a navy (both dark):
	   a cube's equal red and green (#333388, #6666cc, #9999ff)
	   were violets among the blues, the bar's steps blue and
	   purple in turn (EWeb's 256 colours, decided 16 Nov 2026) */
	if (rgb[0] >= rgb[1] && rgb[0] > mx / 8)
		return 0;
	return dist(rgb, q->g_rgb) >= 3000L;	/* (too near the ground, it wouldn't show) */
}

/* the ramp's steps, none matched yet; no blue at all: any pen but the
   ground's is a candidate (the nearest pen of any to each step) */
static void ramp(SEARCH *q, short ground)
{
	short i, p;
	for (i = 0; i < PB_SHADES; i++) {
		int c;
		for (c = 0; c < 3; c++)
			q->want[i][c] = (short) (dark[c] + (long) (light[c] - dark[c]) * i / (PB_SHADES - 1));
		q->bd[i] = 0x7fffffffL;
		pen[i] = -1;
	}
	if (q->nc == 0)
		for (p = 0; p < 256; p++)
			if (p != ground)
				q->cand[q->nc++] = p;
}

/* candidate j against each step: the nearest so far kept (a sum of three
   squares: given up once its first terms are no nearer) */
static void match(SEARCH *q, short h, short j)
{
	short rgb[3], i;
	color(h, q->cand[j], rgb);
	for (i = 0; i < PB_SHADES; i++) {
		short dr = (short) (rgb[0] - q->want[i][0]), dg = (short) (rgb[1] - q->want[i][1]),
		      db = (short) (rgb[2] - q->want[i][2]);
		long d = 3 * ((long) dr * dr);
		if (d >= q->bd[i])
			continue;
		d += 4 * ((long) dg * dg);
		if (d >= q->bd[i])
			continue;
		d += 2 * ((long) db * db);	/* (dist's) */
		if (d < q->bd[i]) {
			q->bd[i] = d;
			pen[i] = q->cand[j];
		}
	}
}

/* the picks, each pen once, dark to light */
static void order(short h)
{
	short i, rgb[3];
	long lm[PB_SHADES];
	npen = 0;
	for (i = 0; i < PB_SHADES; i++) {
		short k, at, cur = pen[i];
		long l;
		if (cur < 0)
			continue;
		for (k = 0; k < npen && pen[k] != cur; k++)
			;
		if (k < npen)
			continue;
		color(h, cur, rgb);
		l = 299L * rgb[0] + 587L * rgb[1] + 114L * rgb[2];
		for (at = npen; at > 0 && lm[at - 1] > l; at--) {
			lm[at] = lm[at - 1];
			pen[at] = pen[at - 1];
		}
		lm[at] = l;
		pen[at] = cur;
		npen++;
	}
	if (npen == 0)
		pen[npen++] = 1;
}

static void step_end(void)
{
	free(step);
	step = 0;
}

void progbar_pens(short h, short ground)
{
	short g[3], rgb[3], p, j;
	if (step)
		step_end();	/* (a step's search, if one was going on, starts again) */
	color(h, ground, g);
	if (planes == 8) {
		/* 256 colours: each of PB_SHADES steps is the pen nearest to its blue
		   on a smooth ramp from deep navy to sky blue, among the pens that are
		   blue at all (pens 16 and up hold whatever palette is loaded: TOS 4's
		   has no light blue, NVDI's and EWeb's do; found again when it
		   changes, the app's call), never the ground's own. Blue is a hue
		   band, not "more blue than green": in a coarse palette the teals and
		   purples next to it made the steps jump (EPDF's shots, 3 Nov 2026).
		   The picks are sorted dark to light, each pen once. */
		SEARCH q;
		q.g_rgb[0] = g[0], q.g_rgb[1] = g[1], q.g_rgb[2] = g[2];
		q.nc = 0;
		for (p = 0; p < 256; p++) {
			color(h, p, rgb);
			if (blue(&q, rgb, p, ground))
				q.cand[q.nc++] = p;
		}
		ramp(&q, ground);
		for (j = 0; j < q.nc; j++)
			match(&q, h, j);
		order(h);
	} else if (planes == 4) {
		/* 16 colours: pens 1 to 15 in order, less any the ground's
		   colour (white, the bar's light grey) */
		npen = 0;
		for (p = 1; p < 16; p++) {
			color(h, p, rgb);
			if (p == ground || dist(rgb, g) < 3000L)
				continue;
			pen[npen++] = p;
		}
		if (npen == 0)
			pen[npen++] = black_pen(h, 16);
	} else {
		/* mono, 4 colours, true colour: black */
		npen = 1;
		pen[0] = black_pen(h, planes < 4 ? (short) (1 << planes) : 16);
	}
}

int progbar_pens_step(short h, short ground, short n)
{
	short k;
	if (planes != 8) {
		progbar_pens(h, ground);	/* (16 pens at most) */
		return 1;
	}
	if (!step) {
		if ((step = (STEP *) malloc(sizeof(STEP))) == 0) {
			progbar_pens(h, ground);	/* (no memory for the parts: at once) */
			return 1;
		}
		vq_color(h, ground, step->s.g_rgb);
		step->s.nc = 0;
		step->asked = 0;
		step->matched = -1;
	}
	/* n pens asked, each a candidate or not */
	for (; n > 0 && step->asked < 256; n--, step->asked++) {
		short *c = step->pal[step->asked];
		vq_color(h, step->asked, c);
		if (blue(&step->s, c, step->asked, ground))
			step->s.cand[step->s.nc++] = step->asked;
	}
	if (step->asked < 256)
		return 0;
	if (step->matched < 0) {
		ramp(&step->s, ground);
		step->matched = 0;
	}
	/* then n candidates matched a call */
	for (k = n > 0 ? n : 1; k > 0 && step->matched < step->s.nc; k--, step->matched++)
		match(&step->s, h, step->matched);
	if (step->matched < step->s.nc)
		return 0;
	order(h);		/* (from what was asked: no VDI call) */
	step_end();
	return 1;
}

void progbar_fill(short h, short x, short y, short w, short hh, short from, short to)
{
	short i, a, b, pxy[4], was[5];
	if (from < 0)
		from = 0;
	if (to > PB_FULL)
		to = PB_FULL;
	if (from >= to || w <= 0 || hh <= 0)
		return;
	a = (short) ((long) w * from / PB_FULL);
	b = (short) ((long) w * to / PB_FULL);
	if (a >= b)
		return;
	/* the fill's state as the app left it, put back at the end: an app that
	   keeps its last fill colour (EFTP's draw.c) drew its next box in the
	   bar's last blue (a report of 28 Nov 2026) */
	vqf_attributes(h, was);
	vsf_interior(h, 1);	/* FIS_SOLID */
	vsf_perimeter(h, 0);
	vswr_mode(h, 1);	/* MD_REPLACE */
	for (i = 0; i < npen; i++) {
		/* each pen's place along the bar: from s to e */
		short s = (short) ((long) w * i / npen), e = (short) ((long) w * (i + 1) / npen);
		if (s < a)
			s = a;
		if (e > b)
			e = b;
		if (s >= e)
			continue;
		vsf_color(h, pen[i]);
		pxy[0] = x + s;
		pxy[1] = y;
		pxy[2] = x + e - 1;
		pxy[3] = y + hh - 1;
		v_bar(h, pxy);
	}
	vsf_interior(h, was[0]);
	vsf_color(h, was[1]);
	vsf_style(h, was[2]);
	vswr_mode(h, was[3]);
	vsf_perimeter(h, was[4]);
}

short progbar_npens(void)
{
	return npen;
}

short progbar_pen(short i)
{
	return i >= 0 && i < npen ? pen[i] : -1;
}

void progbar_pens_from(short ground, const short (*palette)[3])
{
	given = palette;
	progbar_pens(0, ground);	/* (no VDI call: h unused) */
	given = 0;
}

/* (last in the file: an app that starts calling it moves nothing else of progbar.o) */
short progbar_left(char *out, short size, unsigned long secs)
{
	char t[24], d[12];
	const char *unit;
	unsigned long v;
	short n = 0, k = 0;
	if (size <= 0)
		return 0;
	if (!secs) {
		out[0] = 0;
		return 0;
	}
	if (secs >= 3600) {
		v = (secs + 1800) / 3600;
		unit = " h left";
	} else if (secs >= 60) {
		v = (secs + 30) / 60;
		unit = " min left";
	} else {
		v = secs < 5 ? 5 : (secs + 4) / 5 * 5;
		unit = " s left";
	}
	do
		d[k++] = (char)('0' + v % 10);
	while ((v /= 10) && k < (short)sizeof(d));
	while (k)
		t[n++] = d[--k];
	while (*unit)
		t[n++] = *unit++;
	if (n > size - 1)
		n = size - 1;
	for (k = 0; k < n; k++)
		out[k] = t[k];
	out[n] = 0;
	return n;
}
