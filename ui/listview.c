/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * listview.c - a pane's list in columns (listview.h). Shaped from EFTP's
 * file pane for the family's common/ui; it draws through gemui.h only.
 */
#include <string.h>
#include "gem.h"
#include "gemui.h"
#include "panebar.h"
#include "listview.h"

#ifndef KEY_SCAN
#define KEY_SCAN(k) (((k) >> 8) & 0xff)
#endif

#define K_UP     0x48
#define K_DOWN   0x50
#define K_HOME   0x47
#define K_RETURN 0x1c
#define K_ENTER  0x72
#define K_PGUP   0x49
#define K_PGDN   0x51

void lv_init(LISTVIEW *lv, const LVCOL *col, int ncol, void (*cell)(void *, long, int, char *, int, short *),
	     void (*redraw)(void *, const GRECT *), void *u)
{
	memset(lv, 0, sizeof *lv);
	lv->col = col;
	lv->ncol = ncol > 8 ? 8 : ncol;
	lv->cell = cell;
	lv->redraw = redraw;
	lv->u = u;
	lv->cur = -1;
	lv->sort = -1;
}

/* the rows' area: under the head, left of the bar */
static void body(const LISTVIEW *lv, GRECT *b)
{
	b->x = lv->r.x;
	b->y = lv->r.y + lv->head_h;
	b->w = lv->r.w - pb_width();
	b->h = lv->r.h - lv->head_h;
	if (b->w < 0)
		b->w = 0;
	if (b->h < 0)
		b->h = 0;
}

long lv_shown(const LISTVIEW *lv)
{
	long s = (lv->r.h - lv->head_h) / ch;

	return s < 1 ? 1 : s;
}

void lv_layout(LISTVIEW *lv, const GRECT *r)
{
	short cols, used = 0, rest = -1, k;

	lv->r = *r;
	lv->head_h = ch + 2;
	cols = (short)((r->w - pb_width()) / cw) - 1;	/* a cell's margin at the left */
	for (k = 0; k < lv->ncol; k++) {
		const LVCOL *c = &lv->col[k];

		if (c->min_w && cols < c->min_w) {
			lv->wd[k] = -1;
			continue;
		}
		if (!c->w) {
			rest = k;
			lv->wd[k] = 0;
			continue;
		}
		lv->wd[k] = c->w;
		used += c->w + 1;
	}
	if (rest >= 0) {
		lv->wd[rest] = cols - used - 1;
		if (lv->wd[rest] < 4)
			lv->wd[rest] = 4;
	}
	{
		short x = cw;

		for (k = 0; k < lv->ncol; k++) {
			lv->at[k] = lv->wd[k] < 0 ? -1 : x;
			if (lv->wd[k] >= 0)
				x += (lv->wd[k] + 1) * cw;
		}
	}
	lv->bar.r.x = r->x + r->w - pb_width();
	lv->bar.r.y = r->y + lv->head_h;
	lv->bar.r.w = pb_width();
	lv->bar.r.h = r->h - lv->head_h;
	lv->bar.across = 0;
	lv->bar.total = lv->n;
	lv->bar.shown = lv_shown(lv);
	if (lv->top > lv->n - lv->bar.shown)
		lv->top = lv->n - lv->bar.shown;
	if (lv->top < 0)
		lv->top = 0;
	lv->bar.top = lv->top;
}

static int isect(GRECT *a, const GRECT *b)
{
	short x2 = a->x + a->w, y2 = a->y + a->h;

	if (a->x < b->x)
		a->x = b->x;
	if (a->y < b->y)
		a->y = b->y;
	if (x2 > b->x + b->w)
		x2 = b->x + b->w;
	if (y2 > b->y + b->h)
		y2 = b->y + b->h;
	a->w = x2 - a->x;
	a->h = y2 - a->y;
	return a->w > 0 && a->h > 0;
}

