/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * gem.c - minimal AES/VDI bindings.
 * From Claude ST (whomper/ClaudeST), extended for EMail's dialogs, ECal's
 * accessory and iconify, EContact's clipboard and EFTP's VDI cache.
 */
#define GEM_NO_EMU	/* (evnt_multi_ is this file's own: gem_emu.c wraps it for the apps) */
#include "tos.h"
#include "gem.h"

/* ---------------- AES ---------------- */

static short control[5];
static short global[15];
static short aintin[16];
static short aintout[7];
static void *addrin[3];
static void *addrout[1];

static void *aespb[6] = { control, global, aintin, aintout, addrin, addrout };

static short aes_raw(short op, short nin, short nout, short nain, short naout)
{
	control[0] = op;
	control[1] = nin;
	control[2] = nout;
	control[3] = nain;
	control[4] = naout;
	__asm__ volatile("move.l %0,%%d1\n\tmove.w #200,%%d0\n\ttrap #2"
		: : "r"((long)aespb) : "d0", "d1", "d2", "a0", "a1", "a2", "memory", "cc");
	return aintout[0];
}

/* How long the program holds the machine between its event calls
   (evnt_*): the time the program in front, or for an accessory every
   other program, can't run (guideline 2.2), and what the user waits for
   (the guidelines' Speed).
   In every build (decided 26 Oct 2026) the four longest stretches are kept,
   each with what started it: the app's aes_profile_tag since the event, or
   else the event (a key, a click, WM_REDRAW...). aes_slowest() gives them
   as one line for the app's log, so the machine the user has says where it
   waits, not only the emulator.
   Built with -DAES_PROFILE (or -DAES_PROFILE=ms), each stretch of
   AES_PROFILE ms or more (50 when no number is given) also goes to the
   emulator's console (NatFeats) as "AESGAP <ms> ms <tag>" (the tag the
   app set since the event, else the event's); tests/aesgap.py reads them.
   Under plain TOS the AES hands the processor to the other programs in
   calls that do no work of their own (appl_write, appl_find, graf_mkstate,
   wind_update: EContact saw ECal's whole turn of 160 ms run inside its
   graf_mkstate, 21 Oct 2026). The time inside those calls, 5 ms or more a
   call, isn't ours: it is left out of the stretch and, when it reaches
   AES_PROFILE, goes out as "AESOTHER <ms> ms <tag>".
   The first stretch, from appl_init to the first event call (the start,
   the guidelines' Speed), goes out as "AESSTART <ms> ms" whatever its
   length, and is no AESGAP (tests/speed reads it). Only a profiled build
   times it: elsewhere the clock is first read after the first event, so an
   accessory's start costs nothing more. */
#include <stdio.h>
#if defined(AES_PROFILE) && AES_PROFILE < 2
#undef AES_PROFILE
#define AES_PROFILE 50
#endif
#define SLOW_KEPT 4
static const char *gap_tag = "start";
static u32 gap_from, gap_max, other;
static int starting, tagged;
static char ev_tag[20];
static struct {
	u32 ms;
	char tag[24];
} slow[SLOW_KEPT];

void aes_profile_tag(const char *tag)
{
	gap_tag = tag;
	tagged = 1;
}

unsigned long aes_profile_max(void)
{
	return gap_max;
}

static void keep_slow(u32 g, const char *tag)
{
	short i, j = 0;
	for (i = 1; i < SLOW_KEPT; i++)
		if (slow[i].ms < slow[j].ms)
			j = i;
	if (g <= slow[j].ms)
		return;
	slow[j].ms = g;
	for (i = 0; tag[i] && i < (short)sizeof(slow[j].tag) - 1; i++)
		slow[j].tag[i] = tag[i];
	slow[j].tag[i] = 0;
}

const char *aes_slowest(void)
{
	static char b[4 * 40];
	short i, k, n = 0, done[SLOW_KEPT] = { 0 };
	b[0] = 0;
	for (k = 0; k < SLOW_KEPT; k++) {
		short best = -1;
		for (i = 0; i < SLOW_KEPT; i++)
			if (!done[i] && slow[i].ms && (best < 0 || slow[i].ms > slow[best].ms))
				best = i;
		if (best < 0)
			break;
		done[best] = 1;
		n += snprintf(b + n, sizeof(b) - n, "%s%lu ms (%s)", n ? ", " : "",
			      (unsigned long)slow[best].ms, slow[best].tag);
		if (n >= (short)sizeof(b))
			break;
	}
	return b;
}

/* what an event call returned, as the tag of the stretch it starts */
static void event_tag(short op)
{
	static const struct {
		short type;
		const char *name;
	} names[] = {
		{ 10, "MN_SELECTED" }, { 20, "WM_REDRAW" }, { 21, "WM_TOPPED" }, { 22, "WM_CLOSED" },
		{ 23, "WM_FULLED" }, { 24, "WM_ARROWED" }, { 25, "WM_HSLID" }, { 26, "WM_VSLID" },
		{ 27, "WM_SIZED" }, { 28, "WM_MOVED" }, { 40, "AC_OPEN" }, { 41, "AC_CLOSE" },
	};
	short which = op == 25 ? aintout[0] : op == 20 ? MU_KEYBD : op == 21 ? MU_BUTTON :
		      op == 23 ? MU_MESAG : MU_TIMER, i;
	if ((which & MU_MESAG) && addrin[0]) {
		short t = ((short *)addrin[0])[0];
		for (i = 0; i < (short)(sizeof(names) / sizeof(names[0])); i++)
			if (names[i].type == t)
				break;
		if (i < (short)(sizeof(names) / sizeof(names[0])))
			snprintf(ev_tag, sizeof(ev_tag), "%s", names[i].name);
		else
			snprintf(ev_tag, sizeof(ev_tag), "message %d", t);
	} else if (which & MU_KEYBD)
		snprintf(ev_tag, sizeof(ev_tag), "key %04x", (unsigned short)(op == 25 ? aintout[5] : aintout[0]));
	else if (which & MU_BUTTON)
		snprintf(ev_tag, sizeof(ev_tag), "click");
	else
		snprintf(ev_tag, sizeof(ev_tag), "timer");
}

/* conn.c's, where a program links it: the log's file closed in the event
   wait, a second after a line at most (conn.c, log_write's note) */
extern void conn_log_idle(void) __attribute__((weak));
extern void conn_log_flush(void) __attribute__((weak));
extern short _is_acc;		/* crt0.S */

