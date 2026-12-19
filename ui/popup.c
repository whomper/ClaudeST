/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * popup.c - right-click menus (the AERA guidelines, 3.3), ECal's: a
 * GEM-style popup at the mouse, in the system font. Click an item, or
 * press, drag and release; arrows, Return and Esc work too. Adapted from
 * Claude ST's popup. Drawn with the app's own primitives (gemui.h).
 *
 * Labels starting with '-' are separators, with '~' disabled items, and
 * with '\x08' (the Atari check mark) checked ones; "~\x08" both.
 *
 * Two contracts for the labels (D15, 9 Nov 2026; popup.h):
 *   popup(), popup_alt()      the old one: the label carries its own padding,
 *                             two spaces ("  Text", "\x08 Text"), the text 4
 *                             cells in; an unpadded "\x08Text" sits a cell
 *                             right of "Text".
 *   popup_m(), popup_m_alt()  the new one: a label is its words ("Text",
 *                             "~Text", "\x08Text"); the box puts every text 2
 *                             cells in and the tick in the margin before it,
 *                             checked or not, so rows line up.
 */
#include <string.h>
#include "gemui.h"
#include "popup.h"
#include "dialog.h"

/* the clip set through text.c where the app has it (text_clip keeps the
   clip text_n reads: set behind its back, text_n would put the old one
   back; ClaudeST, 26 Oct 2026), else straight */
extern void text_clip(short h, const short *r) __attribute__((weak));
extern void text_noclip(short h) __attribute__((weak));

static void pclip(int on, short *r)
{
	if (text_clip && text_noclip) {
		if (on)
			text_clip(vdi_h, r);
		else
			text_noclip(vdi_h);
	} else {
		vs_clip(vdi_h, on, r);
	}
}

#define MAXROWS 64

static short px, py, pw, ih, sh;
static short margin;			/* 1: popup_m's contract, 0: the old one */
static short rowy[MAXROWS];		/* each row's top, from the box's */

static short rowh(const char *const *lab, short i)
{
	return lab[i][0] == '-' ? sh : ih;
}

/* the rows' places and the box's height: rows of ch + 2 and separators
   as tall as a row; when that runs past the desktop (ECal's accessory
   menu, 24 rows, on an ST: Help and About off the screen), rows of ch
   and separators of 4 pixels */
static short layout(const char *const *lab, short n)
{
	short i, y;
	for (ih = ch + 2, sh = ih;; ih = ch, sh = 4) {
		for (i = 0, y = 2; i < n; i++) {
			rowy[i] = y;
			y += rowh(lab, i);
		}
		if (y + 2 + 2 <= desk_h || ih == ch)
			return y + 2;
	}
}

static void pframe(short x, short y, short w, short h)
{
	GRECT r;
	r.x = x;
	r.y = y;
	r.w = w;
	r.h = h;
	frame(&r, 1);
}

static int selectable(const char *l)
{
	return l[0] != '-' && l[0] != '~';
}

static void item(const char *const *lab, short i, short on)
{
	GRECT r;
	const char *l = lab[i];
	short y = py + rowy[i], x0 = px + 2 * cw;
	r.x = px + 1;
	r.y = y;
	r.w = pw - 2;
	r.h = rowh(lab, i);
	if (l[0] == '-') {
		fill(&r, 0);
		hline(px + 3, px + pw - 4, y + r.h / 2);
		return;
	}
	fill(&r, on ? 1 : 0);
	if (l[0] == '~')		/* greyed; "~\x08Text" greyed and ticked */
		l++;
	if (l[0] == '\x08') {
		/* a check mark in the margin, where the first of the two
		   spaces would be: the old contract's text stays where its
		   padded unchecked text is, the new one's where all text is */
		text_at(px + cw / 2, y + (ih - ch) / 2, "\x08", 1, 1,
			(on ? TX_INVERSE : 0) | (lab[i][0] == '~' ? TX_DIM : 0));
		l++;
		if (!margin)
			x0 = px + 3 * cw;
	}
	text_at(x0, y + (ih - ch) / 2, l, strlen(l), (pw - 2 * cw) / cw,
		TX_LTR | (on ? TX_INVERSE : 0) | (lab[i][0] == '~' ? TX_DIM : 0));
}

