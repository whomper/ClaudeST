/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * The shared dialog loop (ui/dialog.c) on the build machine, against a
 * stand-in AES that does what TOS's does: form_keybd takes Return, Enter,
 * Tab and the arrows, form_button selects and exits, objc_edit types into
 * the field and, as TOS's and EmuTOS's do, clears it on Esc. Each case
 * is a script of keys and clicks.
 *   make test
 */
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gem.h"
#include "dialog.h"
#include "clip.h"
#include "field.h"

#define KEY_RETURN 0x1c0d
#define KEY_ESC    0x011b
#define KEY_UNDO   0x6100
#define KEY_TAB    0x0f09
#define KEY_CTRLBR 0x1a1b	/* ^[ : ASCII's Esc */
#define K(c)       ((short)(0x1e00 | (c)))	/* a letter (its scan code doesn't matter here) */
#define CLICK(o)   { MU_BUTTON, 0, (o), 1 }
#define DCLICK(o)  { MU_BUTTON, 0, (o), 2 }
#define KEY(k)     { MU_KEYBD, (k), 0, 0 }
#define END        { 0, 0, 0, 0 }
#define MSG(t, wh)  { MU_MESAG, (t), (wh), 0 }	/* an AES message for window wh */
#define OUTSIDE    -2				/* a click off the dialog's window */
#define TICK       { MU_TIMER, 0, 0, 0 }	/* nothing before dlg_do's timer runs out: the clock moves on by it */
#define ADVANCE    0x4000			/* not an event: the clock moves on by key ms, then the next step */
#define LATER(ms)  { ADVANCE, (ms), 0, 0 }

typedef struct {
	short which, key, obj, clicks;
} STEP;

/* the dialog: a title, two fields, OK (default), Cancel, a list row
   that answers a double click (TOUCHEXIT) */
enum { ROOT, TITLE, F1, F2, OK, CANCEL, ROW, NOBJ };
static OBJECT tree[NOBJ];
static TEDINFO ted[2];
static char text[2][32];

static const STEP *script;
static short pre_keys[4], npre;		/* typed before the dialog came */
static jmp_buf out;
static int failed, checks;
static int updates, update_low, mouse_off, cursor, ed_char_esc, bells, draws, ed_init, ed_end, ed_moves;
static int dial_start, dial_finish, blits, opened, closed, vwk_fails;
static short planes = 1, blit_dir[2];
/* the multitasking AES: its windows */
static short ap_count = 1, top_win, win_fails, wins_made, wins_open, win_name_set, hook_calls;
static short win[4] = { 200, 100, 320, 160 };	/* the dialog window's work area */
static unsigned short root_drawn_state;
static int evnt_updates = -1;
static long blit_size;
static void *blit_buf;

static void setup(void)
{
	static const short at[NOBJ][4] = {
		{ 0, 0, 320, 160 }, { 16, 8, 200, 16 }, { 16, 32, 200, 16 }, { 16, 56, 200, 16 },
		{ 16, 120, 80, 16 }, { 120, 120, 80, 16 }, { 16, 88, 200, 16 },
	};
	static const unsigned short type[NOBJ] = { G_BOX, G_STRING, G_FTEXT, G_FTEXT, G_BUTTON, G_BUTTON, G_STRING };
	static const unsigned short flags[NOBJ] = {
		0, 0, EDITABLE, EDITABLE, SELECTABLE | DEFAULT | EXIT, SELECTABLE | EXIT, TOUCHEXIT | LASTOB,
	};
	short i;
	memset(tree, 0, sizeof(tree));
	for (i = 0; i < NOBJ; i++) {
		tree[i].ob_next = i + 1 < NOBJ ? i + 1 : 0;
		tree[i].ob_head = tree[i].ob_tail = -1;
		tree[i].ob_type = type[i];
		tree[i].ob_flags = flags[i];
		tree[i].ob_x = at[i][0];
		tree[i].ob_y = at[i][1];
		tree[i].ob_width = at[i][2];
		tree[i].ob_height = at[i][3];
	}
	tree[ROOT].ob_next = -1;
	tree[ROOT].ob_head = 1;
	tree[ROOT].ob_tail = NOBJ - 1;
	tree[OK].ob_spec = (long)"OK";
	tree[CANCEL].ob_spec = (long)"Cancel";
	strcpy(text[0], "hello");
	strcpy(text[1], "world");
	for (i = 0; i < 2; i++) {
		ted[i].te_ptext = text[i];
		ted[i].te_txtlen = 20;
		tree[F1 + i].ob_spec = (long)&ted[i];
	}
	updates = update_low = mouse_off = cursor = ed_char_esc = bells = draws = ed_init = ed_end = ed_moves = 0;
	dial_start = dial_finish = blits = opened = closed = vwk_fails = 0;
	npre = 0;
	planes = 1;
	ap_count = 1;
	top_win = win_fails = wins_made = wins_open = win_name_set = hook_calls = 0;
	dlg_window_on = -1;
	evnt_updates = -1;
	win[0] = 200, win[1] = 100, win[2] = 320, win[3] = 160;
}

short gl_hchar = 16;		/* field.c's eye: the 16 row picture */

/* ---------------- the stand-in AES ---------------- */

void fake_bconout(short dev, short c)
{
	if (dev == 2 && c == 7)
		bells++;
}

void nf_debug(const char *s)
{
	(void)s;
}

/* an AES with 3D objects (AES 4.1, appl_getinfo(13) says so) */
short aes_version(void)
{
	return 0x0410;
}

short appl_getinfo(short type, short *o1, short *o2, short *o3, short *o4)
{
	*o1 = type == 13;
	*o2 = *o3 = *o4 = 0;
	return 1;
}

long get_cookie(long id)
{
	(void)id;
	return 0;
}

short aes_count(void)
{
	return ap_count;
}

#define DLGWIN 5
static short create_h;		/* the last window's height, its border's */
short wind_create(short kind, short x, short y, short w, short h)
{
	(void)kind, (void)x, (void)y, (void)w;
	create_h = h;
	if (win_fails)
		return -1;
	wins_made++;
	return DLGWIN;
}

short wind_open(short h, short x, short y, short w, short ht)
{
	(void)x, (void)y, (void)w, (void)ht;
	if (h == DLGWIN) {
		wins_open++;
		top_win = DLGWIN;
	}
	return 1;
}

short wind_close(short h)
{
	if (h == DLGWIN)
		wins_open--;
	return 1;
}

short wind_delete(short h)
{
	(void)h;
	return 1;
}

short wind_set_str(short h, short field, const char *str)
{
	if (h == DLGWIN && field == WF_NAME && str && !strcmp(str, "Test"))
		win_name_set++;
	if (h == DLGWIN && field == WF_NAME && str && !strcmp(str, "Font"))
		win_name_set += 10;
	return 1;
}

/* the border: a line round it, the title bar 20 high */
short wind_calc(short type, short kind, short x, short y, short w, short h,
		short *ox, short *oy, short *ow, short *oh)
{
	(void)kind;
	if (type == WC_BORDER) {
		*ox = x - 1, *oy = y - 20, *ow = w + 2, *oh = h + 21;
	} else {
		*ox = x + 1, *oy = y + 20, *ow = w - 2, *oh = h - 21;
	}
	return 1;
}

static short rect_step;
short wind_get(short h, short field, short *a, short *b, short *c, short *d)
{
	*a = *b = *c = *d = 0;
	if (field == WF_WORKXYWH && h == 0) {
		*a = 0, *b = 19, *c = 640, *d = 381;
	} else if (field == WF_WORKXYWH && h == DLGWIN) {
		*a = win[0], *b = win[1], *c = win[2], *d = win[3];
	} else if (field == WF_FIRSTXYWH && h == DLGWIN) {
		*a = win[0], *b = win[1], *c = win[2], *d = win[3];
		rect_step = 1;
	} else if (field == WF_NEXTXYWH) {
		rect_step = 0;		/* one rectangle: all of it shows */
	} else if (field == WF_TOP) {
		*a = top_win;
	}
	return 1;
}

short wind_set(short h, short field, short a, short b, short c, short d)
{
	if (field == WF_TOP)
		top_win = h;
	if (field == WF_CURRXYWH && h == DLGWIN) {
		short x, y, w, ht;
		wind_calc(WC_WORK, 0, a, b, c, d, &x, &y, &w, &ht);
		win[0] = x, win[1] = y, win[2] = w, win[3] = ht;
	}
	return 1;
}

short wind_find(short x, short y)
{
	(void)y;
	return x == OUTSIDE ? 0 : DLGWIN;
}

static short posted[8], posts;
short appl_id(void)
{
	return 1;
}

short appl_write(short id, short len, const void *buf)
{
	(void)id;
	memcpy(posted, buf, (size_t)len);
	posts++;
	return 1;
}

/* the menu bar's title shown normal (MD17) */
static int tnormal_calls;
static short tnormal_title, tnormal_normal;
static OBJECT *tnormal_tree;
short menu_tnormal(OBJECT *t, short title, short normal)
{
	tnormal_calls++;
	tnormal_tree = t;
	tnormal_title = title;
	tnormal_normal = normal;
	return 1;
}

/* the app's drawing over the tree: what dlg_cut lets it draw */
static short cut[4], cut_ok, more_calls;
static void more(short x, short y, short w, short h)
{
	(void)x, (void)y, (void)w, (void)h;
	more_calls++;
	cut[0] = 150, cut[1] = 90, cut[2] = 100, cut[3] = 50;	/* a list over the window's corner */
	cut_ok = dlg_cut(&cut[0], &cut[1], &cut[2], &cut[3]);
}

static void hook(const short *msg)
{
	if (msg[0] == WM_REDRAW && msg[3] == 9)
		hook_calls++;
}

short wind_update(short mode)
{
	updates += mode == BEG_UPDATE || mode == 3 ? 1 : -1;
	if (updates < update_low)
		update_low = updates;
	return 1;
}

#ifdef DLG_CLICK
/* click.c stood in for (common/tests/click tests it): what press_double
   says, what press_track gives back, and what dlg_touch asked */
#include "click.h"
static int fake_dbl, fake_track, tracks;
static GRECT tracked;
static void (*tracked_idle)(void);
int press_double(short id, short x, short y) { (void)id, (void)x, (void)y; return fake_dbl; }
int press_track(const GRECT *r, short x, short y, void (*idle)(void), void (*msg)(short *m), short *dx, short *dy)
{
	(void)x, (void)y, (void)msg, (void)dx, (void)dy;
	tracks++;
	tracked = *r;
	tracked_idle = idle;
	return fake_track;
}
#endif
static short asked_clicks;
/* a button held down: the AES gives its press again to each wait for a press (held_left times at most) until
   graf_mkstate has seen it down release_in times */