static short aes(short op, short nin, short nout, short nain, short naout)
{
	short r;
	int ev = op >= 20 && op <= 25;		/* evnt_keybd ... evnt_multi */
	int idle = op == 12 || op == 13 || op == 79 || op == 107;	/* no work of ours */
	u32 t0 = 0;
	if (ev && conn_log_idle)
		conn_log_idle();
	/* an accessory's files belong to the program in front, which may end
	   while we wait: no log file left open across an event call there
	   (2.2), only a program keeps it a second */
	if (ev && _is_acc && conn_log_flush)
		conn_log_flush();
	if (ev && gap_from && starting) {
#ifdef AES_PROFILE
		u32 g = tos_ms() - gap_from;
		char b[48];
		g = g > other ? g - other : 0;
		snprintf(b, sizeof(b), "AESSTART %lu ms\n", (unsigned long)g);
		nf_debug(b);
#endif
		starting = 0;
	} else if (ev && gap_from) {
		u32 g = tos_ms() - gap_from;
		g = g > other ? g - other : 0;
		if (g > gap_max)
			gap_max = g;
		/* the app's tag when it set one since the event, else the event's
		   own: a tag left from background work is not this stretch's */
		const char *tag = tagged ? gap_tag : ev_tag;
		keep_slow(g, tag);
#ifdef AES_PROFILE
		{
			char b[96];
			if (g >= AES_PROFILE) {
				snprintf(b, sizeof(b), "AESGAP %lu ms %s\n", (unsigned long)g, tag);
				nf_debug(b);
			}
			if (other >= AES_PROFILE) {
				snprintf(b, sizeof(b), "AESOTHER %lu ms %s\n", (unsigned long)other, tag);
				nf_debug(b);
			}
		}
#endif
	}
	if (idle && gap_from)
		t0 = tos_ms();
	r = aes_raw(op, nin, nout, nain, naout);
	if (t0) {
		u32 d = tos_ms() - t0;
		if (d >= 5)
			other += d;
	}
#ifdef AES_PROFILE
	if (op == 10 && !gap_from) {
		gap_from = tos_ms();
		other = 0;
		starting = 1;
	}
#endif
	if (ev) {
		gap_from = tos_ms();
		other = 0;
		starting = 0;
		tagged = 0;
		event_tag(op);
	}
	return r;
}

short appl_init(void) { return aes(10, 0, 1, 0, 0); }
static void kq_off(void);

short appl_exit(void)
{
	kq_off();
	if (conn_log_flush)
		conn_log_flush();	/* (the log's file closed: on the disk whole) */
	return aes(19, 0, 1, 0, 0);
}

short graf_handle(short *wchar, short *hchar, short *wbox, short *hbox)
{
	short r = aes(77, 0, 5, 0, 0);
	*wchar = aintout[1];
	*hchar = aintout[2];
	*wbox = aintout[3];
	*hbox = aintout[4];
	return r;
}

short graf_mouse(short num, void *form)
{
	aintin[0] = num;
	addrin[0] = form;
	return aes(78, 1, 1, 1, 0);
}

short graf_mkstate(short *mx, short *my, short *mb, short *ks)
{
	short r = aes(79, 0, 5, 0, 0);
	*mx = aintout[1];
	*my = aintout[2];
	*mb = aintout[3];
	*ks = aintout[4];
	return r;
}

/* drag a rubber box from x,y; its size when the button is released */
short graf_rubberbox(short x, short y, short minw, short minh, short *w, short *h)
{
	short r;
	aintin[0] = x;
	aintin[1] = y;
	aintin[2] = minw;
	aintin[3] = minh;
	r = aes(70, 4, 3, 0, 0);
	*w = aintout[1];
	*h = aintout[2];
	return r;
}

/* drag a w x h box from x,y within the bounds bx,by,bw,bh while the
   button is held (the AES draws its outline); where it was let go */
short graf_dragbox(short w, short h, short x, short y, short bx, short by, short bw, short bh,
		   short *nx, short *ny)
{
	short r;
	aintin[0] = w;
	aintin[1] = h;
	aintin[2] = x;
	aintin[3] = y;
	aintin[4] = bx;
	aintin[5] = by;
	aintin[6] = bw;
	aintin[7] = bh;
	r = aes(71, 8, 3, 0, 0);
	*nx = aintout[1];
	*ny = aintout[2];
	return r;
}

/* rectangle for MU_M1: leave=0 waits for entering it, 1 for leaving */
static short m1[5];

void evnt_set_m1(short leave, short x, short y, short w, short h)
{
	m1[0] = leave;
	m1[1] = x;
	m1[2] = y;
	m1[3] = w;
	m1[4] = h;
}

short menu_bar(OBJECT *tree, short show)
{
	aintin[0] = show;
	addrin[0] = tree;
	return aes(30, 1, 1, 1, 0);
}

short menu_tnormal(OBJECT *tree, short title, short normal)
{
	aintin[0] = title;
	aintin[1] = normal;
	addrin[0] = tree;
	return aes(33, 2, 1, 1, 0);
}

short menu_register(short apid, const char *name)
{
	aintin[0] = apid;
	addrin[0] = (void *)name;
	return aes(35, 1, 1, 1, 0);
}

short rsrc_obfix(OBJECT *tree, short obj)
{
	aintin[0] = obj;
	addrin[0] = tree;
	return aes(114, 1, 1, 1, 0);
}

/* what rsrc_obfix makes of a place or a size: characters in the low
   byte, pixels in the high one (above 128 back from it) */
static short obfix(short v, short unit)
{
	short off = (short)(((unsigned short)v >> 8) & 0xff);
	if (off > 128)
		off -= 256;
	return (short)((v & 0xff) * unit + off);
}

/* rsrc_obfix for objects 0 to n - 1, done here: an AES call an object
   cost TOS 1.04 1.4 ms, 210 ms of EFTP's Settings on an ST (26 Oct 2026) */
void rsrc_obfix_all(OBJECT *tree, short n)
{
	static short wc, hc;
	short i, d;
	if (!wc)
		graf_handle(&wc, &hc, &d, &d);
	for (i = 0; i < n; i++) {
		tree[i].ob_x = obfix(tree[i].ob_x, wc);
		tree[i].ob_y = obfix(tree[i].ob_y, hc);
		tree[i].ob_width = obfix(tree[i].ob_width, wc);
		tree[i].ob_height = obfix(tree[i].ob_height, hc);
	}
}

/* a window's border x moved so its work area starts on a multiple of 8
   across (the guidelines' Speed: text on a byte), the nearest one, for
   wind_create/wind_open and WM_MOVED/WM_SIZED */
short wind_x8(short kind, short x, short y, short w, short h)
{
	short wx, wy, ww, wh;
	short d;
	wind_calc(WC_WORK, kind, x, y, w, h, &wx, &wy, &ww, &wh);
	d = ((wx + 4) & ~7) - wx;
	if (x + d < 0)
		d += 8;			/* not off the screen's left edge */
	return x + d;
}

short wind_find(short x, short y)
{
	aintin[0] = x;
	aintin[1] = y;
	return aes(106, 2, 1, 0, 0);
}

short appl_find(const char *name)
{
	addrin[0] = (void *)name;
	return aes(13, 0, 1, 1, 0);
}

/* the AES's programs one at a time (AES 4.0, MagiC: appl_getinfo(4)'s
   third answer says so): mode 0 the first, 1 the next; 0 when no more */
short appl_search(short mode, char *name, short *type, short *id)
{
	short r;
	aintin[0] = mode;
	addrin[0] = name;
	r = aes(18, 1, 3, 1, 0);
	*type = aintout[1];
	*id = aintout[2];
	return r;
}

short appl_write(short id, short len, const void *buf)
{
	aintin[0] = id;
	aintin[1] = len;
	addrin[0] = (void *)buf;
	return aes(12, 2, 1, 1, 0);
}