static short next(const char *const *lab, short n, short from, short d)
{
	short i = from, k;
	for (k = 0; k < n; k++) {
		i += d;
		if (i < 0)
			i = n - 1;
		if (i >= n)
			i = 0;
		if (selectable(lab[i]))
			return i;
	}
	return from;
}

static short mouse(short *mx, short *my)
{
	short mb, ks;
	graf_mkstate(mx, my, &mb, &ks);
	return mb & 3;
}

GRECT popup_area;
short popup_put_back;

static short popup_run(short x, short y, short alt_y, const char *const *lab, short n);

short popup(short x, short y, const char *const *lab, short n)
{
	return popup_alt(x, y, -1, lab, n);
}

short popup_alt(short x, short y, short alt_y, const char *const *lab, short n)
{
	margin = 0;
	return popup_run(x, y, alt_y, lab, n);
}

static short popup_run(short x, short y, short alt_y, const char *const *lab, short n)
{
	short i, w = 0, sel = -1, res = -1, held, moved = 0, bh;
	short mx, my, ox, oy, m[8], clipr[4];
	GRECT shadow, body;
	AEVENT e;
	void *under;

	font_sys_push();
	if (n > MAXROWS)
		n = MAXROWS;
	for (i = 0; i < n; i++) {
		short g = lab[i][0] == '~';
		short l = (short)strlen(lab[i]) - g - (margin && lab[i][g] == '\x08');
		if (l > w)
			w = l;
	}
	pw = (w + 4) * cw;
	bh = layout(lab, n);
	if (x + pw + 2 > desk_x + desk_w)
		x = desk_x + desk_w - pw - 2;
	if (x < desk_x)
		x = desk_x;
	x &= ~7;			/* its text on a byte (the guidelines' Speed) */
	if (y + bh + 2 > desk_y + desk_h) {
		if (alt_y >= 0)			/* above the item it is for */
			y = alt_y - bh - 2;
		else
			y = y - bh > desk_y ? y - bh : desk_y + desk_h - bh - 2;
	}
	if (y < desk_y)
		y = desk_y;
	px = x;
	py = y;
	popup_area.x = x;
	popup_area.y = y;
	popup_area.w = pw + 3;
	popup_area.h = bh + 3;

	wind_update(BEG_UPDATE);
	wind_update(3);			/* BEG_MCTRL: we own the mouse */
	under = dlg_under(x, y, pw + 3, bh + 3);	/* put back, not redrawn */
	if (!under)		/* START only with its FINISH: MyAES keeps the area its caller's until then */
		form_dial(FMD_START, x, y, pw + 3, bh + 3);
	graf_mouse(M_OFF, 0);
	clipr[0] = 0;
	clipr[1] = 0;
	clipr[2] = scr_w - 1;
	clipr[3] = scr_h - 1;
	pclip(1, clipr);
	shadow.x = x + 2;
	shadow.y = y + 2;
	shadow.w = pw + 1;
	shadow.h = bh + 1;
	fill(&shadow, 1);
	body.x = x;
	body.y = y;
	body.w = pw;
	body.h = bh;
	fill(&body, 0);
	pframe(x, y, pw, bh);
	for (i = 0; i < n; i++)
		item(lab, i, 0);
	graf_mouse(M_ON, 0);

	held = mouse(&ox, &oy);
	for (;;) {
		short hit = -1, nsel, ex, ey;
		evnt_multi_(MU_KEYBD | MU_BUTTON | MU_TIMER, held ? 1 : 0x101, 3, 0, 20, m, &e);
		/* the app's work goes on while the menu is open, as in a dialog's
		   wait (dlg_idle: EPlay's music fed; a FireBee tester, 23 Nov 2026:
		   an MP3 went round a short loop while a row's menu was open) */
		if ((e.which & MU_TIMER) && dlg_idle)
			dlg_idle();
		mouse(&mx, &my);
		ex = (e.which & MU_BUTTON) ? e.mx : mx;
		ey = (e.which & MU_BUTTON) ? e.my : my;
		if (ex - ox > 3 || ox - ex > 3 || ey - oy > 3 || oy - ey > 3)
			moved = 1;
		if (ex >= px && ex < px + pw && ey >= py + 2 && ey < py + bh - 2) {
			for (hit = n - 1; hit > 0 && ey < py + rowy[hit]; hit--)
				;
			if (!selectable(lab[hit]))
				hit = -1;
		}
		nsel = sel;
		if (e.which & MU_KEYBD) {
			short sc = KEY_SCAN(e.kreturn), as = KEY_ASCII(e.kreturn);
			if (as == 0x1b || sc == 0x61)
				break;
			if (sc == 0x48)
				nsel = next(lab, n, sel < 0 ? 0 : sel, -1);
			else if (sc == 0x50)
				nsel = next(lab, n, sel < 0 ? n - 1 : sel, 1);
			else if ((as == 0x0d || as == ' ') && sel >= 0) {
				res = sel;
				break;
			}
		} else if (moved) {
			nsel = hit;
		}
		if (nsel != sel) {
			graf_mouse(M_OFF, 0);
			if (sel >= 0)
				item(lab, sel, 0);
			if (nsel >= 0)
				item(lab, nsel, 1);
			graf_mouse(M_ON, 0);
			sel = nsel;
		}
		if (!(e.which & MU_BUTTON))
			continue;
		if (held) {			/* the opening button came up */
			held = 0;
			if (moved && hit >= 0) {	/* press, drag, release */
				res = hit;
				break;
			}
		} else {			/* a click: an item, or outside to cancel */
			res = hit;
			break;
		}
	}
	pclip(0, clipr);
	popup_put_back = under != 0;
	if (under)
		dlg_under_back(under);
	wind_update(2);			/* END_MCTRL */
	wind_update(END_UPDATE);
	while (mouse(&mx, &my))
		evnt_timer_(10);
	if (!under)
		form_dial(FMD_FINISH, x, y, pw + 3, bh + 3);
	font_sys_pop();
	return res;
}

