/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * qrdraw.h - a QR code (src/qr.h's modules) on the screen, for EChat's QR
 * sign-in: each module a box, scale pixels high, in pen 1 (black) on pen 0
 * (white), with the 4-module quiet zone round it, through gemui.h's fill
 * only (a run of dark modules in a row is one fill). On a screen whose
 * pixels are twice as tall as wide (ST medium, the Falcon's 640 x 200:
 * gl_hchar under 16, as aboutbox.c and eye.c tell it) a module is twice
 * scale wide, so it is square there too; elsewhere scale wide. The caller
 * clips (clip_on) as for any of its drawing.
 */
#ifndef AERA_QRDRAW_H
#define AERA_QRDRAW_H

/* the code of size modules a side, the quiet zone's top left at (x, y) */
void qr_draw(const unsigned char *modules, int size, short x, short y, short scale);

/* the largest scale at which the code and its quiet zone fit in room_w x
   room_h pixels on this screen; 0 when not even 1 does */
short qr_scale_for(int size, short room_w, short room_h);

/* the code's width and height on the screen at scale, quiet zone and all */
void qr_extent(int size, short scale, short *w, short *h);

#endif
