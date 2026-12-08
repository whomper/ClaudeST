/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * libwin.h - the media library's window, its logic (libwin.c, from
 * EPlay's, 1.71): the tabs and Find, the path with << Back, the rows (a
 * picture and two lines each, or the gallery's tiles), the paging, the
 * buttons Open, Play, Add (Played on a tab with a source that has it),
 * Close, and what a click or a key does. It uses no C library: everything
 * it does outside itself goes through the ML_HOST it is given, so an app
 * can keep it in an overlay (EPlay's LIBRARY.OVL) or link it (EVideo), and
 * it is tested on the PC against a made-up host (tests/libwin).
 *
 * The app's GEM side owns the GEM window: it opens it at the size open()
 * asks for, sets the clip to each rectangle of a WM_REDRAW and calls
 * draw(), passes clicks, keys and the slider on, and calls step() each
 * turn while the window is open. Every place given to the window or by it
 * is in pixels from the work area's top left. It calls the window through
 * ML_WINOPS: libwin's own (ml_winops), or the overlay's copy of it.
 *
 * The tabs are the app's table (ML_TAB): what each lists of the account's
 * adapter (medialib.h's MQ_*), or a source of the app's side (ML_SOURCE:
 * the podcasts, ui/libpod.c). EPlay's:
 *
 *     { "Artists", MQ_ARTISTS }, { "Albums", MQ_ALBUMS },
 *     { "Playlists", MQ_PLAYLISTS }, { "Songs", MQ_SONGS },
 *     { "Podcasts", 0, 0, &ml_podcasts }
 *
 * and a video viewer's might be
 *
 *     { "Continue watching", MQ_RESUME, MM_VIDEO }, { "Movies", MQ_MOVIES },
 *     { "Shows", MQ_SERIES }
 *
 * A row with media (a song, an episode, a film) plays; one without (an
 * artist, an album, a playlist, a series, a season, a podcast) opens. An
 * album, a playlist or a season plays whole with Play and Add; an artist,
 * a series or a podcast only opens. What plays goes to the app's play():
 * its lines ("jellyfin:<id>", a source's own) with the items they show.
 */
#ifndef AERA_LIBWIN_H
#define AERA_LIBWIN_H

#include "medialib.h"

#define ML_WIN_MAJOR 1			/* a change the app's side must know of */
#define ML_TABS 8			/* tabs at most */

/* text styles for ML_HOST.text, or'ed */
#define LT_BOLD 1
#define LT_INVERSE 2			/* white on black: the row picked */
#define LT_GREY 4			/* greyed: a button that does nothing now */
#define LT_SMALL 8			/* the system font's small size: a gallery tile's title */
#define LT_SMALL_W 6			/* (its cell: 6 wide, 8 high with its line's room) */
#define LT_SMALL_H 8
#define LT_CONTENT 16			/* the content font (Options > Font...): the rows' text */

/* what play() does with what it is given */
enum { ML_ADD, ML_REPLACE };		/* added at the list's end; the list replaced and the first played */

struct ML_SOURCE;

typedef struct {
	const char *name;		/* as the tab shows it */
	int what;			/* MQ_* of the account's adapter */
	int media;			/* MQ_RESUME's: MM_AUDIO or MM_VIDEO */
	const struct ML_SOURCE *src;	/* 0: the adapter's; else the rows are this source's */
} ML_TAB;

typedef struct ML_HOST {
	short major;			/* ML_WIN_MAJOR */
	short size;			/* sizeof(ML_HOST) as the app was built */
	short cw, ch;			/* a character's cell in the font drawn, pixels */
	const char *app, *version;	/* the app's name and version, for the server (ml_app) */
	const ML_TAB *tabs;		/* the app's tabs, ntabs of them (ML_TABS at most) */
	int ntabs;

	void *(*alloc)(long n);		/* 0 when there isn't the memory */
	void (*release)(void *p);

	/* the adapter chosen in Settings (0 none, else ml_adapter(n - 1)),
	   and its account, written back with account_saved after a sign-in
	   or a tab's view changed it */
	int (*adapter)(void);
	ML_ACCOUNT *(*account)(void);
	void (*account_saved)(void);

	/* a request sent to server and its answer read whole, up to max
	   bytes: 1 with it in *data (from alloc, a 0 after the last byte; the
	   caller releases it), *len and *status (the HTTP status); 0 with why */
	int (*http)(const char *server, const ML_REQ *r, long max, char **data, long *len, int *status, char *why,
		    int wn);

	/* the window (the app's GEM window) */
	void (*title)(const char *s);			/* its title bar's text */
	void (*slider)(long top, long shown, long total);	/* the vertical slider, in rows */
	void (*redraw)(short x, short y, short w, short h);	/* drawn again soon (a WM_REDRAW to itself) */

	/* drawing, inside the rectangle draw() was given (the clip is set) */
	void (*fill)(short x, short y, short w, short h, int black);
	void (*frame)(short x, short y, short w, short h);	/* a 1-pixel box */
	void (*line)(short x1, short y1, short x2, short y2);
	void (*text)(short x, short y, const char *s, short most, int style);	/* most: characters, 0 all */
	/* an item's picture (url: the adapter's picture()), px square at x, y;
	   0 when it isn't there yet (it is fetched in the background and
	   asked to be drawn again when it is) */
	int (*picture)(const char *url, short x, short y, short px);

	/* the app's list: lines (ml_line's, or a source's) with what each
	   shows, ML_ADD or ML_REPLACE; 0 when it is full (the rest left) */
	int (*play)(const char *const *lines, const ML_ITEM *const *items, int n, int how);

	void (*shut)(void);			/* the window closed (its Close button) */

	/* a file beside the app (PODCASTS.TXT): its length, the text in *data
	   (from alloc, a 0 after it; the caller releases it); -1 if none */
	long (*load)(const char *name, char **data);
	int (*save)(const char *name, const char *data, long n);	/* 1 written */
	/* a document at url (http or https, redirects followed: a podcast's
	   feed, a directory's search) handed to piece as it comes, up to max
	   bytes; piece returns 0 to stop (not an error). 1 read, 0 with why */
	int (*fetch)(const char *url, long max, int (*piece)(void *ud, const char *p, long n), void *ud,
		     char *why, int wn);
	void (*alert)(const char *text);	/* a one-button alert, [1][text][ OK ] */
	void (*busy)(int on);			/* the busy bee while a request is out */
	/* the content font's cell (Options > Font...: the rows' and the
	   gallery's titles), and 1 when it is the system font; 0 0: cw and
	   ch. Set again before sized() when it changes */
	short fcw, fch, fsys;
	/* 1: the app keeps a list (EPlay: Add, and an album, a playlist or a
	   season played whole); 0: it plays one item at a time (EVideo): no
	   Add, Play only on what has media, play() given one item and
	   ML_REPLACE. (Last: a host built without it, its size short of it,
	   keeps a list) */
	short list;
} ML_HOST;

/* a tab's rows made by the app's side (the podcasts: ui/libpod.c). The
   window holds the rows (max of them, all at once); the source keeps what
   else it needs of each by its place */
enum { ML_ACT_TAKE, ML_ACT_PLAYED, ML_ACT_REMOVE };
typedef struct ML_SOURCE {
	const char *tag;		/* its lines' prefix: "podcast" */
	int played;			/* 1: the tab shows the Played button */
	void (*bind)(const ML_HOST *h);	/* once, from the window's init */
	/* the rows: at depth 0 its own (or those find finds), deeper those
	   in parent (the id of the row opened); the number, -1 with msg set
	   (msg also set with 0 rows: what to say for none) */
	int (*rows)(int depth, const char *parent, const char *find, ML_ITEM *it, int max, char *msg, int mn);
	/* row i's line for the app's list: its length, -1 none */
	int (*line)(int i, char *out, int n);
	/* row i acted on: ML_ACT_TAKE (a row found: subscribed to; find is
	   an address typed in Find, i -1), ML_ACT_PLAYED, ML_ACT_REMOVE; 1
	   when the rows are to be asked again, 0 when only it changed */
	int (*act)(int what, int i, const char *find, ML_ITEM *it);
	/* a turn's work while its depth 0 shows (it[0..n), n rows): 1 while
	   more is left; *changed set to a row that changed (-1 none) */
	int (*step)(ML_ITEM *it, int n, int *changed);
	/* a line of its own heard to ms (-1 to its end, 0 from the start
	   again) at rate bytes a second (0 not known); the rows shown, to
	   change; where it stopped; its address to play */
	void (*heard)(const char *line, long ms, long rate, ML_ITEM *it, int n);
	long (*heard_at)(const char *line, long *rate);
	int (*stream)(const char *line, long at_ms, char *url, int n);
	void (*close)(void);		/* the window closed: what it holds let go */
} ML_SOURCE;

/* the window's calls, for the app's GEM side */
typedef struct {
	/* once: 0 if the host is one it can't use */
	int (*init)(const ML_HOST *h);
	/* the window opened: its size wanted (pixels, the work area).
	   Opening it again keeps where it was */
	void (*open)(short *w, short *h_);
	void (*close)(void);
	void (*sized)(short w, short h);		/* the work area's new size */
	void (*draw)(short x, short y, short w, short h);
	void (*click)(short x, short y, short clicks, short kstate);
	int (*key)(short ascii, short scan, short kstate);	/* 1 when it was the window's */
	void (*scroll)(int how, long to);		/* LS_* */
	int (*step)(void);				/* 1 while it has more to do */
	/* a line's address to play (the account's server, key and bit rate,
	   or a source's), from at_ms on; -1 if it isn't the library's, or a
	   video's (played through the Gateway by its id) */
	int (*stream)(const char *line, long at_ms, char *url, int n);
	/* Settings' Sign in: a (its server, user and device) signed in to
	   adapter n (ml_adapter(n - 1)) with password: 1 with its uid and key
	   set, 0 with why. The password is used for the one request and kept
	   nowhere; the window, if open, asks its rows again */
	int (*signin)(int n, ML_ACCOUNT *a, const char *password, char *why, int wn);
	/* a source's line heard to ms (-1: to its end; 0 from the start
	   again), rate its bytes a second (0 not known); where it stopped
	   last (0 none, or played to its end), *rate its bytes a second then */
	void (*heard)(const char *line, long ms, long rate);
	long (*heard_at)(const char *line, long *rate);
	/* a line's picture's address, px square at most (its album's, as the
	   window handed it to the app's list this session; else its own):
	   its length, -1 for a line that isn't the adapter's */
	int (*picture)(const char *line, int px, char *url, int n);
	/* where an adapter's line stopped (at_ms) or that it ended, told to
	   its server (medialib.h's report): 1 told, 0 with why (none to tell:
	   no report, or not the adapter's line) */
	int (*report)(const char *line, long at_ms, int ended, char *why, int wn);
} ML_WINOPS;

enum { LS_UP, LS_DOWN, LS_PAGEUP, LS_PAGEDOWN, LS_TO };	/* LS_TO: the slider, to in 0..1000 */

extern const ML_WINOPS ml_winops;	/* libwin.c's */

#endif