short appl_id(void)
{
	return global[2];
}

short form_do(OBJECT *tree, short start)
{
	aintin[0] = start;
	addrin[0] = tree;
	return aes(50, 1, 1, 1, 0);
}

short form_keybd(OBJECT *tree, short obj, short next, short ch, short *onext, short *och)
{
	short r;
	aintin[0] = obj;
	aintin[1] = ch;
	aintin[2] = next;
	addrin[0] = tree;
	r = aes(55, 3, 3, 1, 0);
	*onext = aintout[1];
	*och = aintout[2];
	return r;
}

short form_button(OBJECT *tree, short obj, short clicks, short *onext)
{
	short r;
	aintin[0] = obj;
	aintin[1] = clicks;
	addrin[0] = tree;
	r = aes(56, 2, 2, 1, 0);
	*onext = aintout[1];
	return r;
}

short objc_edit(OBJECT *tree, short obj, short ch, short *idx, short kind)
{
	short r;
	aintin[0] = obj;
	aintin[1] = ch;
	aintin[2] = *idx;
	aintin[3] = kind;
	addrin[0] = tree;
	r = aes(46, 4, 2, 1, 0);
	*idx = aintout[1];
	return r;
}

short form_center(OBJECT *tree, short *x, short *y, short *w, short *h)
{
	short r;
	addrin[0] = tree;
	r = aes(54, 0, 5, 1, 0);
	*x = aintout[1];
	*y = aintout[2];
	*w = aintout[3];
	*h = aintout[4];
	return r;
}

short objc_find(OBJECT *tree, short start, short depth, short x, short y)
{
	aintin[0] = start;
	aintin[1] = depth;
	aintin[2] = x;
	aintin[3] = y;
	addrin[0] = tree;
	return aes(43, 4, 1, 1, 0);
}

short objc_offset(OBJECT *tree, short obj, short *x, short *y)
{
	short r;
	aintin[0] = obj;
	addrin[0] = tree;
	r = aes(44, 1, 3, 1, 0);
	*x = aintout[1];
	*y = aintout[2];
	return r;
}

short menu_icheck(OBJECT *tree, short item, short check)
{
	aintin[0] = item;
	aintin[1] = check;
	addrin[0] = tree;
	return aes(31, 2, 1, 1, 0);
}

short menu_ienable(OBJECT *tree, short item, short enable)
{
	aintin[0] = item;
	aintin[1] = enable;
	addrin[0] = tree;
	return aes(32, 2, 1, 1, 0);
}

/* a button the program draws itself, held: shown in instate while the
   mouse is over it, outstate when not, until the button comes up; 1 let
   go over it (the guidelines' 5.8: done on release, as GEM's own buttons
   in a dialog) */
short graf_watchbox(OBJECT *tree, short obj, short instate, short outstate)
{
	aintin[0] = 0;
	aintin[1] = obj;
	aintin[2] = instate;
	aintin[3] = outstate;
	addrin[0] = tree;
	return aes(75, 4, 1, 1, 0);
}

/* the double click's speed, 0 (slow) to 4 (fast), the desktop's own;
   setit 1 sets it to rate */
short evnt_dclick(short rate, short setit)
{
	aintin[0] = rate;
	aintin[1] = setit;
	return aes(26, 2, 1, 0, 0);
}

short evnt_timer_(unsigned long ms)
{
	aintin[0] = (short)(ms & 0xffff);
	aintin[1] = (short)(ms >> 16);
	return aes(24, 2, 1, 0, 0);
}

/* asked only where the AES has it (AES 4.0 and later, the ?AGI cookie,
   MagiC): TOS 4.04's AES 3.40 answers with "Illegal AES function call"
   (EMail, 28 Oct 2026). 0 elsewhere, as for a question it can't answer */
short appl_getinfo(short type, short *o1, short *o2, short *o3, short *o4)
{
	short r;
	*o1 = *o2 = *o3 = *o4 = 0;
	if (global[0] < 0x0400 && !get_cookie(0x3F414749L) && !get_cookie(0x4D616758L))	/* ?AGI, MagX */
		return 0;
	aintin[0] = type;
	r = aes(130, 1, 5, 0, 0);
	*o1 = aintout[1];
	*o2 = aintout[2];
	*o3 = aintout[3];
	*o4 = aintout[4];
	return r;
}

/* the clipboard: its folder (SCRAP.TXT goes in it) */
short scrp_read(char *path)
{
	addrin[0] = path;
	return aes(80, 0, 1, 1, 0);
}

short scrp_write(const char *path)
{
	addrin[0] = (void *)path;
	return aes(81, 0, 1, 1, 0);
}

short shel_write(short mode, short wisgr, short wiscr, const void *cmd, const void *tail)
{
	aintin[0] = mode;
	aintin[1] = wisgr;
	aintin[2] = wiscr;
	addrin[0] = (void *)cmd;
	addrin[1] = (void *)tail;
	return aes(121, 3, 1, 2, 0);
}

short shel_read(char *cmd, char *tail)
{
	addrin[0] = cmd;
	addrin[1] = tail;
	return aes(120, 0, 1, 2, 0);
}

/* the program's own folder, X:\PATH\ with its backslash, from the command the AES
   started it with (shel_read), where its own files are. Not the current
   folder: a program started by another one with shel_write gets the
   desktop's on TOS 1.04 and 4.04, whatever folder the caller set (EMail
   starting EWeb, which then missed its fonts: a report of 28 Oct 2026; EmuTOS
   and the multitasking AESes do set it). A command without a folder (a
   name alone, the desktop starting it from its own window, which makes
   that folder current) gives the current folder. For a program only: an
   accessory's command is the program's in front */
const char *app_dir(void)
{
	static char dir[256];
	static char cmd[256], tail[256];
	short i, end = -1, drv;
	cmd[0] = 0;
	if (shel_read(cmd, tail) == 0)
		cmd[0] = 0;
	cmd[sizeof(cmd) - 1] = 0;
	for (i = 0; cmd[i]; i++)
		if (cmd[i] == '\\' || cmd[i] == ':')
			end = i;
	if (end > 1 && cmd[end] == '\\' && cmd[1] == ':') {
		for (i = 0; i <= end; i++)	/* the command's own X:\...\ */
			dir[i] = cmd[i];
		dir[i] = 0;
		return dir;
	}
	/* no drive and folder of its own: the current ones */
	drv = (short)Dgetdrv();
	dir[0] = (char)('A' + drv);
	dir[1] = ':';
	if (Dgetpath(dir + 2, drv + 1) < 0)
		dir[2] = 0;
	for (i = 2; dir[i] && i < (short)sizeof(dir) - 2; i++)
		;
	if (i == 2 || dir[i - 1] != '\\') {
		dir[i++] = '\\';
		dir[i] = 0;
	}
	return dir;
}

/* the AES's environment: *value points after "NAME=" (name given with
   its '='), or is 0 where it isn't set */
short shel_envrn(char **value, const char *name)
{
	*value = 0;
	addrin[0] = (void *)value;
	addrin[1] = (void *)name;
	return aes(125, 0, 1, 2, 0);
}

