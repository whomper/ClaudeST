/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * The family's status bar (statbar.h; decided 14 Dec 2026): EWeb's bar
 * (ui/win.c's draw_status, its ground ui/draw.c's) drawn EPDF's way
 * (src/gem/textwin.c: the letters that changed, the ribbon's new part).
 */
#include <string.h>
#include "gemui.h"
#include "text.h"
#include "offdraw.h"
#include "progbar.h"
#include "theme.h"
#include "statbar.h"

short statbar_height(void)
{
	return (short) (gl_hchar + (gl_hchar >= 16 ? 7 : 5));
}

short statbar_ground(void)
{
	return planes >= 4 ? pen[P_PANEL] : 0;
}

/* where its parts are: the words' first cell (a cell in, on a byte), their
   top, the cells there are; the ribbon's rows and box (inside the bar's
   edges, at its foot) */
static short tx(const STATBAR *sb)
{
	return (short) ((sb->r.x + gl_wchar + 7) & ~7);
}

static short ty(const STATBAR *sb)
{
	return (short) (sb->r.y + 2);
}

static short cells(const STATBAR *sb)
{
	short n = (short) ((sb->r.x + sb->r.w - gl_wchar - tx(sb)) / gl_wchar);
	return n < 0 ? 0 : n > SB_CELLS ? SB_CELLS : n;
}

static short rib_rows(void)
{
	return gl_hchar >= 16 ? 3 : 2;
}

static short rib_x(const STATBAR *sb, short at)	/* the ribbon's x at at (PB_FULLths) */
{
	return (short) (sb->r.x + 1 + (long) (sb->r.w - 2) * at / PB_FULL);
}

static short rib_y(const STATBAR *sb)
{
	return (short) (sb->r.y + sb->r.h - rib_rows());
}

short statbar_fit(const char *words, char *out, short n)
{
	short len = (short) strlen(words), k;
	if (n < 0)
		n = 0;
	if (len <= n) {
		memcpy(out, words, len);
		memset(out + len, ' ', n - len);
		out[n] = 0;
		return len;
	}
	if (n < 4) {
		memcpy(out, words, n);	/* no room for the dots */
		out[n] = 0;
		return n;
	}
	k = (short) (n - 3);
	while (k > 0 && words[k - 1] == ' ')
		k--;			/* "the key ..." is "the key..." */
	memcpy(out, words, k);
	memcpy(out + k, "...", 3);
	memset(out + k + 3, ' ', n - k - 3);
	out[n] = 0;
	return k;
}

void statbar_place(STATBAR *sb, short win, short x, short y, short w)
{
	sb->win = win;
	sb->r.x = x;
	sb->r.y = y;
	sb->r.w = w;
	sb->r.h = statbar_height();
	sb->ncells = 0;		/* drawn whole next */
}

/* a box x1..x2, y1..y2 in pen p, cut to the clip text_clip set: pens 0 and
   1 by the CPU where it wins (scr_fill), else the VDI's solid fill */
static void box(short x1, short y1, short x2, short y2, short p)
{
	short xy[4];
	if (x2 < x1 || y2 < y1)
		return;
	xy[0] = x1;
	xy[1] = y1;
	xy[2] = x2;
	xy[3] = y2;
	if ((p == 0 || p == 1) && scr_cpu_wins()) {
		scr_fill(vdi_h, xy, p);
		return;
	}
	vswr_mode(vdi_h, 1);	/* MD_REPLACE */
	vsf_interior(vdi_h, 1);	/* FIS_SOLID */
	vsf_perimeter(vdi_h, 0);
	vsf_color(vdi_h, p);
	vr_recfl(vdi_h, xy);
}

static void clip_to(const GRECT *c)
{
	short xy[4];
	xy[0] = c->x;
	xy[1] = c->y;
	xy[2] = (short) (c->x + c->w - 1);
	xy[3] = (short) (c->y + c->h - 1);
	text_clip(vdi_h, xy);
}

static int cut(GRECT *a, const GRECT *b)	/* a = a and b; 0 when empty */
{
	short x2 = a->x + a->w < b->x + b->w ? a->x + a->w : b->x + b->w;
	short y2 = a->y + a->h < b->y + b->h ? a->y + a->h : b->y + b->h;
	if (a->x < b->x)
		a->x = b->x;
	if (a->y < b->y)
		a->y = b->y;
	a->w = (short) (x2 - a->x);
	a->h = (short) (y2 - a->y);
	return a->w > 0 && a->h > 0;
}

/* the letters s (n of them) at x on a coloured ground g, cut to c, as
   one-plane forms of the system font's glyphs (text_sys_form) put by
   vrt_cpyfm in two pens: the letters in 1, their cells' ground in g, each
   pixel once (EPlay's badge.c's way: a dozen letters 750 us of a stock
   Falcon against the VDI's text's 4,950). The forms go through gemui.h's
   st_ram, at most 512 bytes at a time; 0 when there is none */
static int blit_letters(const STATBAR *sb, short x, const char *s, short n, short g, const GRECT *c,
			const unsigned char *f)
{
	short hh = gl_hchar, per = (short) ((512 / gl_hchar) & ~1), y = ty(sb);
	while (n > 0) {
		short k = n > per ? per : n, wb = (short) ((k + 1) & ~1), r, i;
		unsigned char *m = st_ram((long) wb * hh);
		GRECT d;
		if (!m)
			return 0;
		d.x = x;
		d.y = y;
		d.w = (short) (k * 8);
		d.h = hh;
		if (cut(&d, c)) {		/* (a raster copy takes no clip) */
			MFDB src, dst;
			short pxy[8], col[2];
			for (r = 0; r < hh; r++) {
				unsigned char *o = m + (long) r * wb;
				const unsigned char *fr = f + (long) r * 256;
				for (i = 0; i < k; i++)
					o[i] = fr[(unsigned char) s[i]];
				if (wb > k)
					o[k] = 0;
			}
			memset(&src, 0, sizeof src);
			memset(&dst, 0, sizeof dst);	/* (the screen) */
			src.fd_addr = m;
			src.fd_w = (short) (wb * 8);
			src.fd_h = hh;
			src.fd_wdwidth = (short) (wb / 2);
			src.fd_nplanes = 1;
			pxy[0] = (short) (d.x - x);
			pxy[1] = (short) (d.y - y);
			pxy[2] = (short) (pxy[0] + d.w - 1);
			pxy[3] = (short) (pxy[1] + d.h - 1);
			pxy[4] = d.x;
			pxy[5] = d.y;
			pxy[6] = (short) (d.x + d.w - 1);
			pxy[7] = (short) (d.y + d.h - 1);
			col[0] = 1;
			col[1] = g;
			vrt_cpyfm(vdi_h, 1, pxy, &src, &dst, col);	/* MD_REPLACE */
		}
		x = (short) (x + k * 8);
		s += k;
		n = (short) (n - k);
	}
	return 1;
}

/* the letters s (n of them) at x on the bar's line, cut to c (the clip):
   on white by text_plain in replace mode (each cell painted whole, once);
   on a colour by blit_letters where TOS's own VDI draws the system font,
   else the cells' ground and the letters over it, transparent (the caller
   has them off the screen where it can: offdraw) */
static void letters(const STATBAR *sb, short x, const char *s, short n, short g, const GRECT *c)
{
	const unsigned char *f;
	vst_effects(vdi_h, 0);
	vst_color(vdi_h, 1);
	if (!g) {
		vswr_mode(vdi_h, 1);	/* MD_REPLACE */
		text_plain(vdi_h, x, ty(sb), s, n);
		return;
	}
	if ((f = text_sys_form(gl_hchar)) != 0 && blit_letters(sb, x, s, n, g, c, f))
		return;
	box(x, ty(sb), (short) (x + n * gl_wchar - 1), (short) (ty(sb) + gl_hchar - 1), g);
	while (n > 0 && s[n - 1] == ' ')
		n--;			/* (a space draws nothing) */
	if (n > 0) {
		vswr_mode(vdi_h, 2);	/* MD_TRANS */
		text_n(vdi_h, x, ty(sb), s, n);
	}
}

/* the cells from i on, n of them, as s says, within c (the clip is c):
   the letters up to the last that is not a space by letters, off the
   screen first where it paints their ground before them (NVDI's way:
   EWeb's offdraw, for the letters' cells alone, not the whole bar); on
   a coloured ground the spaces after them are the ground, a box (on
   white text_plain paints them, its cells whole) */
static void cells_draw(const STATBAR *sb, short i, const char *s, short n, short g, const GRECT *c)
{
	short x = (short) (tx(sb) + i * gl_wchar), k = n;
	if (g)
		while (k > 0 && s[k - 1] == ' ')
			k--;
	if (k > 0) {
		GRECT p;
		short off = 0;
		p.x = x;
		p.y = ty(sb);
		p.w = (short) (k * gl_wchar);
		p.h = gl_hchar;
		if (cut(&p, c)) {
			if (g && !text_sys_form(gl_hchar)) {
				/* the ground and the letters off the screen, then
				   shown in one copy: each pixel written once */
				off = off_begin(vdi_h, p.x, p.y, p.w, p.h);
				if (off)
					clip_to(&p);
			}
			letters(sb, x, s, k, g, off ? &p : c);
			if (off) {
				off_end();
				clip_to(c);
			}
		}
	}
	if (k < n)
		box((short) (x + k * gl_wchar), ty(sb), (short) (x + n * gl_wchar - 1), (short) (ty(sb) + gl_hchar - 1), g);
}

void statbar_draw(STATBAR *sb, const GRECT *clip)
{
	GRECT c = sb->r;
	short n, g, x2, y2, by, was[5];
	if (sb->win < 0 || sb->r.w <= 0 || !cut(&c, clip))
		return;
	font_sys_push();
	n = cells(sb);
	if (sb->ncells != n) {		/* placed again: the words for its width */
		statbar_fit(sb->words, sb->shown, n);
		sb->ncells = n;
		sb->rib = sb->rib_want;
	}
	g = statbar_ground();
	x2 = (short) (sb->r.x + sb->r.w - 1);
	y2 = (short) (sb->r.y + sb->r.h - 1);
	by = rib_y(sb);
	vqf_attributes(vdi_h, was);
	/* on the screen: no two of its parts overlap, so each pixel is
	   written once, and only the letters that need the ground under
	   them first go off the screen (cells) */
	clip_to(&c);
	box(sb->r.x, sb->r.y, x2, sb->r.y, 1);			/* the line along its top */
	box(sb->r.x, (short) (sb->r.y + 1), x2, (short) (ty(sb) - 1), g);
	/* either side of the words (letters paints their cells) */
	box(sb->r.x, ty(sb), (short) (tx(sb) - 1), (short) (ty(sb) + gl_hchar - 1), g);
	box((short) (tx(sb) + n * gl_wchar), ty(sb), x2, (short) (ty(sb) + gl_hchar - 1), g);
	box(sb->r.x, (short) (ty(sb) + gl_hchar), x2, (short) (by - 1), g);
	box(sb->r.x, by, sb->r.x, y2, g);				/* the ribbon's edges */
	box(x2, by, x2, y2, g);
	if (sb->rib > 0)
		progbar_fill(vdi_h, (short) (sb->r.x + 1), by, (short) (sb->r.w - 2), rib_rows(), 0, sb->rib);
	box(rib_x(sb, sb->rib), by, (short) (x2 - 1), y2, g);
	if (n > 0)
		cells_draw(sb, 0, sb->shown, n, g, &c);
	clip_to(clip);
	vsf_interior(vdi_h, was[0]);
	vsf_color(vdi_h, was[1]);
	vsf_style(vdi_h, was[2]);
	vswr_mode(vdi_h, was[3]);
	vsf_perimeter(vdi_h, was[4]);
	font_sys_pop();
}

/* from what is drawn to want (n cells) and rib_want, within c (the clip
   is c): the cells from the first letter that changed to the last, in
   one pass (under NVDI each pass is a trip off the screen and back, two
   Setscreen calls and a dozen VDI calls: "Signed in" to "Sending the
   photo: 0 KB of 90 KB" was five), the ribbon's change */
static void change(const STATBAR *sb, const char *want, short n, const GRECT *c, short g)
{
	short i = 0, j = n;
	while (i < n && sb->shown[i] == want[i])
		i++;
	while (j > i && sb->shown[j - 1] == want[j - 1])
		j--;
	if (i < j)
		cells_draw(sb, i, want + i, (short) (j - i), g, c);
	if (sb->rib_want > sb->rib)	/* only its new part (5.9, the Speed) */
		progbar_fill(vdi_h, (short) (sb->r.x + 1), rib_y(sb), (short) (sb->r.w - 2), rib_rows(), sb->rib, sb->rib_want);
	else if (sb->rib_want < sb->rib)
		box(rib_x(sb, sb->rib_want), rib_y(sb), (short) (rib_x(sb, sb->rib) - 1), (short) (sb->r.y + sb->r.h - 1), g);
}

/* the bar brought to its words and ribbon, through the window's
   rectangle list */
static void update(STATBAR *sb)
{
	char want[SB_CELLS + 1];
	short n, g, was[5];
	GRECT r;
	if (sb->win < 0 || sb->r.w <= 0 || !sb->ncells || (n = cells(sb)) != sb->ncells) {
		sb->ncells = 0;		/* not drawn yet: the next statbar_draw draws it */
		return;
	}
	statbar_fit(sb->words, want, n);
	if (!memcmp(want, sb->shown, n) && sb->rib_want == sb->rib)
		return;
	g = statbar_ground();
	wind_update(BEG_UPDATE);
	graf_mouse(M_OFF, 0);
	font_sys_push();
	vqf_attributes(vdi_h, was);
	wind_get(sb->win, WF_FIRSTXYWH, &r.x, &r.y, &r.w, &r.h);
	while (r.w > 0 && r.h > 0) {
		if (cut(&r, &sb->r)) {
			clip_to(&r);
			change(sb, want, n, &r, g);
		}
		wind_get(sb->win, WF_NEXTXYWH, &r.x, &r.y, &r.w, &r.h);
	}
	text_noclip(vdi_h);
	vsf_interior(vdi_h, was[0]);
	vsf_color(vdi_h, was[1]);
	vsf_style(vdi_h, was[2]);
	vswr_mode(vdi_h, was[3]);
	vsf_perimeter(vdi_h, was[4]);
	font_sys_pop();
	graf_mouse(M_ON, 0);
	wind_update(END_UPDATE);
	memcpy(sb->shown, want, n + 1);
	sb->rib = sb->rib_want;
}

static void words_are(STATBAR *sb, const char *words)
{
	size_t k = words ? strlen(words) : 0;
	if (k > SB_CELLS)
		k = SB_CELLS;
	if (k)
		memcpy(sb->words, words, k);
	sb->words[k] = 0;
}

static void ribbon_is(STATBAR *sb, long done, long whole)
{
	short at = 0;
	if (whole > 0) {
		while (whole > 2000000L)	/* (PB_FULL times it in a long) */
			done >>= 1, whole >>= 1;
		at = done <= 0 ? 0 : done >= whole ? PB_FULL : (short) (done * PB_FULL / whole);
	}
	sb->rib_want = at;
}

void statbar_text(STATBAR *sb, const char *words)
{
	words_are(sb, words);
	update(sb);
}

void statbar_progress(STATBAR *sb, long done, long whole)
{
	ribbon_is(sb, done, whole);
	update(sb);
}

void statbar_clear(STATBAR *sb)
{
	sb->words[0] = 0;
	sb->rib_want = 0;
	update(sb);
}

void statbar_show(STATBAR *sb, const char *words, long done, long whole)
{
	words_are(sb, words);
	ribbon_is(sb, done, whole);
	update(sb);
}
