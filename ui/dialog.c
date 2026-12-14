/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * dialog.c - form_do with Undo as Cancel (see dialog.h).
 *
 * The loop is the AES's own form_do (GEM 2.x fm_do, as the Atari
 * Compendium and the Profibuch write it out): evnt_multi for a key or a
 * click, form_keybd for Return, Tab and the arrows, objc_edit for the
 * rest of the keys, form_button for clicks. Undo is taken out before
 * form_keybd and objc_edit see it, and so is Esc in a dialog without a
 * text field; in a text field Esc empties it, as GEM's form_do does.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tos.h"
#include "gem.h"
#include "dialog.h"
#include "field.h"

/* the CPU's drawing into TOS's screen (text.c), in an app that has it;
   weak, as field.c's: without it a dialog is all objc_draw's */
int text_plain_state(void) __attribute__((weak));
int scr_cpu_wins(void) __attribute__((weak));
void scr_clip(const short *r) __attribute__((weak));
void scr_fill(short h, const short *p, short pen) __attribute__((weak));
int scr_text(short x, short y, const char *s, long n, short pen, short height, int ground) __attribute__((weak));
unsigned char *scr_at(long *bpl, short *planes, short *w, short *h) __attribute__((weak));
int scr_spans(short y1, short y2, const short *spans, short n) __attribute__((weak));
int scr_bits(short x, short y, const unsigned char *bits, short wb, short rows, short pen) __attribute__((weak));
int scr_grey_off(const short *p) __attribute__((weak));
void scr_xor(short h, const short *p) __attribute__((weak));
extern int dlg_fast_on;

/* the fields that hold more than they show (field.c), in an app that
   has field.c; weak, so an app without it needn't build it */
LFIELD *lf_of(OBJECT *tree, short obj) __attribute__((weak));
int lf_eye_click(OBJECT *tree, short obj, short *idx, short edit) __attribute__((weak));
void lf_enter(LFIELD *f, short *idx) __attribute__((weak));
int lf_key(LFIELD *f, short key, short ch, short kstate, short *idx) __attribute__((weak));
/* the Hebrew keyboard (hebkey.c), in an app that has it: a key types what key_char
   says; without it, the key's own character */
unsigned char key_char(short kstate, short key) __attribute__((weak));
/* the clipboard in a short (objc_edit) field, in an app that has clip.c and clipedit.c: ^C ^X ^V (a long field's are
   lf_key's); weak, so an app without them adds nothing */
int clip_key(short key) __attribute__((weak));
int clip_edit(OBJECT *tree, short obj, short *idx, short key) __attribute__((weak));
/* -DDLG_NO_LATER leaves out what a program that never calls them needs
   none of: dlg_later's slices, dlg_press_later's press, dlg_keys and
   dlg_badge (some 1 KB: EContact on a 1 MB ST, 19 Nov 2026) */
/* dlg_later's, set by its first call, so a program that never queues links none of it (--gc-sections) */
static void (*sl_run)(unsigned long ms);	/* a slice of the queue: ms milliseconds, 0 all of it */
static void (*sl_drop_for)(OBJECT *tree);	/* the queue dropped when its dialog closes */
static OBJECT *sl_tree;
static short sl_n, sl_next;
short hebrew_kbd __attribute__((weak));
void set_hebrew_kbd(short on) __attribute__((weak));

/* F10 in a dialog: the Hebrew keyboard on or off, where the app has it
   (hebkey.c); the app's hebrew_kbd_hook shows it */
static int heb_f10(short key)
{
	if (((key >> 8) & 0xff) != 0x44 || !set_hebrew_kbd)
		return 0;
	set_hebrew_kbd(!hebrew_kbd);
	return 1;
}

#define BEG_MCTRL 3
#define END_MCTRL 2

int dlg_esc(short key)
{
	short scan = (key >> 8) & 0xff;
	return scan == 0x01 || scan == 0x61 || (key & 0xff) == 0x1b;
}

int dlg_undo(short key)
{
	return ((key >> 8) & 0xff) == 0x61;
}

int dlg_cancel_key(short key, int in_field)
{
	return dlg_undo(key) || (!in_field && dlg_esc(key));
}

/* the first editable field, as form_do finds it; 0 when there is none */
static short first_field(OBJECT *tree)
{
	short i;
	for (i = 0;; i++) {
		if ((tree[i].ob_flags & EDITABLE) && !(tree[i].ob_flags & HIDETREE) &&
		    !(tree[i].ob_state & DISABLED))
			return i;
		if (tree[i].ob_flags & LASTOB)
			return 0;
	}
}

/* keys typed before the dialog came don't answer it (form_do does the
   same) */
static void flush_keys(void)
{
	short m[8];
	AEVENT e;
	do
		evnt_multi_(MU_KEYBD | MU_TIMER, 0, 0, 0, 0, m, &e);
	while (e.which & MU_KEYBD);
}

/* an object drawn again as it is now, through the tree from its root */
static void redraw(OBJECT *tree, short obj)
{
	short x, y;
	objc_offset(tree, obj, &x, &y);
	objc_draw(tree, 0, 8, x - 3, y - 3, tree[obj].ob_width + 6, tree[obj].ob_height + 6);
}

/* ---------------- a dialog in a window (a multitasking AES) ----------------
 * Where the AES runs several programs at once (MiNT with XaAES, N.AES or
 * MyAES; MagiC), a dialog is a window of the AES's (decided 25 Oct 2026):
 * the AES draws its frame, other programs go on running and drawing,
 * and it can be moved. On TOS and EmuTOS it is drawn over the screen as
 * before. */

const char *dlg_title = "";
static const char *next_name;		/* dlg_name's, for the next dlg_open */
static short next_band;			/* dlg_band's, for the next dlg_open */
void (*dlg_redraw_hook)(const short *msg);

/* the app's own windows drawn behind a dialog (in a window: MiNT, MagiC)
   in the app's own font and size, not the system font a family dialog
   pushed (font_sys_push): a GDOS font chosen in the app came out at the
   system font's height after the About box (a report of 28 Nov 2026).
   Weak: a program without the pair draws as before */
#pragma weak font_sys_push
#pragma weak font_sys_pop
void font_sys_push(void);
void font_sys_pop(void);
static void app_redraw(const short *msg)
{
	if (font_sys_pop)
		font_sys_pop();
	dlg_redraw_hook(msg);
	if (font_sys_push)
		font_sys_push();
}
OBJECT *dlg_menu;
int dlg_window_on = -1;

/* a menu title chosen while a dialog window is open (MiNT, MagiC: the AES doesn't hold the menu bar there): the dialog
   is the user's business, so the choice is dropped, as it can't be made on TOS, and the title is shown normal again
   (MD17, 9 Nov 2026: the AES leaves it highlighted until the app says). It used to be kept and run when the dialog
   closed. The app's menu bar is dlg_menu (mbar_build sets it) */
static void menu_drop_msg(const short *msg)
{
	if (dlg_menu)
		menu_tnormal(dlg_menu, msg[3], 1);
}

/* the screen under the box, kept in memory while it shows (form_alert's
   way); vro_cpyfm through a workstation of our own */
typedef struct {
	short vh, pxy[8];		/* vh 0: the CPU's copy */
	MFDB scr, mem;
	unsigned char *at;		/* the CPU's: the box's first row on the screen */
	long bpl;
	short rows, bytes;
} SAVED;

/* the box's rows from the screen to s->mem.fd_addr (back 0), or back */
static void rows_copy(SAVED *s, int back)
{
	unsigned char *scr = s->at, *mem = s->mem.fd_addr;
	short r;
	graf_mouse(M_OFF, 0);
	for (r = s->rows; r > 0; r--, scr += s->bpl, mem += s->bytes)
		if (back)
			memcpy(scr, mem, s->bytes);
		else
			memcpy(mem, scr, s->bytes);
	graf_mouse(M_ON, 0);
}

/* the box (x, y, w, h) and its outline and shadow, within the screen of
   sw by sh, on whole 16-pixel groups across */
static void save_box(short *x, short *y, short *w, short *h, short sw, short sh)
{
	*x -= 4;
	*y -= 4;
	*w += 8;
	*h += 8;
	if (*x < 0) {
		*w += *x;
		*x = 0;
	}
	if (*y < 0) {
		*h += *y;
		*y = 0;
	}
	/* on whole words across: TOS 1.04 copies a block that starts or ends
	   inside a word bit by bit (the guidelines' Speed) */
	*w += *x & 15;
	*x &= ~15;
	*w = (*w + 15) & ~15;
	if (*x + *w > sw)
		*w = sw - *x;
	if (*y + *h > sh)
		*h = sh - *y;
}

static int screen_save(SAVED *s, short x, short y, short w, short h)
{
	short cw, ch, bw, bh, wo[57], ex[57], i, planes, words, sw, sh;
	short phys;
	long size, bpl;
	unsigned char *base = dlg_fast_on && scr_cpu_wins && scr_cpu_wins() ? scr_at(&bpl, &planes, &sw, &sh) : 0;
	if (base) {
		/* TOS's own screen: its rows by the CPU, no workstation (an 8
		   MHz ST: the VDI's way some 70 ms of EFTP's Settings, opened and
		   closed) */
		save_box(&x, &y, &w, &h, sw, sh);
		if (w <= 0 || h <= 0)
			return 0;
		s->bytes = (short)((w >> 4) * 2 * planes);
		s->rows = h;
		s->bpl = bpl;
		s->at = base + (long)y * bpl + (x >> 4) * 2 * planes;
		if (!(s->mem.fd_addr = malloc((long)s->bytes * h)))
			return 0;
		s->vh = 0;
		rows_copy(s, 0);
		return 1;
	}
	phys = graf_handle(&cw, &ch, &bw, &bh);
	s->vh = v_opnvwk_(phys, wo);
	if (s->vh <= 0)
		return 0;
	vq_extnd(s->vh, 1, ex);
	planes = ex[4];
	/* the outline and shadow too, within the screen */
	save_box(&x, &y, &w, &h, (short)(wo[0] + 1), (short)(wo[1] + 1));
	words = (w + 15) >> 4;
	size = (long)words * 2 * h * planes;
	if (w <= 0 || h <= 0 || planes <= 0 || !(s->mem.fd_addr = malloc(size))) {
		v_clsvwk(s->vh);
		return 0;
	}
	s->scr.fd_addr = 0;			/* the screen */
	s->mem.fd_w = words * 16;
	s->mem.fd_h = h;
	s->mem.fd_wdwidth = words;
	s->mem.fd_stand = 0;
	s->mem.fd_nplanes = planes;
	s->mem.fd_r1 = s->mem.fd_r2 = s->mem.fd_r3 = 0;
	s->pxy[0] = x;
	s->pxy[1] = y;
	s->pxy[2] = x + w - 1;
	s->pxy[3] = y + h - 1;
	s->pxy[4] = 0;
	s->pxy[5] = 0;
	s->pxy[6] = w - 1;
	s->pxy[7] = h - 1;
	graf_mouse(M_OFF, 0);
	vro_cpyfm(s->vh, 3, s->pxy, &s->scr, &s->mem);	/* S_ONLY */
	graf_mouse(M_ON, 0);
	for (i = 0; i < 4; i++) {		/* the other way, for screen_back */
		short t = s->pxy[i];
		s->pxy[i] = s->pxy[i + 4];
		s->pxy[i + 4] = t;
	}
	return 1;
}

static void screen_back(SAVED *s)
{
	if (!s->vh) {
		rows_copy(s, 1);
		free(s->mem.fd_addr);
		return;
	}
	graf_mouse(M_OFF, 0);
	vro_cpyfm(s->vh, 3, s->pxy, &s->mem, &s->scr);
	graf_mouse(M_ON, 0);
	free(s->mem.fd_addr);
	v_clsvwk(s->vh);
}


void *dlg_under(short x, short y, short w, short h)
{
	SAVED *s = malloc(sizeof(SAVED));
	if (s && !screen_save(s, x, y, w, h)) {
		free(s);
		s = 0;
	}
	return s;
}

void dlg_under_back(void *p)
{
	if (p) {
		screen_back(p);
		free(p);
	}
}

/* the root moved to a multiple of 16 pixels across, so the text in it
   starts on a byte: TOS 4.04's v_gtext took a stock Falcon 9.1 ms for 39
   letters a pixel off a byte, 3.4 ms on one (tests/speed/vdt.py) */
static void align16(OBJECT *tree, short *x)
{
	short d = ((tree[0].ob_x + 8) & ~15) - tree[0].ob_x;
	tree[0].ob_x += d;
	*x += d;
}

#define DLG_KIND (NAME | CLOSER | MOVER)
#define DLG_NEST 4