static void draw_row(LISTVIEW *lv, long i, short y)
{
	GRECT r;
	int k, lit = i == lv->cur;
	char t[160];
	short fl;

	r.x = lv->r.x;
	r.y = y;
	r.w = lv->r.w - pb_width();
	r.h = ch;
	if (lit)
		fill(&r, 1);
	for (k = 0; k < lv->ncol; k++) {
		short f = 0, n, x, w;

		if (lv->wd[k] < 0)
			continue;
		t[0] = 0;
		lv->cell(lv->u, i, k, t, sizeof t, &f);
		fl = (lit ? TX_INVERSE : 0) | ((f & LV_DIM) && !lit ? TX_DIM : 0) | ((f & LV_BOLD) ? TX_BOLD : 0);
		n = (short)strlen(t);
		if (k == 0 && (f & LV_SPAN)) {
			/* a line under the row above, across the columns */
			w = (short)((r.w - 3 * cw) / cw);
			text_at(r.x + 3 * cw, y, t, n, w, fl);
			break;
		}
		x = r.x + lv->at[k];
		w = lv->wd[k];
		if (lv->col[k].right && n < w)
			x += (w - n) * cw;
		text_at(x, y, t, n, w, fl);
	}
	if (!lit && i == lv->cur && lv->focus)
		frame(&r, 1);
}

void lv_draw(LISTVIEW *lv, const GRECT *clip)
{
	GRECT a = lv->r, b;
	long i, end;
	short k;

	if (!isect(&a, clip))
		return;
	clip_on(&a);
	fill(&a, 0);
	/* the heads, the sorted one bold with its direction */
	if (a.y < lv->r.y + lv->head_h) {
		for (k = 0; k < lv->ncol; k++) {
			char lab[24];
			short n, x;

			if (lv->wd[k] < 0)
				continue;
			n = (short)strlen(lv->col[k].title);
			if (n > 20)
				n = 20;
			memcpy(lab, lv->col[k].title, n);
			if (k == lv->sort) {
				lab[n++] = ' ';
				lab[n++] = lv->rev ? 0x02 : 0x01;
			}
			x = lv->r.x + lv->at[k];
			if (lv->col[k].right && n < lv->wd[k])
				x += (lv->wd[k] - n) * cw;
			text_at(x, lv->r.y, lab, n, lv->wd[k] + 2, k == lv->sort ? TX_BOLD : 0);
		}
		hline(lv->r.x, lv->r.x + lv->r.w - 1, lv->r.y + lv->head_h - 2);
	}
	body(lv, &b);
	if (isect(&b, &a)) {
		i = lv->top + (b.y - (lv->r.y + lv->head_h)) / ch;
		end = lv->top + (b.y + b.h - 1 - (lv->r.y + lv->head_h)) / ch + 1;
		for (; i < lv->n && i < end; i++)
			draw_row(lv, i, lv->r.y + lv->head_h + (short)(i - lv->top) * ch);
	}
	clip_off();
	lv->bar.total = lv->n;
	lv->bar.shown = lv_shown(lv);
	lv->bar.top = lv->top;
	pb_draw(&lv->bar, clip);
}

static void redraw_rows(LISTVIEW *lv, long from, long count)
{
	GRECT r;
	long s = lv_shown(lv);

	if (from < lv->top) {
		count -= lv->top - from;
		from = lv->top;
	}
	if (from + count > lv->top + s)
		count = lv->top + s - from;
	if (count <= 0)
		return;
	r.x = lv->r.x;
	r.y = lv->r.y + lv->head_h + (short)(from - lv->top) * ch;
	r.w = lv->r.w - pb_width();
	r.h = (short)count * ch;
	lv->redraw(lv->u, &r);
}

static void redraw_all(LISTVIEW *lv)
{
	lv->redraw(lv->u, &lv->r);
}

void lv_rows(LISTVIEW *lv, long n, int keep)
{
	long old = lv->n;

	lv->n = n < 0 ? 0 : n;
	if (!keep) {
		lv->top = 0;
		lv->cur = lv->n ? 0 : -1;
		redraw_all(lv);
		return;
	}
	if (lv->cur >= lv->n)
		lv->cur = lv->n - 1;
	if (lv->top > lv->n - lv_shown(lv))
		lv->top = lv->n - lv_shown(lv);
	if (lv->top < 0)
		lv->top = 0;
	/* rows fetched on: only the new ones and the bar */
	if (lv->n > old) {
		GRECT bar = lv->bar.r;

		redraw_rows(lv, old, lv->n - old);
		lv->bar.total = lv->n;
		lv->redraw(lv->u, &bar);
	} else
		redraw_all(lv);
}

void lv_row_changed(LISTVIEW *lv, long row)
{
	redraw_rows(lv, row, 1);
}

