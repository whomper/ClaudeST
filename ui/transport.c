/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * transport.c - a player's controls (transport.h), from EPlay's bar.c.
 */
#include <string.h>
#include <stdio.h>
#include "transport.h"
#include "text.h"
#include "dialog.h"
#include "xalloc.h"

short tp_pen[TP_PENS];
int tp_mono;
int tp_skip_drawn = -1;
GRECT tp_clip;

#define p_bar tp_pen[TP_BAR]
#define p_txt tp_pen[TP_TXT]
#define p_dim tp_pen[TP_DIM]
#define p_acc tp_pen[TP_ACC]
#define p_trk tp_pen[TP_TRK]
#define p_alt tp_pen[TP_ALT]
#define p_hdr tp_pen[TP_HDR]

static unsigned short *pool;
static long pool_words, pool_used;
static void (*sys_font)(void);

void tp_init(unsigned short *p, long words, void (*sysfont)(void))
{
	pool = p;
	pool_words = p ? words : 0;
	sys_font = sysfont;
}

/* ---- the pens ---- */

static int themed;
static short saved[TP_PENS][3];
static const short theme[TP_PENS][3] = {
	{ 114, 133, 188 },		/* #1d2230 the strip */
	{ 1000, 1000, 1000 },		/* its text */
	{ 643, 671, 722 },		/* #a4abb8 dim */
	{ 247, 714, 1000 },		/* #3fb6ff the accent */
	{ 290, 318, 380 },		/* #4a5161 the track */
	{ 945, 953, 965 },		/* #f1f3f6 a list's other rows */
	{ 290, 322, 384 },		/* #4a5262 a list's header */
};

static short (*bar_pal)[3];	/* the screen's 256 pens, while they are searched */
static short n_pens = 256;	/* the pens searched: 192 with TPC_PIC, 16 with TPC_SYS */

/* the nearest of the screen's 256 pens to a theme colour (pen_nearest's
   weights), not one of the pens in not[0..nn-1] while another is near.
   A pen is left as soon as its sum passes the best (the green and blue
   terms not multiplied for most), and not[] looked at only for a pen
   that is the nearest so far */
static short nearest256(const short *want, const short *not, int nn)
{
	short p, best = 1;
	long bd = 0x7fffffffL;
	int k;
	for (p = 0; p < n_pens; p++) {
		const short *c = bar_pal[p];
		short dr = (short)(c[0] - want[0]), dg, db;
		long d = 3 * ((long)dr * dr);
		if (d >= bd)
			continue;
		dg = (short)(c[1] - want[1]);
		d += 4 * ((long)dg * dg);
		if (d >= bd)
			continue;
		db = (short)(c[2] - want[2]);
		d += 2 * ((long)db * db);
		if (d >= bd)
			continue;
		for (k = 0; k < nn; k++)
			if (not[k] == p)
				break;
		if (k < nn)
			continue;
		bd = d;
		best = p;
		if (!d)
			break;
	}
	return best;
}

/* the search's answers on the standard palettes, TOS 4's (NVDI's the
   same) and EmuTOS's: the pens it finds there and the colours they hold.
   While a screen's pens still hold those colours, they are taken and the
   256 reads and the search (32 ms on a stock Falcon, at every start) are
   left out; a picture that changes them (or a palette of its own) has
   the 256 searched */
#define NSTD 2
static const struct {
	short pen[TP_PENS];
	short rgb[TP_PENS][3];
} std_pal[NSTD] = {
	{ { 255, 0, 253, 80, 254, 250, 254 },
	  { { 102, 102, 102 }, { 1000, 1000, 1000 }, { 702, 702, 702 }, { 200, 800, 1000 },
	    { 302, 302, 302 }, { 949, 949, 949 }, { 302, 302, 302 } } },
	{ { 29, 0, 21, 73, 26, 17, 26 },
	  { { 133, 133, 133 }, { 1000, 1000, 1000 }, { 667, 667, 667 }, { 0, 733, 1000 },
	    { 333, 333, 333 }, { 933, 933, 933 }, { 333, 333, 333 } } },
};