short aes_version(void)
{
	return global[0];
}

/* global[1], ap_count: 1 on TOS and EmuTOS, -1 where the AES runs several
   programs at once (MultiTOS, MagiC, N.AES, XaAES, MyAES) */
short aes_count(void)
{
	return global[1];
}

/* an AES that runs several programs at once: ap_count -1, or the MagX or MiNT cookie where a version of the AES
   (MagiC's) reports something else in ap_count: evnt_multi_'s double click needs it (EFTP, 9 Nov) */
static int aes_multi(void)
{
	static short k = -1;		/* worked out once: the cookies don't change while the program runs, and a cookie walk is a Supexec call */
	if (k < 0)
		k = aes_count() < 0 || get_cookie(0x4D616758L) || get_cookie(0x4D694E54L);	/* MagX, MiNT */
	return k;
}

/* set by dialog.c while a dialog in a window holds the screen (wind_update): the file selector is then the AES's
   own window, dragged by the user, and with the screen held nobody gave back what it uncovered (a tester's V4SA,
   EUpdate's "Where its files go", 19 Nov 2026). 0: nothing held */
int (*gem_screen_held)(void);

/* the GEM file selector; the titled version needs AES 1.4 (TOS 1.04). The screen let go while it is up where a
   dialog window holds it (gem_screen_held) */
short fsel_exinput(char *path, char *name, short *button, const char *title)
{
	short r;
	int held = gem_screen_held && gem_screen_held();
	if (held)
		wind_update(END_UPDATE);
	addrin[0] = path;
	addrin[1] = name;
	if (aes_version() >= 0x0104) {
		addrin[2] = (void *)title;
		r = aes(91, 0, 2, 3, 0);
	} else {
		r = aes(90, 0, 2, 2, 0);
	}
	*button = aintout[1];
	if (held)
		wind_update(BEG_UPDATE);
	return r;
}

short rsrc_load(const char *name)
{
	addrin[0] = (void *)name;
	return aes(110, 0, 1, 1, 0);
}

OBJECT *rsrc_tree(short index)
{
	aintin[0] = 0;		/* R_TREE */
	aintin[1] = index;
	aes(112, 2, 1, 0, 1);
	return (OBJECT *)addrout[0];
}

short objc_draw(OBJECT *tree, short start, short depth, short x, short y, short w, short h)
{
	aintin[0] = start;
	aintin[1] = depth;
	aintin[2] = x;
	aintin[3] = y;
	aintin[4] = w;
	aintin[5] = h;
	addrin[0] = tree;
	return aes(42, 6, 1, 1, 0);
}

/* an object's state set and drawn: where only SELECTED changes on a
   flat object, the AES inverts it in place rather than drawing it */
short objc_change(OBJECT *tree, short obj, short x, short y, short w, short h, short state, short redraw)
{
	aintin[0] = obj;
	aintin[1] = 0;
	aintin[2] = x;
	aintin[3] = y;
	aintin[4] = w;
	aintin[5] = h;
	aintin[6] = state;
	aintin[7] = redraw;
	addrin[0] = tree;
	return aes(47, 8, 1, 1, 0);
}

short form_alert(short def, const char *str)
{
	aintin[0] = def;
	addrin[0] = (void *)str;
	return aes(52, 1, 1, 1, 0);
}

short form_dial(short flag, short x, short y, short w, short h)
{
	short i;
	aintin[0] = flag;
	for (i = 0; i < 2; i++) {
		aintin[1 + i * 4] = x;
		aintin[2 + i * 4] = y;
		aintin[3 + i * 4] = w;
		aintin[4 + i * 4] = h;
	}
	return aes(51, 9, 1, 0, 0);
}

short wind_create(short kind, short x, short y, short w, short h)
{
	aintin[0] = kind;
	aintin[1] = x;
	aintin[2] = y;
	aintin[3] = w;
	aintin[4] = h;
	return aes(100, 5, 1, 0, 0);
}

short wind_open(short h, short x, short y, short w, short ht)
{
	aintin[0] = h;
	aintin[1] = x;
	aintin[2] = y;
	aintin[3] = w;
	aintin[4] = ht;
	return aes(101, 5, 1, 0, 0);
}

short wind_close(short h)
{
	aintin[0] = h;
	return aes(102, 1, 1, 0, 0);
}

short wind_delete(short h)
{
	aintin[0] = h;
	return aes(103, 1, 1, 0, 0);
}

short wind_get(short h, short field, short *a, short *b, short *c, short *d)
{
	short r;
	aintin[0] = h;
	aintin[1] = field;
	r = aes(104, 2, 5, 0, 0);
	*a = aintout[1];
	*b = aintout[2];
	*c = aintout[3];
	*d = aintout[4];
	return r;
}

short wind_set(short h, short field, short a, short b, short c, short d)
{
	aintin[0] = h;
	aintin[1] = field;
	aintin[2] = a;
	aintin[3] = b;
	aintin[4] = c;
	aintin[5] = d;
	return aes(105, 6, 1, 0, 0);
}

/* the AES keeps the pointer, so s must stay valid while the window lives */
short wind_set_str(short h, short field, const char *s)
{
	u32 p = (u32)s;
	return wind_set(h, field, (short)(p >> 16), (short)(p & 0xffff), 0, 0);
}

short wind_update(short mode)
{
	aintin[0] = mode;
	return aes(107, 1, 1, 0, 0);
}

short wind_calc(short type, short kind, short x, short y, short w, short h,
		short *ox, short *oy, short *ow, short *oh)
{
	short r;
	aintin[0] = type;
	aintin[1] = kind;
	aintin[2] = x;
	aintin[3] = y;
	aintin[4] = w;
	aintin[5] = h;
	r = aes(108, 6, 5, 0, 0);
	*ox = aintout[1];
	*oy = aintout[2];
	*ow = aintout[3];
	*oh = aintout[4];
	return r;
}

/* The AES sends a click on a window's arrow or on its slider's track
   twice: a second WM_ARROWED, the same, comes as the next event, the
   button let go, so the window moved two pages a click. TOS 4.04 (a real
   Falcon) does it every click; TOS 1.04 now and then, when the program
   draws between the messages (ClaudeST: 1 click in 6 to 12 on an ST).
   It is dropped here: the very next event of a call that can return
   messages, the same as the last one delivered, the button up, within
   40 ms of the call (common/tests/arrowed). A held button's repeats come
   with it down and are kept. Not on MagiC or MiNT, nor on EmuTOS, which
   do otherwise */
static short arr_win = -1, arr_what;

/* A multitasking AES (XaAES, in the hub's rig, 4 Nov 2026) holds a double
   click's presses back and hands the pair to no one who asked for one click
   (EFTP's lists on a CT63 under MiNT: not even the first press selected).
   Programs ask for one click, 0x101 (TOS 4's way of waiting for a press at
   once); there the AES is asked for two, 0x102 as the accessories ask under
   TOS, and a pair it counted as two is left for click.c's press_double in
   aes_double. TOS is asked as before. */
short aes_double;
static unsigned long os_magic;

