/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * statbar.h - the family's status bar (decided 14 Dec 2026): one line of
 * words across the foot of a main window and, along its own foot, the
 * progress bar (progbar.h, the guidelines 5.9). EWeb's and EPDF's bar made
 * once (EWeb's look, EPDF's way of drawing it), for every app that has a
 * status to show (standards/ui/WINDOWS.md 2.3).
 *
 *	a line along its top, in pen 1
 *	the words, one line, in the system font, a cell in from the left and
 *	  on a byte (text.c's text_plain where the ground is white); words
 *	  too long for it are cut and end with "..." (the app logs an
 *	  error's whole words; the bar doesn't)
 *	the ribbon, 2 pixels high (3 with the 8x16 font), filling from the
 *	  left as a job goes on
 *	the ground: theme.c's P_PANEL with 16 colours or more, else white
 *
 * statbar_text and statbar_progress draw at once, through the window's
 * rectangle list, and only what changed: the cells whose letters differ
 * and the ribbon's new part (or the part it lost), each pixel written
 * once, so the bar never flickers and a job's every step is cheap on an
 * ST. On a coloured ground the letters are the system font's glyphs put
 * by one raster copy in two pens (text_sys_form, vrt_cpyfm) where TOS's
 * own VDI draws; elsewhere (NVDI) the ground and the VDI's text, off the
 * screen first where it can be (offdraw.c).
 * statbar_draw draws all of it, for a redraw.
 *
 *	static STATBAR bar;
 *	statbar_place(&bar, win, wx, wy + wh - statbar_height(), ww);	(laid out)
 *	progbar_pens(vdi_h, statbar_ground());				(at the start, or progbar_pens_step in idle turns)
 *	... statbar_draw(&bar, &clip) ...				(in the redraw's rectangles)
 *	statbar_text(&bar, "Sending the photo: 12 KB of 30 KB");
 *	statbar_progress(&bar, 12, 30);
 *	statbar_show(&bar, "Sending the photo: 24 KB of 30 KB", 24, 30);	(both, one pass)
 *	statbar_clear(&bar);
 *
 * It draws with gemui.h's vdi_h and the system font (font_sys_push and
 * font_sys_pop round its drawing; its cell gl_wchar by gl_hchar), its
 * raster copies' forms in st_ram's buffer (512 bytes at a time). The
 * VDI's fill attributes and writing mode are put back as they were; the
 * text is left in pen 1 with no effects.
 */
#ifndef STATBAR_H
#define STATBAR_H

#include "gemui.h"

#define SB_CELLS 160	/* the most characters a bar shows (1280 pixels) */

typedef struct {
	short win;		/* the window it is in (statbar_place); -1 none */
	GRECT r;		/* the bar on the screen: the work area's foot, statbar_height() high */
	char words[SB_CELLS + 1];	/* the words last given, whole (to the bar's width) */
	char shown[SB_CELLS + 1];	/* the cells as drawn, padded with spaces */
	short ncells;		/* cells in shown; 0 not drawn since it was placed */
	short rib;		/* the ribbon as drawn, 0 to PB_FULL */
	short rib_want;		/* as it should be */
} STATBAR;

/* the bar's height in pixels: a line, the words, the ribbon (EWeb's) */
short statbar_height(void);

/* the bar's ground: pen[P_PANEL] with 16 colours or more, else 0 (white);
   the app gives it to progbar_pens */
short statbar_ground(void);

/* where it is: in window win (its rectangle list), from x, y, w pixels
   wide; the words and the ribbon kept, all of it drawn by the next
   statbar_draw (the caller's redraw). win -1: it draws nothing */
void statbar_place(STATBAR *sb, short win, short x, short y, short w);

/* all of it, within clip (the screen's coordinates), as pb_draw: the
   caller holds wind_update and has the mouse off; it leaves the VDI's clip
   at clip */
void statbar_draw(STATBAR *sb, const GRECT *clip);

/* the words (0 or "": none), drawn at once where they changed */
void statbar_text(STATBAR *sb, const char *words);

/* the ribbon: done of whole; whole 0 or less, none. Drawn at once where it
   changed */
void statbar_progress(STATBAR *sb, long done, long whole);

/* no words and no ribbon */
void statbar_clear(STATBAR *sb);

/* statbar_text and statbar_progress at once, in one pass through the
   rectangle list (a job's step changes both: EChat's photo sent, some
   5 ms less a part of a stock Falcon's) */
void statbar_show(STATBAR *sb, const char *words, long done, long whole);

/* the words as the bar shows them in n cells (n <= SB_CELLS): padded with
   spaces, or cut with "..." at the end; returns how many characters of
   words are shown (the tests') */
short statbar_fit(const char *words, char *out, short n);

#endif