/* 1 if the screen's pens hold standard palette n's colours (and none
   of them is past the pens searched) */
static int std_holds(int n)
{
	short c[3];
	int k, j;
	for (k = 0; k < TP_PENS; k++)
		if (std_pal[n].pen[k] >= n_pens)
			return 0;
	for (k = 0; k < TP_PENS; k++) {
		for (j = 0; j < k && std_pal[n].pen[j] != std_pal[n].pen[k]; j++)
			;
		if (j < k)
			continue;	/* (a pen read already) */
		vq_color(vdi_h, std_pal[n].pen[k], c);
		if (c[0] != std_pal[n].rgb[k][0] || c[1] != std_pal[n].rgb[k][1] || c[2] != std_pal[n].rgb[k][2])
			return 0;
	}
	return 1;
}

void tp_colours(int flags)
{
	int i;
	tp_mono = planes < 2 || (flags & TPC_MONO);
	n_pens = flags & TPC_SYS ? 16 : flags & TPC_PIC ? 192 : 256;
	themed = planes > 8 && !tp_mono;
	if (planes == 8 && !tp_mono) {
		short not[3];
		for (i = 0; i < NSTD && !std_holds(i); i++)
			;
		if (flags & TPC_SYS)
			i = NSTD;	/* (the standard palette's pens are past 15: searched) */
		if (i < NSTD) {
std:
			p_bar = std_pal[i].pen[0];
			p_txt = std_pal[i].pen[1];
			p_dim = std_pal[i].pen[2];
			p_acc = std_pal[i].pen[3];
			p_trk = std_pal[i].pen[4];
			p_alt = std_pal[i].pen[5];
			p_hdr = std_pal[i].pen[6];
		} else {
			/* (taken for the search alone, not kept: 1.5 KB more program
			   made a stock Falcon's start 20 ms slower, EPlay 1.57's gate) */
			bar_pal = x_alloc(256L * sizeof *bar_pal, 3);
			if ((long)bar_pal <= 0) {
				bar_pal = 0;
				i = 0;
				goto std;
			}
			for (i = 0; i < 256; i++)
				vq_color(vdi_h, (short)i, bar_pal[i]);
			p_bar = nearest256(theme[0], 0, 0);
			not[0] = p_bar;
			p_txt = nearest256(theme[1], not, 1);
			not[1] = p_txt;
			p_dim = nearest256(theme[2], not, 2);
			p_acc = nearest256(theme[3], not, 2);
			not[2] = p_acc;
			p_trk = nearest256(theme[4], not, 3);
			p_alt = nearest256(theme[5], not, 1);
			p_hdr = nearest256(theme[6], not + 1, 1);
			Mfree(bar_pal);
			bar_pal = 0;
		}
	} else if (themed) {
		for (i = 0; i < TP_PENS; i++) {
			vq_color(vdi_h, 16 + i, saved[i]);
			vs_color(vdi_h, 16 + i, theme[i]);
		}
		p_bar = 16;
		p_txt = 17;
		p_dim = 18;
		p_acc = 19;
		p_trk = 20;
		p_alt = 21;
		p_hdr = 22;
	} else if (tp_mono) {
		p_bar = 1;
		p_txt = p_dim = p_acc = p_trk = 0;
		p_alt = 0;
		p_hdr = 1;
	} else {
		short n = (short)(1 << planes);
		p_bar = 1;
		p_txt = 0;
		p_dim = pen_nearest(vdi_h, n, 643, 671, 722, 0);
		p_acc = pen_nearest(vdi_h, n, 247, 714, 1000, 0);
		p_trk = pen_nearest(vdi_h, n, 290, 318, 380, 0);
		p_alt = 0;
		p_hdr = pen_nearest(vdi_h, n, 290, 322, 384, 1);
		if (p_dim == p_bar)
			p_dim = 0;
		if (p_acc == p_bar)
			p_acc = 0;
		if (p_trk == p_bar || p_trk == p_acc)
			p_trk = p_dim;
	}
}

void tp_colours_back(void)
{
	int i;
	if (themed)
		for (i = 0; i < TP_PENS; i++)
			vs_color(vdi_h, 16 + i, saved[i]);
}

