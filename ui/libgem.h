/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * libgem.h - the media library's window on GEM (libgem.c): EPlay's
 * libhost.c (29 Nov - 1 Dec 2026) made the family's for EVideo's library
 * (decided 6 Dec 2026). It is libwin.c's host (ML_HOST): the GEM window
 * and its messages, its redraws gathered into one, a press and a double
 * click, the slider; the rows' pictures fetched one a turn, dithered to
 * the pens as the VDI has them at that moment (or the true colour
 * screen's own pixels) and kept while the window is open; the requests to
 * the server and the documents fetched through common's http.c, the app's
 * sound fed while they wait.
 *
 * The window's logic is libwin.c's: an app links it and gives &ml_winops,
 * or loads it from its own overlay (EPlay's LIBRARY.OVL) and gives the
 * overlay's. The app gives its settings, its list and its drawing through
 * ML_GEMDEF; the INF's keys stay the app's.
 *
 *     static const ML_GEMDEF def = { ... };
 *     mlg_init(&def);             once, at the start
 *     mlg_open();                 File > Library..., or at the start when it was open
 *     mlg_message(msg), mlg_key(&ev), mlg_button(&ev, idle, msg)   from the main loop
 *     mlg_step();                 each turn: the rows it waits for, then their pictures
 *     mlg_palette_changed();      after the app set pens (picpens_take/give, a
 *                                 video's palette): the pictures made again
 *     mlg_font_changed(cw, ch, sys)   Options > Font...
 *     mlg_quitting(); mlg_close();
 *     mlg_stream(line, at_ms, ...), mlg_signin(...), mlg_report(...)
 */
#ifndef AERA_LIBGEM_H
#define AERA_LIBGEM_H

#include "gemui.h"
#include "medialib.h"
#include "libwin.h"

typedef struct {
	const char *app, *version;	/* "EPlay", "1.72": the server's Client, the User-Agent */
	const ML_TAB *tabs;		/* the app's tabs (libwin.h) */
	int ntabs;
	const char *title;		/* the window's title until the rows give theirs (" Library ") */
	const char *nf;			/* the rigs' NatFeats line's start, "EPLAY library window" (0: none) */
	const char *no_window;		/* the alert when no window is left (0: the family's words) */

	/* the window's logic: &ml_winops, or the app's overlay's once
	   loaded; 0 with why (the alert's words) */
	const ML_WINOPS *(*ops)(char *why, int wn);

	/* Settings: the adapter chosen (0 none, else ml_adapter(n - 1)), its
	   account, written back after a sign-in or a tab's view changed */
	int (*adapter)(void);
	ML_ACCOUNT *(*account)(void);
	void (*account_saved)(void);
	/* the INF: the window's place and size (1 when there is one); kept
	   at a close (open 0) and as the app quits (open 1) */
	int (*place)(short *x, short *y, short *w, short *h);
	void (*set_place)(short x, short y, short w, short h, int open);

	/* the app's list: libwin.h's play */
	int (*play)(const char *const *lines, const ML_ITEM *const *items, int n, int how);

	/* the network there (STinG or MiNTnet found: EPlay's ns_net): 1, or 0
	   with why (0: always there) */
	int (*net)(char *why, int wn);
	/* the app's sound fed while a request, a fetch or a picture's
	   making waits (EPlay's play_feed; EVideo's): called no more than
	   every 30 ms (0: none) */
	void (*feed)(void);
	/* the app's folder, ending in its separator: where load and save
	   keep their files (PODCASTS.TXT) */
	const char *(*dir)(void);
	void (*log)(const char *line);	/* the app's log (0: none) */

	/* drawing: the app's own attributes not as it left them (its
	   draw_forget), before and after the window draws; its text with
	   libwin's LT_ styles (LT_SMALL, LT_CONTENT are the app's fonts),
	   at the screen's x, y (0: text_at with TX_BOLD, TX_INVERSE and
	   TX_DIM, the others as the system font); after a rectangle is
	   drawn, the system font again (0: nothing) */
	void (*forget)(void);
	void (*text)(short x, short y, const char *s, long n, short cols, int lt);
	void (*font_back)(void);
	short fcw, fch, fsys;		/* the content font's cell at the start (0 0: cw, ch) */

	/* the dither of the rows' pictures: sixteenths of a pixel's error
	   passed on (pic_pal_soft), 0 the full dither */
	int soft;
	/* 1: the app keeps a list (EPlay); 0: it plays one item at a time
	   (EVideo): libwin.h's ML_HOST list */
	short list;
} ML_GEMDEF;

void mlg_init(const ML_GEMDEF *d);
/* the window opened, or topped when open: 0 with the alert shown when it
   can't be (no adapter or source, its logic not there, no window left) */
int mlg_open(void);
void mlg_close(void);
int mlg_is_open(void);
/* from the main loop: 1 when it was the window's */
int mlg_message(short *msg);
int mlg_key(const AEVENT *ev);
int mlg_button(const AEVENT *ev, void (*idle)(void), void (*msg)(short *m));
void mlg_step(void);		/* each turn: the rows it waits for, then one picture */
void mlg_quitting(void);	/* its place kept, open, for the INF */
void mlg_font_changed(short fcw, short fch, short fsys);
void mlg_palette_changed(void);	/* the pictures dithered again to the pens as they are now */

/* the window's logic's, through mlg (loaded for it if need be): a line's
   address to play (-1 not the library's, or a video's: by its id through
   the Gateway); Settings' Sign in (a's device named first if it has none);
   a source's line heard and where it stopped; a line's picture's address;
   where a line stopped or that it ended, told to its server */
int mlg_stream(const char *line, long at_ms, char *url, int n, char *why, int wn);
int mlg_signin(int adapter, ML_ACCOUNT *a, const char *password, char *why, int wn);
void mlg_heard(const char *line, long ms, long rate);
long mlg_heard_at(const char *line, long *rate);
int mlg_picture(const char *line, int px, char *url, int n);
int mlg_report(const char *line, long at_ms, int ended, char *why, int wn);

/* the host's network calls, for an app or a test without the window:
   a request to server read whole (libwin.h's http), a document to piece
   as it comes (libwin.h's fetch) */
int mlg_http(const char *server, const ML_REQ *r, long max, char **data, long *len, int *status, char *why, int wn);
int mlg_fetch(const char *url, long max, int (*piece)(void *ud, const char *p, long n), void *ud, char *why, int wn);

#endif