static struct {
	OBJECT *tree;			/* 0: drawn by dlg_draw_fn */
	void (*draw)(short x, short y, short w, short h);
	short h;			/* the window; 0 on TOS */
	short x, y, w, h_;		/* form_dial's space on TOS */
	void *under;			/* the screen under it on TOS (dlg_under), or 0 */
	unsigned short state;		/* the root's, as it was */
	long spec;
	short band, band_h;		/* dlg_band's object, hidden, and its height */
	short tband;			/* dlg_band's object where it shows (TOS): dlg_badge's band */
} dw[DLG_NEST];
static short ndw;

/* the app's own windows to draw again, asked while a dialog window was
   open and the app has no dlg_redraw_hook: each window's area, given back
   as one WM_REDRAW when the last dialog closes */
#define DLG_LATER 8
static struct {
	short h, x1, y1, x2, y2;
} later[DLG_LATER];
static short nlater;

static void keep_redraw(const short *msg)
{
	short k, x2 = msg[4] + msg[6], y2 = msg[5] + msg[7];
	for (k = 0; k < nlater && later[k].h != msg[3]; k++)
		;
	if (k == nlater) {
		if (nlater == DLG_LATER)
			k = DLG_LATER - 1;	/* more windows than that: the last grows */
		else
			nlater++;
		later[k].h = msg[3];
		later[k].x1 = msg[4], later[k].y1 = msg[5], later[k].x2 = x2, later[k].y2 = y2;
		return;
	}
	if (msg[4] < later[k].x1)
		later[k].x1 = msg[4];
	if (msg[5] < later[k].y1)
		later[k].y1 = msg[5];
	if (x2 > later[k].x2)
		later[k].x2 = x2;
	if (y2 > later[k].y2)
		later[k].y2 = y2;
}

/* the app's other messages, asked while a dialog window was open by a
   loop that doesn't take messages (a PEOPLE question, VA_START, AP_TERM,
   AC_CLOSE): on TOS they would wait in the pipe; here they are kept and
   given back, as they came, when the last dialog closes (EContact's
   finding) */
#define DLG_KEPT 8
static short kept[DLG_KEPT][8], nkept;

static void keep_msg(const short *msg)
{
	if (nkept < DLG_KEPT)
		memcpy(kept[nkept++], msg, 16);
}

static void give_back_redraws(void)
{
	short k, m[8];
	for (k = 0; k < nlater; k++) {
		m[0] = WM_REDRAW;
		m[1] = appl_id();
		m[2] = 0;
		m[3] = later[k].h;
		m[4] = later[k].x1;
		m[5] = later[k].y1;
		m[6] = later[k].x2 - later[k].x1;
		m[7] = later[k].y2 - later[k].y1;
		appl_write(m[1], 16, m);
	}
	nlater = 0;
	for (k = 0; k < nkept; k++)
		appl_write(appl_id(), 16, kept[k]);
	nkept = 0;
}

int dlg_windowed(void)
{
	static int magic = -1;
	if (dlg_window_on >= 0)
		return dlg_window_on;
	if (magic < 0)
		magic = get_cookie(0x4D616758L) != 0;	/* MagX */
	return aes_count() != 1 || magic;
}

int dlg_in_window(void)
{
	return ndw > 0 && dw[ndw - 1].h > 0;
}


static int clip(short *x, short *y, short *w, short *h, short cx, short cy, short cw, short ch)
{
	short x2 = *x + *w < cx + cw ? *x + *w : cx + cw;
	short y2 = *y + *h < cy + ch ? *y + *h : cy + ch;
	if (*x < cx)
		*x = cx;
	if (*y < cy)
		*y = cy;
	*w = x2 - *x;
	*h = y2 - *y;
	return *w > 0 && *h > 0;
}

/* dlg_draw_one and dlg_draw_range: part of a flat tree (every object the root's child) in the piece
   (x, y, w, h), each object alone, without the AES's walk through the others. some 1: object a; 2: the root
   alone (the ground), then objects a to b - 1 that show, in the order the tree has them; 3: those objects only.
   The mouse is hidden by the caller. rng_until: the time (tos_ms) after which no more objects are started, 0 none;
   rng_next: the first object not drawn (b when all are) */
static unsigned long rng_until;
static short rng_next;

static int cpu_some(OBJECT *tree, int some, short a, short b, short x, short y, short w, short h);

static int over_budget(short drawn)
{
	return rng_until && drawn && tos_ms() >= rng_until;
}

static void some_draw(OBJECT *tree, int some, short a, short b, short x, short y, short w, short h)
{
	short i, drawn = 0;
	rng_next = b;
	if (cpu_some(tree, some, a, b, x, y, w, h))
		return;
	if (some == 1) {
		objc_draw(tree, a, 0, x, y, w, h);
		return;
	}
	if (some == 2)
		objc_draw(tree, 0, 0, x, y, w, h);
	for (i = a; i < b; i++) {
		if (tree[i].ob_flags & HIDETREE)
			continue;
		if (over_budget(drawn)) {
			rng_next = i;
			return;
		}
		objc_draw(tree, i, 0, x, y, w, h);
		drawn++;
	}
}

/* while a piece of a dialog window is drawn: that piece, which the app's
   own drawing keeps within (dlg_cut) */
static short lim[4];
static int lim_on;

/* the dialog's window, the part (x, y, w, h) of it drawn again through
   the AES's list of what shows of it: the tree, then what the app draws
   over it */
static void win_paint_some(short i, short x, short y, short w, short h, int some, short a, short b)
{
	short rx, ry, rw, rh;
	wind_update(BEG_UPDATE);
	graf_mouse(M_OFF, 0);
	if (dw[i].tree) {
		/* the tree where the window is now: an AES that moves a window itself during a drag (real-time
		   moving) can ask for a piece before our WM_MOVED has put the tree there, and the app's own drawing
		   (filepick's list) went to the old place (a tester's V4SA, EPlay's Add files, 19 Nov 2026) */
		short d1, d2;
		wind_get(dw[i].h, WF_WORKXYWH, &dw[i].tree[0].ob_x, &dw[i].tree[0].ob_y, &d1, &d2);
	}
	wind_get(dw[i].h, WF_FIRSTXYWH, &rx, &ry, &rw, &rh);
	while (rw > 0 && rh > 0) {
		if (clip(&rx, &ry, &rw, &rh, x, y, w, h)) {
			lim[0] = rx, lim[1] = ry, lim[2] = rw, lim[3] = rh;
			lim_on = 1;
			if (dw[i].tree && some)
				some_draw(dw[i].tree, some, a, b, rx, ry, rw, rh);
			else if (dw[i].tree)
				objc_draw(dw[i].tree, 0, 8, rx, ry, rw, rh);
			if (dw[i].draw)
				dw[i].draw(rx, ry, rw, rh);
			lim_on = 0;
		}
		wind_get(dw[i].h, WF_NEXTXYWH, &rx, &ry, &rw, &rh);
	}
	graf_mouse(M_ON, 0);
	wind_update(END_UPDATE);
}

static void win_paint(short i, short x, short y, short w, short h)
{
	win_paint_some(i, x, y, w, h, 0, 0, 0);
}

int dlg_cut(short *x, short *y, short *w, short *h)
{
	short top, d, i = ndw - 1;
	if (lim_on)
		return clip(x, y, w, h, lim[0], lim[1], lim[2], lim[3]);
	if (i < 0 || dw[i].h <= 0)
		return 1;
	wind_get(0, WF_TOP, &top, &d, &d, &d);
	if (top == dw[i].h)
		return 1;		/* in front: all of it shows */
	{
		/* behind another program's window: the AES is asked to have it
		   drawn where it shows, by the next dlg_evnt */
		short m[8];
		m[0] = WM_REDRAW;
		m[1] = appl_id();
		m[2] = 0;
		m[3] = dw[i].h;
		m[4] = *x, m[5] = *y, m[6] = *w, m[7] = *h;
		appl_write(m[1], 16, m);
	}
	return 0;
}

void dlg_more(void (*draw)(short x, short y, short w, short h))
{
	if (ndw > 0)
		dw[ndw - 1].draw = draw;
}

/* the band's text, the window's name where the app gave none */
static const char *band_text(OBJECT *tree, short obj)
{
	short t;
	if (obj <= 0)
		return 0;
	t = tree[obj].ob_type & 0xff;
	if (t == G_STRING || t == G_BUTTON || t == G_TITLE)
		return (const char *)tree[obj].ob_spec;
	if (t == G_TEXT || t == G_BOXTEXT || t == G_FTEXT || t == G_FBOXTEXT)
		return ((TEDINFO *)tree[obj].ob_spec)->te_ptext;
	return 0;
}

/* the dialog's own title band out of the way in a window: hidden, what
   was below it moved up by its height, the box as much shorter; and back */
static void band_move(OBJECT *tree, short obj, short d)
{
	short c;
	for (c = tree[0].ob_head; c > 0; c = tree[c].ob_next) {
		if (c != obj && tree[c].ob_y > tree[obj].ob_y)
			tree[c].ob_y -= d;
		if (tree[c].ob_next == 0)
			break;			/* back at the root */
	}
	tree[0].ob_height -= d;
}

static void band_hide(OBJECT *tree, short i, short obj)
{
	dw[i].band = obj;
	dw[i].band_h = tree[obj].ob_height;
	tree[obj].ob_flags |= HIDETREE;
	band_move(tree, obj, dw[i].band_h);
}

static void band_show(OBJECT *tree, short i)
{
	band_move(tree, dw[i].band, -dw[i].band_h);
	tree[dw[i].band].ob_flags &= ~HIDETREE;
	dw[i].band = 0;
}

#ifdef DLG_CPU
/* ---------------- a dialog drawn partly by the CPU ----------------
 * On TOS's own screen, where text.c's drawing goes into it and beats the
 * AES (scr_cpu_wins(): TOS's VDI, the system font, interleaved planes, a
 * 68000) and the look is flat (no 3D flag), the CPU puts on the screen,
 * at the places and in the pens TOS 1.04's AES does: the root (its fill,
 * frame, outline or shadow), and of the rest flat G_STRINGs, G_BOXTEXTs,
 * G_BOXes with or without a frame, G_BUTTONs and G_IMAGEs (the ticks);
 * objc_draw draws what is left. An 8 MHz ST's AES took 267 ms for EFTP's
 * Settings, 71 of them the root, 64 the five tabs (their words 2 pixels
 * off a byte), 23 its two buttons (EFTP, 31 Oct 2026). An object goes to
 * the CPU only where nothing the AES draws after it overlaps it, so the
 * screen comes out as objc_draw's (tests/dialog: make cmp, run_cmp.py).
 * Each box is a list of rectangles in the AES's order (its inside, its
 * frame, its outline, its shadow), painted a band of rows at a time, each
 * row once (scr_spans). */

int dlg_fast_on = 1;			/* the tests: 0, objc_draw alone */
/* dlg_draw's part of a dialog drawn the fast way only from this share of
   it on, in 1/8ths: a tab of Settings took 51 ms by objc_draw and 60 the
   fast way (the walk and the mouse), the whole 267 and 231. The tests
   set 0 */
int dlg_fast_part = 4;
static long fast_count;
#ifdef DLG_FAST_TIMES
unsigned long dlg_fast_t[4];		/* DLGCMP's: the walk, the root, objc_draw, the CPU's objects */
unsigned long dlg_fast_kt[9];		/* and the CPU's objects by kind (K_), time and */
long dlg_fast_kn[9];			/* how many */
#define FT(k) (dlg_fast_t[k] += tos_ms() - ft0, ft0 = tos_ms())
#else
#define FT(k)
#endif

#define FAST_SHOWN 64			/* more objects shown: objc_draw alone */
#define FAST_MASK3D 0x0600		/* FL3DMASK */

enum { K_AES, K_STRING, K_BOXTEXT, K_NOTHING, K_BOX, K_BUTTON, K_IMAGE, K_FIELD, K_BOXCHAR };
#define FIELD_MAX 128		/* the longest field template the CPU draws */

typedef struct {
	short i, x, y;			/* the object, where it is */
	short x1, y1, x2, y2;		/* what it can draw on */
	unsigned char kind;		/* K_ */
	unsigned char bare;		/* only the root's inside under it */
} SHOWN;

static short aes_ch(void)
{
	static short c;
	if (!c) {
		short w, h, bw, bh;
		graf_handle(&w, &h, &bw, &bh);
		c = w == 8 ? h : -1;
	}
	return c;
}

/* the pen a flat box's inside is filled in (solid or hollow, pen 0 or
   1), or -1 */
static short box_pen(long c)
{
	short pat = (short)((c >> 4) & 7);
	if ((pat != 0 && pat != 7) || (c & 0x0f) > 1)
		return -1;
	return pat == 7 ? (short)(c & 0x0f) : 0;	/* hollow: the VDI's pen 0 */
}

/* a box's frame thickness, outline and shadow as the CPU takes them: a
   frame in pen 0 or 1, OUTLINED with a frame inside or none, SHADOWED with
   a frame inside, not both; SELECTED (the box turned over) with no frame
   inside. 1 if so */