/* ---- the drawing ---- */

static short cur_fill = -1, cur_pat = -1, cur_line = -1, cur_tcol = -1, cur_fx = -1;

void tp_forget(void)
{
	cur_fill = cur_pat = cur_line = cur_tcol = cur_fx = -1;
}

static void rect(GRECT *r, short x, short y, short w, short h)
{
	r->x = x;
	r->y = y;
	r->w = w;
	r->h = h;
}

/* b cut to a; 0 when nothing is left */
static int cut(const GRECT *a, GRECT *b)
{
	short x1 = a->x > b->x ? a->x : b->x, y1 = a->y > b->y ? a->y : b->y;
	short x2 = a->x + a->w < b->x + b->w ? a->x + a->w : b->x + b->w;
	short y2 = a->y + a->h < b->y + b->h ? a->y + a->h : b->y + b->h;
	b->x = x1;
	b->y = y1;
	b->w = x2 - x1;
	b->h = y2 - y1;
	return x2 > x1 && y2 > y1;
}

void tp_begin(const GRECT *clip)
{
	short pxy[4];
	tp_forget();
	tp_clip = *clip;
	pxy[0] = clip->x;
	pxy[1] = clip->y;
	pxy[2] = clip->x + clip->w - 1;
	pxy[3] = clip->y + clip->h - 1;
	text_clip(vdi_h, pxy);
	vswr_mode(vdi_h, 2);		/* (text over its ground: transparent) */
	vsl_type(vdi_h, 1);
}

void tp_end(void)
{
	text_noclip(vdi_h);
}

void tp_box(short x, short y, short w, short h, short pen, int pat)
{
	short p[4];
	if (w <= 0 || h <= 0)
		return;
	if (cur_pat != pat) {
		vsf_interior(vdi_h, pat ? 2 : 1);
		if (pat)
			vsf_style(vdi_h, 4);
		vsf_perimeter(vdi_h, 0);
		cur_pat = pat;
	}
	if (cur_fill != pen) {
		vsf_color(vdi_h, pen);
		cur_fill = pen;
	}
	p[0] = x;
	p[1] = y;
	p[2] = x + w - 1;
	p[3] = y + h - 1;
	vr_recfl(vdi_h, p);
}

static void gbox(const GRECT *r, short pen)
{
	tp_box(r->x, r->y, r->w, r->h, pen, 0);
}

void tp_line(short x1, short y1, short x2, short y2, short pen)
{
	short p[4];
	if (cur_line != pen) {
		vsl_color(vdi_h, pen);
		cur_line = pen;
	}
	p[0] = x1;
	p[1] = y1;
	p[2] = x2;
	p[3] = y2;
	v_pline(vdi_h, 2, p);
}

void tp_text_attr(short pen, short fx)
{
	if (cur_tcol != pen) {
		vst_color(vdi_h, pen);
		cur_tcol = pen;
	}
	if (cur_fx != fx) {
		vst_effects(vdi_h, fx);
		cur_fx = fx;
	}
}

void tp_text(short x, short y, const char *s, short cols, short pen, short fx)
{
	long n = (long)strlen(s);
	if (n > cols)
		n = cols;
	if (n <= 0)
		return;
	if (sys_font)
		sys_font();
	if (!(cw & 7))
		x = (x + 3) & ~7;
	tp_text_attr(pen, fx);
	text_n(vdi_h, x, y, s, n);
}

/* ---- the masks ---- */

static int mask_new(TP_MASK *m, short w, short h)
{
	long n;
	m->w = w;
	m->h = h;
	m->wpl = (short)((w + 15) / 16);
	n = (long)m->wpl * h;
	m->bits = 0;
	if (!pool || pool_used + n > pool_words)
		return 0;
	m->bits = pool + pool_used;
	pool_used += n;
	memset(m->bits, 0, (size_t)n * 2);
	return 1;
}

/* row y's pixels x0 to x1-1 set, a word at a time (a pixel at a time,
   with the disc's square root counted up for each row, took 2 ms more of
   EPlay's start on a Falcon than its bar.c did: the speed run, 6 Dec 2026) */