static short held_obj, held_left, release_in;
static short fake_mb;
static int timer_script, timer_waits;	/* a timer-0 wait takes the script's next event (dlg_later's turns) */
static unsigned long fake_ms, ms_step;	/* the clock (tos_ms) */
/* dlg_do's waits that asked for a timer of more than 0 ms (a countdown's), and, while cd_log is set, the countdown
   button's text and the timer asked (0: none) at each of dlg_do's waits */
static int timer_asks, cd_log, cd_n;
static short cd_obj;
static char cd_text[16][24];
static unsigned long cd_timer[16];
#ifdef DLG_CLICK
static void idle_mark(void) { }
#endif

short evnt_multi_(short flags, short clicks, short mask, short state,
		  unsigned long timer, short *msg, AEVENT *ev)
{
	(void)mask, (void)state, (void)timer;
	if (!(flags & MU_TIMER))
		asked_clicks = clicks;
	memset(ev, 0, sizeof(*ev));
	if ((flags & MU_BUTTON) && (flags & MU_TIMER) && timer > 0)
		timer_asks++;
	if ((flags & MU_BUTTON) && !((flags & MU_TIMER) && timer == 0)) {
		/* dlg_do's own wait (not flush_keys' look, nor dlg_later's timer-0 turns) */
		while (script->which == ADVANCE) {
			fake_ms += (unsigned short)script->key;
			script++;
		}
		if (cd_log) {
			if (cd_n < 16) {
				snprintf(cd_text[cd_n], sizeof(cd_text[0]), "%s", (const char *)tree[cd_obj].ob_spec);
				cd_timer[cd_n] = flags & MU_TIMER ? timer : 0;
			}
			cd_n++;
		}
		if (script->which == MU_TIMER) {
			if (!(flags & MU_TIMER)) {
				checks++, failed++;
				printf("FAIL the script's timer step, but no timer asked\n");
				longjmp(out, 1);
			}
			fake_ms += timer;	/* the timer ran out: nothing else came */
			script++;
			ev->which = MU_TIMER;
			return ev->which;
		}
		flags &= ~MU_TIMER;		/* a key or click comes before the timer runs out */
	}
	if (!(flags & MU_TIMER))
		evnt_updates = updates;
	if (flags & MU_TIMER) {
		timer_waits++;
		if (npre) {
			ev->which = MU_KEYBD;
			ev->kreturn = pre_keys[--npre];
		} else if (timer_script > 1) {
			timer_script--;		/* flush_keys' wait at dlg_do's start: nothing typed ahead */
			ev->which = MU_TIMER;
		} else if (timer_script && script->which) {
			ev->which = script->which;
			ev->kreturn = script->key;
			ev->mx = script->obj;
			ev->breturn = script->clicks;
			script++;
		} else {
			ev->which = MU_TIMER;
		}
		return ev->which;
	}
	if (held_obj && fake_mb && held_left > 0) {
		held_left--;
		ev->which = MU_BUTTON;		/* the same press, the button still down */
		ev->mx = held_obj;
		ev->breturn = 1;
		return ev->which;
	}
	if (!script->which)
		longjmp(out, 1);		/* still waiting when the script ended */
	ev->which = script->which;
	if (script->which == MU_MESAG) {
		memset(msg, 0, 16);
		msg[0] = script->key;
		msg[3] = script->obj;
		if (script->key == WM_REDRAW)
			msg[4] = 0, msg[5] = 0, msg[6] = 640, msg[7] = 480;	/* all of it */
		else
			msg[4] = 300, msg[5] = 200, msg[6] = 322, msg[7] = 181;	/* WM_MOVED: work at 301, 220, put on 304 */
		script++;
		return ev->which;
	}
	ev->kreturn = script->key;
	ev->mx = script->obj;
	ev->breturn = script->clicks;
	script++;
	return ev->which;
}

/* the clipboard (clip.c) */
static char clipboard[256];
static int clip_puts;

int clip_key(short key)
{
	switch (key & 0xff) {
	case 3: return CLIP_COPY;
	case 24: return CLIP_CUT;
	case 22: return CLIP_PASTE;
	}
	return CLIP_NONE;
}

int clip_put(const char *text, long n)
{
	clip_puts++;
	memcpy(clipboard, text, (size_t)n);
	clipboard[n] = 0;
	return 1;
}

long clip_get(char *buf, long size)
{
	strncpy(buf, clipboard, (size_t)size - 1);
	buf[size - 1] = 0;
	return (long)strlen(buf);
}

char *clip_line(char *buf)
{
	char *e = strchr(buf, '\n');
	if (e)
		*e = 0;
	return buf;
}

/* clipedit.c: ^C ^X ^V in a short field */
static int clip_edits;
static short clip_edit_obj, clip_edit_key;
int clip_edit(OBJECT *t, short obj, short *idx, short key)
{
	(void)t, (void)idx;
	clip_edits++;
	clip_edit_obj = obj;
	clip_edit_key = key;
	return 1;
}

/* hebkey.c: F10 switches the Hebrew keyboard */
short hebrew_kbd;
void set_hebrew_kbd(short on)
{
	hebrew_kbd = on;
}

/* the app's badge in the dialog's band */
static int badges;
static short badge_band;
static void app_badge(OBJECT *t, short band)
{
	(void)t;
	badges++;
	badge_band = band;
}

static short find(short from, short inc, unsigned short flag)
{
	short i = from + inc;
	while (i >= 0 && i < NOBJ) {
		if (tree[i].ob_flags & flag)
			return i;
		i += inc;
	}
	return from;
}

short form_keybd(OBJECT *t, short obj, short next, short ch, short *onext, short *och)
{
	short scan = (ch >> 8) & 0xff;
	(void)t;
	*och = 0;
	*onext = next;
	if (scan == 0x1c || scan == 0x72) {
		*onext = find(-1, 1, DEFAULT);
		if (*onext > 0) {
			tree[*onext].ob_state |= SELECTED;
			return 0;
		}
		*onext = 0;
	} else if (scan == 0x0f || scan == 0x50) {
		*onext = find(obj, 1, EDITABLE);
	} else if (scan == 0x48) {
		*onext = find(obj, -1, EDITABLE);
	} else {
		*och = ch;
	}
	return 1;
}

short form_button(OBJECT *t, short obj, short clicks, short *onext)
{
	short cont = 1, high = 0;
	(void)t;
	if (tree[obj].ob_flags & TOUCHEXIT) {
		if (clicks == 2)
			high = (short)0x8000;
		cont = 0;
	}
	if (tree[obj].ob_flags & SELECTABLE)
		tree[obj].ob_state ^= SELECTED;
	if ((tree[obj].ob_state & SELECTED) && (tree[obj].ob_flags & EXIT))
		cont = 0;
	if (cont && !(tree[obj].ob_flags & EDITABLE))
		obj = 0;
	*onext = obj | high;
	return cont;
}

short objc_edit(OBJECT *t, short obj, short ch, short *idx, short kind)
{
	char *s;
	if (obj != F1 && obj != F2) {
		checks++, failed++;
		printf("FAIL objc_edit on object %d, not a field\n", obj);
		return 0;
	}
	s = ((TEDINFO *)t[obj].ob_spec)->te_ptext;
	if (kind == ED_INIT) {
		*idx = (short)strlen(s);
		cursor++;
		ed_init++;
	} else if (kind == ED_END) {
		cursor--;
		ed_end++;
	} else if (kind == ED_CHAR) {
		if (ch == KEY_ESC || (ch & 0xff) == 0x1b) {
			ed_char_esc++;
			s[0] = 0;		/* what TOS does with Esc in a field */
			*idx = 0;
		} else if (ch == 0x4b00) {	/* the cursor left */
			ed_moves++;
			if (*idx > 0)
				(*idx)--;
		} else if (ch == 0x4d00) {	/* the cursor right */
			ed_moves++;
			if (*idx < (short)strlen(s))
				(*idx)++;
		} else if ((ch & 0xff) >= ' ' && *idx < 30) {
			s[(*idx)++] = (char)ch;
			s[*idx] = 0;
		}
	}
	return 1;
}

short objc_find(OBJECT *t, short start, short depth, short x, short y)
{
	(void)t, (void)start, (void)depth, (void)y;
	return x;			/* the script's object, -1 for outside */
}

short objc_offset(OBJECT *t, short obj, short *x, short *y)
{
	*x = t[0].ob_x + (obj ? t[obj].ob_x : 0);
	*y = t[0].ob_y + (obj ? t[obj].ob_y : 0);
	return 1;
}

short objc_draw(OBJECT *t, short start, short depth, short x, short y, short w, short h)
{
	(void)start, (void)depth, (void)x, (void)y, (void)w, (void)h;
	draws++;
	root_drawn_state = t[0].ob_state;
	return 1;
}

short form_center(OBJECT *t, short *x, short *y, short *w, short *h)
{
	t[0].ob_x = 160;
	t[0].ob_y = 120;
	*x = 160;
	*y = 120;
	*w = t[0].ob_width;
	*h = t[0].ob_height;
	return 1;
}

short form_dial(short flag, short x, short y, short w, short h)
{
	(void)x, (void)y, (void)w, (void)h;
	if (flag == FMD_START)
		dial_start++;
	if (flag == FMD_FINISH)
		dial_finish++;
	return 1;
}

/* dlg_win_button's: the button's state now, and where it is let go */
static short fake_watch, watches;
/* (gem.c's: dialog.c sets it when a dialog opens in a window) */
int (*gem_screen_held)(void);

short graf_mkstate(short *mx, short *my, short *mb, short *ks)
{
	*mx = *my = *ks = 0;
	*mb = fake_mb;
	if (fake_mb && release_in && --release_in == 0)
		fake_mb = 0;
	return 1;
}

short graf_watchbox(OBJECT *t, short obj, short instate, short outstate)
{
	watches++;
	t[obj].ob_state = fake_watch ? instate : outstate;
	return fake_watch;
}

short graf_handle(short *wchar, short *hchar, short *wbox, short *hbox)
{
	*wchar = 8;
	*hchar = 16;
	*wbox = 10;
	*hbox = 19;
	return 1;		/* the physical workstation */
}