static int box_ok(short th, short bpen, unsigned short state)
{
	if (bpen > 1 && th)
		return 0;
	if ((state & OUTLINED) && (state & SHADOWED))
		return 0;
	if ((state & OUTLINED) && th < 0)
		return 0;
	if ((state & SHADOWED) && th <= 0)
		return 0;
	if ((state & SELECTED) && th > 0)
		return 0;
	return 1;
}

/* rows y1..y2 of spans sp (n of them), and where sh, the shadow's right
   side beside the box (x2 + 1 to x2 + 2 sh, from the box's top + sh on) */
static short band_top;			/* the box's top, for the shadow */
static void band(short y1, short y2, short *sp, short n, short sh, short x2, short pen)
{
	short i;
	if (y1 > y2 || n <= 0)
		return;
	if (sh) {
		short s0 = (short)(band_top + sh);
		if (y1 < s0) {			/* above the shadow: as it is */
			band(y1, (short)(s0 - 1), sp, n, 0, 0, 0);
			y1 = s0;
			if (y1 > y2)
				return;
		}
		sp[3 * n] = (short)(x2 + 1), sp[3 * n + 1] = (short)(x2 + 2 * sh), sp[3 * n + 2] = pen;
		n++;
	}
	if (scr_spans(y1, y2, sp, n))
		return;
	for (i = 0; i < n; i++) {	/* more pieces than a band keeps: each its own fill */
		short p[4];
		p[0] = sp[3 * i];
		p[1] = y1;
		p[2] = sp[3 * i + 1];
		p[3] = y2;
		scr_fill(0, p, sp[3 * i + 2]);
	}
}

/* a box (x, y, w, h) as TOS 1.04's AES draws it: its inside in fpen (-1:
   none), a frame of th pixels (inside it above 0, outside below) in bpen,
   the outline (black 3 pixels out, white between), the shadow (2 th wide,
   th down and across, in bpen). All but the shadow are rings round it, so
   the bands of rows come straight from them: above it a band for each
   ring, the middle with every ring's sides, below the same; each band's
   spans (scr_spans) written row by row once. A list of rectangles swept
   into bands took an 8 MHz ST some 30 ms for the root of EFTP's Settings */
static void box_paint(short x, short y, short w, short h, short th, short bpen, short fpen, unsigned short state)
{
	/* the rings' outer edges, as offsets out from the box (pixel x - o
	   across, y - o down), each ring to the next one's; their pens */
	short e[5], pen[4], k = 0, i, j, x2 = (short)(x + w - 1), y2 = (short)(y + h - 1), sp[3 * 12], m;
	short sh = (state & SHADOWED) ? th : 0;
	band_top = y;
	if (state & OUTLINED) {
		e[k] = 3, pen[k++] = 1;
		e[k] = 2, pen[k++] = 0;
	}
	if (th < 0)
		e[k] = (short)-th, pen[k++] = bpen;
	else if (th > 0)
		e[k] = 0, pen[k++] = bpen;
	e[k] = (short)(th > 0 ? -th : 0);	/* the inside's edge */
	/* above: ring i whole across, the outer rings' sides beside it */
	for (i = 0; i < k; i++) {
		for (m = 0, j = 0; j < i; j++) {
			sp[3 * m] = (short)(x - e[j]), sp[3 * m + 1] = (short)(x - e[j + 1] - 1), sp[3 * m + 2] = pen[j], m++;
		}
		sp[3 * m] = (short)(x - e[i]), sp[3 * m + 1] = (short)(x2 + e[i]), sp[3 * m + 2] = pen[i], m++;
		for (j = (short)(i - 1); j >= 0; j--) {
			sp[3 * m] = (short)(x2 + e[j + 1] + 1), sp[3 * m + 1] = (short)(x2 + e[j]), sp[3 * m + 2] = pen[j], m++;
		}
		band(y - e[i], y - e[i + 1] - 1, sp, m, 0, 0, 0);
		band(y2 + e[i + 1] + 1, y2 + e[i], sp, m, sh, x2, bpen);
	}
	/* the middle: every ring's sides and the inside */
	for (m = 0, j = 0; j < k; j++) {
		sp[3 * m] = (short)(x - e[j]), sp[3 * m + 1] = (short)(x - e[j + 1] - 1), sp[3 * m + 2] = pen[j], m++;
	}
	if (fpen >= 0) {
		sp[3 * m] = (short)(x - e[k]), sp[3 * m + 1] = (short)(x2 + e[k]), sp[3 * m + 2] = fpen, m++;
	}
	for (j = (short)(k - 1); j >= 0; j--) {
		sp[3 * m] = (short)(x2 + e[j + 1] + 1), sp[3 * m + 1] = (short)(x2 + e[j]), sp[3 * m + 2] = pen[j], m++;
	}
	band(y - e[k], y2 + e[k], sp, m, sh, x2, bpen);
	if (sh) {
		/* the shadow's foot */
		sp[0] = (short)(x + sh), sp[1] = (short)(x2 + 2 * sh), sp[2] = bpen;
		band(y2 + 1, y2 + 2 * sh, sp, 1, 0, 0, 0);
	}
}

/* a field's text as the AES shows it: the template, each '_' taken by
   the next character of the text while there is one ("@" first: none);
   right-justified, the text takes the last of them (DLGCMP) */
static void field_text(const TEDINFO *e, char *d)
{
	const char *t = e->te_ptext, *m = e->te_ptmplt;
	short skip = 0;
	if (*t == '@')
		t = "";
	if (e->te_just == 1) {
		for (; *m; m++)
			skip += *m == '_';
		skip -= (short)strlen(t);
		m = e->te_ptmplt;
	}
	for (; *m; m++)
		*d++ = *m != '_' ? *m : skip > 0 ? (skip--, '_') : *t ? *t++ : '_';
	*d = 0;
}

/* what the CPU can draw of object i (not the root): K_STRING, K_BOXTEXT,
   K_FIELD, K_BOX, K_BOXCHAR, K_BUTTON, K_IMAGE, or K_AES. A box with objects in it
   is the CPU's only while all of them are (fast_draw: an AES object
   after it that meets it, its own included, gives it to the AES) */
static int fast_kind(OBJECT *tree, short i, short ch)
{
	OBJECT *o = &tree[i];
	short t = o->ob_type & 0xff;
	unsigned short st = o->ob_state;
	if ((o->ob_flags & FAST_MASK3D) || (o->ob_head >= 0 && t != G_BOX) || (st & (CROSSED | CHECKED)))
		return K_AES;
	if (t == G_BOX) {
		short th = (signed char)(o->ob_spec >> 16), bpen = (short)((o->ob_spec >> 12) & 0x0f);
		if ((st & DISABLED) || box_pen(o->ob_spec) < 0 || !box_ok(th, bpen, st))
			return K_AES;
		return K_BOX;
	}
	if (t == G_IMAGE) {
		const BITBLK *b = (const BITBLK *)o->ob_spec;
		if ((st & ~SELECTED) || !b || !b->bi_pdata || b->bi_x || b->bi_y || b->bi_color > 1 || b->bi_wb <= 0 ||
		    b->bi_hl <= 0)
			return K_AES;
		return K_IMAGE;
	}
	if (o->ob_height < ch)
		return K_AES;
	if (t == G_STRING)		/* a line high, as checked; selected turned over */
		return !(st & ~SELECTED) && o->ob_spec && o->ob_height == ch ? K_STRING : K_AES;
	if (t == G_BUTTON) {
		/* flat: a frame outside, 1 and 1 more for EXIT and DEFAULT, the
		   word centred; selected turned over, disabled greyed */
		if ((st & ~(SELECTED | DISABLED)) || (st == (SELECTED | DISABLED)) || !o->ob_spec || o->ob_height != ch ||
		    (long)strlen((const char *)o->ob_spec) * 8 > o->ob_width)
			return K_AES;
		return K_BUTTON;
	}
	if (t == G_BOXTEXT) {
		const TEDINFO *e = (const TEDINFO *)o->ob_spec;
		short c = e->te_color;
		/* a frame inside it: TOS 1.04's AES draws no word at all (DLGCMP),
		   so that stays the AES's */
		if ((st & ~SELECTED) || e->te_font != 3 || e->te_thickness > 0 || box_pen(c) < 0 || ((c >> 8) & 0x0f) > 1 ||
		    !box_ok(e->te_thickness, (short)((c >> 12) & 0x0f), st) || e->te_just < 0 || e->te_just > 2 ||
		    !e->te_ptext || (long)strlen(e->te_ptext) * 8 > o->ob_width)
			return K_AES;
		return K_BOXTEXT;
	}
	if (t == G_BOXCHAR) {
		/* a box with a character in it (a list's arrows), flat; disabled
		   greyed as a button */
		short th = (signed char)(o->ob_spec >> 16), bpen = (short)((o->ob_spec >> 12) & 0x0f);
		if ((st & ~(SELECTED | DISABLED)) || st == (SELECTED | DISABLED) || th > 0 || box_pen(o->ob_spec) < 0 ||
		    !box_ok(th, bpen, st) || ((o->ob_spec >> 8) & 0x0f) > 1)
			return K_AES;
		return K_BOXCHAR;
	}
	if (t == G_FBOXTEXT) {
		/* a field, as a G_BOXTEXT of its text in its template */
		const TEDINFO *e = (const TEDINFO *)o->ob_spec;
		short c = e->te_color;
		if ((st & ~SELECTED) || e->te_font != 3 || e->te_thickness > 0 || box_pen(c) < 0 || ((c >> 8) & 0x0f) > 1 ||
		    !box_ok(e->te_thickness, (short)((c >> 12) & 0x0f), st) || e->te_just < 0 || e->te_just > 2 ||
		    !e->te_ptext || !e->te_ptmplt || strlen(e->te_ptmplt) >= FIELD_MAX ||
		    (long)strlen(e->te_ptmplt) * 8 > o->ob_width)
			return K_AES;
		return K_FIELD;
	}
	return K_AES;
}

/* the root by the CPU: a flat G_BOX, solid or hollow in pen 0 or 1, its
   frame, its outline or shadow; 1 if so */
static int root_ok(OBJECT *tree)
{
	long c = tree[0].ob_spec;
	if ((tree[0].ob_type & 0xff) != G_BOX || (tree[0].ob_flags & FAST_MASK3D) ||
	    (tree[0].ob_state & ~(OUTLINED | SHADOWED)) || box_pen(c) < 0)
		return 0;
	return box_ok((signed char)(c >> 16), (short)((c >> 12) & 0x0f), tree[0].ob_state);
}

/* the screen an object can draw on: its box, a G_STRING's text however
   long, 3 pixels round anything with an outline, a frame outside it or a
   button's, 8 round a shadow */
static void reach(OBJECT *tree, short i, short x, short y, SHOWN *s)
{
	short t = tree[i].ob_type & 0xff, w = tree[i].ob_width, h = tree[i].ob_height, out = 0;
	if (t == G_STRING || t == G_BUTTON || t == G_TITLE) {
		long n = tree[i].ob_spec ? (long)strlen((const char *)tree[i].ob_spec) * 8 : 0;
		if (n > w)
			w = (short)n;
	}
	s->x = x;
	s->y = y;
	if (t == G_BUTTON || (tree[i].ob_state & (OUTLINED | SHADOWED)))
		out = 3;
	else if (t == G_STRING || t == G_IMAGE)
		out = 0;
	else if (t == G_BOX || t == G_IBOX || t == G_BOXCHAR) {
		if ((signed char)(tree[i].ob_spec >> 16) < 0)
			out = 3;
	} else if (t == G_BOXTEXT || t == G_FBOXTEXT || t == G_TEXT || t == G_FTEXT) {
		if (((const TEDINFO *)tree[i].ob_spec)->te_thickness < 0)
			out = 3;
	} else
		out = 3;		/* pictures and the rest: anything */
	if (tree[i].ob_state & SHADOWED)
		out = 8;
	if (t == G_IMAGE && tree[i].ob_spec) {
		const BITBLK *b = (const BITBLK *)tree[i].ob_spec;	/* the picture however big */
		if (b->bi_wb * 8 > w)
			w = (short)(b->bi_wb * 8);
		if (b->bi_hl > h)
			h = b->bi_hl;
	}
	s->x1 = x - out;
	s->y1 = y - out;
	s->x2 = x + w - 1 + out;
	s->y2 = y + h - 1 + out;
}

static int meets(const SHOWN *a, const SHOWN *b)
{
	return a->x1 <= b->x2 && b->x1 <= a->x2 && a->y1 <= b->y2 && b->y1 <= a->y2;
}

/* text centred, right or left in the box (x, w), as TOS 1.04's AES puts
   a TEDINFO's (GEM's gr_just: half the room rounded up, across and down);
   just 3: a button's, centred with half the room rounded down (DLGCMP) */