static void mask_run(TP_MASK *m, short y, short x0, short x1)
{
	unsigned short *w, *e;
	unsigned short a, b;
	if (x1 <= x0)
		return;
	w = m->bits + (long)y * m->wpl + (x0 >> 4);
	e = m->bits + (long)y * m->wpl + ((x1 - 1) >> 4);
	a = (unsigned short)(0xffffu >> (x0 & 15));
	b = (unsigned short)(0xffffu << (15 - ((x1 - 1) & 15)));
	if (w == e) {
		*w |= a & b;
		return;
	}
	*w++ |= a;
	while (w < e)
		*w++ = 0xffff;
	*e |= b;
}

/* a disc 2r across: row dy (-r to r-1) is 2dx wide, dx the whole square
   root of (4r*r - (2dy+1)^2) / 4, which is r*r - ((2dy+1)^2 + 3) / 4 (an
   odd number's square is one more than a multiple of 4). The root carried
   from row to row (it moves by a little each row), the squares kept by
   adding: no multiply, division or search in the loop, for the 68000 */
int tp_mask_disc(TP_MASK *m, short r)
{
	short dy, dx = 0;
	long rr = (long)r * r, yy = 1 - 2L * r, y2 = yy * yy, sq = 0, v;
	if (!mask_new(m, 2 * r, 2 * r))
		return 0;
	for (dy = -r; dy < r; dy++) {
		v = rr - ((y2 + 3) >> 2);
		while (sq + 2 * dx + 1 <= v) {	/* (dx+1)^2 */
			sq += 2 * dx + 1;
			dx++;
		}
		while (sq > v) {
			dx--;
			sq -= 2 * dx + 1;
		}
		mask_run(m, dy + r, r - dx, r + dx);
		y2 += 4 * yy + 4;		/* (yy+2)^2 */
		yy += 2;
	}
	return 1;
}

/* pointing right (dir 1) or left (-1), w by h */
static void mask_tri(TP_MASK *m, short w, short h, int dir)
{
	short i;
	if (!mask_new(m, w, h))
		return;
	for (i = 0; i < h; i++) {
		short d = i < h - 1 - i ? i : h - 1 - i;
		short len = (short)(((long)w * (2 * d + 1) + h - 1) / h);
		if (len > w)
			len = w;
		mask_run(m, i, dir > 0 ? 0 : w - len, dir > 0 ? len : w);
	}
}

/* the 10 s buttons' sign (EPlay, 17-18 Nov 2026: clear arrows, a thinner
   ring, no bigger than the other buttons, a smaller 10 centred): a ring a
   pixel wide, its end turned into an arrowhead pointing down and a gap
   after it, a pixel clear of a small "10" (3 by 5) centred in it; drawn
   by hand, a pixel at a time, for the VGA's square pixels (18
   by 13, Previous and Next 11 high) and for a low resolution's flat ones
   (18 by 9). Bit 0 of each row its right-hand pixel */
static const unsigned long skip_big[2][13] = {	/* 18 by 13: back, forward */
	{ 0x00FC0UL, 0x03870UL, 0x06018UL, 0x04008UL, 0x0C5CCUL, 0x3ED44UL,
	  0x1C544UL, 0x08544UL, 0x005CCUL, 0x04008UL, 0x06018UL, 0x03870UL,
	  0x00FC0UL
	},
	{ 0x00FC0UL, 0x03870UL, 0x06018UL, 0x04008UL, 0x0C5CCUL, 0x08D5FUL,
	  0x0854EUL, 0x08544UL, 0x0C5C0UL, 0x04008UL, 0x06018UL, 0x03870UL,
	  0x00FC0UL
	}
};
static const unsigned long skip_small[2][9] = {	/* 18 by 9: back, forward */
	{ 0x01FE0UL, 0x07038UL, 0x0C5CCUL, 0x3ED44UL, 0x1C544UL, 0x00544UL,
	  0x045CCUL, 0x07038UL, 0x01FE0UL
	},
	{ 0x01FE0UL, 0x07038UL, 0x0C5CCUL, 0x08D5FUL, 0x0854EUL, 0x08540UL,
	  0x0C5C8UL, 0x07038UL, 0x01FE0UL
	}
};