static void sup_magic(void)
{
	const unsigned char *os;
	__asm__ volatile("move.l 0x4f2.w,%0" : "=a"(os));	/* _sysbase */
	os_magic = *(const unsigned long *)(os + 0x2c);
}

/* EmuTOS, by the magic its OS header carries ('ETOS'): looked at once */
static int is_emutos(void)
{
	static short e = -1;
	if (e < 0) {
		Supexec(sup_magic);
		e = os_magic == 0x45544F53L;
	}
	return e;
}

static int arrow_echoes(void)
{
	static short k = -1;
	if (k < 0)
		k = global[0] < 0x0400 && !is_emutos()
		    && !get_cookie(0x4D616758L) && !get_cookie(0x4D694E54L);	/* MagX, MiNT */
	return k;
}

/* Keys typed while the program is busy (key_ctrl, key_shift in gem.h). TOS's
   AES reads a key from the BIOS keyboard buffer when the program next
   calls it, and gives kstate as it is then: a Shift+^N typed during a
   long draw comes as 0x310E with kstate 0, the same as ^N (Hatari, TOS
   1.04: tests/busykeys). With conterm's bit 3 set (0x484) every entry
   in the BIOS buffer carries the shift state of the moment it was typed
   in its top byte, and the AES doesn't mind. So the first call of
   evnt_multi_ (or key_state_init) sets the bit and notes where the
   buffer's end is; when the AES gives a key, the entries written since are
   added to a list (the AES moves the keys out of the BIOS buffer into its
   own queue at once, the entries stay where they were written), the key is
   looked for in it, and the state it was typed with goes into kstate:
   every shortcut test is right with no change in the app. The ones that
   waited before it in the list were taken by someone else (a form_do)
   and go. appl_exit puts the bit back if it was off. Not under MagiC or
   MiNT, whose AES takes the keys as they are typed, and not under EmuTOS:
   ECal's speed rig lost its mouse there with the bit set (10 Nov 2026; the
   same build on real TOS 4.04 with NVDI is the same with it and without),
   so EmuTOS keeps the keys as it gives them. */
static unsigned char kq_old;
static short kq_state = -1;		/* -1 not looked at, 0 off, 1 on */
static short kq_last;			/* the BIOS buffer's write place when the list was last brought up to date */
static IOREC *kq_io;
#define KQ_MAX 32
static struct {
	unsigned char shift;
	short key;
} kq[KQ_MAX];
static short kq_n;

static void sup_kq_on(void)
{
	unsigned char v;
	__asm__ volatile("move.b 0x484.w,%0" : "=d"(v));
	kq_old = v;
#ifdef __mcoldfire__	/* (no or.b or and.b to memory on a ColdFire) */
	__asm__ volatile("move.b 0x484.w,%%d0\n\tor.l #8,%%d0\n\tmove.b %%d0,0x484.w" : : : "d0", "cc", "memory");
#else
	__asm__ volatile("or.b #8,0x484.w" : : : "cc", "memory");
#endif
}

static void sup_kq_off(void)
{
	if (!(kq_old & 8))
#ifdef __mcoldfire__
		__asm__ volatile("move.b 0x484.w,%%d0\n\tand.l #0xf7,%%d0\n\tmove.b %%d0,0x484.w" : : : "d0", "cc", "memory");
#else
		__asm__ volatile("and.b #0xf7,0x484.w" : : : "cc", "memory");
#endif
}

static void kq_off(void)
{
	if (kq_state == 1) {
		Supexec(sup_kq_off);
		kq_state = 0;
	}
}

/* the shift state on from here, if the AES is TOS's */
static void kq_init(void)
{
	kq_state = 0;
	kq_n = 0;
	if (global[0] < 0x0400 && !is_emutos() && !get_cookie(0x4D616758L) && !get_cookie(0x4D694E54L)) {	/* MagX, MiNT */
		kq_io = Iorec(1);
		if (kq_io && kq_io->ibufsiz >= 8) {
			Supexec(sup_kq_on);
			kq_last = kq_io->ibuftl;
			kq_state = 1;
		}
	}
}

/* the keys written to the BIOS buffer since the last time, with their shift state, added to the list */
static void kq_note(void)
{
	short tl = kq_io->ibuftl;
	while (kq_last != tl) {
		const unsigned char *p;
		kq_last = (short)(kq_last + 4);
		if (kq_last >= kq_io->ibufsiz)
			kq_last = 0;
		p = (const unsigned char *)kq_io->ibuf + kq_last;
		if (kq_n == KQ_MAX) {		/* full: the oldest goes */
			short i;
			for (i = 1; i < KQ_MAX; i++)
				kq[i - 1] = kq[i];
			kq_n--;
		}
		kq[kq_n].shift = (unsigned char)(p[0] & 0x0f);
		kq[kq_n].key = (short)(p[1] << 8 | p[3]);
		kq_n++;
	}
}

/* the AES gave a key: kstate gets what was held when it was typed */
static void kq_fix(AEVENT *ev)
{
	short i, j;
	if (kq_state != 1)
		return;
	kq_note();
	for (j = 0; j < kq_n && kq[j].key != ev->kreturn; j++)
		;
	if (j == kq_n)			/* not in it: kstate stays as the AES gave it */
		return;
	ev->kstate |= kq[j].shift;
	for (i = j + 1; i < kq_n; i++)
		kq[i - j - 1] = kq[i];
	kq_n -= j + 1;
}

static short evnt_multi_aes(short flags, short clicks, short mask, short state,
			    unsigned long timer, short *msg, AEVENT *ev);

short evnt_multi_(short flags, short clicks, short mask, short state,
		  unsigned long timer, short *msg, AEVENT *ev)
{
	for (;;) {
		short last = arr_win, which;	/* only the very next event can be its echo */
		u32 t0 = last >= 0 ? tos_ms() : 0;
		/* A wait for the left button's press, asked as 0x101 or as the plain 1, 1, 1 that filepick's, EFTP's
		   and the guidelines' 5.8 window loops ask: XaAES drops a double click whole for either (the hub's
		   rig, 9 Nov 2026). Asked for two as 0x102, the plain 1, 1, 1's state 1 makes it hand back the
		   same press every 10 ms; 0x102 with the state 0 (what the callers of 0x101 ask: mask 3, state 0)
		   gives each press once, with its count. A wait for a release (state 0) keeps its count. */
		short two = aes_multi() && (clicks == 0x101 || (clicks == 1 && mask == 1 && state == 1));
		short st = two && clicks == 1 ? 0 : state;
		if (flags & MU_MESAG)
			arr_win = -1;
		if ((flags & MU_KEYBD) && kq_state < 0)
			kq_init();
		which = evnt_multi_aes(flags, two ? 0x102 : clicks, mask, st, timer, msg, ev);
		if (which & MU_KEYBD)
			kq_fix(ev);
		if (two && (which & MU_BUTTON))
			aes_double = ev->breturn >= 2;
		if (!(which & MU_MESAG) || msg[0] != WM_ARROWED || !arrow_echoes())
			return which;
		if (msg[3] == last && msg[4] == arr_what && !(ev->mbutton & 1) && tos_ms() - t0 < 40) {
			/* the echo: dropped */
			if (which & ~MU_MESAG)
				return ev->which = (short) (which & ~MU_MESAG);
			continue;
		}
		arr_win = msg[3];
		arr_what = msg[4];
		return which;
	}
}

