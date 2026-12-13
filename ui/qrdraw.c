/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * qrdraw.c - a QR code on the screen (qrdraw.h), for EChat's QR sign-in.
 * The modules are read a byte at a time as src/qr.c lays them out (QR_ROW
 * bytes a row); no multiply or divide in a loop, for the 68000 (the few
 * there are, once a code before the loops, are muls.w: tests/qr checks
 * that no routine is called for one).
 */
#include "gemui.h"
#include "qr.h"
#include "qrdraw.h"

/* a module's width in pixels for a height of scale */
static short mod_w(short scale)
{
	return gl_hchar >= 16 ? scale : (short)(scale + scale);
}

void qr_extent(int size, short scale, short *w, short *h)
{
	short side = (short)(size + 8);
	*w = (short)(side * mod_w(scale));
	*h = (short)(side * scale);
}

void qr_draw(const unsigned char *modules, int size, short x, short y, short scale)
{
	short mw = mod_w(scale), row, col;
	GRECT r;
	if (size <= 0 || size > QR_MAX_SIZE || scale <= 0)
		return;
	/* the ground, quiet zone and all */
	r.x = x;
	r.y = y;
	qr_extent(size, scale, &r.w, &r.h);
	fill(&r, 0);
	/* each row's runs of dark modules */
	r.h = scale;
	r.y = (short)(y + (scale << 2));
	for (row = 0; row < size; row++, modules += QR_ROW) {
		const unsigned char *p = modules;
		unsigned char b = 0x80;
		short px = (short)(x + (mw << 2)), start = 0, dark = 0;
		for (col = 0; col < size; col++) {
			if (*p & b) {
				if (!dark)
					start = px;
				dark = 1;
			} else if (dark) {
				r.x = start;
				r.w = (short)(px - start);
				fill(&r, 1);
				dark = 0;
			}
			px = (short)(px + mw);
			b >>= 1;
			if (!b) {
				b = 0x80;
				p++;
			}
		}
		if (dark) {
			r.x = start;
			r.w = (short)(px - start);
			fill(&r, 1);
		}
		r.y = (short)(r.y + scale);
	}
}

short qr_scale_for(int size, short room_w, short room_h)
{
	short side = (short)(size + 8), sw = gl_hchar >= 16 ? side : (short)(side + side);
	short s = 0, w = sw, h = side;
	if (size <= 0)
		return 0;
	while (w <= room_w && h <= room_h) {
		s++;
		w = (short)(w + sw);
		h = (short)(h + side);
	}
	return s;
}
