/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * A pane's list in columns (ui/listview.c) on the build machine: the
 * columns' layout (a column left out under its min_w, the rest column),
 * the rows shown, a click on the head (LV_SORT and its column), on a row
 * (LV_SELECT, LV_OPEN for a double, LV_MENU for the right button), on
 * the bar (pb_click, the rows scrolled), the keys, lv_rows keeping or
 * resetting, two lists at once (no state outside a LISTVIEW), and a
 * draw asking only the rows in the clip for their cells.
 *   make test
 */
#include <stdio.h>
#include <string.h>
#include "gem.h"
#include "gemui.h"
#include "panebar.h"
#include "listview.h"

static int failed, checks;

static void check(int ok, const char *what)
{
	checks++;
	if (!ok) {
		failed++;
		printf("FAIL %s\n", what);
	}
}

/* ---------------- stand-ins ---------------- */

short vdi_h, cw = 8, ch = 16, scr_w = 640, scr_h = 400, desk_x, desk_y, desk_w, desk_h, planes = 1;
static int n_text, n_fill, clipped;
static char last_text[200];

void fill(GRECT *r, short color) { (void)r; (void)color; n_fill++; }
void frame(GRECT *r, short color) { (void)r; (void)color; }
void hline(short x1, short x2, short y) { (void)x1; (void)x2; (void)y; }
void text_at(short x, short y, const char *s, long n, short cols, short flags)
{
	(void)x; (void)y; (void)cols; (void)flags;
	n_text++;
	snprintf(last_text, sizeof last_text, "%.*s", (int)n, s);
}
void clip_on(GRECT *r) { (void)r; clipped = 1; }
void clip_off(void) { clipped = 0; }

short pb_width(void) { return 16; }
void pb_draw(const PANEBAR *b, const GRECT *clip) { (void)b; (void)clip; }
GRECT pb_moved(const PANEBAR *b, long old_top) { (void)old_top; return b->r; }
/* a press on the bar: the scripted scroll (three rows down, then a goto) */
static long pb_script_n = 3, pb_script_goto = -1;
void pb_click(PANEBAR *b, short x, short y, int (*scroll)(long n), int (*goto_top)(long t))
{
	(void)b; (void)x; (void)y;
	scroll(pb_script_n);
	if (pb_script_goto >= 0)
		goto_top(pb_script_goto);
}

/* ---------------- the app's side ---------------- */

static long asked_lo = -1, asked_hi = -1;
static int redraws;

static void cell(void *u, long row, int k, char *out, int n, short *flags)
{
	(void)u;
	if (asked_lo < 0 || row < asked_lo)
		asked_lo = row;
	if (row > asked_hi)
		asked_hi = row;
	snprintf(out, n, "r%ld c%d", row, k);
	*flags = row == 5 && k == 0 ? LV_SPAN : 0;
}

static void redraw(void *u, const GRECT *r)
{
	(void)r;
	redraws++;
	lv_draw((LISTVIEW *)u, r);
}

static const LVCOL cols[] = {
	{ "Name", 0, 0, 0 },
	{ "Pages", 5, 1, 0 },
	{ "Size", 7, 1, 0 },
	{ "Added", 6, 0, 40 },	/* left out below 40 cells */
};