static void scrolled(LISTVIEW *lv, long old_top)
{
	GRECT b, m;

	if (lv->top == old_top)
		return;
	body(lv, &b);
	lv->redraw(lv->u, &b);
	lv->bar.total = lv->n;
	lv->bar.shown = lv_shown(lv);
	m = pb_moved(&lv->bar, old_top);
	lv->bar.top = lv->top;
	lv->redraw(lv->u, &m);
}

void lv_set_cursor(LISTVIEW *lv, long row)
{
	long old = lv->cur, top = lv->top, s = lv_shown(lv);

	if (row >= lv->n)
		row = lv->n - 1;
	if (row < 0)
		row = lv->n ? 0 : -1;
	if (row == old)
		return;
	lv->cur = row;
	if (row >= 0 && row < lv->top)
		lv->top = row;
	else if (row >= lv->top + s)
		lv->top = row - s + 1;
	if (lv->top != top) {
		lv->bar.top = top;
		scrolled(lv, top);
		return;
	}
	if (old >= 0)
		redraw_rows(lv, old, 1);
	if (row >= 0)
		redraw_rows(lv, row, 1);
}

long lv_row_at(const LISTVIEW *lv, short x, short y)
{
	GRECT b;
	long i;

	body(lv, &b);
	if (x < b.x || x >= b.x + b.w || y < b.y || y >= b.y + b.h)
		return -1;
	i = lv->top + (y - b.y) / ch;
	return i < lv->n ? i : -1;
}

/* pb_click's callbacks take no pointer: the list being scrolled, set
   only for the length of lv_click's pb_click call (each list's state is
   its LISTVIEW, the caller's) */
static LISTVIEW *pressed;

static int pb_scroll(long n)
{
	LISTVIEW *lv = pressed;
	long old = lv->top, t = lv->top + n, most = lv->n - lv_shown(lv);

	if (most < 0)
		most = 0;
	if (t > most)
		t = most;
	if (t < 0)
		t = 0;
	lv->top = t;
	lv->bar.top = old;
	scrolled(lv, old);
	return t != old && t != 0 && t != most;
}

static int pb_goto(long t)
{
	return pb_scroll(t - pressed->top);
}

int lv_click(LISTVIEW *lv, short x, short y, int clicks, int right, int *col)
{
	long row;
	int k;

	if (x >= lv->bar.r.x && x < lv->bar.r.x + lv->bar.r.w && y >= lv->bar.r.y && y < lv->bar.r.y + lv->bar.r.h) {
		if (right)
			return LV_NONE;
		pressed = lv;
		lv->bar.total = lv->n;
		lv->bar.shown = lv_shown(lv);
		lv->bar.top = lv->top;
		pb_click(&lv->bar, x, y, pb_scroll, pb_goto);
		pressed = NULL;
		lv->bar.top = lv->top;
		return LV_MOVED;
	}
	if (y >= lv->r.y && y < lv->r.y + lv->head_h) {
		if (right)
			return LV_NONE;
		for (k = lv->ncol - 1; k >= 0; k--)
			if (lv->wd[k] >= 0 && x >= lv->r.x + lv->at[k] - cw / 2) {
				if (col)
					*col = k;
				return LV_SORT;
			}
		return LV_NONE;
	}
	row = lv_row_at(lv, x, y);
	if (row < 0)
		return LV_NONE;
	lv_set_cursor(lv, row);
	if (right)
		return LV_MENU;
	return clicks >= 2 ? LV_OPEN : LV_SELECT;
}

int lv_key(LISTVIEW *lv, short kstate, short key)
{
	int sc = KEY_SCAN(key), shift = (kstate & 3) != 0;
	long s = lv_shown(lv);

	switch (sc) {
	case K_UP:
		lv_set_cursor(lv, shift ? lv->cur - s : lv->cur - 1);
		return LV_SELECT;
	case K_DOWN:
		lv_set_cursor(lv, shift ? lv->cur + s : lv->cur + 1);
		return LV_SELECT;
	case K_PGUP:
		lv_set_cursor(lv, lv->cur - s);
		return LV_SELECT;
	case K_PGDN:
		lv_set_cursor(lv, lv->cur + s);
		return LV_SELECT;
	case K_HOME:
		lv_set_cursor(lv, shift ? lv->n - 1 : 0);
		return LV_SELECT;
	case K_RETURN:
	case K_ENTER:
		return lv->cur >= 0 ? LV_OPEN : LV_NONE;
	}
	return LV_NONE;
}
