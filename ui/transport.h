/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * transport.h - a player's controls, as EPlay draws them (its design D, 3
 * Nov 2026, and the 10 s buttons of 17 Nov 2026), so that every player in
 * the family has the same ones (EVideo's strip under the picture, decided
 * 6 Dec 2026): Previous, 10 s back, Play/Pause, 10 s forward and Next in
 * a row, the position under them with the times either side, and the
 * speaker with the volume. From EPlay's bar.c.
 *
 * Rectangles and lines are the VDI's; a triangle or a sign is a one-plane
 * mask made once (tp_layout) in a block of ST RAM the program gives
 * (tp_init), blitted in its pen (vrt_cpyfm, transparent) and cut to the
 * redraw's rectangle by hand, as a raster copy isn't clipped. Sizes follow
 * the system font's cell (ch 16 on VGA: the round button's radius 13).
 *
 *     tp_init(pool, words, sysfont);    once: the masks' ST RAM
 *     tp_colours(0);                    at the start; tp_colours_back()
 *                                       at the end
 *     tp_layout(&controls, &volume);    as the window is laid out
 *     tp_begin(&clip); tp_draw(TPP_ALL, &state); tp_end();
 *     tp_hit(x, y), tp_pos_at(x), tp_vol_at(x, max)
 *
 * The drawing helpers (tp_box, tp_line, tp_text, the masks) keep the VDI's
 * fill, line and text attributes as last set, so a program that draws the
 * rest of its window through them shares that; one that sets those
 * attributes itself calls tp_forget() after.
 */
#ifndef AERA_TRANSPORT_H
#define AERA_TRANSPORT_H

#include "gemui.h"

/* the controls (tp_hit, tp_area, TP_STATE's held) */
enum { TP_NONE, TP_PREV, TP_BACK, TP_PLAY, TP_FWD, TP_NEXT, TP_POS, TP_VOL };

/* what tp_draw draws: or-ed */
#define TPP_PLAY 1		/* Play/Pause */
#define TPP_NAV  2		/* Previous, 10 s back, 10 s forward, Next */
#define TPP_TIME 4		/* the times and the position */
#define TPP_VOL  8		/* the speaker and the volume */
#define TPP_ALL  15

/* the pens (tp_pen[]): the strip's ground, its text, dim text, the accent,
   the track; and a list's other rows and its header, for a program that
   shows one under the strip (EPlay) */
enum { TP_BAR, TP_TXT, TP_DIM, TP_ACC, TP_TRK, TP_ALT, TP_HDR, TP_PENS };
extern short tp_pen[TP_PENS];
extern int tp_mono;		/* black and white: a mono screen, or TPC_MONO */

/* the pens from the screen: in true colour pens 16 to 22 set to the
   family's (the guidelines' 5.2: tp_colours_back puts them back); in 256
   colours the nearest of the screen's own, the palette left as it is; in
   16 or 4 the strip black with white text, the rest the nearest of those;
   in mono black and white. TPC_MONO: black and white on any screen (the
   video holding the colour pens) */
#define TPC_MONO 1
/* TPC_PIC: on 256 colours none of the picture's pens 192-255 (picpens.h),
   which a picture of the program's own takes while its window is on top
   (EVideo's video): the nearest of pens 0-191 */
#define TPC_PIC 2
/* TPC_SYS: on 256 colours GEM's 16 pens alone, 0-15 (which are the
   registers 0-14 and 255): a picture of the program's own holds every
   other register while its window is on top (EVideo's f8, its 239 colours
   in registers 16-254) */
#define TPC_SYS 4
void tp_colours(int flags);
void tp_colours_back(void);

/* pool: ST RAM for the masks, words long (EPlay's 1,536 holds its record's
   discs as well); sysfont: called before a text, to have the system font
   (0: it always is) */
void tp_init(unsigned short *pool, long words, void (*sysfont)(void));

/* ctl: the controls' place, the buttons at its top, the position at its
   foot; vol: the speaker's and the volume's, its x and width (its foot
   level with ctl's). Makes the masks */
void tp_layout(const GRECT *ctl, const GRECT *vol);
/* a control's rectangle (TP_...); TPP_NAV, Previous to Next; TPP_TIME, the
   times' row; TPP_VOL, the speaker and the volume (parts given as -part) */
void tp_area(int what, GRECT *r);

typedef struct {
	int playing;		/* Pause's two bars; else Play's triangle */
	int loaded;		/* something to play: Play in the accent, else the track's pen */
	int can_prev, can_next;	/* bright, else dim */
	int can_skip;		/* the 10 s buttons bright, else dim */
	int held;		/* the control drawn pressed (TP_...), TP_NONE */
	int live;		/* a stream: the time since it began, "Live", no position */
	long at_ms, len_ms;	/* the position (live: the time since it began) */
	int vol, vol_max;	/* the volume, 0 to vol_max */
} TP_STATE;

/* the redraw's rectangle: the text clipped to it, the writing mode
   transparent, the line solid; tp_end the text unclipped */
void tp_begin(const GRECT *clip);
void tp_end(void);
void tp_draw(int parts, const TP_STATE *s);
extern int tp_skip_drawn;	/* can_skip as the 10 s buttons were last drawn (-1: not yet) */

int tp_hit(short x, short y);	/* TP_... (the position and the volume a little larger than drawn) */
int tp_pos_at(short x);		/* x on the position: 0 to 1000 */
int tp_vol_at(short x, int max);	/* x on the volume: 0 to max */

/* ---- the drawing the controls do, for the rest of the window ---- */
extern GRECT tp_clip;		/* tp_begin's */
void tp_forget(void);		/* the attributes not as last set here */
void tp_box(short x, short y, short w, short h, short pen, int pat);	/* pat: a grey pattern */
void tp_line(short x1, short y1, short x2, short y2, short pen);
/* text in a pen, transparent, cut to cols characters, in the system font;
   fx the VDI's effects */
void tp_text(short x, short y, const char *s, short cols, short pen, short fx);
void tp_text_attr(short pen, short fx);	/* the text's pen and effects, for the program's own text */

typedef struct {
	short w, h, wpl;
	unsigned short *bits;
} TP_MASK;
int tp_mask_disc(TP_MASK *m, short r);	/* a disc of radius r, after the controls' masks */
void tp_mask_draw(const TP_MASK *m, short x, short y, short pen);	/* cut to tp_clip */

#endif