short graf_mouse(short num, void *form)
{
	(void)form;
	mouse_off += num == M_OFF ? 1 : num == M_ON ? -1 : 0;
	return 1;
}

short v_opnvwk_(short phys, short *work_out)
{
	(void)phys;
	work_out[0] = 639;
	work_out[1] = 399;
	if (vwk_fails)
		return 0;
	opened++;
	return 7;
}

void v_clsvwk(short h)
{
	(void)h;
	closed++;
}

void vq_extnd(short h, short owflag, short *work_out)
{
	(void)h, (void)owflag;
	work_out[4] = planes;
}

void vro_cpyfm(short h, short mode, const short *pxy, MFDB *src, MFDB *dst)
{
	MFDB *m = src->fd_addr ? src : dst;
	long need;
	(void)h, (void)mode;
	blit_dir[blits++ & 1] = src->fd_addr == 0;	/* 1: from the screen */
	need = (long)m->fd_wdwidth * 2 * m->fd_h * m->fd_nplanes;
	blit_size = need;
	blit_buf = m->fd_addr;
	if (m->fd_nplanes != planes || pxy[6] - pxy[4] != pxy[2] - pxy[0] ||
	    pxy[7] - pxy[5] != pxy[3] - pxy[1])
		blit_size = -1;
	memset(m->fd_addr, 0x55, need);	/* AddressSanitizer: the whole of it is ours */
}

/* ---------------- the cases ---------------- */

static void check(int ok, const char *what)
{
	checks++;
	if (!ok)
		failed++;
	printf("%s %s\n", ok ? "ok  " : "FAIL", what);
}

/* runs the loop on a script; -999 when the script ended first */
static short run(short start, short cancel, const STEP *s)
{
	script = s;
	if (setjmp(out))
		return -999;
	return dlg_do(tree, start, cancel);
}

static void tidy(const char *what)
{
	char b[160];
	snprintf(b, sizeof(b), "%s: the cursor gone, the screen and mouse given back", what);
	check(cursor == 0 && updates == 0 && update_low >= 0 && mouse_off == 0, b);
}

/* ---------------- fields that hold more than they show (field.c) ---------------- */

#define TOKEN "github_pat_11ABCDEFG0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789a"

static void test_long_fields(void)
{
	static char big[100], tmpl[] = "____________________";	/* shows 20 */
	static STEP s[120];
	LFIELD f, g;
	short r, i, n = 0;

	/* the editing alone */
	memset(&g, 0, sizeof(g));
	strcpy(big, "abc");
	g.text = big;
	g.cap = 5;
	g.show = 3;
	lf_end(&g);
	check(g.cur == 3 && !strcmp(g.view, "abc"), "lf: the cursor at the end, the text shown");
	lf_edit(&g, K('d'), 'd', 0);
	check(!strcmp(big, "abcd") && !strcmp(g.view, "bcd") && g.off == 1, "lf: typing past the width scrolls");
	lf_edit(&g, K('e'), 'e', 0);
	lf_edit(&g, K('f'), 'f', 0);
	check(!strcmp(big, "abcde"), "lf: no more than it holds");
	lf_edit(&g, 0x4b00, 0, 1);
	check(g.cur == 0 && g.off == 0 && !strcmp(g.view, "abc"), "lf: Shift+Left to the start, shown from there");
	lf_edit(&g, 0x5300, 0, 0);
	check(!strcmp(big, "bcde") && g.cur == 0, "lf: Delete takes the letter at the cursor");
	lf_edit(&g, 0x4d00, 0, 1);
	lf_edit(&g, 0x0e08, 8, 0);
	check(!strcmp(big, "bcd") && g.cur == 3 && !strcmp(g.view, "bcd"), "lf: Backspace at the end");
	lf_edit(&g, 0x4700, 0, 0);
	lf_edit(&g, K('Z'), 'Z', 0);
	check(!strcmp(big, "Zbcd") && g.cur == 1 && g.off == 0, "lf: ClrHome, then typing in front");
	check(!lf_edit(&g, KEY_RETURN, 13, 0) && !lf_edit(&g, KEY_TAB, 9, 0) && !lf_edit(&g, 0x3b00, 0, 0),
	      "lf: Return, Tab and a function key are the dialog's");
	g.mask = '*';
	lf_view(&g);
	check(!strcmp(g.view, "***"), "lf: a password shows stars");
	lf_edit(&g, 0x4b00, 0, 0);
	lf_edit(&g, 0x4b00, 0, 0);
	check(g.cur == 0, "lf: Left stops at the start");
	g.mask = 0;
	lf_edit(&g, 0x4d36, '6', 0);
	check(g.cur == 4 && !strcmp(big, "Zbcd"), "lf: Shift+Right by its '6' alone (TOS 1.04: kstate 0), to the end");
	lf_edit(&g, 0x4b34, '4', 0);
	check(g.cur == 0, "lf: Shift+Left by its '4' alone, to the start");
	lf_edit(&g, 0x4737, '7', 0);
	check(g.cur == 4 && !strcmp(big, "Zbcd"), "lf: Shift+ClrHome by its '7' alone, to the end");

	/* a 93-character token typed into a field 20 wide, in dlg_do */
	setup();
	ted[0].te_ptmplt = tmpl;
	big[0] = 0;
	lf_init(&f, tree, F1, big, 99, 0);
	check(lf_of(tree, F1) == &f && !lf_of(tree, F2) && ted[0].te_ptext == f.view && ted[0].te_txtlen == 21,
	      "lf_init: the field shows its view, 20 wide");
	for (i = 0; TOKEN[i]; i++)
		s[n++] = (STEP)KEY(K(TOKEN[i]));
	s[n++] = (STEP)KEY(KEY_RETURN);
	s[n] = (STEP)END;
	r = run(F1, CANCEL, s);
	check(r == OK && !strcmp(big, TOKEN) && strlen(TOKEN) == 93,
	      "a 93-character token typed into a field showing 20: all of it kept");
	check(!strcmp(f.view, TOKEN + 73) && f.cur == 93, "... the field shows its last 20, the cursor after them");
	tidy("a long field");

	/* letters typed at the end of an empty field showing 20: the AES's objc_edit adds each and draws its
	   cell; the field is never drawn whole (35 ms a key on TOS 1.04: EUpdate's Find, 29 Nov 2026) */
	setup();
	ted[0].te_ptmplt = tmpl;
	big[0] = 0;
	lf_init(&f, tree, F1, big, 99, 0);
	n = 0;
	for (i = 0; i < 5; i++)
		s[n++] = (STEP)KEY(K("hello"[i]));
	s[n++] = (STEP)KEY(KEY_RETURN);
	s[n] = (STEP)END;
	draws = 0;
	r = run(F1, CANCEL, s);
	check(r == OK && !strcmp(big, "hello") && !strcmp(f.view, "hello") && f.cur == 5 && draws == 0,
	      "five letters at the end of the view: the AES types them, nothing drawn whole");
	tidy("letters at the end");

	/* the cursor moved back, a letter put in there, Esc keeps it all */
	setup();
	ted[0].te_ptmplt = tmpl;
	strcpy(big, TOKEN);
	lf_init(&f, tree, F1, big, 99, 0);
	n = 0;
	for (i = 0; i < 30; i++)
		s[n++] = (STEP)KEY(0x4b00);
	s[n++] = (STEP)KEY(K('#'));
	s[n++] = (STEP)KEY(KEY_UNDO);
	s[n] = (STEP)END;
	r = run(F1, CANCEL, s);
	check(r == CANCEL && big[63] == '#' && !strcmp(big + 64, TOKEN + 63) && strlen(big) == 94,
	      "Left 30 times, then a letter: put in there; Undo cancels and the text stays");
	check(ed_char_esc == 0 && cursor == 0, "... Undo never reached objc_edit");

	/* the arrows inside the view: the cursor moves one place in the AES, it is not put at the end and
	   walked back (the jump to the end and back on every arrow, a report of 8 Nov) */
	setup();
	ted[0].te_ptmplt = tmpl;
	strcpy(big, TOKEN);
	lf_init(&f, tree, F1, big, 99, 0);
	n = 0;
	for (i = 0; i < 6; i++)
		s[n++] = (STEP)KEY(0x4b00);
	for (i = 0; i < 3; i++)
		s[n++] = (STEP)KEY(0x4d00);
	s[n++] = (STEP)KEY(0x4b00);
	s[n++] = (STEP)KEY(KEY_RETURN);
	s[n] = (STEP)END;
	r = run(F1, CANCEL, s);
	check(r == OK && f.cur == 93 - 6 + 3 - 1 && !strcmp(big, TOKEN), "Left 6, Right 3, Left: the cursor in the right place, the text as it was");
	check(ed_init == 1, "... the cursor put at the end once (when the dialog opened), not for every arrow");
	check(ed_moves == 10, "... each arrow one move in the AES");
	tidy("arrows in a long field");

	/* Esc in a long field empties it, as GEM's fields; the dialog stays */
	setup();
	ted[0].te_ptmplt = tmpl;
	strcpy(big, TOKEN);
	lf_init(&f, tree, F1, big, 99, 0);
	{
		static const STEP e[] = { KEY(KEY_ESC), KEY(K('n')), KEY(KEY_RETURN), END };
		r = run(F1, CANCEL, e);
	}
	check(r == OK && !strcmp(big, "n") && !strcmp(f.view, "n") && f.cur == 1,
	      "Esc in a long field: emptied, the dialog open; typing goes on from there");
	check(ed_char_esc == 0, "... the long field's own, not objc_edit's");

	/* the clipboard: a paste takes the whole token; a password is never copied out */
	setup();
	ted[0].te_ptmplt = tmpl;
	big[0] = 0;
	strcpy(clipboard, TOKEN "\nsecond line");
	clip_puts = 0;
	lf_init(&f, tree, F1, big, 99, '*');
	{
		static const STEP p[] = { KEY(0x2f16), KEY(0x2e03), KEY(0x2d18), KEY(KEY_RETURN), END };
		r = run(F1, CANCEL, p);
	}
	check(r == OK && !strcmp(big, TOKEN), "^V into a long password field: the whole first line");
	check(clip_puts == 0 && !strcmp(f.view, "********************"), "... ^C and ^X take nothing out of it, stars shown");
	lf_forget(tree);
	check(!lf_of(tree, F1), "lf_forget: the dialog's fields let go");

	/* the eye (C11, C12): a click on it shows the password in clear, another hides it; shown or not, nothing is copied out */
	setup();
	ted[0].te_ptmplt = tmpl;
	big[0] = 0;
	clip_puts = 0;
	lf_init(&f, tree, F1, big, 99, '*');
	check(f.secret && !f.clear, "lf_init with a mask: a secret, the eye closed");
	check(lf_eye_image(&f) != 0, "lf_eye_image: an eye to give");
	lf_eye_set(&f, ROW);
	{
		static const STEP p[] = { KEY(K('a')), KEY(K('b')), KEY(K('c')), CLICK(ROW), KEY(0x2e03), KEY(0x2d18),
					  KEY(KEY_RETURN), END };
		r = run(F1, CANCEL, p);
	}
	check(r == OK && !strcmp(big, "abc"), "typed abc, the eye clicked: the dialog went on to OK, ^X took nothing out");
	check(f.clear && f.mask == 0 && !strcmp(f.view, "abc"), "... the password shown in clear");
	check(clip_puts == 0 && f.secret, "... never copied out while shown (4.4)");
	{
		static const STEP p[] = { CLICK(ROW), KEY(KEY_RETURN), END };
		r = run(F1, CANCEL, p);
	}
	check(r == OK && !f.clear && f.mask == '*' && !strcmp(f.view, "***"), "the eye again: the stars back");
	/* the button still down after the click on the eye: the AES gives the press again to the next wait; dlg_do
	   waits for it to come up, so the eye turns once (EFTP, 17 Nov 2026: it turned back at once) */
	{
		static const STEP p[] = { KEY(KEY_RETURN), END };
		fake_mb = 1, held_obj = ROW, held_left = 2, release_in = 2;
		r = run(F1, CANCEL, p);
		held_obj = 0, fake_mb = 0;
	}
	check(r == OK && f.clear && f.mask == 0, "the eye clicked and held: turned once, the text shown (the button waited for)");
	check(!lf_eye_click(tree, ROW + 1, &i, 0) && !lf_eye_click(tree, 0, &i, 0), "lf_eye_click: other objects are not its");
	lf_forget(tree);
	check(!lf_of(tree, F1) && !lf_eye_click(tree, ROW, &i, 0), "lf_forget: the eyes let go with the fields");
}