static short evnt_multi_aes(short flags, short clicks, short mask, short state,
			    unsigned long timer, short *msg, AEVENT *ev)
{
	short i;
	aintin[0] = flags;
	aintin[1] = clicks;
	aintin[2] = mask;
	aintin[3] = state;
	for (i = 4; i < 14; i++)
		aintin[i] = 0;
	for (i = 0; i < 5; i++)
		aintin[4 + i] = m1[i];
	aintin[14] = (short)(timer & 0xffff);
	aintin[15] = (short)(timer >> 16);
	addrin[0] = msg;
	aes(25, 16, 7, 1, 0);
	ev->which = aintout[0];
	ev->mx = aintout[1];
	ev->my = aintout[2];
	ev->mbutton = aintout[3];
	ev->kstate = aintout[4];
	ev->kreturn = aintout[5];
	ev->breturn = aintout[6];
	return ev->which;
}

/* ---------------- VDI ---------------- */

static short contrl[12];
static short vintin[128];
static short ptsin[128];
static short vintout[128];
static short ptsout[128];

static void *vdipb[5] = { contrl, vintin, ptsin, vintout, ptsout };

static void vdi(short op, short nptsin, short nintin, short h)
{
	contrl[0] = op;
	contrl[1] = nptsin;
	contrl[3] = nintin;
	contrl[5] = 0;
	contrl[6] = h;
	__asm__ volatile("move.l %0,%%d1\n\tmove.w #115,%%d0\n\ttrap #2"
		: : "r"((long)vdipb) : "d0", "d1", "d2", "a0", "a1", "a2", "memory", "cc");
}

enum { A_WR, A_FINT, A_FSTY, A_FCOL, A_FPER, A_LCOL, A_TCOL, A_TEFF, A_N };
static short attr_h = -1, attr[A_N];

short v_opnvwk_(short phys, short *work_out)
{
	short i;
	for (i = 0; i < 10; i++)
		vintin[i] = 1;
	vintin[10] = 2;		/* raster coordinates */
	attr_h = -1;		/* a new workstation: its attributes are the defaults */
	vdi(100, 0, 11, phys);
	for (i = 0; i < 45; i++)
		work_out[i] = vintout[i];
	for (i = 0; i < 12; i++)
		work_out[45 + i] = ptsout[i];
	return contrl[6];
}

void v_clsvwk(short h) { vdi(101, 0, 0, h); }

/* the mouse as the VDI has it: its buttons in *b, where it is in *x, *y (a
   VDI call, no AES dispatch: TOS 1.04's graf_mkstate took an ST 4.9 ms) */
void vq_mouse(short h, short *b, short *x, short *y)
{
	vdi(124, 0, 0, h);
	*b = vintout[0];
	*x = ptsout[0];
	*y = ptsout[1];
}

void vq_extnd(short h, short owflag, short *work_out)
{
	short i;
	vintin[0] = owflag;
	vdi(102, 0, 1, h);
	for (i = 0; i < 45; i++)
		work_out[i] = vintout[i];
}

/* NVDI's vq_scrninfo (vq_extnd, sub-function 1, mode 2): how pixels are
 * kept, in work_out[0..271] (format, planes, colours, where each colour's
 * bits go, the pen of each VDI colour); 0 when the VDI hasn't got it (TOS
 * and EmuTOS answer as vq_extnd does, with 45 words) */
static short scrninfo_out[272];

short vq_scrninfo(short h, short *work_out)
{
	short i;
	vdipb[3] = scrninfo_out;
	vintin[0] = 2;
	contrl[0] = 102;
	contrl[1] = 0;
	contrl[3] = 1;
	contrl[4] = 0;
	contrl[5] = 1;
	contrl[6] = h;
	__asm__ volatile("move.l %0,%%d1\n\tmove.w #115,%%d0\n\ttrap #2"
		: : "r"((long)vdipb) : "d0", "d1", "d2", "a0", "a1", "a2", "memory", "cc");
	vdipb[3] = vintout;
	if (contrl[4] < 272)
		return 0;
	for (i = 0; i < 272; i++)
		work_out[i] = scrninfo_out[i];
	return 1;
}

void vs_clip(short h, short on, const short *pxy)
{
	vintin[0] = on;
	ptsin[0] = pxy[0];
	ptsin[1] = pxy[1];
	ptsin[2] = pxy[2];
	ptsin[3] = pxy[3];
	vdi(129, 2, 1, h);
}

/* VDI attributes as last set (ECal's draw.c does this; here in the
   bindings, so every caller gets it and none can make it stale): each
   call is a trap, and on an 8 MHz ST setting them again for every piece
   of text cost more than the text. One workstation at a time: another
   handle starts again. */

static void vdi_attr(short h, int which, short v, short op)
{
	if (h != attr_h) {
		short i;
		for (i = 0; i < A_N; i++)
			attr[i] = -32768;
		attr_h = h;
	}
	if (attr[which] == v)
		return;
	attr[which] = v;
	vintin[0] = v;
	vdi(op, 0, 1, h);
}

void vswr_mode(short h, short mode) { vdi_attr(h, A_WR, mode, 32); }
void vsf_interior(short h, short s) { vdi_attr(h, A_FINT, s, 23); }
void vsf_style(short h, short s) { vdi_attr(h, A_FSTY, s, 24); }
void vsf_color(short h, short c) { vdi_attr(h, A_FCOL, c, 25); }
void vsf_perimeter(short h, short on) { vdi_attr(h, A_FPER, on, 104); }
void vsl_color(short h, short c) { vdi_attr(h, A_LCOL, c, 17); }
void vsl_type(short h, short t) { vintin[0] = t; vdi(15, 0, 1, h); }
void vst_color(short h, short c) { vdi_attr(h, A_TCOL, c, 22); }
void vst_effects(short h, short fx) { vdi_attr(h, A_TEFF, fx, 106); }

void vst_alignment(short h, short hor, short ver)
{
	vintin[0] = hor;
	vintin[1] = ver;
	vdi(39, 0, 2, h);
}

void vst_height(short h, short height, short *cw_, short *ch_)
{
	ptsin[0] = 0;
	ptsin[1] = height;
	vdi(12, 1, 0, h);
	*cw_ = ptsout[2];
	*ch_ = ptsout[3];
}

/* the fill's interior, colour, style, writing mode and perimeter */
void vqf_attributes(short h, short *a)
{
	short i;
	vdi(37, 0, 0, h);
	for (i = 0; i < 5; i++)
		a[i] = vintout[i];
}

void vqt_attributes(short h, short *a)
{
	short i;
	vdi(38, 0, 0, h);
	for (i = 0; i < 6; i++)
		a[i] = vintout[i];
	for (i = 0; i < 4; i++)
		a[6 + i] = ptsout[i];
}