static void word_at(short x, short y, short w, short h, short just, const char *t, short pen, short ch, int ground)
{
	short l = (short)(strlen(t) * 8), tx = x;
	if (just == 1)
		tx = (short)(x + w - l);
	else if (just == 2)
		tx = (short)(x + (w - l + 1) / 2);
	else if (just == 3)
		tx = (short)(x + (w - l) / 2);
	scr_text(tx, (short)(y + (h - ch + 1) / 2), t, (long)strlen(t), pen, ch, ground);
}

/* one object of the CPU's, after objc_draw; ground: the pen already
   under its box (the root's inside alone), or -1. A fill in that pen is
   left out: Settings' white tabs, buttons and choices on its white root
   cost an 8 MHz ST some 3 ms each */
static void cpu_object(OBJECT *o, short kind, short x, short y, short ch, short ground)
{
	short p[4];
	p[0] = x;
	p[1] = y;
	p[2] = x + o->ob_width - 1;
	p[3] = y + o->ob_height - 1;
	switch (kind) {
	case K_STRING:
		word_at(x, y, o->ob_width, o->ob_height, 0, (const char *)o->ob_spec, 1, ch, 0);
		break;
	case K_BOX:
		{
			short f = box_pen(o->ob_spec);
			box_paint(x, y, o->ob_width, o->ob_height, (signed char)(o->ob_spec >> 16),
				  (short)((o->ob_spec >> 12) & 0x0f), f == ground ? -1 : f, o->ob_state & (OUTLINED | SHADOWED));
		}
		break;
	case K_BOXTEXT:
	case K_FIELD: {
		const TEDINFO *e = (const TEDINFO *)o->ob_spec;
		short c = e->te_color;
		static char f[FIELD_MAX];
		const char *t = e->te_ptext;
		if (kind == K_FIELD) {
			field_text(e, f);
			t = f;
		}
		box_paint(x, y, o->ob_width, o->ob_height, e->te_thickness, (short)((c >> 12) & 0x0f),
			  box_pen(c) == ground ? -1 : box_pen(c), 0);
		/* MD_REPLACE over the box's own pen 0 is MD_TRANS: the cells'
		   ground is that pen already */
		word_at(x, y, o->ob_width, o->ob_height, e->te_just, t, (short)((c >> 8) & 0x0f), ch,
			(c & 0x80) && box_pen(c) != 0);
		break;
	}
	case K_BUTTON: {
		short th = (short)(-1 - ((o->ob_flags & EXIT) != 0) - ((o->ob_flags & DEFAULT) != 0));
		box_paint(x, y, o->ob_width, o->ob_height, th, 1, ground == 0 ? -1 : 0, 0);
		word_at(x, y, o->ob_width, o->ob_height, 3, (const char *)o->ob_spec, 1, ch, 0);
		if (o->ob_state & DISABLED)
			scr_grey_off(p);
		break;
	}
	case K_BOXCHAR: {
		short f = box_pen(o->ob_spec);
		char c[2];
		c[0] = (char)(o->ob_spec >> 24);
		c[1] = 0;
		box_paint(x, y, o->ob_width, o->ob_height, (signed char)(o->ob_spec >> 16), (short)((o->ob_spec >> 12) & 0x0f),
			  f == ground ? -1 : f, 0);
		word_at(x, y, o->ob_width, o->ob_height, 2, c, (short)((o->ob_spec >> 8) & 0x0f), ch,
			(o->ob_spec & 0x80) && f != 0);
		if (o->ob_state & DISABLED)
			scr_grey_off(p);
		break;
	}
	case K_IMAGE: {
		const BITBLK *b = (const BITBLK *)o->ob_spec;
		scr_bits(x, y, (const unsigned char *)b->bi_pdata, b->bi_wb, b->bi_hl, b->bi_color);
		break;
	}
	}
	if (o->ob_state & SELECTED)
		scr_xor(0, p);
}

/* objc_draw(tree, 0, 8, ...) of the area (cx, cy, cw, ch), part by the CPU */
static void fast_draw(OBJECT *tree, short cx, short cy, short cw, short cch, int hidden)
{
	static SHOWN sh[FAST_SHOWN];
	short n = 0, i, k, stack[12], sx[12], sy[12], depth = 0, ch = aes_ch(), cpu = 0;
	short clip[4];
	unsigned short root_type = tree[0].ob_type, root_state = tree[0].ob_state;
	long root_spec = tree[0].ob_spec;
#ifdef DLG_FAST_TIMES
	unsigned long ft0 = tos_ms();
#endif

	stack[0] = -1;

	if (!dlg_fast_on || !scr_cpu_wins || !scr_cpu_wins() || ch < 0 || dlg_windowed() || !root_ok(tree)) {
		objc_draw(tree, 0, 8, cx, cy, cw, cch);
		return;
	}
	/* the objects shown, in the order the AES draws them (the root, then
	   each one's children after it) */
	i = 0;
	sx[0] = tree[0].ob_x;
	sy[0] = tree[0].ob_y;
	for (;;) {
		short x = sx[depth], y = sy[depth];
		if (i == 0 || !(tree[i].ob_flags & HIDETREE)) {
			if (i > 0) {
				x += tree[i].ob_x;
				y += tree[i].ob_y;
			}
			if (n == FAST_SHOWN) {
				objc_draw(tree, 0, 8, cx, cy, cw, cch);
				return;
			}
			sh[n].i = i;
			reach(tree, i, x, y, &sh[n]);
			/* an object that doesn't reach the piece drawn: nothing to do
			   with it here (objc_draw cuts it away, and it can't cover
			   anything there); a small piece, a tab, is then left most
			   of the walk's and the CPU's work */
			if (i && (sh[n].x2 < cx || sh[n].y2 < cy || sh[n].x1 >= cx + cw || sh[n].y1 >= cy + cch))
				sh[n].kind = K_NOTHING;
			else
				sh[n].kind = i ? (unsigned char)fast_kind(tree, i, ch) : K_AES;
			if (!sh[n].kind && (tree[i].ob_type & 0xff) == G_IBOX && !tree[i].ob_state &&
			    (signed char)(tree[i].ob_spec >> 16) == 0)
				sh[n].kind = K_NOTHING;
			n++;
			if (tree[i].ob_head >= 0) {
				if (depth == 11) {	/* deeper than any dialog: the AES's */
					objc_draw(tree, 0, 8, cx, cy, cw, cch);
					return;
				}
				stack[++depth] = i;
				sx[depth] = x;
				sy[depth] = y;
				i = tree[i].ob_head;
				continue;
			}
		}
		/* on to the next brother; after the last child, the parent's */
		for (;;) {
			short nx;
			if (i == 0)
				goto walked;
			nx = tree[i].ob_next;
			if (nx < 0)
				goto walked;
			if (nx == stack[depth]) {
				i = stack[depth--];
				continue;
			}
			i = nx;
			break;
		}
	}
walked:
	/* nothing the AES draws later over it */
	for (k = 1; k < n; k++) {
		short j;
		if (sh[k].kind == K_AES || sh[k].kind == K_NOTHING)
			continue;
		for (j = k + 1; j < n; j++)
			if (sh[j].kind == K_AES && meets(&sh[k], &sh[j]))
				break;
		if (j < n)
			sh[k].kind = K_AES;
		else {
			tree[sh[k].i].ob_flags |= HIDETREE;
			cpu++;
		}
	}
	{
		/* the CPU's objects with only the root's inside under them: no
		   object drawn before meets them, and they lie inside the root's
		   frame */
		short t = (signed char)(root_spec >> 16), rx1, ry1, rx2, ry2;
		if (t < 0)
			t = 0;
		rx1 = (short)(tree[0].ob_x + t);
		ry1 = (short)(tree[0].ob_y + t);
		rx2 = (short)(tree[0].ob_x + tree[0].ob_width - 1 - t);
		ry2 = (short)(tree[0].ob_y + tree[0].ob_height - 1 - t);
		for (k = 1; k < n; k++) {
			short j;
			sh[k].bare = 0;
			if (sh[k].kind == K_AES || sh[k].kind == K_NOTHING || sh[k].x1 < rx1 || sh[k].y1 < ry1 ||
			    sh[k].x2 > rx2 || sh[k].y2 > ry2)
				continue;
			for (j = 1; j < k; j++)
				if (sh[j].kind != K_NOTHING && meets(&sh[j], &sh[k]))
					break;
			sh[k].bare = j == k;
		}
	}
	FT(0);
	clip[0] = cx;
	clip[1] = cy;
	clip[2] = cx + cw - 1;
	clip[3] = cy + cch - 1;
	scr_clip(clip);
	if (!hidden)
		graf_mouse(M_OFF, 0);
	{
		/* the root whole, then objc_draw of it as a box with nothing */
		box_paint(tree[0].ob_x, tree[0].ob_y, tree[0].ob_width, tree[0].ob_height, (signed char)(root_spec >> 16),
			  (short)((root_spec >> 12) & 0x0f), box_pen(root_spec), root_state);
	}
	FT(1);
	tree[0].ob_type = (unsigned short)((root_type & 0xff00) | G_IBOX);
	tree[0].ob_spec = root_spec & 0xFF00FFFFL;	/* no frame */
	tree[0].ob_state = 0;
	objc_draw(tree, 0, 8, cx, cy, cw, cch);
	tree[0].ob_type = root_type;
	tree[0].ob_spec = root_spec;
	tree[0].ob_state = root_state;
	FT(2);
	for (k = 1; k < n; k++) {
		if (sh[k].kind == K_AES || sh[k].kind == K_NOTHING)
			continue;
		tree[sh[k].i].ob_flags &= ~HIDETREE;
#ifdef DLG_FAST_TIMES
		{
			unsigned long t0 = tos_ms();
			cpu_object(&tree[sh[k].i], sh[k].kind, sh[k].x, sh[k].y, ch, sh[k].bare ? box_pen(root_spec) : -1);
			dlg_fast_kt[sh[k].kind] += tos_ms() - t0;
			dlg_fast_kn[sh[k].kind]++;
		}
#else
		cpu_object(&tree[sh[k].i], sh[k].kind, sh[k].x, sh[k].y, ch, sh[k].bare ? box_pen(root_spec) : -1);
#endif
	}
	FT(3);
	if (!hidden)
		graf_mouse(M_ON, 0);
	scr_clip(0);
	fast_count += cpu + 1;
}

long dlg_fast_count(void)
{
	return fast_count;
}

/* some_draw's objects the CPU's way where fast_draw's conditions hold (TOS's own screen, flat, text.c's drawing
   in it): the objects in the order the tree has them, each drawn whole before the next, so what overlaps comes out
   as objc_draw's with none of fast_draw's reckoning of what the AES draws later; the root's ground first (some 2).
   1 if drawn, 0 where the AES does it all */
static int cpu_some(OBJECT *tree, int some, short a, short b, short cx, short cy, short cw, short cch)
{
	short ch = aes_ch(), clip[4], i, to = some == 1 ? (short)(a + 1) : b, drawn = 0;
	if (!dlg_fast_on || !scr_cpu_wins || !scr_cpu_wins() || ch < 0 || dlg_windowed() || !root_ok(tree))
		return 0;
	clip[0] = cx;
	clip[1] = cy;
	clip[2] = cx + cw - 1;
	clip[3] = cy + cch - 1;
	scr_clip(clip);
	if (some == 2)
		box_paint(tree[0].ob_x, tree[0].ob_y, tree[0].ob_width, tree[0].ob_height, (signed char)(tree[0].ob_spec >> 16),
			  (short)((tree[0].ob_spec >> 12) & 0x0f), box_pen(tree[0].ob_spec), tree[0].ob_state);
	for (i = a; i < to; i++) {
		SHOWN sh;
		short kind;
		if (tree[i].ob_flags & HIDETREE)
			continue;
		reach(tree, i, (short)(tree[0].ob_x + tree[i].ob_x), (short)(tree[0].ob_y + tree[i].ob_y), &sh);
		if (sh.x2 < cx || sh.y2 < cy || sh.x1 >= cx + cw || sh.y1 >= cy + cch)
			continue;
		if (over_budget(drawn)) {
			rng_next = i;
			break;
		}
		kind = fast_kind(tree, i, ch);
		if (kind == K_AES)
			objc_draw(tree, i, 0, cx, cy, cw, cch);
		else
			cpu_object(&tree[i], kind, sh.x, sh.y, ch, -1);
		drawn++;
	}
	scr_clip(0);
	return 1;
}
#else

static int cpu_some(OBJECT *tree, int some, short a, short b, short x, short y, short w, short h)
{
	(void)tree, (void)some, (void)a, (void)b, (void)x, (void)y, (void)w, (void)h;
	return 0;
}

/* without -DDLG_CPU (accessories, programs for the 68030 only): every
   dialog objc_draw's, none of the CPU's drawing linked in (EMAILCHK.ACC
   grew 5.7 KB with it, 1 Nov 2026: the accessories' first-boot memory) */