/* dlg_keys (the app's keys, settings.c's and EFTP's keyboard reach, D25): 0 leaves the key to dlg_do, 1 takes it,
   2 ends dlg_do with the object it names, as a click on it would */
static short key_goes, key_field;
static int app_keys(OBJECT *t, short key, short kstate, short edit, short *field)
{
	(void)t, (void)kstate, (void)edit;
	if ((key & 0xff) != ' ')
		return 0;
	*field = key_field;
	return key_goes;
}

static void test_keys_end(void)
{
	short r;
	dlg_keys = app_keys;

	setup();
	key_goes = 2, key_field = OK;
	{
		static const STEP s[] = { KEY(0x3920), END };
		r = run(F1, CANCEL, s);
	}
	check(r == OK && (tree[OK].ob_state & SELECTED) && draws >= 1 && ed_end == 1 && !strcmp(text[0], "hello"),
	      "dlg_keys 2 on an EXIT button: dlg_do returns it, drawn selected as after a click, the field ended untyped");
	tidy("dlg_keys 2");

	setup();
	key_goes = 2, key_field = ROW;
	{
		static const STEP s[] = { KEY(0x3920), END };
		r = run(F1, CANCEL, s);
	}
	check(r == ROW && !(tree[ROW].ob_state & SELECTED) && !strcmp(text[0], "hello"),
	      "dlg_keys 2 on a TOUCHEXIT: dlg_do returns it, its state the app's");
	tidy("dlg_keys 2, a TOUCHEXIT");

	setup();
	key_goes = 2, key_field = 0;
	{
		static const STEP s[] = { KEY(0x3920), KEY(K('a')), KEY(KEY_RETURN), END };
		r = run(F1, CANCEL, s);
	}
	check(r == OK && !strcmp(text[0], "helloa"), "dlg_keys 2 with no object: the key taken, as 1, the dialog goes on");

	setup();
	key_goes = 1, key_field = F2;
	{
		static const STEP s[] = { KEY(0x3920), KEY(K('z')), KEY(KEY_RETURN), END };
		r = run(F1, CANCEL, s);
	}
	check(r == OK && !strcmp(text[0], "hello") && !strcmp(text[1], "worldz"),
	      "dlg_keys 1: the key taken, the cursor to the field it named, as before");

	setup();
	key_goes = 0, key_field = OK;
	{
		static const STEP s[] = { KEY(0x3920), KEY(KEY_RETURN), END };
		r = run(F1, CANCEL, s);
	}
	check(r == OK && !strcmp(text[0], "hello "), "dlg_keys 0: the key dlg_do's, typed into the field, as before");
	tidy("dlg_keys 0");
	dlg_keys = 0;
}

/* dlg_3d: the AES's 3D flags (0x0200 indicator, 0x0400 background, 0x0600
   activator) on each kind of object, none in a list (a white framed box)
   and none when the setting says flat */
static void test_3d(void)
{
	enum { T_BOX, T_LABEL, T_FIELD, T_OK, T_RADIO, T_TOGGLE, T_ARROW, T_CHAR, T_LINE, T_POPUP, T_PAGE, T_LIST,
		T_ROW, T_UP, N3 };
	static const unsigned short type[N3] = { G_BOX, G_STRING, G_FTEXT, G_BUTTON, G_BUTTON, G_BUTTON, G_BOXCHAR,
		G_BOXCHAR, G_BOX, G_BOXTEXT, G_BOXTEXT, G_BOX, G_STRING, G_BOXCHAR };
	static const unsigned short flags[N3] = { 0, 0, EDITABLE, SELECTABLE | DEFAULT | EXIT, SELECTABLE | RBUTTON,
		SELECTABLE, TOUCHEXIT, 0, 0, TOUCHEXIT, TOUCHEXIT, 0, TOUCHEXIT, TOUCHEXIT };
	/* the root, a separator line (black), a list (white, framed) */
	static const long spec[N3] = { 0x00021100L, 0, 0, 0, 0, 0, 0, 0, 0x00001171L, 0, 0, 0x00FF1100L, 0, 0 };
	/* a pop-up (framed) raised, a sidebar's page (no frame) on the ground */
	static const unsigned short want[N3] = { 0x0400, 0x0400, 0, 0x0600, 0x0200, 0x0200, 0x0600, 0x0400, 0x0400,
		0x0600, 0x0400, 0, 0, 0x0600 };
	static TEDINFO popup, page;
	OBJECT t[N3];
	int i, ok = 1;
	memset(t, 0, sizeof t);
	popup.te_thickness = -1;
	page.te_thickness = 0;
	for (i = 0; i < N3; i++) {
		t[i].ob_type = type[i];
		t[i].ob_flags = flags[i] | (i == N3 - 1 ? LASTOB : 0);
		t[i].ob_spec = i == T_POPUP ? (long)&popup : i == T_PAGE ? (long)&page : spec[i];
		t[i].ob_head = t[i].ob_tail = -1;
		/* the root's children: all but the list's row, in the list */
		t[i].ob_next = i == 0 ? -1 : i == T_LIST - 1 ? T_LIST : i == T_LIST ? T_UP : i == N3 - 1 ? 0 : i + 1;
	}
	t[T_ROW].ob_next = T_LIST;
	t[T_LIST].ob_head = t[T_LIST].ob_tail = T_ROW;
	t[0].ob_head = 1;
	t[0].ob_tail = N3 - 1;
	check(dlg_3d_ok(), "dlg_3d_ok: an AES 4.1 that has 3D objects");
	dlg_3d(t);
	for (i = 0; i < N3; i++)
		if ((t[i].ob_flags & 0x0600) != want[i] || (t[i].ob_flags & ~0x0600) != (flags[i] | (i == N3 - 1 ? LASTOB : 0)))
			ok = 0;
	check(ok, "dlg_3d: box, labels and a sidebar's page background, the field none, OK, a touch-exit box and a "
	      "pop-up activators, radio and toggle indicators");
	check(!(t[T_LIST].ob_flags & 0x0600) && !(t[T_ROW].ob_flags & 0x0600),
	      "... a list (a white framed box) and its rows none: they stay white");
	dlg_3d(t);
	for (i = 0; i < N3; i++)
		if ((t[i].ob_flags & 0x0600) != want[i])
			ok = 0;
	check(ok, "... the same again when a tree is shown again");
	dlg_3d_on = 0;
	dlg_3d(t);
	for (i = 0; i < N3; i++)
		if (t[i].ob_flags != (flags[i] | (i == N3 - 1 ? LASTOB : 0)))
			ok = 0;
	check(ok, "DIALOGS3D=0: every 3D flag taken off, the rest kept");
	dlg_3d_on = 1;
}

/* the pens: a TT's 16 by default (light 9-14), for pen_nearest */
static const short tt_pal[16][3] = {
	{1000, 1000, 1000}, {0, 0, 0}, {1000, 0, 0}, {0, 1000, 0}, {0, 0, 1000}, {0, 1000, 1000},
	{1000, 1000, 0}, {1000, 0, 1000}, {800, 800, 800}, {533, 533, 533}, {1000, 533, 533},
	{533, 1000, 533}, {533, 533, 1000}, {533, 1000, 1000}, {1000, 1000, 533}, {1000, 533, 1000}
};
void vq_color(short h, short index, short *rgb)
{
	(void)h;
	rgb[0] = tt_pal[index][0];
	rgb[1] = tt_pal[index][1];
	rgb[2] = tt_pal[index][2];
}

/* the clock (fake_ms, ms_step: above): still, unless a case steps it (dlg_later's 30 ms slices) */
static int dlg_turns;		/* dlg_open's turn between the save and the drawing */
short evnt_timer_(unsigned long ms)
{
	(void)ms;
	dlg_turns++;
	return 1;
}

unsigned long tos_ms(void)
{
	fake_ms += ms_step;
	return fake_ms;
}


/* ---------------- what dlg_do took from EFTP's form_loop (17 Nov 2026) ---------------- */