void vs_color(short h, short index, const short *rgb)
{
	vintin[0] = index;
	vintin[1] = rgb[0];
	vintin[2] = rgb[1];
	vintin[3] = rgb[2];
	vdi(14, 0, 4, h);
}

void vq_color(short h, short index, short *rgb)
{
	vintin[0] = index;
	vintin[1] = 0;		/* the value that was set */
	vdi(26, 0, 2, h);
	rgb[0] = vintout[1];
	rgb[1] = vintout[2];
	rgb[2] = vintout[3];
}

void vr_recfl(short h, const short *pxy)
{
	ptsin[0] = pxy[0];
	ptsin[1] = pxy[1];
	ptsin[2] = pxy[2];
	ptsin[3] = pxy[3];
	vdi(114, 2, 0, h);
}

void v_pline(short h, short n, const short *pxy)
{
	short i;
	for (i = 0; i < n * 2; i++)
		ptsin[i] = pxy[i];
	vdi(6, n, 0, h);
}

void vro_cpyfm(short h, short mode, const short *pxy, MFDB *src, MFDB *dst)
{
	short i;
	vintin[0] = mode;
	for (i = 0; i < 8; i++)
		ptsin[i] = pxy[i];
	contrl[7] = (short)((u32)src >> 16);
	contrl[8] = (short)((u32)src & 0xffff);
	contrl[9] = (short)((u32)dst >> 16);
	contrl[10] = (short)((u32)dst & 0xffff);
	vdi(109, 4, 1, h);
}

void vrt_cpyfm(short h, short mode, const short *pxy, MFDB *src, MFDB *dst, const short *colors)
{
	short i;
	vintin[0] = mode;
	vintin[1] = colors[0];
	vintin[2] = colors[1];
	for (i = 0; i < 8; i++)
		ptsin[i] = pxy[i];
	contrl[7] = (short)((u32)src >> 16);
	contrl[8] = (short)((u32)src & 0xffff);
	contrl[9] = (short)((u32)dst >> 16);
	contrl[10] = (short)((u32)dst & 0xffff);
	vdi(121, 4, 3, h);
}

short vq_gdos(void)
{
	register long r __asm__("d0");
	__asm__ volatile("moveq #-2,%%d0\n\ttrap #2"
		: "=r"(r) : : "d1", "d2", "a0", "a1", "a2", "memory", "cc");
	return (short)r != -2;
}

short vst_load_fonts(short h, short select)
{
	vintin[0] = select;
	vdi(119, 0, 1, h);
	return vintout[0];
}

void vst_unload_fonts(short h, short select)
{
	vintin[0] = select;
	vdi(120, 0, 1, h);
}

short vqt_name(short h, short index, char *name)
{
	short i;
	vintin[0] = index;
	vdi(130, 0, 1, h);
	for (i = 0; i < 32; i++)
		name[i] = (char)vintout[1 + i];
	name[32] = 0;
	return vintout[0];
}

/* NVDI and SpeedoGDOS also say what kind of font it is (intout[34]):
 * 1 bitmap, 2 Speedo, 4 TrueType, 8 Type 1; 0 when the VDI doesn't */
short vqt_font_format(short h, short index)
{
	vintin[0] = index;
	vintin[1] = 0;
	contrl[4] = 0;
	vdi(130, 0, 2, h);
	if (contrl[4] < 35)
		return 0;
	return vintout[34] & 0xff;
}

short vst_font(short h, short id)
{
	vintin[0] = id;
	vdi(21, 0, 1, h);
	return vintout[0];
}

short vst_point(short h, short point, short *cw_, short *ch_)
{
	vintin[0] = point;
	vdi(107, 0, 1, h);
	*cw_ = ptsout[2];
	*ch_ = ptsout[3];
	return vintout[0];
}

short vqt_width(short h, short c)
{
	vintin[0] = c;
	vdi(117, 0, 1, h);
	return ptsout[0];
}

/* how wide n characters draw, the effects in force with them */
short vqt_extent_n(short h, const char *s, short n)
{
	short i;
	if (n > 127)
		n = 127;
	if (n <= 0)
		return 0;
	for (i = 0; i < n; i++)
		vintin[i] = (u8)s[i];
	vdi(116, 0, n, h);
	return ptsout[2] - ptsout[0];
}

/* NVDI 5: a character's index in another mapping (0 the font's own
 * index, 1 the Atari character set, 2 Unicode); -1 when the font hasn't
 * got it or the VDI can't say */
long vqt_char_index(short h, unsigned short c, short from, short to)
{
	vintin[0] = (short)c;
	vintin[1] = from;
	vintin[2] = to;
	contrl[4] = 0;
	vdi(190, 0, 3, h);
	if (contrl[4] < 1 || (unsigned short)vintout[0] == 0xffff)
		return -1;
	return (unsigned short)vintout[0];
}

/* NVDI 4 and later: how text codes are read (0 the font's own index,
 * 1 the Atari character set); the mode now in force, -1 without */
short vst_map_mode(short h, short mode)
{
	vintin[0] = mode;
	contrl[4] = 0;
	vdi(236, 0, 1, h);
	return contrl[4] < 1 ? -1 : vintout[0];
}

/* NVDI 3 and later, SpeedoGDOS 5: the font's names; 0 when the VDI
 * doesn't answer (TOS's, FONTGDOS) or has no such font */
short vqt_xfntinfo(short h, short flags, short id, short index, XFNT_INFO *info)
{
	info->size = sizeof(*info);
	info->format = 0;
	vintin[0] = flags;
	vintin[1] = id;
	vintin[2] = index;
	vintin[3] = (short)((u32)info >> 16);
	vintin[4] = (short)((u32)info & 0xffff);
	contrl[4] = 0;
	vdi(229, 0, 5, h);
	if (contrl[4] < 1 || !vintout[0])
		return 0;
	return vintout[0];
}

/* text given as 16-bit codes (font indices in map mode 0) */
void v_gtext_w(short h, short x, short y, const unsigned short *s, short n)
{
	short i;
	if (n > 127)
		n = 127;
	if (n <= 0)
		return;
	for (i = 0; i < n; i++)
		vintin[i] = (short)s[i];
	ptsin[0] = x;
	ptsin[1] = y;
	vdi(8, 1, n, h);
}

void v_hide_c(short h) { vdi(123, 0, 0, h); }

void v_show_c(short h, short reset)
{
	vintin[0] = reset;
	vdi(122, 0, 1, h);
}

void v_gtext_n(short h, short x, short y, const char *s, short n)
{
	short i;
	if (n > 127)
		n = 127;
	if (n <= 0)
		return;
	for (i = 0; i < n; i++)
		vintin[i] = (u8)s[i];
	ptsin[0] = x;
	ptsin[1] = y;
	vdi(8, 1, n, h);
}

/* ---------------- more VDI (from EHypView) ---------------- */

/* a GDP call (opcode 11) with its sub-function */
static void gdp(short sub, short nptsin, short h)
{
	contrl[0] = 11;
	contrl[1] = nptsin;
	contrl[3] = 0;
	contrl[5] = sub;
	contrl[6] = h;
	__asm__ volatile("move.l %0,%%d1\n\tmove.w #115,%%d0\n\ttrap #2"
		: : "r"((long)vdipb) : "d0", "d1", "d2", "a0", "a1", "a2", "memory", "cc");
}

