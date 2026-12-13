/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * listview.h - a pane's list in columns: a row of column titles, the
 * rows under it a cell high, a cursor and the selected row inverted, a
 * pane bar of its own at the right (panebar.c). Shaped from EFTP's file
 * pane (ui/files.c) for the family's common/ui; EPDF's Library window
 * first. It draws only through the app's gemui.h (fill, frame, hline,
 * text_at) and keeps no rows itself: the app gives each cell's words
 * when a row is drawn, so a list of 214 documents fetched 50 at a time
 * costs nothing more here.
 *
 * A row may be a line under another (a find's "p 3: ..."): its cell 0
 * spans the row, indented, and the cursor passes over it.
 *
 * Coordinates are the screen's. The app holds wind_update and has the
 * mouse off around lv_draw, as for any redraw, and gives the redraw
 * through its window's rectangle list (lv->redraw).
 */
#ifndef AERA_LISTVIEW_H
#define AERA_LISTVIEW_H

#include "gemui.h"
#include "panebar.h"

typedef struct {
	const char *title;	/* its head */
	short w;		/* cells wide; 0: the rest of the row (one such column) */
	short right;		/* 1: the words set to the column's right edge */
	short min_w;		/* the list's width in cells below which it is left out (0: never) */
} LVCOL;

/* a cell's flags, from the app's cell() */
#define LV_DIM   1		/* in the dim pen (TX_DIM) */
#define LV_SPAN  2		/* (cell 0) a line under the row above: across every column, indented */
#define LV_BOLD  4

typedef struct LISTVIEW {
	GRECT r;		/* the pane, its bar included (lv_layout) */
	const LVCOL *col;
	int ncol;
	long n;			/* the rows there are */
	long top;		/* the first shown */
	long cur;		/* the cursor's (the selected) row, -1 none */
	int sort, rev;		/* the column sorted by (-1 none) and reversed */
	short focus;		/* 1: the cursor framed (the pane has the keys) */
	PANEBAR bar;
	/* the words of a row's column k (at most n - 1), its LV_* flags */
	void (*cell)(void *u, long row, int k, char *out, int n, short *flags);
	/* the list's rectangle r drawn again (the window's rectangle list) */
	void (*redraw)(void *u, const GRECT *r);
	void *u;
	/* (lv_layout's) */
	short at[8], wd[8];	/* each column's start (pixels from r.x) and width in cells, -1 left out */
	short head_h;
} LISTVIEW;

/* what a click or a key did, for the app */
enum { LV_NONE, LV_MOVED, LV_SELECT, LV_OPEN, LV_SORT, LV_MENU };

void lv_init(LISTVIEW *lv, const LVCOL *col, int ncol, void (*cell)(void *, long, int, char *, int, short *),
	     void (*redraw)(void *, const GRECT *), void *u);
/* the pane's rectangle (the window moved or was sized) */
void lv_layout(LISTVIEW *lv, const GRECT *r);
/* the rows the pane shows at once */
long lv_shown(const LISTVIEW *lv);
/* draw within clip */
void lv_draw(LISTVIEW *lv, const GRECT *clip);
/* the number of rows changed (a new list: top 0, cursor 0 when keep is 0;
   rows fetched on: the cursor and top kept); drawn again */
void lv_rows(LISTVIEW *lv, long n, int keep);
/* a row's cells changed: that row drawn again */
void lv_row_changed(LISTVIEW *lv, long row);
/* the cursor to row (made seen), drawn again where it moved */
void lv_set_cursor(LISTVIEW *lv, long row);
/* a press at x, y (button still down for the bar); clicks 2 a double;
   right 1 the right button (the cursor to that row first). LV_*;
   *col the head's column for LV_SORT */
int lv_click(LISTVIEW *lv, short x, short y, int clicks, int right, int *col);
/* a key (KEY_SCAN in the high byte, as evnt_multi's): cursor up and
   down, Shift for a page, Home, Shift+Home, Return (LV_OPEN). LV_NONE
   for a key it doesn't take */
int lv_key(LISTVIEW *lv, short kstate, short key);
/* the row at a point, -1 none */
long lv_row_at(const LISTVIEW *lv, short x, short y);

#endif