/* (popup_m, popup_m_alt and popup_over last in the file: an app that starts calling them moves nothing else of
   popup.o; EContact, 17 Nov 2026) */
short popup_m(short x, short y, const char *const *lab, short n)
{
	return popup_m_alt(x, y, -1, lab, n);
}

short popup_m_alt(short x, short y, short alt_y, const char *const *lab, short n)
{
	margin = 1;
	return popup_run(x, y, alt_y, lab, n);
}

/* A choice pop-up over its button (D27, the AES's own pop-ups' way, 5.7): the ticked row `sel` is over the
   button whose top-left is (x, y): the box's rows start 2 pixels down and their text a pixel in, so its row
   `sel` begins a pixel above the button. Rows are those layout() makes (separators count), so the place is
   right for a menu with lines and when the rows are squeezed to fit a short screen. Where that would put the
   box off the desktop it is moved, not flipped above. The new contract (popup_m): labels are words. */
short popup_over(short x, short y, const char *const *lab, short n, short sel)
{
	short bh, top;
	font_sys_push();
	if (n > MAXROWS)
		n = MAXROWS;
	if (sel < 0 || sel >= n)
		sel = 0;
	bh = layout(lab, n);
	top = (short)(y - rowy[sel] - 1);
	if (top + bh + 2 > desk_y + desk_h)
		top = (short)(desk_y + desk_h - bh - 2);
	if (top < desk_y)
		top = desk_y;
	font_sys_pop();
	margin = 1;
	return popup_run(x, top, -1, lab, n);
}