static void test_form_loop(void)
{
	short r;
	/* dlg_later: queued objects drawn a slice a turn on timer-0 waits, then the script */
	setup();
	ms_step = 40;			/* each object a slice over 30 ms: one a turn */
	timer_waits = 0;
	dlg_later(tree, TITLE);
	dlg_later(tree, F1);
	dlg_later(tree, ROW);
	check(dlg_later_waiting() && draws == 0, "dlg_later: three of seven queued, nothing drawn yet");
	{
		static const STEP s[] = { KEY(KEY_RETURN), END };
		r = run(0, CANCEL, s);
	}
	check(r == OK && !dlg_later_waiting() && timer_waits == 4 && draws >= 3,
	      "dlg_do: a slice a turn (three timer-0 turns after flush_keys' one), then Return: OK");
	check(mouse_off == 0, "... the mouse shown again after each slice");
	dlg_later_drop();

	/* a key draws what waits first, then goes into the field */
	setup();
	timer_script = 2, timer_waits = 0;
	dlg_later(tree, TITLE);
	dlg_later(tree, ROW);
	{
		static const STEP s[] = { KEY(K('a')), KEY(KEY_RETURN), END };
		r = run(0, CANCEL, s);
	}
	check(r == OK && !dlg_later_waiting() && !strcmp(text[0], "helloa") && draws >= 2,
	      "a key while objects wait: all of them drawn first, then the key typed");
	dlg_later_drop();

	/* a press is taken at once, the rest left for later turns; dlg_later_drop forgets them */
	setup();
	ms_step = 40;
	timer_script = 2;
	dlg_later(tree, TITLE);
	dlg_later(tree, ROW);
	{
		static const STEP s[] = { CLICK(CANCEL), END };
		r = run(0, CANCEL, s);
	}
	check(r == CANCEL && dlg_later_waiting() && draws == 0, "a press while objects wait: taken at once, nothing drawn first");
	dlg_later_drop();
	check(!dlg_later_waiting(), "dlg_later_drop: the queue gone");
	timer_script = 0, ms_step = 0;

	/* more than half the tree: the whole at once */
	setup();
	dlg_later(tree, TITLE);
	dlg_later(tree, F1);
	dlg_later(tree, F2);
	dlg_later(tree, OK);
	check(!dlg_later_waiting() && draws >= 1, "dlg_later: more than half the tree: the whole drawn at once");
	dlg_later(tree, F1);
	dlg_later(tree, F1);
	check(dlg_later_waiting(), "dlg_later: an object queued twice waits once");
	dlg_later_drop();

	/* ^C ^X ^V in a short field go to clip_edit; elsewhere nothing */
	setup();
	clip_edits = 0;
	{
		static const STEP s[] = { KEY(0x2e03), KEY(0x2f16), KEY(KEY_RETURN), END };
		r = run(0, CANCEL, s);
	}
	check(r == OK && clip_edits == 2 && clip_edit_obj == F1 && clip_edit_key == 0x2f16,
	      "^C and ^V in a short field: clip_edit, the field's");
	setup();
	tree[F1].ob_flags &= ~EDITABLE;
	tree[F2].ob_flags &= ~EDITABLE;
	clip_edits = 0;
	{
		static const STEP s[] = { KEY(0x2e03), KEY(KEY_RETURN), END };
		r = run(0, CANCEL, s);
	}
	check(r == OK && clip_edits == 0, "^C with no field: no clip_edit");

	/* cancel 0: Esc and Undo take the tree's Cancel, else its only exit button, else nothing */
	setup();
	tree[F1].ob_flags &= ~EDITABLE;
	tree[F2].ob_flags &= ~EDITABLE;
	{
		static const STEP s[] = { KEY(KEY_ESC), END };
		r = run(0, 0, s);
	}
	check(r == CANCEL, "cancel 0: Esc takes the tree's Cancel button");
	setup();
	{
		static const STEP s[] = { KEY(KEY_UNDO), END };
		r = run(0, 0, s);
	}
	check(r == CANCEL && !strcmp(text[0], "hello"), "cancel 0: Undo in a field takes Cancel, the field as it was");
	setup();
	tree[CANCEL].ob_spec = (long)"Later";
	{
		static const STEP s[] = { KEY(KEY_UNDO), KEY(KEY_RETURN), END };
		r = run(0, 0, s);
	}
	check(r == OK, "cancel 0, two exit buttons and no Cancel: Undo does nothing, Return still OK");
	setup();
	tree[CANCEL].ob_flags &= ~EXIT;
	tree[F1].ob_flags &= ~EDITABLE;
	tree[F2].ob_flags &= ~EDITABLE;
	{
		static const STEP s[] = { KEY(KEY_ESC), END };
		r = run(0, 0, s);
	}
	check(r == OK, "cancel 0, one exit button (OK): Esc takes it");

	/* the band's badge: when the dialog starts, and after F10, where the band shows (TOS) */
	setup();
	dlg_badge = app_badge;
	badges = 0, hebrew_kbd = 0;
	{
		short x, y, w, h;
		static const STEP s[] = { KEY(0x4400), KEY(KEY_RETURN), END };
		dlg_window_on = 0;
		dlg_band(TITLE);
		dlg_open(tree, &x, &y, &w, &h);
		script = s;
		if (!setjmp(out))
			r = dlg_do(tree, 0, CANCEL);
		check(r == OK && badges == 2 && badge_band == TITLE && hebrew_kbd == 1,
		      "dlg_badge: drawn when dlg_do starts and after F10 (the keyboard switched), in the band");
		dlg_close();
	}
	dlg_badge = 0;
	hebrew_kbd = 0;
}

/* ---------------- a countdown on a button (dlg_countdown) ---------------- */

#define CD_FMT   "Again in %u:%02u"
#define CD_PLAIN "Send it again"

static int idles;
static void idle_count(void)
{
	idles++;
}

/* the button's texts and timers dlg_do's waits saw, against the expected ones */
static int cd_seen(int n, const char *const *text, const unsigned long *timer)
{
	int i;
	if (cd_n != n)
		return 0;
	for (i = 0; i < n; i++)
		if (strcmp(cd_text[i], text[i]) || cd_timer[i] != timer[i])
			return 0;
	return 1;
}

static void cd_start(unsigned seconds)
{
	setup();
	tree[OK].ob_spec = (long)CD_PLAIN;
	cd_obj = OK;
	cd_n = 0;
	cd_log = 1;
	draws = 0;
	dlg_countdown(tree, OK, seconds, CD_FMT, CD_PLAIN);
}

static void test_countdown(void)
{
	static OBJECT other[2];
	short r;
	int ok;

	/* no button counts: dlg_do never asks for a timer (every case above ran so) */
	check(timer_asks == 0, "countdown: none counting, no timer asked of evnt_multi in any dialog so far");
	setup();
	other[0].ob_next = -1, other[0].ob_head = other[0].ob_tail = 1;
	other[1].ob_next = 0, other[1].ob_head = other[1].ob_tail = -1;
	other[1].ob_type = G_BUTTON, other[1].ob_flags = SELECTABLE | EXIT | LASTOB;
	other[1].ob_spec = (long)CD_PLAIN;
	dlg_countdown(other, 1, 30, CD_FMT, CD_PLAIN);
	{
		static const STEP s[] = { KEY(K('a')), KEY(KEY_RETURN), END };
		r = run(0, CANCEL, s);
	}
	check(r == OK && timer_asks == 0, "countdown: a button counting in another dialog: still no timer asked in this one");
	check(dlg_countdown_left(other, 1) == 30 && (other[1].ob_state & DISABLED), "... the other one counts on (30 s left)");
	dlg_countdown(other, 1, 0, CD_FMT, CD_PLAIN);
	check(!(other[1].ob_state & DISABLED) && !strcmp((const char *)other[1].ob_spec, CD_PLAIN) &&
	      dlg_countdown_left(other, 1) == 0, "dlg_countdown, 0 seconds: ended at once, the plain text, live");

	/* a countdown left running on a tree whose memory is then another dialog's: let go, never written, no timer */
	setup();
	other[1].ob_spec = (long)CD_PLAIN;
	other[1].ob_state = 0;
	dlg_countdown(other, 1, 30, CD_FMT, CD_PLAIN);
	other[1].ob_spec = (long)"Another";	/* the memory taken again: a button of another dialog */
	other[1].ob_state = 0;
	timer_asks = 0;
	ok = dlg_countdown_left(other, 1) == 0 && !strcmp((const char *)other[1].ob_spec, "Another") &&
	     !(other[1].ob_state & DISABLED);
	check(ok, "countdown on a tree taken again: let go, the new button untouched");
	cd_start(2);
	check(dlg_countdown_left(tree, OK) == 2, "... its slot free again: a new countdown counts (2 s)");
	dlg_countdown(tree, OK, 0, CD_FMT, CD_PLAIN);
	cd_log = 0;

	/* the text each second, from 3 to 0, across the clock's wrap */
	fake_ms = (unsigned long)-1500;
	ms_step = 0;
	cd_start(3);
	check(!strcmp((const char *)tree[OK].ob_spec, "Again in 0:03") && (tree[OK].ob_state & DISABLED) && draws == 0,
	      "dlg_countdown(3 s): \"Again in 0:03\", greyed, nothing drawn");
	{
		static const STEP s[] = { TICK, TICK, TICK, CLICK(OK), END };
		static const char *const seen[] = { "Again in 0:03", "Again in 0:02", "Again in 0:01", CD_PLAIN };
		static const unsigned long timer[] = { 1000, 1000, 1000, 0 };
		timer_asks = 0;
		r = run(0, CANCEL, s);
		check(r == OK && cd_seen(4, seen, timer),
		      "3, 2, 1 s left: \"0:03\", \"0:02\", \"0:01\", a timer of a second each; at 0: \"Send it again\", no timer, a click takes it");
		check(draws == 3, "... the button drawn once each time its text changed, nothing else");
		check(!(tree[OK].ob_state & DISABLED) && dlg_countdown_left(tree, OK) == 0, "... live at zero");
		tidy("countdown");
	}

	/* a press, and Return on the default, refused while it counts; live at zero */
	cd_start(2);
	{
		static const STEP s[] = { CLICK(OK), KEY(KEY_RETURN), TICK, CLICK(OK), KEY(KEY_RETURN), TICK, KEY(KEY_RETURN), END };
		r = run(0, CANCEL, s);
		ok = r == OK && cd_n == 7 && !strcmp(cd_text[4], "Again in 0:01") && !strcmp(cd_text[6], CD_PLAIN);
		check(ok, "a click and Return on the button while it counts (2 s, 1 s): refused, the dialog goes on; at 0 Return takes it");
		check(!strcmp(text[0], "hello") && bells == 0, "... nothing typed into the field, no bell");
		tidy("countdown refused");
	}

	/* a press in the middle of a second: the timer then asked is what is left of it */
	cd_start(2);
	{
		static const STEP s[] = { LATER(400), KEY(K('a')), TICK, KEY(KEY_UNDO), END };
		static const char *const seen[] = { "Again in 0:02", "Again in 0:02", "Again in 0:01" };
		static const unsigned long timer[] = { 1000, 600, 1000 };
		r = run(0, CANCEL, s);
		check(r == CANCEL && cd_seen(3, seen, timer) && !strcmp(text[0], "helloa"),
		      "a key 0.4 s in: typed, the next wake 0.6 s on, when \"0:01\" shows");
	}

	/* Esc and Undo throughout, and the count goes on across dlg_do calls */
	{
		static const STEP s[] = { KEY(KEY_ESC), TICK, KEY(KEY_UNDO), END };
		cd_start(3);
		r = run(0, CANCEL, s);
		check(r == CANCEL && !strcmp(text[0], "") && ed_char_esc == 1 && (tree[OK].ob_state & DISABLED),
		      "counting: Esc in the field empties it, as ever; Undo: Cancel, the button still counting");
		check(dlg_countdown_left(tree, OK) == 2, "... 2 s left after it");
		tidy("countdown Undo");
	}
	{
		static const STEP s[] = { TICK, KEY(KEY_ESC), END };
		static const char *const seen[] = { "Again in 0:02", "Again in 0:01" };
		static const unsigned long timer[] = { 1000, 1000 };
		cd_n = 0;
		tree[F1].ob_flags &= ~EDITABLE;
		tree[F2].ob_flags &= ~EDITABLE;
		r = run(0, CANCEL, s);
		check(r == CANCEL && cd_seen(2, seen, timer) && !(tree[OK].ob_state & SELECTED),
		      "dlg_do again: the count goes on from 0:02; no field: Esc is Cancel while it counts");
	}
	{
		static const STEP s[] = { TICK, KEY(KEY_UNDO), END };
		cd_n = 0;
		r = run(0, CANCEL, s);
		check(r == CANCEL && cd_n == 2 && !strcmp(cd_text[1], CD_PLAIN) && cd_timer[1] == 0 &&
		      !(tree[OK].ob_state & DISABLED), "at zero: live, no timer; Undo is Cancel still");
	}
	{
		static const STEP s[] = { KEY(KEY_ESC), END };
		cd_start(3);
		tree[F1].ob_flags &= ~EDITABLE;
		tree[F2].ob_flags &= ~EDITABLE;
		r = run(0, -1, s);
		check(r == -1, "counting, cancel -1, no field: Esc gives -1 as ever");
		dlg_countdown(tree, OK, 0, CD_FMT, CD_PLAIN);
	}

	/* minutes; the app's dlg_idle still called while the button counts */
	cd_start(65);
	check(!strcmp((const char *)tree[OK].ob_spec, "Again in 1:05"), "65 s: \"Again in 1:05\"");
	dlg_idle = idle_count;
	idles = 0;
	{
		static const STEP s[] = { TICK, TICK, KEY(KEY_UNDO), END };
		r = run(0, CANCEL, s);
		check(r == CANCEL && cd_n == 3 && cd_timer[0] == 20 && cd_timer[2] == 20 && idles == 2,
		      "with dlg_idle set: woken every 20 ms, dlg_idle called each time");
	}
	dlg_idle = 0;
	dlg_countdown(tree, OK, 0, CD_FMT, CD_PLAIN);

	/* four at once; a fifth refused, the button as it was */
	setup();
	{
		static OBJECT t5[4][2];
		int i, n = 0;
		for (i = 0; i < 4; i++) {
			t5[i][1].ob_spec = (long)"x";
			n += dlg_countdown(t5[i], 1, 5, CD_FMT, "x");
		}
		tree[OK].ob_spec = (long)"OK";
		check(n == 4 && !dlg_countdown(tree, OK, 5, CD_FMT, CD_PLAIN) && !strcmp((const char *)tree[OK].ob_spec, "OK") &&
		      !(tree[OK].ob_state & DISABLED), "four buttons count at once; a fifth: 0, the button as it was");
		for (i = 0; i < 4; i++)
			dlg_countdown(t5[i], 1, 0, CD_FMT, "x");
		check(dlg_countdown(tree, OK, 5, CD_FMT, CD_PLAIN) == 1, "... room again once they end");
		dlg_countdown(tree, OK, 0, CD_FMT, CD_PLAIN);
	}
	cd_log = 0;
	fake_ms = 0;
}