static void gdp_box(short sub, short h, const short *pxy)
{
	short i;
	for (i = 0; i < 4; i++)
		ptsin[i] = pxy[i];
	gdp(sub, 2, h);
}

void v_bar(short h, const short *pxy) { gdp_box(1, h, pxy); }

/* GDP 10: n characters drawn to a width of len, the room between the
   characters (char_space 1) and the words (word_space 1) made to fit */
void v_justified_n(short h, short x, short y, const char *s, short n, short len, short word_space, short char_space)
{
	short i;
	if (n > 125)
		n = 125;
	if (n <= 0)
		return;
	vintin[0] = word_space;
	vintin[1] = char_space;
	for (i = 0; i < n; i++)
		vintin[2 + i] = (u8)s[i];
	ptsin[0] = x;
	ptsin[1] = y;
	ptsin[2] = len;
	ptsin[3] = 0;
	contrl[0] = 11;
	contrl[1] = 2;
	contrl[3] = n + 2;
	contrl[5] = 10;
	contrl[6] = h;
	__asm__ volatile("move.l %0,%%d1\n\tmove.w #115,%%d0\n\ttrap #2"
		: : "r"((long)vdipb) : "d0", "d1", "d2", "a0", "a1", "a2", "memory", "cc");
}
void v_rbox(short h, const short *pxy) { gdp_box(8, h, pxy); }
void v_rfbox(short h, const short *pxy) { gdp_box(9, h, pxy); }

void vsl_ends(short h, short beg, short end)
{
	vintin[0] = beg;
	vintin[1] = end;
	vdi(108, 0, 2, h);
}

void vr_trnfm(short h, MFDB *src, MFDB *dst)
{
	contrl[7] = (short)((u32)src >> 16);
	contrl[8] = (short)((u32)src & 0xffff);
	contrl[9] = (short)((u32)dst >> 16);
	contrl[10] = (short)((u32)dst & 0xffff);
	vdi(110, 0, 0, h);
}

/* (last in the file: an app that starts calling it moves no other function of gem.o; EContact, 17 Nov 2026) */
/* an app that is busy before its first evnt_multi_ (its start) calls this right after appl_init: the keys typed
   from then on carry their shift state */
void key_state_init(void)
{
	if (kq_state < 0)
		kq_init();
}

/* a physical workstation: a printer or a file driver from ASSIGN.SYS (GDOS/NVDI: 21-30 printers, 31 metafile,
   91 picture files), its 57 words as v_opnvwk's; the handle, 0 when there is none. Drawing on it as on the
   screen, v_updwk prints the page, v_clrwk starts the next, v_clswk ends the job (common/ui/print.c) */
short v_opnwk(const short *work_in, short *work_out)
{
	short i;
	for (i = 0; i < 11; i++)
		vintin[i] = work_in[i];
	attr_h = -1;
	vdi(1, 0, 11, 0);
	for (i = 0; i < 45; i++)
		work_out[i] = vintout[i];
	for (i = 0; i < 12; i++)
		work_out[45 + i] = ptsout[i];
	return contrl[6];
}

void v_clswk(short h) { vdi(2, 0, 0, h); attr_h = -1; }
void v_clrwk(short h) { vdi(3, 0, 0, h); }
void v_updwk(short h) { vdi(4, 0, 0, h); }

/* WDIALOG's print dialog (MagiC, or WDIALOG.PRG in AUTO under TOS; appl_getinfo(7)'s bit 4), and NVDI 5's
   v_opnprn: the printer the user chose opened with their settings (common/ui/print.c). The settings are
   PRN_SETTINGS, whose layout the app reads only through these calls and a few documented fields */
void *pdlg_create(short flags)
{
	addrout[0] = 0;				/* an AES without WDIALOG leaves it */
	aintin[0] = flags;
	aes(200, 1, 0, 0, 1);
	return addrout[0];
}

short pdlg_delete(void *dlg)
{
	addrin[0] = dlg;
	return aes(201, 0, 1, 1, 0);
}

static short pdlg_sub(short sub, void *dlg, void *set)
{
	aintin[0] = sub;
	addrin[0] = dlg;
	addrin[1] = set;
	return aes(205, 1, 1, set ? 2 : 1, 0);
}

void *pdlg_new_settings(void *dlg)
{
	aintin[0] = 5;
	addrin[0] = dlg;
	aes(205, 1, 0, 1, 1);
	return addrout[0];
}

short pdlg_free_settings(void *set) { aintin[0] = 6; addrin[0] = set; return aes(205, 1, 1, 1, 0); }
short pdlg_dflt_settings(void *dlg, void *set) { return pdlg_sub(7, dlg, set); }
short pdlg_validate_settings(void *dlg, void *set) { return pdlg_sub(8, dlg, set); }
short pdlg_use_settings(void *dlg, void *set) { return pdlg_sub(9, dlg, set); }
short pdlg_save_default_settings(void *dlg, void *set) { return pdlg_sub(10, dlg, set); }

short pdlg_do(void *dlg, void *set, const char *name, short options)
{
	aintin[0] = options;
	addrin[0] = dlg;
	addrin[1] = set;
	addrin[2] = (void *)name;
	return aes(207, 1, 1, 3, 0);
}

/* the printer in set, through the physical workstation base (graf_handle's): its handle, 0 if none */
short v_opnprn(short base, void *set, short *work_out)
{
	unsigned char *p = set;
	short i;
	vintin[0] = *(short *)(p + 32);		/* driver_id */
	for (i = 1; i < 10; i++)
		vintin[i] = 1;
	vintin[10] = 2;
	vintin[11] = (short)*(long *)(p + 80);	/* size_id */
	vintin[12] = (short)((u32)(p + 128) >> 16);	/* device: the output's file name */
	vintin[13] = (short)((u32)(p + 128) & 0xffff);
	vintin[14] = (short)((u32)p >> 16);
	vintin[15] = (short)((u32)p & 0xffff);
	attr_h = -1;
	vdi(1, 0, 16, base);
	for (i = 0; i < 45; i++)
		work_out[i] = vintout[i];
	for (i = 0; i < 12; i++)
		work_out[45 + i] = ptsout[i];
	return contrl[6];
}

/* shel_find (AES 124): looks for the file named in path (a buffer of 128
   bytes at least) in the AES's search (the current folder, the program's,
   PATH, the boot drive's root: each AES's own order) and writes the full
   name found back into it; 0 where it isn't found. Last in the file, so
   nothing before it moves */
short shel_find(char *path)
{
	addrin[0] = path;
	return aes(124, 0, 1, 1, 0);
}

/* a program that doesn't link gem_emu.o still links (EmuTOS's repeats then not
   dropped): gem_emu.c's evnt_multi_emu, where linked, takes the place of this
   alias. A symbol only: no code here moves */
short evnt_multi_emu(short flags, short clicks, short mask, short state,
		     unsigned long timer, short *msg, AEVENT *ev)
	__attribute__((weak, alias("evnt_multi_")));