static void mask_skip(TP_MASK *m, int big, int fwd)
{
	short w = 18, h = big ? 13 : 9, y;
	const unsigned long *rows = big ? skip_big[fwd] : skip_small[fwd];
	if (!mask_new(m, w, h))
		return;
	/* (a row in one step: its bits to the top of a long, two words; not
	   a pixel at a time, a shift each, 5 ms on an 8 MHz 68000) */
	for (y = 0; y < h; y++) {
		unsigned long v = rows[y] << (32 - w);
		m->bits[y * m->wpl] = (unsigned short)(v >> 16);
		m->bits[y * m->wpl + 1] = (unsigned short)v;
	}
}

void tp_mask_draw(const TP_MASK *m, short x, short y, short pen)
{
	GRECT r;
	MFDB src, dst;
	short pxy[8], colors[2];
	if (!m->bits)
		return;
	rect(&r, x, y, m->w, m->h);
	if (!cut(&tp_clip, &r))
		return;
	memset(&src, 0, sizeof(src));
	memset(&dst, 0, sizeof(dst));
	src.fd_addr = m->bits;
	src.fd_w = (short)(m->wpl * 16);
	src.fd_h = m->h;
	src.fd_wdwidth = m->wpl;
	src.fd_nplanes = 1;
	pxy[0] = r.x - x;
	pxy[1] = r.y - y;
	pxy[2] = pxy[0] + r.w - 1;
	pxy[3] = pxy[1] + r.h - 1;
	pxy[4] = r.x;
	pxy[5] = r.y;
	pxy[6] = r.x + r.w - 1;
	pxy[7] = r.y + r.h - 1;
	colors[0] = pen;
	colors[1] = 0;
	vrt_cpyfm(vdi_h, 2, pxy, &src, &dst, colors);	/* transparent */
}

/* ---- the layout ---- */

static GRECT w_ctl, w_pos, w_track, w_vol;
static GRECT b_btn[TP_NEXT + 1];	/* by TP_PREV .. TP_NEXT */
static short rad;
static TP_MASK k_ptri, k_prev, k_next, k_spk, k_back, k_fwd;

void tp_layout(const GRECT *ctl, const GRECT *vol)
{
	short y, mid, bw, gap, sw, h = ctl->h;
	w_ctl = *ctl;
	rect(&w_vol, vol->x + 18, ctl->y + h - 6 - ch / 2 - 5, vol->w - 18, 10);
	/* Previous, 10 s back, Play/Pause, 10 s forward, Next, the position
	   under them. The 10 s buttons either side of Play/Pause, Previous and
	   Next a button further out (EPlay, 17 Nov 2026) */
	rad = (ch * 13 + 8) / 16;		/* the round button's radius: 13 on VGA */
	bw = (ch * 22 + 8) / 16;
	gap = 6;
	mid = w_ctl.x + w_ctl.w / 2;
	y = ctl->y + 6;
	rect(&b_btn[TP_PLAY], mid - rad, y, 2 * rad, 2 * rad);
	sw = ch >= 16 ? bw : bw + 7;	/* (the 10 s buttons: room for the "10" in a low resolution's flat pixels) */
	rect(&b_btn[TP_BACK], mid - rad - gap - sw, y + rad - bw / 2, sw, bw);
	rect(&b_btn[TP_FWD], mid + rad + gap, y + rad - bw / 2, sw, bw);
	rect(&b_btn[TP_PREV], mid - rad - 2 * gap - sw - bw, y + rad - bw / 2, bw, bw);
	rect(&b_btn[TP_NEXT], mid + rad + 2 * gap + sw, y + rad - bw / 2, bw, bw);
	/* the times, 5 characters and a gap each side of the track */
	y = w_vol.y + 5 - ch / 2;
	rect(&w_pos, w_ctl.x, y, w_ctl.w, ch);
	rect(&w_track, w_ctl.x + 5 * cw + 4, y + ch / 2 - 2, w_ctl.w - 10 * cw - 8, 4);
	{
		short g = (short)(rad * 14 / 13), hh = b_btn[TP_PREV].h / 2;
		pool_used = 0;
		mask_tri(&k_ptri, g * 3 / 4 + 1, g, 1);
		mask_tri(&k_prev, hh * 3 / 4 + 1, hh, -1);
		mask_tri(&k_next, hh * 3 / 4 + 1, hh, 1);
		mask_tri(&k_spk, 5, 13, -1);
		mask_skip(&k_back, ch >= 16, 0);
		mask_skip(&k_fwd, ch >= 16, 1);
	}
}