int dlg_fast_on = 0;
int dlg_fast_part = 4;

static void fast_draw(OBJECT *tree, short cx, short cy, short cw, short cch, int hidden)
{
	(void)hidden;
	objc_draw(tree, 0, 8, cx, cy, cw, cch);
}

long dlg_fast_count(void)
{
	return 0;
}

#endif /* DLG_CPU */

static short open_any(OBJECT *tree, void (*draw)(short, short, short, short),
		      short *x, short *y, short *w, short *h)
{
	short i = ndw, dx, dy, dwid, dh, bx, by, bw, bh;
	if (i == DLG_NEST)
		i = DLG_NEST - 1;	/* deeper than any app goes: the last one is reused */
	dw[i].tree = tree;
	dw[i].draw = draw;
	dw[i].h = 0;
	if (tree) {
		form_center(tree, x, y, w, h);
		dw[i].state = tree[0].ob_state;
		dw[i].spec = tree[0].ob_spec;
	} else {
		wind_get(0, WF_WORKXYWH, &dx, &dy, &dwid, &dh);
		*x = dx + (dwid - *w) / 2;
		*y = dy + (dh - *h) / 2;
	}
	dw[i].band = 0;
	dw[i].tband = 0;
	if (dlg_windowed() && tree && next_band > 0)
		band_hide(tree, i, next_band);
	else if (tree && next_band > 0)
		dw[i].tband = next_band;
	if (dlg_windowed()) {
		short wx = tree ? tree[0].ob_x : *x, wy = tree ? tree[0].ob_y : *y;
		short ww = tree ? tree[0].ob_width : *w, wh = tree ? tree[0].ob_height : *h;
		wind_get(0, WF_WORKXYWH, &dx, &dy, &dwid, &dh);
		wx = (wx + 8) & ~15;		/* its text on a byte, as align16 */
		wind_calc(WC_BORDER, DLG_KIND, wx, wy, ww, wh, &bx, &by, &bw, &bh);
		if (by < dy) {			/* below the menu bar */
			wy += dy - by;
			by = dy;
		}
		dw[i].h = wind_create(DLG_KIND, bx, by, bw, bh);
		if (dw[i].h > 0) {
			wind_set_str(dw[i].h, WF_NAME, next_name ? next_name : band_text(tree, dw[i].band) ?
				     band_text(tree, dw[i].band) : dlg_title ? dlg_title : "");
			if (tree) {
				/* in the window the AES's frame is the frame */
				tree[0].ob_state &= ~(OUTLINED | SHADOWED);
				if ((tree[0].ob_type & 0xff) == G_BOX || (tree[0].ob_type & 0xff) == G_IBOX)
					tree[0].ob_spec &= ~0x00ff0000L;
				tree[0].ob_x = wx;
				tree[0].ob_y = wy;
			}
			wind_open(dw[i].h, bx, by, bw, bh);
			wind_get(dw[i].h, WF_WORKXYWH, x, y, w, h);
			if (tree) {
				tree[0].ob_x = *x;
				tree[0].ob_y = *y;
			}
			ndw = i + 1;
			win_paint(i, *x, *y, *w, *h);
			wind_update(BEG_UPDATE);	/* as on TOS: the caller draws and runs it */
			gem_screen_held = dlg_in_window;	/* fsel_exinput lets it go while the selector is up */
			return 1;
		}
		/* no window to be had: over the screen, as on TOS */
		if (dw[i].band)
			band_show(tree, i);
		form_center(tree, x, y, w, h);
	}
	wind_update(BEG_UPDATE);
	wind_update(BEG_MCTRL);
	if (tree)
		align16(tree, x);
	dw[i].x = *x;
	dw[i].y = *y;
	dw[i].w = *w;
	dw[i].h_ = *h;
	dw[i].under = dlg_under(*x, *y, *w, *h);
	if (dw[i].under)
		evnt_timer_(0);		/* a turn between the screen's save (48 ms of a Falcon's under NVDI) and the drawing */
	if (!dw[i].under)	/* START only with its FINISH (dlg_close): MyAES keeps the area its caller's until then */
		form_dial(FMD_START, *x, *y, *w, *h);
	graf_mouse(M_OFF, 0);
	if (tree)
		fast_draw(tree, *x, *y, *w, *h, 1);	/* the mouse hidden here */
	else if (draw)
		draw(*x, *y, *w, *h);
	graf_mouse(M_ON, 0);
	ndw = i + 1;
	return 1;
}

void dlg_name(const char *name)
{
	next_name = name;
}

void dlg_band(short obj)
{
	next_band = obj;
}

short dlg_open(OBJECT *tree, short *x, short *y, short *w, short *h)
{
	short r = open_any(tree, 0, x, y, w, h);
	next_name = 0;
	next_band = 0;
	return r;
}

short dlg_open_area(void (*draw)(short x, short y, short w, short h),
		    short *x, short *y, short *w, short *h)
{
	short r = open_any(0, draw, x, y, w, h);
	next_name = 0;
	next_band = 0;
	return r;
}

void dlg_close(void)
{
	short i;
	if (ndw > 0 && sl_drop_for)
		sl_drop_for(dw[ndw - 1].tree);	/* what was still queued: the dialog goes */
	if (!ndw)
		return;
	i = --ndw;
	if (dw[i].h > 0) {
		wind_update(END_UPDATE);
		wind_close(dw[i].h);
		wind_delete(dw[i].h);
		if (dw[i].tree) {
			dw[i].tree[0].ob_state = dw[i].state;
			dw[i].tree[0].ob_spec = dw[i].spec;
			if (dw[i].band)
				band_show(dw[i].tree, i);
		}
		if (!ndw)
			give_back_redraws();
	} else {
		if (dw[i].under)
			dlg_under_back(dw[i].under);
		else
			form_dial(FMD_FINISH, dw[i].x, dw[i].y, dw[i].w, dw[i].h_);
		dw[i].under = 0;
		wind_update(END_MCTRL);
		wind_update(END_UPDATE);
	}
}

void dlg_area(short *x, short *y, short *w, short *h)
{
	short i = ndw - 1;
	if (i < 0)
		return;
	if (dw[i].h > 0)
		wind_get(dw[i].h, WF_WORKXYWH, x, y, w, h);
	else {
		*x = dw[i].x;
		*y = dw[i].y;
		*w = dw[i].w;
		*h = dw[i].h_;
	}
}

void dlg_draw(OBJECT *tree, short obj)
{
	short x, y, w, h, i = ndw - 1;
	objc_offset(tree, obj, &x, &y);
	w = tree[obj].ob_width;
	h = tree[obj].ob_height;
	x -= 3;			/* an outline, a 3D edge */
	y -= 3;
	w += 6;
	h += 6;
	if (i >= 0 && dw[i].h > 0)
		win_paint(i, x, y, w, h);
	else if ((long)w * h * 8 >= (long)tree[0].ob_width * tree[0].ob_height * dlg_fast_part)
		fast_draw(tree, x, y, w, h, 0);
	else
		objc_draw(tree, 0, 8, x, y, w, h);
}

/* the area (x, y, w, h) of the open dialog drawn by some_draw: through the window's list of what shows, or
   straight over the screen */
static void draw_some(OBJECT *tree, int some, short a, short b, short x, short y, short w, short h)
{
	short i = ndw - 1;
	if (i >= 0 && dw[i].h > 0) {
		win_paint_some(i, x, y, w, h, some, a, b);
		return;
	}
	graf_mouse(M_OFF, 0);
	some_draw(tree, some, a, b, x, y, w, h);
	graf_mouse(M_ON, 0);
}

void dlg_draw_one(OBJECT *tree, short obj)
{
	short x, y;
	rng_until = 0;
	objc_offset(tree, obj, &x, &y);
	draw_some(tree, 1, obj, 0, x, y, tree[obj].ob_width, tree[obj].ob_height);
}

short dlg_draw_range(OBJECT *tree, short area, short first, short end, int ground, unsigned long budget_ms)
{
	short x, y;
	rng_until = budget_ms && !dlg_in_window() ? tos_ms() + budget_ms : 0;
	objc_offset(tree, area, &x, &y);
	draw_some(tree, ground ? 2 : 3, first, end, x - 3, y - 3, tree[area].ob_width + 6, tree[area].ob_height + 6);
	rng_until = 0;
	return rng_next;
}

#ifdef DLG_CLICK
#include "click.h"

/* a message that comes while a row is held, as dlg_evnt would take it:
   the dialog window's own redraw drawn, the app's other windows' given to
   dlg_redraw_hook (in a window only: on TOS the dialog is over them),
   the rest kept for when the dialog is gone */
static void held_msg(short *msg)
{
	short k, i = ndw - 1;
	for (k = 0; k <= i && dw[k].h != msg[3]; k++)
		;
	if (msg[0] == MN_SELECTED && dlg_in_window()) {
		menu_drop_msg(msg);
	} else if (msg[0] == WM_REDRAW && k <= i && dw[k].h > 0) {
		wind_update(END_UPDATE);
		win_paint(k, msg[4], msg[5], msg[6], msg[7]);
		wind_update(BEG_UPDATE);
	} else if (msg[0] == WM_REDRAW && dlg_redraw_hook && dlg_in_window()) {
		wind_update(END_UPDATE);
		app_redraw(msg);
		wind_update(BEG_UPDATE);
	} else if (msg[0] == WM_REDRAW) {
		keep_redraw(msg);
	} else if (!(k <= i && dw[k].h > 0)) {
		keep_msg(msg);
	}
}

/* a row's first press, handed back at once: its release still to come */
static struct {
	int on;
	GRECT r;
	short x, y;
} held;

int dlg_touch_up(void)
{
	return dlg_touch_up_idle(0);
}

int dlg_touch_up_idle(void (*idle)(void))
{
	short m[8];
	AEVENT e;
	int r;
	if (!held.on)
		return -1;
	held.on = 0;
	r = press_track(&held.r, held.x, held.y, idle, held_msg, 0, 0);
	if (r == PRESS_DRAG)
		evnt_multi_(MU_BUTTON, 1, 1, 0, 0, m, &e);	/* moved off: just its release */
	return r;
}

void dlg_touch(OBJECT *tree, short *next, short x, short y)
{
	short o = (short)(*next & 0x7fff);
	GRECT r;
	if (o <= 0 || !(tree[o].ob_flags & TOUCHEXIT))
		return;
	*next = o;
	objc_offset(tree, o, &r.x, &r.y);
	r.w = tree[o].ob_width;
	r.h = tree[o].ob_height;
	if (!press_double(o, x, y)) {
		held.on = 1;		/* the caller acts on the press; touch_up waits */
		held.r = r;
		held.x = x;
		held.y = y;
	} else {
		int t = press_track(&r, x, y, 0, held_msg, 0, 0);
		short m[8];
		AEVENT e;
		if (t == PRESS_IN)
			*next = (short)(o | 0x8000);
		else if (t == PRESS_DRAG)	/* no drag in a dialog: its release, not a press elsewhere */
			evnt_multi_(MU_BUTTON, 1, 1, 0, 0, m, &e);
	}
}
#endif

/* a press taken by a loop's own look between turns of its drawing (settings.c's page), given to the next wait that
   asks for the mouse as its own event: TOS 1.04 drops a press made while the program draws, and a quick second
   click on a page's name was lost (EHypView's gui-test on ST-1, 17 Nov 2026) */
static struct {
	int on;
	short x, y, ks;
} pend;

void dlg_press_later(short x, short y, short kstate)
{
	pend.on = 1;
	pend.x = x;
	pend.y = y;
	pend.ks = kstate;
}

int dlg_press_waiting(void)
{
	return pend.on;
}

