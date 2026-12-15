/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * The family's progress bar (the guidelines 5.9; decided 3 Nov 2026): one
 * bar for a whole job, filling from left to right, its colours fixed
 * along its width.
 *   - 256 colours: blue, dark navy at the left edge to light sky blue at
 *     the right, in PB_SHADES steps;
 *   - 16 colours: pens 1 to 15 in order, left to right, less any pen the
 *     colour of the bar's own ground;
 *   - any other screen (mono, 4 colours, true colour): black.
 * Filling reveals the colours where they lie, so a bar nearly full shows
 * them all. The words beside it say what is being done.
 *
 * progbar_pens() finds the pens once, for the screen and the palette
 * loaded: at the start, and again after the app changes pens 16 and up
 * (EWeb's pictures' palette). progbar_fill() draws a part of the bar,
 * from..to in 1024ths of its width: an app draws what is new since the
 * last turn (the guidelines' Speed), and the ground beyond the filled part
 * itself.
 */
#ifndef PROGBAR_H
#define PROGBAR_H

#define PB_SHADES 16	/* the 256-colour bar's steps */
#define PB_FULL 1024	/* the whole bar */

/* the bar's pens on this screen, for a bar on ground (a pen); the
   planes are gemui.h's */
void progbar_pens(short h, short ground);

/* progbar_pens a few pens at a time, for an app's idle turns: on 256
   colours it asks the VDI for every pen (some 30 ms of a stock Falcon's
   under NVDI), n of them a call; 1 when all are asked and the pens found
   (then as progbar_pens), 0 while some are left. The palette must not
   change between the calls */
int progbar_pens_step(short h, short ground, short n);

/* the bar's part from..to (0 to PB_FULL), in the box x, y, w, hh */
void progbar_fill(short h, short x, short y, short w, short hh, short from, short to);

/* the pens found, left to right (for the tests) */
short progbar_npens(void);
short progbar_pen(short i);

/* progbar_pens from a palette the app has read already (theme.h's
   theme_palette: its first 256 pens with 256 colours, 16 with 16; VDI
   0 to 1000): the search alone, no vq_color call */
void progbar_pens_from(short ground, const short (*palette)[3]);

/* the time left in a job's words (D35, EPDF's): "3 h left" from an hour
   on, "2 min left" from a minute, else "20 s left" in steps of 5 (5 at
   the least), each rounded as EPDF's eta_words; secs 0, nothing known:
   "". Into out (size bytes, cut to fit); the words' length */
short progbar_left(char *out, short size, unsigned long secs);

#endif
