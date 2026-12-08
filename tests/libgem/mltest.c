/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * MLTEST.PRG: the media library's window (ui/libwin.c, its logic, linked
 * as EVideo links it; ui/libgem.c, its GEM side) and common's Jellyfin
 * adapter (src/libjf.c) on their own, against run.py's stand-in server
 * through FAKESTNG. Its account in C:\ACCOUNT.TXT (the server, the user,
 * the password: three lines): it signs in first, as Settings' Sign in
 * does, then opens the window; the music's tabs, or a video library's
 * where C:\VIDEO is, as an app that plays one item at a time (EVideo's).
 * Common's stand-in for an app's drawing (../langs/stub/draw.c). On the console (NatFeats): "MLTEST signed in
 * <uid>" or "MLTEST signin: <why>", the window's "MLTEST library window
 * x y w h", "MLTEST ready" at its first turn, and for each hand-over to
 * the app's list "MLTEST play <n> <how> <first line> | <its name> | fed
 * <the sound's feeds so far>"; the window's log lines after "MLTEST log".
 */
#include <stdio.h>
#include <string.h>
#include "tos.h"
#include "gem.h"
#include "ui.h"
#include "plat.h"
#include "medialib.h"
#include "libjf.h"
#include "libwin.h"
#include "libgem.h"
#include "text.h"

long nf_on = 1;		/* a test program: NatFeats always */

short vdi_h, cw, ch, scr_w, scr_h, desk_x, desk_y, desk_w, desk_h, planes, gl_wchar, gl_hchar, ap_id;

static ML_ACCOUNT acct;
static char password[64];
static long feeds;

static int a_adapter(void) { return 1; }
static ML_ACCOUNT *a_account(void) { return &acct; }
static void a_saved(void) {}
static int a_place(short *x, short *y, short *w, short *h) { (void)x, (void)y, (void)w, (void)h; return 0; }
static void a_set_place(short x, short y, short w, short h, int open) { (void)x, (void)y, (void)w, (void)h, (void)open; }
static void a_feed(void) { feeds++; }
static const char *a_dir(void) { return "C:\\"; }

static void say(const char *s)
{
	nf_debug(s);
}

static void a_log(const char *s)
{
	char b[220];
	snprintf(b, sizeof(b), "MLTEST log %s\n", s);
	say(b);
}

static int a_play(const char *const *lines, const ML_ITEM *const *items, int n, int how)
{
	char b[240];
	snprintf(b, sizeof(b), "MLTEST play %d %s %s | %s | fed %ld\n", n, how == ML_REPLACE ? "replace" : "add",
		 n ? lines[0] : "-", n ? items[0]->name : "-", feeds);
	say(b);
	return 1;
}

static const ML_WINOPS *a_ops(char *why, int wn)
{
	(void)why, (void)wn;
	return &ml_winops;
}

static const ML_TAB music[] = { { "Artists", MQ_ARTISTS, 0, 0 }, { "Albums", MQ_ALBUMS, 0, 0 },
				{ "Songs", MQ_SONGS, 0, 0 } };
static const ML_TAB video[] = { { "Shows", MQ_SERIES, 0, 0 }, { "Movies", MQ_MOVIES, 0, 0 },
				{ "Continue watching", MQ_RESUME, MM_VIDEO, 0 } };

static ML_GEMDEF def = { "MLTest", "1.0", music, 3, " Library ", "MLTEST library window", 0, a_ops,
			 a_adapter, a_account, a_saved, a_place, a_set_place, a_play, 0, a_feed, a_dir,
			 a_log, draw_forget, 0, 0, 0, 0, 1, 0, 1 };

/* C:\ACCOUNT.TXT's three lines */
static int account(void)
{
	static char t[400];
	char *l[3], *p = t;
	long h = Fopen("C:\\ACCOUNT.TXT", 0), n;
	int i;
	if (h < 0)
		return 0;
	n = Fread((short)h, (long)sizeof(t) - 1, t);
	Fclose((short)h);
	if (n <= 0)
		return 0;
	t[n] = 0;
	for (i = 0; i < 3; i++) {
		l[i] = p;
		while (*p && *p != '\r' && *p != '\n')
			p++;
		if (*p == '\r')
			*p++ = 0;
		if (*p == '\n')
			*p++ = 0;
	}
	snprintf(acct.server, sizeof(acct.server), "%s", l[0]);
	snprintf(acct.user, sizeof(acct.user), "%s", l[1]);
	snprintf(password, sizeof(password), "%s", l[2]);
	acct.kbps = 192;
	return acct.server[0] != 0;
}

int main(void)
{
	short wo[57], dd, m[8];
	AEVENT e;
	char why[120], b[160];
	int said = 0;
	ap_id = appl_init();
	vdi_h = graf_handle(&gl_wchar, &gl_hchar, &dd, &dd);
	cw = gl_wchar;
	ch = gl_hchar;
	vdi_h = v_opnvwk_(vdi_h, wo);
	scr_w = wo[0] + 1;
	scr_h = wo[1] + 1;
	vq_extnd(vdi_h, 1, wo);
	planes = wo[4];
	vst_alignment(vdi_h, 0, 5);
	text_font(vdi_h, 1, cw, ch);
	wind_get(0, WF_WORKXYWH, &desk_x, &desk_y, &desk_w, &desk_h);
	graf_mouse(ARROW, 0);
	if (Fsfirst("C:\\VIDEO", 0) == 0)
		def.tabs = video, def.list = 0;	/* (EVideo's: one item at a time) */
	ml_register(&ml_jellyfin);
	mlg_init(&def);
	if (!account() || !net_init()) {
		say("MLTEST no account or no network\n");
		appl_exit();
		return 1;
	}
	if (mlg_signin(1, &acct, password, why, (int)sizeof(why)))
		snprintf(b, sizeof(b), "MLTEST signed in %s\n", acct.uid);
	else
		snprintf(b, sizeof(b), "MLTEST signin: %s\n", why);
	say(b);
	mlg_open();
	for (;;) {
		evnt_multi_(MU_KEYBD | MU_BUTTON | MU_MESAG | MU_TIMER, 1, 1, 1, 50, m, &e);
		if (e.which & MU_MESAG)
			mlg_message(m);
		if (e.which & MU_KEYBD)
			mlg_key(&e);
		if (e.which & MU_BUTTON)
			mlg_button(&e, 0, 0);
		mlg_step();
		if (!said++)
			say("MLTEST ready\n");
	}
}