static short dlg_evnt_(short flags, short clicks, short mask, short state,
		       unsigned long timer, short *msg, AEVENT *e)
{
	short i, k, top, d1;
#ifdef DLG_CLICK
	dlg_touch_up();
#endif
#ifndef DLG_NO_LATER
	if (pend.on && (flags & MU_BUTTON)) {
		memset(e, 0, sizeof(*e));
		e->which = MU_BUTTON;
		e->mx = pend.x;
		e->my = pend.y;
		e->kstate = pend.ks;
		e->breturn = 1;
		pend.on = 0;
		return MU_BUTTON;
	}
#endif
	if (!dlg_in_window())
		return evnt_multi_(flags, clicks, mask, state, timer, msg, e);
	i = ndw - 1;
	for (;;) {
		wind_update(END_UPDATE);	/* the others draw while we wait */
		evnt_multi_(flags | MU_MESAG, clicks, mask, state, timer, msg, e);
		wind_update(BEG_UPDATE);
		if (e->which & MU_MESAG) {
			int mine = 1;		/* taken here: the caller doesn't see it */
			for (k = 0; k <= i && dw[k].h != msg[3]; k++)
				;
			if (msg[0] == MN_SELECTED) {
				menu_drop_msg(msg);	/* a menu choice while the dialog waits: dropped (MD17), whoever asked for messages */
			} else if (msg[0] == WM_REDRAW && k <= i && dw[k].h > 0) {
				wind_update(END_UPDATE);
				win_paint(k, msg[4], msg[5], msg[6], msg[7]);
				wind_update(BEG_UPDATE);
			} else if (msg[0] == WM_MOVED && k <= i && dw[k].h > 0) {
				short wx, wy, ww, wh;
				/* the work area stays on 16 pixels across */
				wind_calc(WC_WORK, DLG_KIND, msg[4], msg[5], msg[6], msg[7], &wx, &wy, &ww, &wh);
				msg[4] += ((wx + 8) & ~15) - wx;
				/* (without the screen held: the AES gives back what the window uncovered, the desktop and the
				   windows under it, while it moves; held, an AES that redraws those through its screen
				   manager or the desktop's owner left the dialog's old places on the screen, trails at each
				   step of a drag: a tester's V4SA, EUpdate's and EPlay's file dialogs, 19 Nov 2026) */
				wind_update(END_UPDATE);
				wind_set(dw[k].h, WF_CURRXYWH, msg[4], msg[5], msg[6], msg[7]);
				wind_update(BEG_UPDATE);
				if (dw[k].tree)
					wind_get(dw[k].h, WF_WORKXYWH, &dw[k].tree[0].ob_x,
						 &dw[k].tree[0].ob_y, &d1, &d1);
			} else if (msg[0] == WM_CLOSED && k == i) {
				/* the closer: as Undo (Esc may be a field's) */
				e->which |= MU_KEYBD;
				e->kreturn = 0x6100;
				e->kstate = 0;
			} else if (msg[0] == WM_REDRAW && dlg_redraw_hook) {
				wind_update(END_UPDATE);
				app_redraw(msg);
				wind_update(BEG_UPDATE);
			} else if (msg[0] == WM_REDRAW && !(flags & MU_MESAG)) {
				keep_redraw(msg);	/* for when the dialog is gone */
			} else if (msg[0] == WM_TOPPED || msg[0] == WM_NEWTOP || msg[0] == WM_ONTOP) {
				wind_set(dw[i].h, WF_TOP, 0, 0, 0, 0);	/* the dialog stays in front of ours */
			} else if (k <= i && dw[k].h > 0 && msg[0] >= WM_REDRAW && msg[0] < 40) {
				/* a dialog window's own (fulled, iconified...): nothing */
			} else if (!(flags & MU_MESAG)) {
				keep_msg(msg);		/* for when the dialog is gone */
			} else {
				mine = 0;
			}
			if (mine || !(flags & MU_MESAG))
				e->which &= ~MU_MESAG;
		}
		if (e->which & (MU_BUTTON | MU_KEYBD)) {
			wind_get(0, WF_TOP, &top, &d1, &d1, &d1);
			if (top != dw[i].h) {
				/* the click or key that brings it to the front only does that */
				wind_set(dw[i].h, WF_TOP, 0, 0, 0, 0);
				e->which &= ~(MU_BUTTON | MU_KEYBD);
			} else if ((e->which & MU_BUTTON) && wind_find(e->mx, e->my) != dw[i].h) {
				Bconout(2, 7);	/* outside the dialog: the bell */
				e->which &= ~MU_BUTTON;
			}
		}
		if (e->which)
			return e->which;
	}
}

void (*dlg_idle)(void);

#define DLG_IDLE_MS 20

/* dlg_evnt_, with the app's work done meanwhile: while dlg_idle is set
   and the caller asks for no timer of its own, the wait wakes every
   DLG_IDLE_MS (AES time, not CPU) and calls dlg_idle, then waits on; what
   the caller gets is as without it (no MU_TIMER). A caller with its own
   timer (a held press, a blinking cursor) keeps it and its own idle. */
short dlg_evnt(short flags, short clicks, short mask, short state,
	       unsigned long timer, short *msg, AEVENT *e)
{
	if (!dlg_idle || (flags & MU_TIMER))
		return dlg_evnt_(flags, clicks, mask, state, timer, msg, e);
	for (;;) {
		short r = dlg_evnt_(flags | MU_TIMER, clicks, mask, state, DLG_IDLE_MS, msg, e);
		e->which = r & ~MU_TIMER;
		if (e->which)
			return e->which;
		if (dlg_idle)
			dlg_idle();
	}
}

/* objc_find(tree, 0, 8, mx, my) in C: the last (topmost) object that shows and holds the point, children
   after their parent, -1 outside the root. The AES's walk through a Settings dialog's hundred objects took
   an 8 MHz ST 45 to 50 ms a click (TOS 1.04, 9 Nov 2026); this is under a millisecond */
static short find_near;		/* the point is just outside a 3D button: the AES decides (dlg_find) */

#define FIND_3D 3			/* how far the AES's 3D look may draw a button outside its box */

static short find_in(OBJECT *tree, short i, short ox, short oy, short depth, short mx, short my)
{
	short x = (short)(ox + tree[i].ob_x), y = (short)(oy + tree[i].ob_y), found = i, k;
	if (tree[i].ob_flags & HIDETREE)
		return -1;
	if (mx < x || my < y || mx >= x + tree[i].ob_width || my >= y + tree[i].ob_height) {
		/* an indicator's or activator's 3D border (FL3DIND, part of FL3DACT) is part of it in AES 4's objc_find */
		if ((tree[i].ob_flags & 0x0200) && mx >= x - FIND_3D && my >= y - FIND_3D &&
		    mx < x + tree[i].ob_width + FIND_3D && my < y + tree[i].ob_height + FIND_3D)
			find_near = 1;
		return -1;
	}
	if (depth > 0 && tree[i].ob_head >= 0) {
		for (k = tree[i].ob_head;; k = tree[k].ob_next) {	/* the last child's next is the parent */
			short r = find_in(tree, k, x, y, (short)(depth - 1), mx, my);
			if (r >= 0)
				found = r;
			if (tree[k].ob_next == i || tree[k].ob_next < 0)
				break;
		}
	}
	return found;
}

int dlg_find_own = 1;

/* ours; where the AES draws 3D, the AES's own for a point within FIND_3D pixels outside a raised button or
   indicator, whose border AES 4 reckons part of it in objc_find. Asked for every click, the AES's walk took a
   Falcon 20-30 ms a press in EFTP's Site Manager (17 Nov 2026), where EFTP's own loop had taken none */
short dlg_find(OBJECT *tree, short mx, short my)
{
	short r;
	if (!dlg_find_own)
		return objc_find(tree, 0, 8, mx, my);
	find_near = 0;
	r = find_in(tree, 0, 0, 0, 8, mx, my);
	if (find_near && (tree[0].ob_flags & 0x0600))		/* FL3DMASK */
		return objc_find(tree, 0, 8, mx, my);
	return r;
}

int (*dlg_keys)(OBJECT *tree, short key, short kstate, short edit, short *field);

/* ---------------- objects drawn a slice at a time (dlg_later) ----------------
 * A dialog's own loop may change many objects at once: EFTP's Site Manager, a site chosen, fills ten fields, some
 * 200 ms of an 8 MHz ST in one go, and a quick double click's second press, read only after it, came too late to
 * count (the hub, 11 Nov 2026). dlg_later queues them; dlg_do draws the queue 30 ms a turn on a timer-0 event, a
 * key drawing the rest first (the field it types into is whole), a press taken at once. In a dialog window, or when
 * more than half the tree waits, they are drawn at once. Each object is drawn alone: objc_draw from the root,
 * clipped, cost the AES 40-65 ms on an 8 MHz ST, from the object 6-16. An object that fills its box is drawn from
 * itself through its frame and edge; one drawn over what is under it (a string, an image) from the nearest box round
 * it that fills it, clipped to itself; then every later object in the tree that reaches into that piece, there, as
 * the whole tree would be (EFTP's dialogs.c, 11 Nov 2026). */
#define SL_MAX 256			/* trees with more objects are drawn at once */
static short sl_nobj;
/* taken at the first dlg_later, not in BSS (2.3 KB a program that never uses it kept for nothing; a 1 MB ST) */
static struct {
	short q[SL_MAX];
	unsigned char pending[SL_MAX];	/* queued, its own turn still to come */
	struct {
		short x, y;
		unsigned char hid;	/* hidden, or inside a hidden one */
		unsigned char out;	/* how far the AES draws it outside its box */
	} at[SL_MAX];
} *sl;
#define sl_q sl->q
#define sl_pending sl->pending
#define sl_at sl->at

static short sl_count(OBJECT *tree)
{
	short n = 0;
	while (n < SL_MAX && !(tree[n].ob_flags & LASTOB))
		n++;
	return (short)(n + 1);		/* SL_MAX + 1: too many */
}

static int sl_opaque(OBJECT *tree, short o)
{
	switch (tree[o].ob_type & 0xff) {
	case G_BOX: case G_BOXCHAR: case G_BOXTEXT: case G_FBOXTEXT: case G_BUTTON:
		return 1;
	}
	return 0;
}

/* how far the AES draws an object outside its box: a frame outside, the outline (3), the shadow (twice the frame),
   the 3D edge */
static unsigned char sl_reach(OBJECT *tree, short o)
{
	short th = 0, out;
	switch (tree[o].ob_type & 0xff) {
	case G_BOX: case G_IBOX: case G_BOXCHAR:
		th = (signed char)(tree[o].ob_spec >> 16);
		break;
	case G_BOXTEXT: case G_FBOXTEXT:
		th = ((TEDINFO *)tree[o].ob_spec)->te_thickness;
		break;
	case G_BUTTON:
		th = (short)(-1 - ((tree[o].ob_flags & EXIT) != 0) - ((tree[o].ob_flags & DEFAULT) != 0));
		break;
	}
	out = th < 0 ? -th : 0;
	if ((tree[o].ob_state & OUTLINED) && out < 3)
		out = 3;
	if (tree[o].ob_state & SHADOWED)
		out += 2 * (th < 0 ? -th : th);
	if (tree[o].ob_flags & 0x0600)	/* the 3D look's edge */
		out += 3;
	return (unsigned char)out;
}

/* where each object is and whether it shows, in one pass over the tree (a parent comes before its children):
   objc_offset is an AES call, a millisecond or more each */
static void sl_fill(OBJECT *tree)
{
	short i, c;
	sl_at[0].x = tree[0].ob_x;
	sl_at[0].y = tree[0].ob_y;
	sl_at[0].hid = (tree[0].ob_flags & HIDETREE) != 0;
	sl_at[0].out = sl_reach(tree, 0);
	for (i = 0; i < sl_nobj; i++)
		for (c = tree[i].ob_head; c > 0 && c != i && c < sl_nobj; c = tree[c].ob_next) {
			sl_at[c].x = (short)(sl_at[i].x + tree[c].ob_x);
			sl_at[c].y = (short)(sl_at[i].y + tree[c].ob_y);
			sl_at[c].hid = sl_at[i].hid || (tree[c].ob_flags & HIDETREE);
			sl_at[c].out = sl_reach(tree, c);
		}
}

static short sl_parent(OBJECT *tree, short o)
{
	short p = o;
	while (tree[p].ob_next >= 0 && tree[tree[p].ob_next].ob_tail != p)
		p = tree[p].ob_next;
	return tree[p].ob_next < 0 ? 0 : tree[p].ob_next;
}

/* the objects from the from-th on that reach into c[], drawn there, each alone */
static void sl_draw_from(OBJECT *tree, short from, const short *c)
{
	short j;
	for (j = from; j < sl_nobj; j++) {
		short r = sl_at[j].out;
		if (sl_at[j].hid || sl_pending[j] || sl_at[j].x - r > c[2] || sl_at[j].y - r > c[3] ||
		    sl_at[j].x + tree[j].ob_width - 1 + r < c[0] || sl_at[j].y + tree[j].ob_height - 1 + r < c[1])
			continue;
		objc_draw(tree, j, 0, c[0], c[1], (short)(c[2] - c[0] + 1), (short)(c[3] - c[1] + 1));
	}
}

static void sl_draw_one(OBJECT *tree, short o)
{
	short x = sl_at[o].x, y = sl_at[o].y, r = sl_at[o].out, from = o, c[4];
	if (sl_opaque(tree, o)) {
		c[0] = (short)(x - r), c[1] = (short)(y - r);
		c[2] = (short)(x + tree[o].ob_width - 1 + r), c[3] = (short)(y + tree[o].ob_height - 1 + r);
	} else {
		c[0] = x, c[1] = y, c[2] = (short)(x + tree[o].ob_width - 1), c[3] = (short)(y + tree[o].ob_height - 1);
		do
			from = from ? sl_parent(tree, from) : 0;
		while (from && !(sl_opaque(tree, from) && sl_at[from].x <= c[0] && sl_at[from].y <= c[1] &&
				 sl_at[from].x + tree[from].ob_width > c[2] && sl_at[from].y + tree[from].ob_height > c[3]));
	}
	sl_draw_from(tree, from, c);
}