void tp_area(int what, GRECT *r)
{
	if (what >= TP_PREV && what <= TP_NEXT)
		*r = b_btn[what];
	else if (what == -TPP_NAV) {
		*r = b_btn[TP_PREV];
		r->w = b_btn[TP_NEXT].x + b_btn[TP_NEXT].w - r->x;
	} else if (what == -TPP_TIME || what == TP_POS)
		*r = w_pos;
	else if (what == -TPP_VOL || what == TP_VOL) {
		*r = w_vol;
		r->x -= 18;
		r->w += 18;
	} else
		*r = w_ctl;
}

static int in(const GRECT *b, short x, short y)
{
	return x >= b->x && x < b->x + b->w && y >= b->y && y < b->y + b->h;
}

int tp_hit(short x, short y)
{
	int i;
	GRECT pos;
	for (i = TP_PREV; i <= TP_NEXT; i++)
		if (in(&b_btn[i], x, y))
			return i;
	pos = w_track;
	pos.y = w_pos.y - 2;
	pos.h = w_pos.h + 4;
	pos.x -= 4;
	pos.w += 8;
	if (in(&pos, x, y))
		return TP_POS;
	pos = w_vol;			/* (a little taller and wider than it looks) */
	pos.x -= 4;
	pos.w += 8;
	pos.y -= 3;
	pos.h += 6;
	if (in(&pos, x, y))
		return TP_VOL;
	return TP_NONE;
}

int tp_pos_at(short x)
{
	long p = (long)(x - w_track.x) * 1000 / (w_track.w > 0 ? w_track.w : 1);
	return p < 0 ? 0 : p > 1000 ? 1000 : (int)p;
}

int tp_vol_at(short x, int max)
{
	long v = ((long)(x - w_vol.x) * max + w_vol.w / 2) / (w_vol.w > 0 ? w_vol.w : 1);
	return v < 0 ? 0 : v > max ? max : (int)v;
}

/* ---- the controls ---- */

static void fmt_time(char *out, int n, long ms)
{
	long s = ms / 1000;
	snprintf(out, (size_t)n, "%ld:%02ld", s / 60, s % 60);
}

/* the speaker (its waves as loud as it is) and the volume, drawn as the
   position is (EPlay, 3 Nov 2026) */
static void draw_vol(const TP_STATE *s)
{
	short x = w_vol.x - 18, y = w_vol.y + 5;
	int v = s->vol;
	short fillw = s->vol_max > 0 ? (short)((long)w_vol.w * v / s->vol_max) : 0;
	tp_box(x, w_vol.y, w_vol.x - x, w_vol.h, p_bar, 0);
	tp_box(w_vol.x, w_vol.y, w_vol.w, w_vol.h, p_bar, 0);
	tp_box(x, y - 2, 4, 5, p_txt, 0);
	tp_mask_draw(&k_spk, x + 3, y - 6, p_txt);
	if (v > 0)
		tp_line(x + 10, y - 2, x + 10, y + 2, p_txt);
	if (v > s->vol_max / 2)
		tp_line(x + 13, y - 4, x + 13, y + 4, p_txt);
	tp_box(w_vol.x, w_vol.y + 4, w_vol.w, 2, p_trk, 0);
	tp_box(w_vol.x, w_vol.y + 3, fillw, 4, p_acc, 0);
}

