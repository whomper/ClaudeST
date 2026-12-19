/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * loadwin.h - a player's Performance window (EPlay's, 3-4 Dec 2026, its
 * engine shared from EPlay's loadwin.c for EVideo's, decided 6 Dec 2026):
 * rows of meters (25 segments, 4 % each, green to 60 %, yellow to 84 %, red
 * above, the most of the last 10 s a segment held lit, the figure beside)
 * and bars (a cyan bar on a scale the app gives), each with its label and,
 * for a meter, a grey second line; a grey footer under them. A click in it
 * folds it to one line, the small view (meters of 10 segments, no scales,
 * no second lines), and back. Fewer than 16 colours give patterns in place
 * of the colours: half, three quarters, solid. Only what changed is drawn
 * again. Drawn with the app's own drawing (gemui.h), the small figures and
 * the grey lines with the VDI's, as EPlay drew them.
 *
 * The app gives the rows and, once a second while the window is on top
 * (each 5 s while another window is, decided 15 Dec 2026), its figures:
 * its look() calls lw_meter, lw_bar, lw_sub and lw_foot. The INF
 * keeps the window's place, whether it was open and which view (the app's
 * place callbacks: EPlay's LOADWINDOW=x,y,open,line).
 *
 *     static const LW_ROW rows[] = {
 *         { LW_METER, "68030", 0, 0, 0, 0 },
 *         { LW_METER, "Frames", 0, 1, 1, 0 },        (a second line, green to full)
 *         { LW_BAR, "Video ready", "Ready", 0, 0, 0 },
 *         { LW_BAR, "Kept", 0, 0, 0, 1 },            (not in the small view)
 *     };
 *     lw_open(&def);         View > Performance, or at the start when it was open
 *     lw_step();             each turn: look() once a second
 *     lw_message(msg), lw_button(&ev, idle, msg), lw_quitting(), lw_close()
 */
#ifndef AERA_LOADWIN_H
#define AERA_LOADWIN_H

#include "gemui.h"

#define LW_MAX_ROWS 4

enum { LW_METER, LW_BAR };

typedef struct {
	int kind;			/* LW_METER or LW_BAR */
	const char *label;		/* the regular view's (the meter's row: the CPU's name, the app's) */
	const char *small;		/* the small view's (0: label) */
	int sub;			/* a meter's grey second line (lw_sub), the regular view's */
	int green;			/* a meter green to full: more is better (EVideo's frames) */
	int no_small;			/* left out of the small view (EVideo's Kept: four in a line are wider than 640) */
} LW_ROW;

typedef struct {
	const LW_ROW *rows;
	int nrows;			/* up to LW_MAX_ROWS (more are left out) */
	short lab_cols;			/* the regular view's labels, in columns (EPlay: 23 with the DSP's line, 13 without) */
	const char *nf;			/* the rigs' NatFeats lines' start (0: none): "EPLAY load" gives
					   "EPLAY load window x y w h full" at the open and a change of view,
					   "EPLAY load height 13 of 13" after each look */
	const char *foot;		/* the footer until the first look ("Nothing plays."; 0: none) */
	void (*look)(void);		/* once a second on top, each 5 s behind: lw_meter, lw_bar, lw_sub, lw_foot */
	void (*watch)(int on);		/* the window opened (1) or closed (0): the app measures meanwhile (0: none) */
	void (*forget)(void);		/* the app's drawing attributes not as it left them (its draw_forget):
					   its own text height's cache too, since the engine sets
					   the height with vst_height itself */
	/* the INF: the place (1 when there is one), whether open, the small view */
	int (*place)(short *x, short *y);
	void (*set_place)(short x, short y, int open);
	int (*small_view)(void);
	void (*set_small_view)(int on);
} LW_DEF;

int lw_open(const LW_DEF *d);	/* opened, or topped when open: 0 when no window is left */
void lw_close(void);
int lw_is_open(void);
int lw_message(short *msg);	/* 1 when the message was its own */
void lw_step(void);		/* each turn: the look once a second on top, each 5 s behind */
void lw_quitting(void);		/* its place kept, open, for the INF */
/* 1: a click of its own (let go over it: the other view) */
int lw_button(const AEVENT *ev, void (*idle)(void), void (*msg)(short *m));
int lw_small(void);		/* the small view shown */

/* the look's figures, for row: a meter's percent (-1: none, "-"), and its
   figure as text (0: "n %" as EPlay's; the small view "n%"); a figure is
   at most 11 characters (cut there; the regular view shows 7, the small
   view 4 for a meter and 6 for a bar); a bar's
   value of max (value -1: none, "-"), its figure, and its scale's end at
   the right ("5 s"; 0: none); a meter's second line (31 characters; a row
   without one: nothing); the footer (63). Each is compared with what is
   drawn, and drawn again only when it changed. */
void lw_meter(int row, int pc, const char *figure, const char *small_figure);
void lw_bar(int row, long value, long max, const char *figure, const char *small_figure, const char *scale_end);
void lw_sub(int row, const char *text);
void lw_foot(const char *text);

/* a bar's scale over a value: 1, 2, 5, 10, 20, 30 s, then minutes, at or
   over seen and no more than cap (EPlay's music ready ahead; ms) */
long lw_scale_ms(long seen, long cap);

#endif