void dlg_later_drop(void)
{
	while (sl && sl_next < sl_n)
		sl_pending[sl_q[sl_next++]] = 0;
	sl_n = sl_next = 0;
	sl_tree = 0;
}

/* a slice of the queue: up to ms milliseconds (0: all of it) */
static void sl_slice(unsigned long ms)
{
	unsigned long t0 = tos_ms();
	if (sl_next >= sl_n)
		return;
	sl_fill(sl_tree);
	graf_mouse(M_OFF, 0);
	do {
		short o = sl_q[sl_next++];
		sl_pending[o] = 0;
		sl_draw_one(sl_tree, o);
	} while (sl_next < sl_n && (!ms || tos_ms() - t0 < ms));
	graf_mouse(M_ON, 0);
	if (sl_next >= sl_n)
		sl_n = sl_next = 0;
}

static void sl_drop_tree(OBJECT *tree);

void dlg_later(OBJECT *tree, short obj)
{
	if (!sl && (sl = calloc(1, sizeof(*sl))) == 0) {
		dlg_draw(tree, obj > 0 ? obj : 0);	/* no memory: at once, as before */
		return;
	}
	sl_run = sl_slice;
	sl_drop_for = sl_drop_tree;
	if (sl_tree != tree) {
		dlg_later_drop();
		sl_tree = tree;
		sl_nobj = sl_count(tree);
	}
	if (obj <= 0 || obj >= sl_nobj || sl_nobj > SL_MAX || dlg_in_window()) {
		/* the root, a tree too big for the queue, or a window (dlg_draw draws through what shows of it): now */
		dlg_draw(tree, obj > 0 && obj < sl_nobj ? obj : 0);
		return;
	}
	if (sl_pending[obj])
		return;
	if (sl_n - sl_next + 1 > sl_nobj / 2) {	/* most of it: the whole, once */
		dlg_later_drop();
		dlg_draw(tree, 0);
		return;
	}
	sl_pending[obj] = 1;
	sl_q[sl_n++] = obj;
}

static void sl_drop_tree(OBJECT *tree)
{
	if (tree && sl_tree == tree)
		dlg_later_drop();
}

int dlg_later_waiting(void)
{
	return sl_n > sl_next;
}

/* until the left button is let go (a second at most): a press acted on while held isn't taken again */
static void button_up(void)
{
	short mx, my, mb, ks, n, m[8];
	AEVENT e;
	for (n = 0; n < 50; n++) {
		graf_mkstate(&mx, &my, &mb, &ks);
		if (!(mb & 1))
			return;
		dlg_evnt(MU_TIMER, 0, 0, 0, 20, m, &e);
	}
}

/* what Undo presses, and Esc where no field has the cursor, when the caller gives cancel 0: the tree's "Cancel" exit
   button, else its only exit button (OK in a box that only says something); 0 when neither is there, and then they
   do nothing (EFTP's esc_button, the guidelines 3.5) */
static short esc_button(OBJECT *tree)
{
	short i, exits = 0, last = 0;
	for (i = 1;; i++) {
		if ((tree[i].ob_type & 0xff) == G_BUTTON && (tree[i].ob_flags & EXIT) && !(tree[i].ob_flags & HIDETREE)) {
			if (tree[i].ob_spec && !strcmp((const char *)tree[i].ob_spec, "Cancel"))
				return i;
			exits++;
			last = i;
		}
		if (tree[i].ob_flags & LASTOB)
			break;
	}
	return exits == 1 ? last : 0;
}

void (*dlg_badge)(OBJECT *tree, short band);

/* the band's badge (the Hebrew keyboard's), drawn by the app's dlg_badge where the band shows: on TOS, the dialog's
   band from dlg_band; in a window the band is hidden and the title is the AES's */
static void badge(OBJECT *tree)
{
	if (dlg_badge && ndw > 0 && dw[ndw - 1].h <= 0 && dw[ndw - 1].tree == tree && dw[ndw - 1].tband > 0)
		dlg_badge(tree, dw[ndw - 1].tband);
}

/* a button's countdown (dlg_countdown, at the end of the file), reached through this one pointer, which only
   dlg_countdown sets: an app that never calls it links none of the countdown's code or data (--gc-sections).
   op CD_TICK: the tree's countdowns brought to now, a button drawn when its text changed (live at zero);
   CD_WAIT: *wait the ms until one of the tree's changes its text, 0 when none counts; CD_ON: 1 when obj counts */
enum { CD_TICK, CD_WAIT, CD_ON };
static int (*cd_hook)(int op, OBJECT *tree, short obj, unsigned long *wait);

short dlg_do(OBJECT *tree, short start, short cancel)
{
	short next, edit = 0, idx = 0, cont = 1, m[8];
#ifndef DLG_NO_LATER
	short hk, want;
#endif
	int win = dlg_in_window();
	AEVENT e;
	if (!win) {
		wind_update(BEG_UPDATE);
		wind_update(BEG_MCTRL);
	}
	flush_keys();
	badge(tree);			/* the dialog has just been drawn, its band with it */
	next = start > 0 ? start : start < 0 ? 0 : first_field(tree);
	while (cont) {
		LFIELD *lf;
		if (next > 0 && next != edit) {
			edit = next;
			next = 0;
			lf = lf_of ? lf_of(tree, edit) : 0;
			if (lf)
				lf_enter(lf, &idx);
			else
				objc_edit(tree, edit, 0, &idx, ED_INIT);
		}
		lf = lf_of && edit > 0 ? lf_of(tree, edit) : 0;
		if (cd_hook)
			cd_hook(CD_TICK, tree, 0, 0);	/* a countdown's text, drawn when it changed; live at zero */
#ifndef DLG_NO_LATER
		if (sl_run && sl_tree == tree && sl_n > sl_next) {
			/* objects queued by dlg_later: a slice of them, then a look at the mouse and keys */
			dlg_evnt(MU_KEYBD | MU_BUTTON | MU_TIMER, DLG_CLICKS, 1, 1, 0, m, &e);
			if (!(e.which & (MU_KEYBD | MU_BUTTON))) {
				sl_run(30);
				continue;
			}
			if (e.which & MU_KEYBD)
				sl_run(0);	/* a key: the fields whole before it goes into one */
			/* a press: at once (a double click's second), the rest on later turns */
		} else
#endif
		{
			unsigned long cw = 0;
			if (cd_hook)
				cd_hook(CD_WAIT, tree, 0, &cw);
			if (!cw) {
				dlg_evnt(MU_KEYBD | MU_BUTTON, DLG_CLICKS, 1, 1, 0, m, &e);
			} else {
				/* a button counts down: woken when its text changes (no timer asked without one). A timer
				   of ours keeps dlg_evnt from the app's dlg_idle, so it is called here as dlg_evnt would */
				if (dlg_idle && cw > DLG_IDLE_MS)
					cw = DLG_IDLE_MS;
				dlg_evnt(MU_KEYBD | MU_BUTTON | MU_TIMER, DLG_CLICKS, 1, 1, cw, m, &e);
				if (!(e.which & (MU_KEYBD | MU_BUTTON))) {
					if (dlg_idle)
						dlg_idle();
					continue;
				}
			}
		}
		if (e.which & MU_KEYBD) {
			if (dlg_esc(e.kreturn) && !dlg_undo(e.kreturn))
				e.kreturn = 0x011b;	/* ^[ too: the key objc_edit empties a field on */
#ifndef DLG_NO_LATER
			want = 0;
#endif
			if (heb_f10(e.kreturn)) {
				/* the Hebrew keyboard switched: the band's badge shown or gone */
#ifndef DLG_NO_LATER
				if (dlg_badge && !win && ndw > 0 && dw[ndw - 1].tree == tree && dw[ndw - 1].tband > 0) {
					redraw(tree, dw[ndw - 1].tband);
					badge(tree);
				}
#endif
#ifndef DLG_NO_LATER
			} else if (dlg_keys && (hk = dlg_keys(tree, e.kreturn, e.kstate, edit, &want)) != 0) {
				/* the app's own key (settings.c's focus, Space, the arrows); it says where the text cursor goes */
				if (hk == 2 && want > 0 && cd_hook && cd_hook(CD_ON, tree, want, 0)) {
					/* a button counting down: refused, as a click on it is */
				} else if (hk == 2 && want > 0) {
					/* the key acts on an object (Space on a button, a tick): dlg_do ends with it, as a
					   click on it would, an EXIT button drawn selected for the caller to deselect */
					if ((tree[want].ob_flags & EXIT) && !(tree[want].ob_state & SELECTED)) {
						tree[want].ob_state |= SELECTED;
						redraw(tree, want);
					}
					next = want;
					cont = 0;
				} else if (hk == 2) {
					/* no object: the key taken, as 1 */
				} else if (want > 0) {
					next = want;
				} else if (want < 0 && edit > 0) {
					objc_edit(tree, edit, 0, &idx, ED_END);
					edit = 0;
					next = 0;
				}
#endif
			} else if (lf && !dlg_undo(e.kreturn) && lf_key(lf, e.kreturn, key_char ? key_char(e.kstate, e.kreturn) : e.kreturn & 0xff, e.kstate, &idx)) {
				/* the long field took it (Esc empties it) */
			} else if (dlg_cancel_key(e.kreturn, edit > 0)) {
				/* Cancel: the field isn't given the key, so it keeps its text. cancel 0: the tree's Cancel,
				   else its only exit button; with neither the key does nothing */
				short c = cancel ? cancel : esc_button(tree);
				if (c) {
					next = c;
					cont = 0;
					if (c > 0 && (tree[c].ob_state & SELECTED)) {
						tree[c].ob_state &= ~SELECTED;
						redraw(tree, c);
					}
				}
			} else if (edit > 0 && !lf && clip_key && clip_edit && clip_key(e.kreturn)) {
				/* ^C ^X ^V in a short field (CLIP_NONE is 0); a long field's are lf_key's, which never
				   copies or cuts a password (LFIELD.secret) */
				clip_edit(tree, edit, &idx, e.kreturn);
			} else {
				short kr;
				cont = form_keybd(tree, edit, next, e.kreturn, &next, &kr);
				if (!cont && next > 0 && cd_hook && cd_hook(CD_ON, tree, next, 0)) {
					/* Return on a default button that counts down: refused, the dialog goes on */
					tree[next].ob_state &= ~SELECTED;
					cont = 1;
					next = 0;
				}
				if (kr && edit > 0 && !lf) {	/* a long field's text isn't objc_edit's */
					/* a letter key types its Hebrew letter while that keyboard is on */
					if (key_char && (kr & 0xff) == (e.kreturn & 0xff))
						kr = (short)((kr & 0xff00) | key_char(e.kstate, e.kreturn));
					objc_edit(tree, edit, kr, &idx, ED_CHAR);
				}
			}
		}
		if ((e.which & MU_BUTTON) && cont) {
			next = dlg_find(tree, e.mx, e.my);
			if (next < 0) {
				Bconout(2, 7);		/* outside the box: the bell, as form_do */
				next = 0;
			} else if (cd_hook && cd_hook(CD_ON, tree, next, 0)) {
				next = 0;		/* a button counting down: refused, whatever the AES's form_button does */
			} else {
				cont = form_button(tree, next, e.breturn, &next);
				if (!cont && lf_eye_click && lf_eye_click(tree, next, &idx, edit)) {
					cont = 1;	/* a password's eye: the stars or the text, the dialog goes on */
					next = 0;
					/* and nothing more until the button is up: asked for again while it was held, the
					   press came back at once and turned the eye back (EFTP, 17 Nov 2026) */
					button_up();
				}
#ifdef DLG_CLICK
				if (!cont)
					dlg_touch(tree, &next, e.mx, e.my);
#endif
			}
		}
		if ((!cont || (next > 0 && next != edit)) && edit > 0)
			objc_edit(tree, edit, 0, &idx, ED_END);
	}
	if (!win) {
		wind_update(END_MCTRL);
		wind_update(END_UPDATE);
	}
	return next;
}

int dlg_win_button(OBJECT *tree, short o)
{
	short mx, my, mb, ks;
	if (o < 0 || !(tree[o].ob_flags & EXIT) || (tree[o].ob_state & DISABLED))
		return 0;
	graf_mkstate(&mx, &my, &mb, &ks);
	if (!(mb & 1))
		return 0;		/* the button already up: no press on it */
	if (!graf_watchbox(tree, o, SELECTED, 0))
		return 0;		/* let go elsewhere */
	tree[o].ob_state &= ~SELECTED;
	return 1;
}

#ifdef DLG_TRACE
/* built with -DDLG_TRACE: each exit object's place on the screen to the
   emulator's console (NatFeats), "DLG exit OBJ X Y W H TEXT", so a test
   rig in Hatari can click it */