static void draw_play(const TP_STATE *s)
{
	GRECT *b = &b_btn[TP_PLAY];
	short cx = b->x + rad, cy = b->y + rad, g = (short)(rad * 14 / 13);
	/* the bare symbol in the family's accent, as the volume's (EPlay's
	   design E, 8 Nov 2026: no disc round it); white while pressed */
	short pen = s->held == TP_PLAY ? p_txt : s->loaded ? p_acc : p_trk, w = (short)((g + 2) / 4);
	gbox(b, p_bar);
	if (s->playing) {
		/* Pause's two bars, a bar's width apart */
		tp_box(cx - w - w / 2, cy - g / 2, w, g, pen, 0);
		tp_box(cx + w - w / 2, cy - g / 2, w, g, pen, 0);
	} else
		tp_mask_draw(&k_ptri, cx - g * 3 / 8, cy - g / 2, pen);
}

static void draw_nav(const TP_STATE *s)
{
	/* Previous, Next: dim where there is none; the 10 s buttons dim where
	   the file can't go there (none, a stream, no length) */
	static const unsigned char order[4] = { TP_PREV, TP_NEXT, TP_BACK, TP_FWD };
	int k;
	for (k = 0; k < 4; k++) {
		int i = order[k];
		GRECT *c = &b_btn[i], r = *c;
		short x = c->x + c->w / 2, y = c->y + c->h / 2, h = c->h / 2, ww = h * 3 / 4, pen;
		const TP_MASK *m;
		if (!cut(&tp_clip, &r))
			continue;	/* (only those in the redraw's rectangle) */
		gbox(c, p_bar);
		switch (i) {
		case TP_PREV:
			pen = s->held == TP_PREV ? p_acc : s->can_prev ? p_txt : p_dim;
			tp_box(x - ww / 2 - 2, y - h / 2, 2, h, pen, 0);
			tp_mask_draw(&k_prev, x - ww / 2, y - h / 2, pen);
			break;
		case TP_NEXT:
			pen = s->held == TP_NEXT ? p_acc : s->can_next ? p_txt : p_dim;
			tp_mask_draw(&k_next, x - ww / 2, y - h / 2, pen);
			tp_box(x + ww / 2 + 1, y - h / 2, 2, h, pen, 0);
			break;
		default:
			pen = s->held == i ? p_acc : s->can_skip ? p_txt : p_dim;
			tp_skip_drawn = s->can_skip;
			m = i == TP_BACK ? &k_back : &k_fwd;
			tp_mask_draw(m, c->x + (c->w - m->w) / 2, c->y + (c->h - m->h) / 2, pen);
			break;
		}
	}
}

static void draw_time(const TP_STATE *s)
{
	char a[12], b[12];
	long len = s->len_ms, at = s->at_ms, fillw;
	gbox(&w_pos, p_bar);
	if (s->live) {
		/* a stream: the time since it began, "Live" for the length, the
		   position greyed (nothing to go to) */
		fmt_time(a, sizeof(a), at);
		tp_text(w_track.x - 4 - (short)strlen(a) * cw, w_pos.y, a, 6, p_dim, 0);
		tp_text(w_track.x + w_track.w + 4, w_pos.y, "Live", 6, p_dim, 0);
		tp_box(w_track.x, w_track.y + 1, w_track.w, 2, p_trk, 0);
		return;
	}
	fmt_time(a, sizeof(a), at);
	fmt_time(b, sizeof(b), len);
	tp_text(w_track.x - 4 - (short)strlen(a) * cw, w_pos.y, a, 6, p_dim, 0);
	tp_text(w_track.x + w_track.w + 4, w_pos.y, b, 6, p_dim, 0);
	tp_box(w_track.x, w_track.y + 1, w_track.w, 2, p_trk, 0);
	fillw = len > 0 ? w_track.w * at / len : 0;
	tp_box(w_track.x, w_track.y, (short)fillw, 4, p_acc, 0);
}

void tp_draw(int parts, const TP_STATE *s)
{
	if (parts & TPP_VOL)
		draw_vol(s);
	if (parts & TPP_PLAY)
		draw_play(s);
	if (parts & TPP_NAV)
		draw_nav(s);
	if (parts & TPP_TIME)
		draw_time(s);
}