int main(void)
{
	LISTVIEW a, b;
	GRECT r = { 100, 50, 416, 200 }, nar = { 0, 0, 216, 200 };
	int col = -1, k;

	lv_init(&a, cols, 4, cell, redraw, &a);
	lv_init(&b, cols, 4, cell, redraw, &b);
	check(a.cur == -1 && a.sort == -1, "a new list: no cursor, no sort");

	/* the layout: (416 - 16) / 8 - 1 = 49 cells; the rest column takes what the others leave */
	lv_layout(&a, &r);
	check(a.head_h == 18, "the head a cell and 2 high");
	check(a.wd[1] == 5 && a.wd[2] == 7 && a.wd[3] == 6, "the fixed columns' widths");
	check(a.wd[0] == 49 - (6 + 8 + 7) - 1, "Name takes the rest");
	check(a.at[0] == 8 && a.at[1] == 8 + (a.wd[0] + 1) * 8, "the columns' starts");
	check(a.bar.r.x == 100 + 416 - 16 && a.bar.r.y == 50 + 18 && a.bar.r.h == 200 - 18, "the bar at the right, under the head");
	check(lv_shown(&a) == (200 - 18) / 16, "the rows shown");
	lv_layout(&b, &nar);
	check(b.wd[3] == -1 && b.at[3] == -1, "a narrow list leaves Added out");

	/* rows, and a draw asks only the rows in the clip */
	lv_rows(&a, 100, 0);
	check(a.n == 100 && a.top == 0 && a.cur == 0, "a new list: top and cursor at 0");
	asked_lo = asked_hi = -1;
	{
		GRECT c = { 100, 50 + 18 + 2 * 16, 400, 16 };

		lv_draw(&a, &c);
	}
	check(asked_lo == 2 && asked_hi == 2, "a clip one row high asks that row alone");
	asked_lo = asked_hi = -1;
	lv_draw(&a, &r);
	check(asked_lo == 0 && asked_hi == (200 - 18 + 15) / 16 - 1, "a whole draw asks the rows shown, the last part-shown one too");

	/* clicks: the head, a row, a double, the right button, nothing */
	check(lv_click(&a, 100 + a.at[1] + 4, 50 + 4, 1, 0, &col) == LV_SORT && col == 1, "the head's Pages: LV_SORT, column 1");
	check(lv_click(&a, 100 + 20, 50 + 4, 1, 0, &col) == LV_SORT && col == 0, "the head's Name: column 0");
	check(lv_click(&a, 100 + 20, 50 + 4, 1, 1, &col) == LV_NONE, "the right button on the head: nothing");
	check(lv_click(&a, 100 + 20, 50 + 18 + 3 * 16 + 4, 1, 0, &col) == LV_SELECT && a.cur == 3, "a row: LV_SELECT, the cursor there");
	check(lv_click(&a, 100 + 20, 50 + 18 + 3 * 16 + 4, 2, 0, &col) == LV_OPEN, "a double: LV_OPEN");
	check(lv_click(&a, 100 + 20, 50 + 18 + 4 * 16 + 4, 1, 1, &col) == LV_MENU && a.cur == 4, "the right button: LV_MENU, the cursor first");
	check(lv_row_at(&a, 100 + 20, 50 + 18 + 4 * 16 + 4) == 4, "lv_row_at");
	check(lv_row_at(&a, 100 + 20, 50 + 4) == -1, "lv_row_at on the head: none");

	/* the bar: pb_click's scroll moves top; its callbacks reach the list pressed */
	redraws = 0;
	check(lv_click(&a, a.bar.r.x + 4, a.bar.r.y + 40, 1, 0, &col) == LV_MOVED && a.top == 3, "the bar: three rows down");
	check(redraws > 0, "the rows scrolled drawn again");
	pb_script_n = 0;
	pb_script_goto = 1000;
	lv_click(&a, a.bar.r.x + 4, a.bar.r.y + 40, 1, 0, &col);
	check(a.top == 100 - lv_shown(&a), "a goto past the end: the last screenful");
	pb_script_goto = -1;
	check(lv_click(&a, a.bar.r.x + 4, a.bar.r.y + 40, 1, 1, &col) == LV_NONE, "the right button on the bar: nothing");

	/* keys */
	lv_set_cursor(&a, 10);
	check(a.cur == 10 && a.top <= 10 && 10 < a.top + lv_shown(&a), "lv_set_cursor makes the row seen");
	check(lv_key(&a, 0, 0x5000) == LV_SELECT && a.cur == 11, "Down");
	check(lv_key(&a, 0, 0x4800) == LV_SELECT && a.cur == 10, "Up");
	lv_key(&a, 1, 0x5000);
	check(a.cur == 10 + lv_shown(&a), "Shift+Down: a page");
	check(lv_key(&a, 0, 0x1c0d) == LV_OPEN, "Return: LV_OPEN");
	check(lv_key(&a, 0, 0x1e61) == LV_NONE, "a letter isn't taken");
	lv_key(&a, 0, 0x4700);
	check(a.cur == 0 && a.top == 0, "Home");
	for (k = 0; k < 300; k++)
		lv_key(&a, 0, 0x5000);
	check(a.cur == 99, "Down stops at the last row");

	/* rows fetched on keep the cursor and top; a new list resets them */
	lv_rows(&a, 150, 1);
	check(a.cur == 99 && a.n == 150, "rows fetched on: the cursor kept");
	lv_rows(&a, 3, 0);
	check(a.cur == 0 && a.top == 0 && a.n == 3, "a new list of 3");
	lv_rows(&a, 0, 0);
	check(a.n == 0 && lv_click(&a, 100 + 20, 50 + 18 + 4, 1, 0, &col) == LV_NONE, "an empty list: a click is nothing");

	/* two lists: b untouched by everything above */
	check(b.n == 0 && b.top == 0 && b.cur == -1, "the second list kept its own state");
	lv_rows(&b, 20, 0);
	check(b.n == 20 && a.n == 0, "each list its own rows");
	check(!clipped, "the clip given back after each draw");
	(void)n_text;
	(void)n_fill;
	(void)last_text;

	printf("%d checks, %d failed\n", checks, failed);
	return failed != 0;
}