static void trace(OBJECT *tree)
{
	short i, x, y, w, h;
	char b[80];
	if (dlg_in_window()) {
		wind_get(dw[ndw - 1].h, WF_CURRXYWH, &x, &y, &w, &h);
		snprintf(b, sizeof(b), "DLG window %d %d %d %d\n", x, y, w, h);
		nf_debug(b);
	}
	for (i = 0;; i++) {
		if (tree[i].ob_flags & (EXIT | TOUCHEXIT)) {
			objc_offset(tree, i, &x, &y);
			snprintf(b, sizeof(b), "DLG exit %d %d %d %d %d %s\n", i, x, y,
				 tree[i].ob_width, tree[i].ob_height,
				 (tree[i].ob_type & 0xff) == G_BUTTON ? (const char *)tree[i].ob_spec : "");
			nf_debug(b);
		}
		if (tree[i].ob_flags & LASTOB)
			break;
	}
}
#else
#define trace(tree) ((void)0)
#endif

#define FL3DIND 0x0200
#define FL3DBAK 0x0400
#define FL3DACT 0x0600
#define FL3DMASK 0x0600

static short g3_v, g3_q[4], g3_asked, g3_rc;

int dlg_3d_ok(void)
{
	static int ok = -1;
	short v, a, b, c, d;
	if (ok < 0) {
		v = aes_version();
		g3_v = v;
		ok = v >= 0x0340;
		/* appl_getinfo(13): 3D objects; asked only where it exists (an
		   AES 4, or ?AGI): EmuTOS's hangs */
		if (ok && (v >= 0x0400 || get_cookie(0x3F414749L))) {
			g3_asked = 1;
			g3_rc = appl_getinfo(13, &a, &b, &c, &d);
			g3_q[0] = a; g3_q[1] = b; g3_q[2] = c; g3_q[3] = d;
			if (g3_rc)
				ok = a != 0;
		}
	}
	return ok;
}

/* one line for the log: what dlg_3d_ok asked the AES and what it answered
   (a dialog drawn flat where it should be 3D: a real Falcon, 8 Nov) */
int dlg_3d_why(char *buf, int size)
{
	int ok = dlg_3d_ok();
	return snprintf(buf, size, "3D dialogs: %s; AES %04x, appl_getinfo(13) %s: %d %d %d %d",
			ok ? "on" : "off", g3_v & 0xffff, g3_asked ? (g3_rc ? "answered" : "failed") : "not asked",
			g3_q[0], g3_q[1], g3_q[2], g3_q[3]);
}

int dlg_3d_on = 1;

/* the object that holds i (objc_parent's way: along its brothers to the
   one whose last child it is) */
static short parent_of(OBJECT *tree, short i)
{
	short p;
	for (;;) {
		p = tree[i].ob_next;
		if (p < 0 || tree[p].ob_tail == i)
			return p;
		i = p;
	}
}

/* a white box with a frame, not the dialog's own: a list or a text area
   (EFTP's Sites, EMail's signature), which stays white in 3D, as fields
   and the Font dialog's lists do, and so does what is in it */
static int is_well(OBJECT *tree, short i)
{
	long spec = tree[i].ob_spec;
	return i > 0 && (tree[i].ob_type & 0xff) == G_BOX && (signed char)(spec >> 16) != 0 &&
	       ((spec & 0x70) == 0 || (spec & 0x0f) == 0);
}

/* a G_BOXTEXT or G_BOX with a frame */
static int framed(OBJECT *tree, short i)
{
	short t = tree[i].ob_type & 0xff;
	if (t == G_BOXTEXT)
		return ((TEDINFO *)tree[i].ob_spec)->te_thickness != 0;
	return t == G_BOX && (signed char)(tree[i].ob_spec >> 16) != 0;
}

static int in_well(OBJECT *tree, short i)
{
	for (i = parent_of(tree, i); i > 0; i = parent_of(tree, i))
		if (is_well(tree, i))
			return 1;
	return 0;
}

void dlg_3d(OBJECT *tree)
{
	short i, t, f;
	if (!dlg_3d_ok())
		return;
	for (i = 0;; i++) {
		t = tree[i].ob_type & 0xff;
		f = tree[i].ob_flags & ~FL3DMASK;
		if (!dlg_3d_on)		/* flat (the tests) */
			t = -1;
		/* buttons, and what is clicked to act or to choose (a pop-up, an
		   arrow box), out of a list, raised as the AES's buttons; a box
		   only with a frame (a pop-up has one: a page in a sidebar has
		   none and stays on the background; EHypView) */
		if (t == G_BUTTON ||
		    (t >= 0 && (t == G_BOXCHAR || framed(tree, i)) && (f & (EXIT | TOUCHEXIT)) && !in_well(tree, i)))
			f |= (f & (EXIT | TOUCHEXIT)) && !(f & RBUTTON) ? FL3DACT : FL3DIND;
		else if (t >= 0 && t != G_FTEXT && t != G_FBOXTEXT && (i == 0 || (!is_well(tree, i) && !in_well(tree, i))))
			f |= FL3DBAK;		/* the box, its text, its pictures */
		tree[i].ob_flags = f;
		if (tree[i].ob_flags & LASTOB)
			break;
	}
}

static short modal(OBJECT *tree, short start, short cancel, int save)
{
	short x, y, w, h, r;
	int win = dlg_windowed();
	SAVED s;
	dlg_3d(tree);
	if (win) {
		dlg_open(tree, &x, &y, &w, &h);
		save = 0;
	} else {
		wind_update(BEG_UPDATE);
		wind_update(BEG_MCTRL);
		form_center(tree, &x, &y, &w, &h);
		align16(tree, &x);
		save = screen_save(&s, x, y, w, h);
		if (!save)	/* START only with its FINISH, as dlg_open */
			form_dial(FMD_START, x, y, w, h);
		/* the CPU's way where it can, as dlg_open draws (EBackup's Backup set
		   dialog: 335 ms on an 8 MHz ST through objc_draw, 8 Dec 2026) */
		graf_mouse(M_OFF, 0);
		fast_draw(tree, x, y, w, h, 1);
		graf_mouse(M_ON, 0);
	}
	trace(tree);
	r = dlg_do(tree, start, cancel);
	if (r != cancel || cancel >= 0)
		r &= 0x7fff;		/* not the double-click bit */
	if (win) {
		dlg_close();
	} else {
		if (save)
			screen_back(&s);
		else
			form_dial(FMD_FINISH, x, y, w, h);
		wind_update(END_MCTRL);
		wind_update(END_UPDATE);
	}
	if (r > 0)
		tree[r].ob_state &= ~SELECTED;
	return r;
}

short dlg_modal(OBJECT *tree, short start, short cancel)
{
	return modal(tree, start, cancel, 0);
}

short dlg_modal_save(OBJECT *tree, short start, short cancel)
{
	return modal(tree, start, cancel, 1);
}

/* the pen nearest a colour: the pens are the system's, set by TOS, NVDI
   or the user, not ours (a TT's 16 have light colours where a Falcon's
   have dark ones: EUpdate's "New release" came out pale yellow) */
short pen_nearest(short h, short npens, short r, short g, short b, int text)
{
	short p, best = -1, rgb[3];
	long bd = 0x7fffffffL;
	int pass;
	if (npens > 16)
		npens = 16;		/* pens 16 and up are pictures' (5.x) */
	for (pass = 0; pass < 2 && best < 0; pass++)
		for (p = 0; p < npens; p++) {
			long dr, dg, db, d;
			vq_color(h, p, rgb);
			/* text on white: no pen lighter than this, while one is left */
			if (text && !pass && 299L * rgb[0] + 587L * rgb[1] + 114L * rgb[2] > 600000L)
				continue;
			dr = rgb[0] - r;
			dg = rgb[1] - g;
			db = rgb[2] - b;
			d = 3 * dr * dr + 4 * dg * dg + 2 * db * db;
			if (d < bd) {
				bd = d;
				best = p;
			}
		}
	return best < 0 ? 1 : best;
}

/* ---------------- a countdown on a button (dlg_countdown) ----------------
 * A button that can't be pressed until a time has passed (EChat's "Send it again" at sign-in): greyed, its text
 * counting the seconds down, then its own text and live. The text is drawn in a buffer of ours while it counts, so
 * the caller's strings are only read. dlg_do asks evnt_multi for a timer only while a button of its tree counts,
 * and wakes when the text changes, not oftener. The time is tos_ms(), which dialog.c already reads. Nothing here is
 * reached but through dlg_countdown (it sets cd_hook), and the slots are taken from the heap at its first call, so
 * an app that never calls it pays one pointer (cd_hook) and one test of it in dlg_do. */
#define CD_MAX 4			/* buttons counting at once, in all the dialogs */
#define CD_TEXT 48

typedef struct {
	OBJECT *tree;			/* 0: free */
	short obj;
	unsigned long end;		/* tos_ms() at zero */
	const char *fmt, *plain;
	char text[CD_TEXT];
} CDSLOT;

static CDSLOT *cd;			/* CD_MAX of them, from the first dlg_countdown */

/* slot k brought to time now: 1 when the button's text or state changed */
static int cd_set(short k, unsigned long now)
{
	OBJECT *o = &cd[k].tree[cd[k].obj];
	long left = (long)(cd[k].end - now);
	unsigned secs;
	char t[CD_TEXT];
	if (left <= 0) {
		o->ob_spec = (long)cd[k].plain;
		o->ob_state &= ~(DISABLED | SELECTED);
		cd[k].tree = 0;
		return 1;
	}
	secs = (unsigned)((left + 999) / 1000);
	snprintf(t, sizeof(t), cd[k].fmt, secs / 60, secs % 60);
	o->ob_state |= DISABLED;
	if (o->ob_spec == (long)cd[k].text && !strcmp(t, cd[k].text))
		return 0;
	strcpy(cd[k].text, t);
	o->ob_spec = (long)cd[k].text;
	return 1;
}

/* a slot whose button no longer shows its text is let go, never written: the tree was freed (and its memory
   perhaps another tree's now) or the app set the button itself. While a slot counts, ob_spec is its text. */
static int cd_live(short k)
{
	if (cd[k].tree && cd[k].tree[cd[k].obj].ob_spec != (long)cd[k].text)
		cd[k].tree = 0;
	return cd[k].tree != 0;
}

static short cd_find(OBJECT *tree, short obj)
{
	short k;
	for (k = 0; k < CD_MAX; k++)
		if (cd[k].tree == tree && cd[k].obj == obj && cd_live(k))
			return k;
	return -1;
}

/* dlg_do's cd_hook */
static int cd_op(int op, OBJECT *tree, short obj, unsigned long *wait)
{
	unsigned long now, w;
	short k, o;
	if (op == CD_ON)
		return obj > 0 && cd_find(tree, obj) >= 0;
	now = tos_ms();
	if (op == CD_WAIT)
		*wait = 0;
	for (k = 0; k < CD_MAX; k++) {
		if (cd[k].tree != tree || !cd_live(k))
			continue;
		if (op == CD_TICK) {
			o = cd[k].obj;
			if (cd_set(k, now))
				dlg_draw(tree, o);
		} else {
			/* the ms until its text changes (1 at least) */
			long left = (long)(cd[k].end - now);
			w = left <= 0 ? 1 : left % 1000 ? (unsigned long)(left % 1000) : 1000;
			if (!*wait || w < *wait)
				*wait = w;
		}
	}
	return 0;
}

int dlg_countdown(OBJECT *tree, short obj, unsigned seconds, const char *fmt, const char *plain)
{
	unsigned long now = tos_ms();
	short k;
	if (!cd && (cd = calloc(CD_MAX, sizeof(*cd))) == 0) {
		if (seconds)
			return 0;		/* no memory: the button as it was */
		tree[obj].ob_spec = (long)plain;
		tree[obj].ob_state &= ~DISABLED;
		return 1;
	}
	cd_hook = cd_op;
	k = cd_find(tree, obj);
	if (k < 0 && seconds) {
		for (k = 0; k < CD_MAX && cd_live(k); k++)
			;
		if (k == CD_MAX)
			return 0;
	}
	if (k < 0) {			/* none counting: the plain text, live */
		tree[obj].ob_spec = (long)plain;
		tree[obj].ob_state &= ~DISABLED;
		return 1;
	}
	cd[k].tree = tree;
	cd[k].obj = obj;
	cd[k].fmt = fmt;
	cd[k].plain = plain;
	cd[k].text[0] = 0;
	cd[k].end = now + seconds * 1000UL;
	cd_set(k, now);
	return 1;
}

unsigned dlg_countdown_left(OBJECT *tree, short obj)
{
	short k;
	unsigned long now = tos_ms();
	if (!cd || (k = cd_find(tree, obj)) < 0)
		return 0;
	cd_set(k, now);
	if (!cd[k].tree)
		return 0;
	return (unsigned)(((long)(cd[k].end - now) + 999) / 1000);
}