int main(void)
{
	short r;
	setvbuf(stdout, 0, _IOLBF, 0);
	dlg_find_own = 0;		/* this stand-in's objc_find answers from the script; dlg_find is tested in ../settings */

	test_3d();
	test_keys_end();

	setup();
	{
		static const STEP s[] = { KEY(K('a')), KEY(K('b')), KEY(KEY_RETURN), END };
		r = run(0, CANCEL, s);
		check(r == OK, "typing, then Return: OK, the default");
		check(!strcmp(text[0], "helloab"), "typed into the first field");
		check(tree[OK].ob_state & SELECTED, "OK left selected, as form_do leaves it");
		tidy("Return");
	}

	setup();
	{
		static const STEP s[] = { KEY(K('x')), KEY(KEY_ESC), KEY(K('y')), KEY(KEY_RETURN), END };
		r = run(0, CANCEL, s);
		check(r == OK, "Esc in a text field: the dialog stays open (GEM's form_do; decided 27 Oct 2026)");
		check(!strcmp(text[0], "y"), "... the field emptied by objc_edit, as form_do's");
		check(ed_char_esc == 1, "... Esc given to objc_edit once");
		check(!(tree[CANCEL].ob_state & SELECTED), "... Cancel not selected");
		tidy("Esc");
	}

	setup();
	{
		static const STEP s[] = { KEY(KEY_UNDO), END };
		r = run(0, CANCEL, s);
		check(r == CANCEL && !strcmp(text[0], "hello") && !ed_char_esc, "Undo: Cancel, the field as it was");
		tidy("Undo");
	}

	setup();
	{
		static const STEP s[] = { KEY(KEY_CTRLBR), KEY(KEY_UNDO), END };
		r = run(0, CANCEL, s);
		check(r == CANCEL && !strcmp(text[0], "") && ed_char_esc == 1, "^[ (ASCII's Esc): empties the field too");
	}

	setup();
	{
		static const STEP s[] = { KEY(KEY_TAB), KEY(K('z')), KEY(KEY_ESC), KEY(KEY_UNDO), END };
		r = run(0, CANCEL, s);
		check(r == CANCEL && !strcmp(text[1], "") && !strcmp(text[0], "hello"),
		      "Tab to the second field, typing, Esc: that field emptied, the first kept; Undo: Cancel");
		tidy("Tab");
	}

	setup();
	{
		static const STEP s[] = { KEY(K('q')), END };
		script = s;
		if (!setjmp(out))
			dlg_do(tree, F2, CANCEL);
		check(!strcmp(text[1], "worldq") && !strcmp(text[0], "hello"), "start = F2: the cursor starts there");
	}

	setup();
	tree[CANCEL].ob_state |= SELECTED;
	{
		static const STEP s[] = { KEY(KEY_UNDO), END };
		draws = 0;
		r = run(0, CANCEL, s);
		check(r == CANCEL && !(tree[CANCEL].ob_state & SELECTED) && draws == 1,
		      "Undo with Cancel shown selected: deselected and drawn again");
	}

	/* a dialog without a text field: Esc is Cancel */
	setup();
	tree[F1].ob_flags &= ~EDITABLE;
	tree[F2].ob_flags &= ~EDITABLE;
	{
		static const STEP s[] = { KEY(KEY_ESC), END };
		r = run(0, CANCEL, s);
		check(r == CANCEL && !ed_char_esc && !strcmp(text[0], "hello"), "no text field: Esc is Cancel");
	}
	setup();
	tree[F1].ob_flags &= ~EDITABLE;
	tree[F2].ob_flags &= ~EDITABLE;
	{
		static const STEP s[] = { KEY(KEY_CTRLBR), END };
		r = run(0, CANCEL, s);
		check(r == CANCEL, "no text field: ^[ is Cancel too");
	}

	setup();
	{
		static const STEP s[] = { KEY(K('k')), KEY(KEY_UNDO), END };
		draws = 0;
		r = run(0, -1, s);
		check(r == -1, "cancel -1 (no do-nothing button): Undo gives -1, told apart from every button");
		check(!strcmp(text[0], "hellok") && !ed_char_esc, "... the field kept");
		check(draws == 0 && !(tree[OK].ob_state & SELECTED) && !(tree[CANCEL].ob_state & SELECTED),
		      "... nothing drawn or selected");
		tidy("cancel -1");
	}

	setup();
	{
		static const STEP s[] = { KEY(KEY_ESC), END };
		tree[F1].ob_flags &= ~EDITABLE;
		tree[F2].ob_flags &= ~EDITABLE;
		r = run(0, -1, s);
		check(r == -1, "cancel -1, no text field: Esc gives -1 too");
	}

	setup();
	{
		static const STEP s[] = { KEY(KEY_UNDO), END };
		script = s;
		r = dlg_modal(tree, 0, -1);
		check(r == -1 && dial_start == 0 && dial_finish == 0 && blits == 2, "dlg_modal, cancel -1: Undo gives -1, the dialog put away (the screen put back)");
		check(!(tree[OK].ob_state & SELECTED) && !(tree[CANCEL].ob_state & SELECTED), "... no object changed");
		tidy("dlg_modal cancel -1");
	}

	setup();
	{
		static const STEP s[] = { KEY(KEY_UNDO), END };
		script = s;
		r = dlg_modal_save(tree, 0, -1);
		check(r == -1 && blits == 2 && closed == 1, "dlg_modal_save, cancel -1: -1, the screen put back");
		tidy("dlg_modal_save cancel -1");
	}

	setup();
	{
		static const STEP s[] = { KEY(KEY_RETURN), END };
		script = s;
		r = dlg_modal(tree, 0, -1);
		check(r == OK, "dlg_modal, cancel -1: Return still gives the default");
	}

	setup();
	{
		static const STEP s[] = { CLICK(CANCEL), END };
		r = run(0, CANCEL, s);
		check(r == CANCEL && (tree[CANCEL].ob_state & SELECTED), "a click on Cancel: Cancel, selected");
		tidy("click");
	}

	setup();
	{
		static const STEP s[] = { CLICK(F2), KEY(K('m')), CLICK(TITLE), KEY(K('n')), KEY(KEY_RETURN), END };
		r = run(0, CANCEL, s);
		check(r == OK && !strcmp(text[1], "worldmn") && !strcmp(text[0], "hello"),
		      "a click on the second field moves the cursor there; on the title it stays");
		tidy("field click");
	}

	setup();
	{
		static const STEP s[] = { CLICK(-1), KEY(KEY_RETURN), END };
		r = run(0, CANCEL, s);
		check(r == OK && bells == 1, "a click outside: the bell, and the dialog stays");
	}

#ifndef DLG_CLICK
	setup();
	{
		static const STEP s[] = { DCLICK(ROW), END };
		r = run(0, CANCEL, s);
		check(r == (short)(ROW | 0x8000), "a double click on a TOUCHEXIT row: its number with the high bit");
		check(asked_clicks == 2, "the AES asked for two clicks");
	}
#else
	/* -DDLG_CLICK (the guidelines, 5.8): one click asked for, the double
	   click timed by click.c and counted when let go over the row */
	setup();
	{
		static const STEP s[] = { CLICK(ROW), END }, s2[] = { KEY(KEY_RETURN), END };
		short x, y;
		fake_dbl = 0, fake_track = PRESS_IN, tracks = 0;
		r = run(0, CANCEL, s);
		check(asked_clicks == 1, "DLG_CLICK: the AES asked for one click, so a press comes at once");
		check(r == ROW && tracks == 0, "a first press on a TOUCHEXIT row: its number at once, on the press");
		setup();
		r = run(0, CANCEL, s2);
		objc_offset(tree, ROW, &x, &y);
		check(r == OK && tracks == 1 && tracked.x == x && tracked.y == y && tracked.w == tree[ROW].ob_width &&
		      tracked.h == tree[ROW].ob_height,
		      "... its release waited for over the row before the next press is asked for");
	}
	setup();
	{
		static const STEP s[] = { CLICK(ROW), END }, s2[] = { KEY(KEY_RETURN), END };
		fake_dbl = 1, fake_track = PRESS_IN, tracks = 0;
		r = run(0, CANCEL, s);
		check(r == (short)(ROW | 0x8000) && tracks == 1,
		      "a double click's second, let go over the row: its number with the high bit");
		setup();
		run(0, CANCEL, s2);
		check(tracks == 1, "... its release already waited for: nothing more to wait for");
	}
	setup();
	{
		static const STEP s[] = { CLICK(ROW), END };
		fake_dbl = 0, fake_track = PRESS_IN, tracks = 0;
		run(0, CANCEL, s);
		check(dlg_touch_up_idle(idle_mark) == PRESS_IN && tracks == 1 && tracked_idle == idle_mark,
		      "dlg_touch_up_idle: the release waited for now, idle() handed to press_track");
		check(dlg_touch_up() == -1, "... and then nothing held");
	}
	setup();
	{
		static const STEP s[] = { CLICK(ROW), END };
		fake_dbl = 1, fake_track = PRESS_OUT;
		r = run(0, CANCEL, s);
		check(r == ROW, "a double click's second let go elsewhere: the row alone, no double click");
	}
	setup();
	{
		static const STEP s[] = { CLICK(OK), END };
		fake_dbl = 1, fake_track = PRESS_IN, tracks = 0;
		r = run(0, CANCEL, s);
		check(r == OK && tracks == 0, "a button (EXIT, not TOUCHEXIT): as before");
		fake_dbl = 0;		/* the cases below: single presses */
	}
#endif

	setup();
	{
		static const STEP s[] = { CLICK(ROW), END };
		r = run(0, CANCEL, s);
		check(r == ROW, "a single click on it: its number");
	}

	setup();
	pre_keys[0] = KEY_RETURN;
	npre = 1;
	{
		static const STEP s[] = { KEY(KEY_UNDO), END };
		r = run(0, CANCEL, s);
		check(r == CANCEL && npre == 0, "a Return typed before the dialog came doesn't answer it");
	}

	/* the whole of it */
	setup();
	{
		static const STEP s[] = { DCLICK(ROW), END };
		script = s;
		r = dlg_modal(tree, 0, CANCEL);
		check(r == ROW, "dlg_modal: the object without the double-click bit");
		check(dial_start == 0 && dial_finish == 0 && blits == 2, "dlg_modal: the screen saved and put back: no form_dial START or FINISH (paired or neither: MyAES keeps a START's area until its FINISH), no redraw (the guidelines' Speed)");
		tidy("dlg_modal");
	}

	setup();
	{
		static const STEP s[] = { KEY(KEY_RETURN), END };
		script = s;
		r = dlg_modal(tree, 0, CANCEL);
		check(r == OK && !(tree[OK].ob_state & SELECTED), "dlg_modal: OK, deselected after");
	}

	setup();
	{
		static const STEP s[] = { KEY(KEY_UNDO), END };
		script = s;
		r = dlg_modal(tree, 0, CANCEL);
		check(r == CANCEL && !strcmp(text[0], "hello"), "dlg_modal: Undo gives Cancel, the field kept");
	}

	setup();
	{
		static const STEP s[] = { KEY(KEY_UNDO), END };
		script = s;
		r = dlg_modal_save(tree, 0, CANCEL);
		check(r == CANCEL, "dlg_modal_save: Undo gives Cancel");
		check(blits == 2 && blit_dir[0] == 1 && blit_dir[1] == 0 && dial_finish == 0,
		      "dlg_modal_save: the screen saved and put back, no redraw");
		/* x 160, less 4 for the outline: from 144 (a word) to 496 (whole words) */
		check(blit_size == (long)(352 / 16) * 2 * (160 + 8), "... the box and its outline, one plane, on whole words");
		check(opened == 1 && closed == 1, "... its own workstation, closed after");
		tidy("dlg_modal_save");
	}

	setup();
	planes = 16;
	{
		static const STEP s[] = { KEY(KEY_RETURN), END };
		script = s;
		r = dlg_modal_save(tree, 0, CANCEL);
		check(r == OK && blits == 2 && blit_size == (long)(352 / 16) * 2 * (160 + 8) * 16,
		      "dlg_modal_save in 16 planes (Falcon true colour): sixteen times the memory");
	}

	setup();
	vwk_fails = 1;
	{
		static const STEP s[] = { KEY(KEY_RETURN), END };
		script = s;
		r = dlg_modal_save(tree, 0, CANCEL);
		check(r == OK && blits == 0 && dial_finish == 1,
		      "dlg_modal_save without a workstation: form_dial's redraw instead");
		tidy("no workstation");
	}

	/* ---- in a window: a multitasking AES (MiNT, MagiC) ---- */
	setup();
	ap_count = -1;
	check(dlg_windowed(), "ap_count -1 (XaAES, MagiC, N.AES): dialogs in a window");
	ap_count = 1;
	check(!dlg_windowed(), "ap_count 1 (TOS, EmuTOS): over the screen, as before");

	setup();
	ap_count = -1;
	dlg_title = "Test";
	tree[ROOT].ob_state = OUTLINED;
	tree[ROOT].ob_spec = 0x00021100L;
	{
		static const STEP s[] = { MSG(WM_REDRAW, DLGWIN), MSG(WM_MOVED, DLGWIN), KEY(K('w')), CLICK(OK), END };
		script = s;
		draws = 0;
		r = dlg_modal(tree, 0, CANCEL);
		check(r == OK && !strcmp(text[0], "hellow"), "in a window: typing, a click on OK: OK");
		check(wins_made == 1 && wins_open == 0 && win_name_set == 1 && dial_start == 0 && dial_finish == 0,
		      "... a window of the AES's with the app's name, closed after; no form_dial");
		check(draws >= 2 && !(root_drawn_state & OUTLINED), "... drawn when it opened and when the AES asked, without the outline");
		check(tree[ROOT].ob_state == OUTLINED && tree[ROOT].ob_spec == 0x00021100L, "... the root as it was, after");
		check(tree[ROOT].ob_x == 304 && tree[ROOT].ob_y == 220, "... moved: the tree with the window, its work area on 16 pixels");
		check(evnt_updates == 0, "... the screen not held while it waits (the others draw)");
		tidy("in a window");
	}

	setup();
	ap_count = -1;
	{
		static const STEP s[] = { KEY(K('c')), MSG(WM_CLOSED, DLGWIN), END };
		script = s;
		r = dlg_modal(tree, 0, CANCEL);
		check(r == CANCEL && !strcmp(text[0], "helloc"), "the window's closer: as Undo, Cancel, the field kept");
		tidy("closer");
	}

	setup();
	ap_count = -1;
	{
		static const STEP s[] = { MSG(WM_REDRAW, 9), CLICK(OUTSIDE), KEY(KEY_RETURN), END };
		script = s;
		dlg_redraw_hook = hook;
		r = dlg_modal(tree, 0, CANCEL);
		dlg_redraw_hook = 0;
		check(r == OK && hook_calls == 1, "the app's own window to draw: its redraw, the dialog goes on");
		check(bells == 1, "a click off the dialog: the bell, and the dialog stays");
		tidy("hook");
	}

	setup();
	ap_count = -1;
	{
		static const STEP s[] = { CLICK(CANCEL), KEY(KEY_RETURN), END };
		script = s;
		r = run(0, CANCEL, s);	/* dlg_do alone: no window open, as before */
		check(r == CANCEL, "dlg_do with no dialog window open: as before");
	}

	setup();
	ap_count = -1;
	{
		static const STEP s[] = { CLICK(CANCEL), KEY(KEY_RETURN), END };
		static const STEP s2[] = { MSG(WM_TOPPED, 9), KEY(KEY_RETURN), END };
		short x, y, w, h;
		script = s;
		r = -999;
		if (!setjmp(out)) {
			dlg_open(tree, &x, &y, &w, &h);
			top_win = 9;			/* another program's window came to the front */
			r = dlg_do(tree, 0, CANCEL);
			dlg_close();
		}
		check(r == OK && top_win == DLGWIN, "behind another window: the click brings it to the front and does nothing else");
		tidy("behind");
		script = s2;
		r = -999;
		if (!setjmp(out)) {
			dlg_open(tree, &x, &y, &w, &h);
			top_win = 0;
			r = dlg_do(tree, 0, CANCEL);
			dlg_close();
		}
		check(r == OK && top_win == DLGWIN, "one of the app's own windows asked to the front: the dialog stays in front");
		tidy("topped");
	}

	setup();
	ap_count = -1;
	win_fails = 1;
	{
		static const STEP s[] = { KEY(KEY_RETURN), END };
		script = s;
		r = dlg_modal(tree, 0, CANCEL);
		check(r == OK && dial_start == 0 && dial_finish == 0 && blits == 2, "no window to be had: over the screen, as on TOS");
		tidy("no window");
	}

	setup();
	ap_count = -1;
	{
		static const STEP s1[] = { KEY(KEY_RETURN), END };
		short x, y, w, h, x2, y2, w2, h2;
		script = s1;
		dlg_open(tree, &x, &y, &w, &h);
		dlg_area(&x2, &y2, &w2, &h2);
		check(x == x2 && y == y2 && w == 320 && h == 160 && dlg_in_window(), "dlg_area: where the open dialog is");
		draws = 0;
		dlg_draw(tree, OK);
		check(draws == 1, "dlg_draw: the object through the window's rectangles");
		dlg_close();
		check(!dlg_in_window() && wins_open == 0, "dlg_close: no dialog open after");
		tidy("open and close");
	}

	setup();
	ap_count = -1;
	{
		static const STEP s[] = { MSG(WM_REDRAW, 9), MSG(WM_REDRAW, 9), KEY(KEY_RETURN), END };
		script = s;
		posts = 0;
		r = dlg_modal(tree, 0, CANCEL);
		check(r == OK && posts == 1 && posted[0] == WM_REDRAW && posted[3] == 9 && posted[6] == 640,
		      "no hook: the app's window's redraws kept, given back as one when the dialog closes");
		tidy("kept redraws");
	}

	/* the dialog's own title band, in a window */
	setup();
	ap_count = -1;
	tree[TITLE].ob_spec = (long)"Test";
	{
		static const STEP s[] = { KEY(KEY_RETURN), END };
		short x, y, w, h, f1_y = tree[F1].ob_y, ok_y = tree[OK].ob_y, root_h = tree[ROOT].ob_height;
		script = s;
		dlg_band(TITLE);
		dlg_open(tree, &x, &y, &w, &h);
		check((tree[TITLE].ob_flags & HIDETREE) && tree[F1].ob_y == f1_y - 16 && tree[OK].ob_y == ok_y - 16 &&
		      tree[ROOT].ob_height == root_h - 16 && create_h == root_h - 16 + 21,
		      "dlg_band in a window: the band hidden, the rest up by its height, the box shorter");
		check(win_name_set == 1, "... the window named from the band's text");
		r = dlg_do(tree, 0, CANCEL);
		dlg_close();
		check(r == OK && !(tree[TITLE].ob_flags & HIDETREE) && tree[F1].ob_y == f1_y && tree[OK].ob_y == ok_y &&
		      tree[ROOT].ob_height == root_h, "... all put back at dlg_close");
		tidy("band");
	}
	setup();
	{
		static const STEP s[] = { KEY(KEY_RETURN), END };
		short x, y, w, h;
		script = s;
		dlg_band(TITLE);
		dlg_open(tree, &x, &y, &w, &h);
		check(!(tree[TITLE].ob_flags & HIDETREE) && tree[ROOT].ob_height == 160 && dial_start == 0,
		      "dlg_band on TOS: nothing changes");
		r = dlg_do(tree, 0, CANCEL);
		dlg_close();
	}

	setup();
	ap_count = -1;
	{
		/* a PEOPLE question (0x4ae0 here) and AP_TERM while the dialog
		   waits, then a WM_FULLED for the dialog's own window */
		static const STEP s[] = { MSG(0x4ae0, 0), MSG(50, 0), MSG(WM_FULLED, DLGWIN), KEY(KEY_RETURN), END };
		script = s;
		posts = 0;
		r = dlg_modal(tree, 0, CANCEL);
		check(r == OK && posts == 2 && posted[0] == 50, "other messages kept and given back as they came when the dialog closes");
		check(posts == 2, "... the dialog window's own WM_FULLED not given back");
		tidy("kept messages");
	}

	/* MD17: a menu choice while a dialog window is open is dropped (not kept and run when the dialog closes), the title normal */
	setup();
	ap_count = -1;
	{
		static OBJECT bar[2];
		static const STEP s[] = { MSG(MN_SELECTED, 3), MSG(0x4ae0, 0), MSG(MN_SELECTED, 5), KEY(KEY_RETURN), END };
		script = s;
		posts = 0;
		tnormal_calls = 0;
		dlg_menu = bar;
		r = dlg_modal(tree, 0, CANCEL);
		check(r == OK && tnormal_calls == 2 && tnormal_title == 5 && tnormal_normal == 1 && tnormal_tree == bar,
		      "a menu choice while a dialog window waits: dropped, its title set normal again (menu_tnormal(bar, title, 1))");
		check(posts == 1 && posted[0] == 0x4ae0,
		      "... only the other message (a PEOPLE question) is given back when the dialog closes: the menu choices are not");
		dlg_menu = 0;
		tidy("menu choice dropped");
	}
	setup();
	ap_count = -1;
	{
		static const STEP s[] = { MSG(MN_SELECTED, 3), KEY(KEY_RETURN), END };
		script = s;
		posts = 0;
		tnormal_calls = 0;
		dlg_menu = 0;
		r = dlg_modal(tree, 0, CANCEL);
		check(r == OK && posts == 0 && tnormal_calls == 0, "... with no menu bar known: dropped all the same, nothing given back");
		tidy("menu choice dropped, no bar");
	}
	setup();
	{
		/* on TOS there is no such message: the stand-in sends one anyway and nothing of the window code runs */
		static const STEP s[] = { KEY(KEY_RETURN), END };
		script = s;
		tnormal_calls = 0;
		r = dlg_modal(tree, 0, CANCEL);
		check(r == OK && tnormal_calls == 0, "over the screen (TOS): nothing to drop");
	}

	/* the app's own drawing in a dialog window */
	setup();
	ap_count = -1;
	{
		static const STEP s[] = { MSG(WM_REDRAW, DLGWIN), KEY(KEY_RETURN), END };
		short x, y, w, h, c[4] = { 10, 20, 30, 40 };
		script = s;
		posts = more_calls = 0;
		check(dlg_cut(&c[0], &c[1], &c[2], &c[3]) && c[0] == 10 && c[3] == 40, "dlg_cut with no dialog open: all of it");
		dlg_name("Font");
		dlg_open(tree, &x, &y, &w, &h);
		check(win_name_set == 10, "dlg_name: the dialog's own name on its window");
		dlg_more(more);
		r = dlg_do(tree, 0, CANCEL);
		check(r == OK && more_calls == 1, "dlg_more: drawn again with the tree when the AES asks");
		check(cut_ok && cut[0] == 200 && cut[1] == 100 && cut[2] == 50 && cut[3] == 40,
		      "... and dlg_cut keeps it within the piece being drawn");
		top_win = 9;
		c[0] = 210, c[1] = 110, c[2] = 20, c[3] = 10;
		check(!dlg_cut(&c[0], &c[1], &c[2], &c[3]) && posts == 1 && posted[0] == WM_REDRAW &&
		      posted[3] == DLGWIN && posted[4] == 210 && posted[6] == 20,
		      "dlg_cut behind another program's window: nothing now, a WM_REDRAW for it asked");
		top_win = DLGWIN;
		c[0] = 210, c[1] = 110, c[2] = 20, c[3] = 10;
		check(dlg_cut(&c[0], &c[1], &c[2], &c[3]) && c[2] == 20, "... in front: all of it");
		dlg_close();
		dlg_name("Font");
		dlg_name(0);
		tidy("dlg_more");
	}

	test_long_fields();
	test_form_loop();
	test_countdown();

	check(dlg_esc(KEY_ESC) && dlg_esc(KEY_UNDO) && !dlg_esc(KEY_RETURN) && !dlg_esc(K('a')) &&
	      !dlg_esc(0x0e08), "dlg_esc: Esc and Undo only");
	check(dlg_undo(KEY_UNDO) && !dlg_undo(KEY_ESC) && !dlg_undo(KEY_CTRLBR), "dlg_undo: Undo only");
	check(dlg_cancel_key(KEY_UNDO, 1) && dlg_cancel_key(KEY_UNDO, 0) && dlg_cancel_key(KEY_ESC, 0) &&
	      dlg_cancel_key(KEY_CTRLBR, 0) && !dlg_cancel_key(KEY_ESC, 1) && !dlg_cancel_key(KEY_CTRLBR, 1) &&
	      !dlg_cancel_key(KEY_RETURN, 0), "dlg_cancel_key: Undo always, Esc where no field has the cursor");

		/* pen_nearest on a TT's 16 */
	check(pen_nearest(1, 16, 0, 0, 900, 1) == 4, "pen_nearest: blue is pen 4");
	check(pen_nearest(1, 16, 900, 450, 0, 0) == 10 || pen_nearest(1, 16, 900, 450, 0, 0) == 2,
	      "pen_nearest: orange, any pen: the nearest");
	check(pen_nearest(1, 16, 1000, 1000, 500, 1) != 14 && pen_nearest(1, 16, 1000, 1000, 500, 1) != 6,
	      "pen_nearest: pale yellow for text: not a pale pen");
	check(pen_nearest(1, 16, 1000, 1000, 500, 0) == 14, "pen_nearest: pale yellow, not for text: pen 14");
	check(pen_nearest(1, 2, 1000, 0, 0, 1) == 1, "pen_nearest: two pens, text: black");
	check(pen_nearest(1, 256, 0, 0, 1000, 1) == 4, "pen_nearest: 256 pens: only the first 16");
	/* a window's button (dlg_win_button): taken only on a press let go over it */
	setup();
	fake_mb = 0, fake_watch = 1, watches = 0;
	check(!dlg_win_button(tree, OK) && !watches, "dlg_win_button: the button already up: nothing (a selector's click)");
	fake_mb = 1;
	check(dlg_win_button(tree, OK) && watches == 1 && !(tree[OK].ob_state & SELECTED),
	      "dlg_win_button: pressed and let go over it: taken, SELECTED off again");
	fake_watch = 0;
	check(!dlg_win_button(tree, OK), "dlg_win_button: let go elsewhere: nothing");
	fake_watch = 1;
	tree[OK].ob_state |= DISABLED;
	check(!dlg_win_button(tree, OK), "dlg_win_button: a disabled button: nothing");
	tree[OK].ob_state &= ~DISABLED;
	check(!dlg_win_button(tree, TITLE) && !dlg_win_button(tree, -1), "dlg_win_button: not an EXIT object: nothing");
	fake_mb = 0;
printf("%d checks, %d failed\n", checks, failed);
	return failed != 0;
}
