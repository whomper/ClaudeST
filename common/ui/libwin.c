/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * libwin.c - the media library window's logic (libwin.h), from EPlay's
 * (1.71): no C library, everything it does outside itself through the
 * ML_HOST it is given.
 *
 * The window, top to bottom (Erez's design for EPlay, 28 Nov 2026): the
 * tabs (the app's) and Find; the path ("Artists  >>  Test Card  >>  all
 * 3", with << Back once it is deeper than a tab); the rows, each a picture
 * and two lines; the buttons Open, Play, Add, Close. A double click or
 * Return does a row's default: it opens what holds others (an artist, an
 * album, a playlist, a series, a season, a podcast: its rows listed; Play
 * plays it, the app's list replaced by it) and plays what plays, as Play
 * does.
 *
 * The rows come from the server a page at a time (LW_CACHE around the
 * rows shown), fetched in step(), never inside a redraw: a row not yet
 * there is drawn empty and step() asks for it. A source's rows (the
 * podcasts) come all at once, LW_CACHE at most.
 */
#include "libwin.h"

#define LW_CACHE 48			/* items held, around the rows shown */
#define LW_DEPTH 3			/* tab, artist, album */
#define LW_FIND 40
#define LW_PAGE 50			/* songs asked for at a time to fill EPlay's list */
#define LW_ROWS 7			/* rows in a new window */
#define LW_COLS 76			/* its width, in characters (76: room for Find beside the Gallery button) */
#define LW_ANSWER (256L * 1024)		/* the largest answer read */

static const ML_HOST *H;
static short ww, wh;			/* the work area */
static int open_;
static void pic_keep(const char *line, const ML_ITEM *it);

typedef struct {
	int what;			/* MQ_* (a source's tab: its tab's) */
	char parent[ML_ID];		/* MQ_IN */
	int parent_kind;
	char name[ML_NAME];		/* for the path */
	long total;			/* -1 not asked yet */
	long top;			/* the first row shown */
	long pick;			/* the row picked, -1 none */
} LEVEL;

static LEVEL lv[LW_DEPTH];
static int depth;			/* lv[depth] is shown */
static int tab;				/* H->tabs[tab] is shown */
static char find[LW_FIND], asked[LW_FIND];	/* typed, and what lv[0] was asked with */

static ML_ITEM *cache;			/* LW_CACHE items, from base */
static long base, have;			/* cache[0] is row base; have rows held */
static int want;			/* step() has rows to fetch */
static char msg[160];			/* shown over the rows: an error, or "Not signed in" */

/* ---- the little the C library would have given ---- */

/* the adapter in Settings, 0 none */
static const ML_ADAPTER *plat(void)
{
	int n = H ? H->adapter() : 0;
	return n > 0 ? ml_adapter(n - 1) : 0;
}

/* the tab's source, 0 the adapter's */
static const ML_SOURCE *src(void)
{
	return H->tabs[tab].src;
}

static int slen(const char *s)
{
	int n = 0;
	while (s[n])
		n++;
	return n;
}

static void scpy(char *d, const char *s, int n)
{
	int i = 0;
	while (s[i] && i < n - 1) {
		d[i] = s[i];
		i++;
	}
	d[i] = 0;
}

static int seq(const char *a, const char *b)
{
	while (*a && *a == *b)
		a++, b++;
	return *a == *b;
}

/* m:ss, or h:mm:ss */
static int put_time(char *o, int k, int n, long ms)
{
	long s = ms / 1000;
	if (s >= 3600) {
		k = ml_n(o, k, n, s / 3600);
		k = ml_s(o, k, n, ":");
		if ((s / 60) % 60 < 10)
			k = ml_s(o, k, n, "0");
		k = ml_n(o, k, n, (s / 60) % 60);
	} else
		k = ml_n(o, k, n, s / 60);
	k = ml_s(o, k, n, ":");
	if (s % 60 < 10)
		k = ml_s(o, k, n, "0");
	return ml_n(o, k, n, s % 60);
}

#define DOT " \xFA "			/* the Atari font's middle dot */
/* a video watched to its end or part way: the owner's words to choose
   (EPlay's for now); an episode of a podcast keeps EPlay's */
#define V_DONE "played"
#define V_PART "part played"

/* ---- the layout, in pixels from the work area's top left ---- */

#define NTABS (H->ntabs)
static const char *tab_name(int i) { return H->tabs[i].name; }
static const char *const but_name[] = { "Open", "Play", "Add", "Played", "Close" };
enum { B_OPEN, B_PLAY, B_ADD, B_PLAYED, B_CLOSE, NBUTS };
/* the app keeps a list (ML_HOST's list; a host without the field does) */
static int listing(void)
{
	return H->size < (short)(__builtin_offsetof(ML_HOST, list) + sizeof(H->list)) || H->list;
}
/* the buttons shown, in their order: Add only where the app keeps a list,
   Played on a source's tab that has it (the podcasts') */
static int shows_but(int b)
{
	return b == B_ADD ? listing() : b == B_PLAYED ? src() && src()->played : 1;
}
static int buts(void)
{
	int b, n = 0;
	for (b = 0; b < NBUTS; b++)
		n += shows_but(b);
	return n;
}
static int but_of(int i)
{
	int b;
	for (b = 0; b < NBUTS; b++)
		if (shows_but(b) && !i--)
			return b;
	return B_CLOSE;
}

static short gap(void) { return H->cw; }
/* the content font's cell (the rows' text), the system font's where the
   host gives none */
static short fcw(void) { return H->fcw > 0 ? H->fcw : H->cw; }
static short fch(void) { return H->fch > 0 ? H->fch : H->ch; }
static short fline(void) { return fch() > H->ch ? fch() : H->ch; }	/* a row's line */
static int fsys(void) { return H->fcw <= 0 || H->fsys; }
static short bar_h(void) { return (short)(H->ch + 6); }
static short tabs_y(void) { return (short)(H->ch / 2); }
static short path_y(void) { return (short)(tabs_y() + bar_h() + H->ch / 2); }
static short rows_y(void) { return (short)(path_y() + bar_h() + 2); }
static short row_h(void) { return (short)(2 * fline() + 4); }
static short buts_y(void) { return (short)(wh - bar_h() - H->ch / 2); }

/* ---- the gallery (Erez, 1 Dec 2026): the rows as tiles, a 64-pixel
   picture each and its title under it in the small font, one line; a
   Gallery button beside Find, each tab keeping its own choice (the
   account's views, EPLAY.INF's LIBVIEW). The rows' logic counts items:
   per() of them to a line, lines() lines shown ---- */
#define TILE 64
static int gal(void) { return (H->account()->views >> tab) & 1; }
static short tile_w(void) { return (short)(TILE + 2 * H->cw); }
/* a title in the small system font, or in the content font where one is
   chosen (Options > Font...) */
static short title_h(void) { return fsys() ? LT_SMALL_H : fch(); }
static short title_w(void) { return fsys() ? LT_SMALL_W : fcw(); }
static short tile_h(void) { return (short)(TILE + title_h() + 8); }
static short line_h(void) { return gal() ? tile_h() : row_h(); }

static int per(void)
{
	int c;
	if (!gal())
		return 1;
	c = (ww - gap()) / tile_w();
	return c < 1 ? 1 : c > LW_CACHE ? LW_CACHE : c;
}

static int lines(void)
{
	int n = (buts_y() - H->ch / 2 - rows_y()) / line_h();
	if (n < 1)
		n = 1;
	while (n > 1 && n * per() > LW_CACHE)
		n--;			/* (no more than the rows held) */
	return n;
}

/* items shown */
static int rows_shown(void) { return lines() * per(); }
static long nlines(long total) { return (total + per() - 1) / per(); }
/* the top that shows item i at the bottom line */
static long top_for(long i) { return (i / per() - lines() + 1) * per(); }

static short tab_x(int i)
{
	short x = gap();
	int k;
	for (k = 0; k < i; k++)
		x = (short)(x + (slen(tab_name(k)) + 2) * H->cw + H->cw / 2);
	return x;
}

static short tab_w(int i) { return (short)((slen(tab_name(i)) + 2) * H->cw); }

static short find_x(void) { return (short)(tab_x(NTABS) + H->cw); }
static short find_box_x(void) { return (short)(find_x() + 6 * H->cw); }
static short view_w(void) { return (short)(9 * H->cw); }
static short view_x(void) { return (short)(ww - gap() - view_w()); }
static short find_box_w(void)
{
	short w = (short)(view_x() - H->cw - find_box_x());
	return w < 4 * H->cw ? (short)(4 * H->cw) : w;
}

static short but_w(void) { return (short)(8 * H->cw); }
static short but_x(int i) { return (short)(ww - gap() - (buts() - i) * (but_w() + H->cw) + H->cw); }

static short back_w(void) { return (short)(9 * H->cw); }

static int in(short x, short y, short bx, short by, short bw, short bh)
{
	return x >= bx && x < bx + bw && y >= by && y < by + bh;
}

/* ---- the rows ---- */

static LEVEL *cur(void) { return &lv[depth]; }

static ML_ITEM *row(long i)
{
	return cache && i >= base && i < base + have ? &cache[i - base] : 0;
}

static void forget(void)
{
	base = have = 0;
	want = 1;
}

static void ask(int what, const char *parent, int kind, const char *name)
{
	LEVEL *l = cur();
	l->what = what;
	scpy(l->parent, parent ? parent : "", ML_ID);
	l->parent_kind = kind;
	scpy(l->name, name ? name : "", ML_NAME);
	l->total = -1;
	l->top = 0;
	l->pick = -1;
	msg[0] = 0;
	forget();
}

static void again(void)
{
	if (open_)
		H->redraw(0, 0, ww, wh);
}

static void slider(void)
{
	LEVEL *l = cur();
	H->slider(l->top / per(), lines(), l->total < 0 ? 0 : nlines(l->total));
}

static void say(const char *a, const char *b)
{
	int k = ml_s(msg, 0, sizeof(msg), a);
	if (b)
		ml_s(msg, k, sizeof(msg), b);
}

/* a, the app's name, b */
static void say_app(const char *a, const char *b)
{
	int k = ml_s(msg, 0, sizeof(msg), a);
	k = ml_s(msg, k, sizeof(msg), ml_app_name);
	ml_s(msg, k, sizeof(msg), b);
}

/* a request out and its answer back: the body (H->alloc'ed), or 0 with
   msg set */
static char *fetch(ML_REQ *r, long *len)
{
	char why[96], *d = 0;
	int status = 0;
	ML_ACCOUNT *a = H->account();
	H->busy(1);
	if (!H->http(a->server, r, LW_ANSWER, &d, len, &status, why, sizeof(why))) {
		H->busy(0);
		say("The server didn't answer: ", why);
		return 0;
	}
	H->busy(0);
	if (status == 401 || status == 403) {
		H->release(d);
		say("The server turned the sign-in down: sign in again in Settings, Library.", 0);
		return 0;
	}
	if (status != 200) {
		char t[16];
		ml_n(t, 0, sizeof(t), status);
		H->release(d);
		say("The server answered with an error ", t);
		return 0;
	}
	return d;
}

static int signed_in(void)
{
	ML_ACCOUNT *a = H->account();
	return plat() && a->token[0] && a->server[0];
}

/* rows from..from+n of query q into it; the number read, -1 on an error */
static int get_rows(const ML_QUERY *q, ML_ITEM *it, int max, long *total)
{
	const ML_ADAPTER *p = plat();
	ML_REQ r;
	long len = 0;
	char *d;
	int n;
	if (p->list(H->account(), q, &r) < 0) {
		say_app("The request is too long for ", ".");
		return -1;
	}
	if (!(d = fetch(&r, &len)))
		return -1;
	n = p->items(d, len, it, max, total);
	H->release(d);
	if (n < 0) {
		say_app("The server's answer isn't one ", " reads.");
		return -1;
	}
	return n;
}

static void query_of(const LEVEL *l, ML_QUERY *q, long start, int count)
{
	q->what = l->what;
	q->media = H->tabs[tab].media;
	q->parent = l->parent;
	q->parent_kind = l->parent_kind;
	q->find = depth == 0 ? asked : "";
	q->start = start;
	q->count = count;
}

/* ---- a source's tab (the podcasts: ui/libpod.c) ---- */

static int starts(const char *s, const char *p)
{
	while (*p && *s == *p)
		s++, p++;
	return !*p;
}

/* days since 1 Jan 1970 as "27 Nov 2026" */
static int put_day(char *o, int k, int n, long days)
{
	static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
	long z = days + 719468, era = z / 146097, doe = z - era * 146097;
	long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
	long doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
	long d = doy - (153 * mp + 2) / 5 + 1, m = mp < 10 ? mp + 3 : mp - 9, y = yoe + era * 400 + (m <= 2);
	char mo[4];
	mo[0] = months[3 * (m - 1)], mo[1] = months[3 * (m - 1) + 1], mo[2] = months[3 * (m - 1) + 2], mo[3] = 0;
	k = ml_n(o, k, n, d);
	k = ml_s(o, k, n, " ");
	k = ml_s(o, k, n, mo);
	k = ml_s(o, k, n, " ");
	return ml_n(o, k, n, y);
}

/* the source whose lines start line ("podcast:..."), 0 none */
static const ML_SOURCE *src_of(const char *line)
{
	int i, k;
	if (!H)
		return 0;
	for (i = 0; i < NTABS; i++) {
		const ML_SOURCE *o = H->tabs[i].src;
		if (!o)
			continue;
		k = slen(o->tag);
		if (starts(line, o->tag) && line[k] == ':')
			return o;
	}
	return 0;
}

/* the rows of a source's tab: all of them at once */
static void src_rows(void)
{
	LEVEL *l = cur();
	int n;
	if (!cache && !(cache = H->alloc((long)LW_CACHE * (long)sizeof(ML_ITEM)))) {
		say("There isn't the memory for the library's rows.", 0);
		return;
	}
	base = 0;
	have = 0;
	msg[0] = 0;
	n = src()->rows(depth, l->parent, depth ? "" : asked, cache, LW_CACHE, msg, sizeof(msg));
	if (n < 0) {
		if (!msg[0])
			say("The rows didn't come.", 0);
		l->total = 0;
		return;
	}
	have = n;
	l->total = have;
	if (l->top >= l->total)
		l->top = l->total > 0 ? l->total - 1 : 0;
	slider();
}

/* a source's row to the app's list; how: ML_REPLACE or ML_ADD */
static void src_play(const ML_ITEM *it, int how)
{
	char line[400];
	const char *lp[1];
	const ML_ITEM *ip[1];
	long i = it - cache;
	if (i < 0 || i >= have || src()->line((int)i, line, sizeof(line)) < 0)
		return;
	lp[0] = line;
	ip[0] = it;
	H->play(lp, ip, 1, how);
}

/* the tab's top again (after a podcast subscribed to, or one taken out) */
static void to_tab_top(void)
{
	find[0] = asked[0] = 0;
	depth = 0;
	ask(H->tabs[tab].what, 0, 0, 0);
	slider();
	again();
}

static void src_act(int what, ML_ITEM *it)
{
	long i = it ? it - cache : -1;
	if (src()->act(what, (int)i, find, it))
		to_tab_top();
	else
		again();
}

/* the cache filled around the rows shown */
static void load(void)
{
	LEVEL *l = cur();
	ML_QUERY q;
	long from = l->top - (LW_CACHE - rows_shown()) / 2, total = -1;
	int n;
	want = 0;
	if (src()) {
		src_rows();
		return;
	}
	if (!plat()) {
		int i;
		for (i = 0; i < NTABS && !H->tabs[i].src; i++)
			;
		if (i < NTABS) {
			char t[100];
			int k = ml_s(t, 0, sizeof(t), " (the ");
			k = ml_s(t, k, sizeof(t), tab_name(i));
			ml_s(t, k, sizeof(t), " tab needs none).");
			say("Choose the library's platform in Settings, Library", t);
		} else
			say("Choose the library's platform in Settings, Library.", 0);
		return;
	}
	if (!(plat()->lists >> l->what & 1)) {
		say("This server doesn't list these.", 0);
		return;
	}
	if (!signed_in()) {
		say("Not signed in: choose a server and sign in in Settings, Library.", 0);
		return;
	}
	if (!cache && !(cache = H->alloc((long)LW_CACHE * (long)sizeof(ML_ITEM)))) {
		say("There isn't the memory for the library's rows.", 0);
		return;
	}
	if (l->total >= 0 && from > l->total - LW_CACHE)
		from = l->total - LW_CACHE;
	if (from < 0)
		from = 0;
	query_of(l, &q, from, LW_CACHE);
	n = get_rows(&q, cache, LW_CACHE, &total);
	if (n < 0) {
		have = 0;
		return;
	}
	base = from;
	have = n;
	l->total = total >= 0 ? total : from + n;
	if (l->top >= l->total)
		l->top = l->total > 0 ? l->total - 1 : 0;
	slider();
}

/* ---- what the rows do ---- */

/* every item in an album, a playlist or a season to the app's list, a
   page at a time; how: ML_REPLACE (the first played) or ML_ADD */
static void songs_of(const ML_ITEM *it, int how)
{
	LEVEL l;
	ML_QUERY q;
	ML_ITEM *page = H->alloc((long)LW_PAGE * (long)sizeof(ML_ITEM));
	char (*line)[ML_ID + 16];
	const char *lp[LW_PAGE];
	const ML_ITEM *ip[LW_PAGE];
	long start = 0, total = -1;
	int n, i, d = depth;
	line = H->alloc((long)LW_PAGE * (long)sizeof(*line));
	if (!page || !line) {
		H->release(page);
		H->release(line);
		H->alert(it->kind == MK_SEASON ? "There isn't the memory for the season's episodes."
					       : "There isn't the memory for the album's songs.");
		return;
	}
	l.what = MQ_IN;
	scpy(l.parent, it->id, ML_ID);
	l.parent_kind = it->kind;
	depth = 1;			/* (query_of: no find text inside one) */
	do {
		query_of(&l, &q, start, LW_PAGE);
		n = get_rows(&q, page, LW_PAGE, &total);
		if (n <= 0)
			break;
		for (i = 0; i < n; i++) {
			ml_line(plat(), page[i].id, line[i], ML_ID + 16);
			lp[i] = line[i];
			ip[i] = &page[i];
			pic_keep(line[i], &page[i]);
		}
		if (!H->play(lp, ip, n, how == ML_REPLACE && start == 0 ? ML_REPLACE : ML_ADD))
			break;
		start += n;
	} while (total < 0 ? n == LW_PAGE : start < total);
	depth = d;
	if (n < 0 && msg[0]) {
		H->alert(msg);
		msg[0] = 0;
	}
	H->release(line);
	H->release(page);
}

/* the pictures of the songs handed to the app's list this session (a
   song's is its album's: the row's), for the bar as one plays; the oldest
   given up for a new one */
#define LW_PICS 256
static struct {
	char line[ML_ID + 16];
	char pic[ML_ID];
} pics[LW_PICS];
static int pics_next;

static void pic_keep(const char *line, const ML_ITEM *it)
{
	int i;
	if (!it->pic[0])
		return;
	for (i = 0; i < LW_PICS; i++)
		if (seq(pics[i].line, line)) {
			scpy(pics[i].pic, it->pic, ML_ID);
			return;
		}
	scpy(pics[pics_next].line, line, ML_ID + 16);
	scpy(pics[pics_next].pic, it->pic, ML_ID);
	pics_next = (pics_next + 1) % LW_PICS;
}

static void song(const ML_ITEM *it, int how)
{
	char line[ML_ID + 16];
	const char *lp[1];
	const ML_ITEM *ip[1];
	ml_line(plat(), it->id, line, sizeof(line));
	lp[0] = line;
	ip[0] = it;
	pic_keep(line, it);
	H->play(lp, ip, 1, how);
}

/* what a row is: one that holds others opens (one found is taken); one
   with media plays; an album, a playlist or a season also plays whole */
static int openable(const ML_ITEM *it)
{
	return it->media == MM_NONE && it->kind != MK_FOUND && depth < LW_DEPTH - 1;
}

static int playable(const ML_ITEM *it)
{
	return it->kind != MK_ARTIST && it->kind != MK_SERIES && it->kind != MK_PODCAST && it->kind != MK_FOUND &&
	       (it->media != MM_NONE || !src());
}

static void open_item(const ML_ITEM *it)
{
	if (!openable(it))
		return;
	depth++;
	ask(MQ_IN, it->id, it->kind, it->name);
	slider();
	again();
}

static void back(void)
{
	if (!depth)
		return;
	depth--;
	msg[0] = 0;
	forget();
	slider();
	again();
}

static int can(int b, const ML_ITEM *it)
{
	if (b == B_CLOSE)
		return 1;
	if (!it)
		return 0;
	if (b == B_PLAYED)
		return src() && it->media != MM_NONE && !it->played;
	if (it->kind == MK_FOUND)
		return b == B_OPEN;	/* (one found subscribed to) */
	if (b == B_OPEN)
		return openable(it);
	if (!shows_but(b))
		return 0;
	/* (an artist, a series, a podcast: opened, not played; an app that
	   plays one item at a time plays only what has media) */
	return playable(it) && (listing() || it->media != MM_NONE);
}

static void play_item(const ML_ITEM *it, int how)
{
	if (!listing()) {
		if (it->media == MM_NONE)
			return;		/* (opened, never played whole) */
		how = ML_REPLACE;
	}
	if (src())
		src_play(it, how);
	else if (it->media != MM_NONE)
		song(it, how);
	else
		songs_of(it, how);
}

static void button(int b)
{
	ML_ITEM *it = row(cur()->pick);
	if (!can(b, it))
		return;
	if (b == B_CLOSE) {
		H->shut();
		return;
	}
	if (b == B_PLAYED)
		src_act(ML_ACT_PLAYED, it);
	else if (it->kind == MK_FOUND)
		src_act(ML_ACT_TAKE, it);
	else if (b == B_OPEN)
		open_item(it);
	else
		play_item(it, b == B_PLAY ? ML_REPLACE : ML_ADD);
}

/* the double click and Return (Erez's, for EPlay): each row's own action,
   its default button's: what holds others opened, its rows listed (Erez,
   29 Nov 2026; Play plays an album); what plays played (Erez, 30 Nov
   2026: any row's default) */
static void twice(const ML_ITEM *it)
{
	if (it->kind == MK_FOUND)
		src_act(ML_ACT_TAKE, (ML_ITEM *)it);
	else if (it->media == MM_NONE)
		open_item(it);
	else
		play_item(it, ML_REPLACE);
}

/* ---- drawing ---- */

static void sub_line(const ML_ITEM *it, char *o, int n)
{
	int k = 0;
	o[0] = 0;
	switch (it->kind) {
	case MK_PODCAST:
		if (it->count > 0)
			k = ml_n(o, k, n, it->count), ml_s(o, k, n, " new");
		break;
	case MK_FOUND:
		ml_s(o, k, n, it->album);	/* (its feed's address) */
		break;
	case MK_EPISODE:
		k = ml_s(o, k, n, it->count ? "new" : it->played ? "played" : it->resume_ms > 0 ? "part played" : "");
		if (it->day)
			k = ml_s(o, k, n, k ? DOT : ""), k = put_day(o, k, n, it->day);
		if (it->len_ms)
			k = ml_s(o, k, n, k > 0 ? DOT : ""), put_time(o, k, n, it->len_ms);
		break;
	case MK_SERIES:
		if (it->year)
			ml_n(o, k, n, it->year);
		break;
	case MK_SEASON:
		if (it->count)
			k = ml_n(o, k, n, it->count), ml_s(o, k, n, it->count == 1 ? " episode" : " episodes");
		break;
	case MK_ARTIST:
		if (it->count)
			k = ml_n(o, k, n, it->count), ml_s(o, k, n, it->count == 1 ? " album" : " albums");
		break;
	case MK_ALBUM:
		k = ml_s(o, k, n, it->artist);
		if (it->year)
			k = ml_s(o, k, n, k ? DOT : ""), ml_n(o, k, n, it->year);
		break;
	case MK_PLAYLIST:
		if (it->count)
			k = ml_n(o, k, n, it->count), k = ml_s(o, k, n, it->count == 1 ? " song" : " songs");
		if (it->len_ms)
			k = ml_s(o, k, n, k > 0 ? DOT : ""), put_time(o, k, n, it->len_ms);
		break;
	default:
		/* (a song; an episode of a series, its series and season as a
		   song's artist and album; a film, its year) */
		k = ml_s(o, k, n, it->artist);
		if (it->album[0] && (depth == 0 || (cur()->parent_kind != MK_ALBUM && cur()->parent_kind != MK_SEASON)))
			k = ml_s(o, k, n, k ? DOT : ""), k = ml_s(o, k, n, it->album);
		if (it->kind == MK_MOVIE && it->year)
			k = ml_s(o, k, n, k > 0 ? DOT : ""), k = ml_n(o, k, n, it->year);
		if (it->len_ms)
			k = ml_s(o, k, n, k > 0 ? DOT : ""), k = put_time(o, k, n, it->len_ms);
		if (it->media == MM_VIDEO && (it->played || it->resume_ms > 0))
			k = ml_s(o, k, n, k > 0 ? DOT : ""), ml_s(o, k, n, it->played ? V_DONE : V_PART);
		break;
	}
}

static void draw_bar(short x, short y, short w, const char *s, int on, int grey)
{
	short h = bar_h();
	H->fill(x, y, w, h, on);
	H->frame(x, y, w, h);
	H->text((short)(x + (w - slen(s) * H->cw) / 2), (short)(y + 3), s, 0,
		(on ? LT_INVERSE : 0) | (grey ? LT_GREY : 0));
}

static void draw_tabs(void)
{
	int i;
	for (i = 0; i < NTABS; i++)
		draw_bar(tab_x(i), tabs_y(), tab_w(i), tab_name(i), tab == i, 0);
	H->text(find_x(), (short)(tabs_y() + 3), "Find:", 0, 0);
	H->fill(find_box_x(), tabs_y(), find_box_w(), bar_h(), 0);
	H->frame(find_box_x(), tabs_y(), find_box_w(), bar_h());
	{
		short most = (short)(find_box_w() / H->cw - 2);
		int n = slen(find);
		const char *s = n > most ? find + n - most : find;
		H->text((short)(find_box_x() + H->cw / 2), (short)(tabs_y() + 3), s, most, 0);
		H->fill((short)(find_box_x() + H->cw / 2 + slen(s) * H->cw), (short)(tabs_y() + 3), 2, H->ch, 1);
	}
	draw_bar(view_x(), tabs_y(), view_w(), "Gallery", gal(), 0);
}

static void draw_path(void)
{
	char p[200];
	int k = 0, i;
	short x = gap();
	LEVEL *l = cur();
	if (depth) {
		draw_bar(x, path_y(), back_w(), "\xAE Back", 0, 0);
		x = (short)(x + back_w() + H->cw);
	}
	k = ml_s(p, k, sizeof(p), tab_name(tab));
	for (i = 1; i <= depth; i++)
		k = ml_s(p, k, sizeof(p), "  \xAF  "), k = ml_s(p, k, sizeof(p), lv[i].name);
	if (l->total >= 0) {
		k = ml_s(p, k, sizeof(p), "  \xAF  ");
		k = ml_s(p, k, sizeof(p), depth == 0 && asked[0] ? "found " : "all ");
		k = ml_n(p, k, sizeof(p), l->total);
	}
	{
		/* too long: its start left out, so the count and where it is show */
		int most = (ww - x - gap()) / H->cw, n = k < 0 ? slen(p) : k;
		const char *s = p;
		if (n > most && most > 3) {
			s = p + n - (most - 3);
			H->text(x, (short)(path_y() + 3), "...", 0, 0);
			x = (short)(x + 3 * H->cw);
			most -= 3;
		}
		H->text(x, (short)(path_y() + 3), s, (short)most, 0);
	}
}

static void draw_row(long i, short y)
{
	ML_ITEM *it = row(i);
	short px = (short)(2 * fline()), x = gap(), tx, most;
	int on = i == cur()->pick;
	char sub[160];
	H->fill(0, y, ww, row_h(), on);
	if (!it)
		return;
	tx = (short)(x + px + H->cw);
	most = (short)((ww - tx - gap()) / fcw());
	{
		char url[400];
		if (!it->pic[0] || !plat() || plat()->picture(H->account(), it->pic, px, url, sizeof(url)) < 0 ||
		    !H->picture(url, x, (short)(y + 2), px))
			H->frame(x, (short)(y + 2), px, px);
	}
	H->text(tx, (short)(y + 2), it->name, most, LT_CONTENT | (on ? LT_INVERSE : 0));
	sub_line(it, sub, sizeof(sub));
	H->text(tx, (short)(y + 2 + fline()), sub, most, LT_CONTENT | (on ? LT_INVERSE : 0));
}

/* (whether a part meets the area asked to be drawn) */
static short da_y, da_h;
static int meets(short y, short h)
{
	return y < da_y + da_h && da_y < y + h;
}

/* item i's tile at x, y: its picture (a frame where it has none) and its
   title centred under it, cut to the tile; the one picked framed twice
   and its title white on black */
static void draw_tile(long i, short x, short y)
{
	ML_ITEM *it = row(i);
	short w = tile_w(), h = tile_h(), px = (short)(x + H->cw), ty = (short)(y + TILE + 4);
	int on = i == cur()->pick, most = (w - 4) / title_w(), n;
	H->fill(x, y, w, h, 0);
	if (!it)
		return;
	{
		char url[400];
		if (!it->pic[0] || !plat() || plat()->picture(H->account(), it->pic, TILE, url, sizeof(url)) < 0 ||
		    !H->picture(url, px, (short)(y + 2), TILE))
			H->frame(px, (short)(y + 2), TILE, TILE);
	}
	if (on) {
		H->frame((short)(px - 2), y, (short)(TILE + 4), (short)(TILE + 4));
		H->frame((short)(px - 3), (short)(y - 1), (short)(TILE + 6), (short)(TILE + 6));
	}
	n = slen(it->name);
	if (n > most)
		n = most;
	if (on)
		H->fill((short)(x + 1), (short)(ty - 1), (short)(w - 2), (short)(title_h() + 1), 1);
	H->text((short)(x + (w - n * title_w()) / 2), ty, it->name, (short)most,
		(fsys() ? LT_SMALL : LT_CONTENT) | (on ? LT_INVERSE : 0));
}

/* the gallery's tiles, and the ground right of and below them */
static void draw_tiles(void)
{
	LEVEL *l = cur();
	int k, n = rows_shown(), pp = per();
	short y0 = rows_y(), right = (short)(gap() + pp * tile_w());
	if (meets(y0, (short)(lines() * tile_h()))) {
		H->fill(0, y0, gap(), (short)(lines() * tile_h()), 0);
		if (right < ww)
			H->fill(right, y0, (short)(ww - right), (short)(lines() * tile_h()), 0);
	}
	for (k = 0; k < n; k++) {
		short x = (short)(gap() + (k % pp) * tile_w()), y = (short)(y0 + (k / pp) * tile_h());
		if (!meets(y, tile_h()))
			continue;
		if (l->total < 0 || l->top + k < l->total)
			draw_tile(l->top + k, x, y);
		else
			H->fill(x, y, tile_w(), tile_h(), 0);
	}
}

static void draw_rows(void)
{
	LEVEL *l = cur();
	int n = rows_shown(), k;
	short y = rows_y();
	if (meets((short)(y - 2), 1))
		H->line(0, (short)(y - 2), ww, (short)(y - 2));
	if (msg[0]) {
		H->fill(0, y, ww, (short)(lines() * line_h()), 0);
		H->text(gap(), (short)(y + H->ch), msg, (short)((ww - 2 * gap()) / H->cw), 0);
		return;
	}
	if (gal())
		draw_tiles();
	else
	for (k = 0; k < n; k++, y = (short)(y + row_h()))
		if (!meets(y, row_h()))
			;			/* (a row the area leaves out: not drawn) */
		else if (l->total < 0 || l->top + k < l->total)
			draw_row(l->top + k, y);
		else
			H->fill(0, y, ww, row_h(), 0);
	if (l->total == 0)
		H->text(gap(), (short)(rows_y() + H->ch), depth == 0 && asked[0] ? "Nothing has that name." : "None.",
			0, 0);
}

static void draw_buttons(void)
{
	ML_ITEM *it = row(cur()->pick);
	int b;
	H->line(0, (short)(buts_y() - H->ch / 2), ww, (short)(buts_y() - H->ch / 2));
	for (b = 0; b < buts(); b++)
		draw_bar(but_x(b), buts_y(), but_w(), but_name[but_of(b)], 0, !can(but_of(b), it));
}

static void lw_draw(short x, short y, short w, short h)
{
	/* only the parts the area meets (the host clips to it): a row picked
	   draws its two rows and the buttons, not the window; the rows fill
	   their own ground, so an area within them is not cleared first (it
	   flickered: Erez, 29 Nov 2026) */
	short ry = rows_y(), rh = (short)(lines() * line_h());
	(void)x, (void)w;
	if (!open_)
		return;
	da_y = y;
	da_h = h;
	if (msg[0] || y < ry || y + h > ry + rh)
		H->fill(x, y, w, h, 0);
	if (meets(tabs_y(), bar_h()))
		draw_tabs();
	if (meets(path_y(), bar_h()))
		draw_path();
	if (meets((short)(ry - 2), (short)(rh + 2)))
		draw_rows();
	if (meets((short)(buts_y() - H->ch / 2), (short)(bar_h() + H->ch / 2)))
		draw_buttons();
}

/* ---- the host's calls ---- */

static void lw_close(void)
{
	int i;
	open_ = 0;
	for (i = 0; i < NTABS; i++)
		if (H->tabs[i].src)
			H->tabs[i].src->close();
	if (cache)
		H->release(cache);
	cache = 0;
	have = 0;
}

static int lw_init(const ML_HOST *h)
{
	int i;
	if (!h || h->major != ML_WIN_MAJOR || h->size < (short)sizeof(ML_HOST) || !h->tabs || h->ntabs < 1 ||
	    h->ntabs > ML_TABS)
		return 0;
	H = h;
	if (tab >= NTABS)
		tab = 0;		/* (another table: its first) */
	ml_app(h->app, h->version);
	for (i = 0; i < NTABS; i++)
		if (h->tabs[i].src)
			h->tabs[i].src->bind(h);
	return 1;
}

static void lw_open(short *w, short *h_)
{
	if (!open_) {
		ww = (short)(LW_COLS * H->cw);
		wh = 0;
		wh = (short)(rows_y() + LW_ROWS * row_h() + H->ch + bar_h() + H->ch / 2 + 2);
		depth = 0;
		if (!plat()) {
			/* (no adapter: the first tab with a source, what the
			   window has without one) */
			int i;
			for (i = 0; i < NTABS && !H->tabs[i].src; i++)
				;
			if (i < NTABS)
				tab = i;
		}
		ask(H->tabs[tab].what, 0, 0, 0);
	}
	open_ = 1;
	H->title(" Library ");
	*w = ww;
	*h_ = wh;
	slider();
}

/* the smallest it is laid out for (the host clips what is past the work
   area) */
static void least(void)
{
	short w = (short)((tab_x(NTABS) / H->cw + 12) * H->cw + view_w() + H->cw),
	      h = (short)(rows_y() + line_h() + H->ch + bar_h() + H->ch);
	if (ww < w)
		ww = w;
	if (wh < h)
		wh = h;
}

static void lw_sized(short w, short h)
{
	ww = w;
	wh = h;
	least();
	cur()->top -= cur()->top % per();	/* (a line's first: the columns may have changed) */
	if (cur()->pick >= 0 && cur()->pick >= cur()->top + rows_shown())
		cur()->top = top_for(cur()->pick);
	if ((cur()->top < base || cur()->top + rows_shown() > base + have) && base + have < cur()->total)
		want = 1;
	slider();
	again();
}

/* the top row moved to t, the cache asked for if it no longer holds it */
static void to_top(long t)
{
	LEVEL *l = cur();
	long most = (nlines(l->total) - lines()) * per();
	t -= t % per();
	if (t > most)
		t = most;
	if (t < 0)
		t = 0;
	if (t == l->top)
		return;
	l->top = t;
	if (t < base || t + rows_shown() > base + have)
		want = base + have < l->total || t < base;
	slider();
	again();
}

/* the Find box drawn again */
static void again_find(void)
{
	if (open_)
		H->redraw(find_box_x(), tabs_y(), find_box_w(), bar_h());
}

/* row i drawn again, if it shows */
static void again_row(long i)
{
	LEVEL *l = cur();
	if (open_ && i >= l->top && i < l->top + rows_shown()) {
		long k = i - l->top;
		if (gal())
			H->redraw((short)(gap() + (k % per()) * tile_w()), (short)(rows_y() + (k / per()) * tile_h()),
				  tile_w(), tile_h());
		else
			H->redraw(0, (short)(rows_y() + k * row_h()), ww, row_h());
	}
}

static void pick(long i)
{
	LEVEL *l = cur();
	long was = l->pick, top = l->top;
	if (l->total <= 0)
		return;
	if (i < 0)
		i = 0;
	if (i >= l->total)
		i = l->total - 1;
	l->pick = i;
	if (i < l->top)
		to_top(i);
	else if (i >= l->top + rows_shown())
		to_top(top_for(i));
	if (l->top != top)
		return;			/* (to_top drew the rows) */
	if (i == was)
		return;
	/* (the two rows and the buttons, which grey by the row picked) */
	again_row(was);
	again_row(i);
	if (open_)
		H->redraw(0, (short)(buts_y() - H->ch / 2), ww, (short)(bar_h() + H->ch / 2));
}

/* the tab's view: the gallery (on) or the list, kept in EPLAY.INF */
static void set_view(int on)
{
	ML_ACCOUNT *a = H->account();
	int bit = 1 << tab;
	if (on == gal())
		return;
	a->views = on ? a->views | bit : a->views & ~bit;
	H->account_saved();
	cur()->top -= cur()->top % per();
	if (cur()->pick >= cur()->top + rows_shown())
		cur()->top = top_for(cur()->pick);
	if (cur()->top < base || cur()->top + rows_shown() > base + have)
		want = 1;
	slider();
	again();
}

static void set_tab(int t)
{
	if (t == tab && !depth)
		return;
	tab = t;
	depth = 0;
	ask(H->tabs[tab].what, 0, 0, 0);
	slider();
	again();
}

static void lw_click(short x, short y, short clicks, short kstate)
{
	int i;
	(void)kstate;
	if (!open_ || (clicks >= 2 && (y < rows_y() || msg[0])))
		return;		/* (a second press: a row's alone; the first did the rest) */
	if (y >= tabs_y() && y < tabs_y() + bar_h()) {
		if (in(x, y, view_x(), tabs_y(), view_w(), bar_h())) {
			set_view(!gal());
			return;
		}
		for (i = 0; i < NTABS; i++)
			if (in(x, y, tab_x(i), tabs_y(), tab_w(i), bar_h()))
				set_tab(i);
		return;
	}
	if (depth && in(x, y, gap(), path_y(), back_w(), bar_h())) {
		back();
		return;
	}
	if (y >= buts_y() && y < buts_y() + bar_h()) {
		for (i = 0; i < buts(); i++)
			if (in(x, y, but_x(i), buts_y(), but_w(), bar_h()))
				button(but_of(i));
		return;
	}
	if (y >= rows_y() && !msg[0]) {
		int k = (y - rows_y()) / line_h();
		LEVEL *l = cur();
		ML_ITEM *it;
		if (gal()) {
			int c = x < gap() ? -1 : (x - gap()) / tile_w();
			if (c < 0 || c >= per())
				return;
			k = k * per() + c;
		}
		if (k >= rows_shown() || l->top + k >= l->total)
			return;
		if (clicks < 2)
			pick(l->top + k);
		else if ((it = row(l->pick)) != 0 && l->pick == l->top + k)
			twice(it);
	}
}

static void search(void)
{
	if (src() && (starts(find, "http://") || starts(find, "https://"))) {
		/* an address: subscribed to at once (its title when it is opened) */
		src()->act(ML_ACT_TAKE, -1, find, 0);
		to_tab_top();
		return;
	}
	if (seq(find, asked) && !depth)
		return;
	scpy(asked, find, LW_FIND);
	depth = 0;
	ask(H->tabs[tab].what, 0, 0, 0);
	slider();
	again();
}

static int lw_key(short ascii, short scan, short kstate)
{
	LEVEL *l = cur();
	ML_ITEM *it;
	int n = slen(find);
	if (!open_)
		return 0;
	switch (scan) {
	case 0x48:
		pick(l->pick < 0 ? l->top : l->pick - per());
		return 1;
	case 0x50:
		pick(l->pick < 0 ? l->top : l->pick + per());
		return 1;
	case 0x4b:			/* (Left and Right: the gallery's; in the list, EPlay's 10 s) */
	case 0x4d:
		if (!gal() || (kstate & 3))
			return 0;
		pick(l->pick < 0 ? l->top : l->pick + (scan == 0x4b ? -1 : 1));
		return 1;
	case 0x47:
		pick(0);
		return 1;
	case 0x53:			/* Del: a podcast no longer subscribed to */
		if (src() && !depth && !asked[0] && (it = row(l->pick)) != 0 && it->kind == MK_PODCAST &&
		    src()->act(ML_ACT_REMOVE, (int)(l->pick - base), "", it)) {
			ask(H->tabs[tab].what, 0, 0, 0);
			slider();
			again();
		}
		return 1;
	}
	if (ascii == 13) {
		if (!seq(find, asked))
			search();
		else if ((it = row(l->pick)) != 0)
			twice(it);
		return 1;
	}
	if (ascii == 27) {			/* Esc: the find text cleared, else back */
		if (find[0]) {
			find[0] = 0;
			search();
		} else
			back();
		again();
		return 1;
	}
	/* (a letter typed or taken back: the Find box alone drawn again) */
	if (ascii == 8) {
		if (n)
			find[n - 1] = 0;
		again_find();
		return 1;
	}
	if ((unsigned char)ascii >= 32 && ascii != 127 && n < LW_FIND - 1) {
		find[n] = (char)ascii;
		find[n + 1] = 0;
		again_find();
		return 1;
	}
	return 0;
}

static void lw_scroll(int how, long to)
{
	LEVEL *l = cur();
	int n = rows_shown();
	long nl = nlines(l->total);
	switch (how) {
	case LS_UP: to_top(l->top - per()); break;
	case LS_DOWN: to_top(l->top + per()); break;
	case LS_PAGEUP: to_top(l->top - n); break;
	case LS_PAGEDOWN: to_top(l->top + n); break;
	default:
		if (nl > lines())
			to_top((nl - lines()) * to / 1000 * per());
		break;
	}
}

/* a source's turn of work (the podcasts' new episodes counted) while
   its tab's top shows: 1 while more is left */
static int src_step(void)
{
	int changed = -1, more;
	if (!src() || depth || asked[0] || !cache)
		return 0;
	more = src()->step(cache, (int)have, &changed);
	if (changed >= 0)
		again();
	return more;
}

static int lw_step(void)
{
	if (!open_)
		return 0;
	if (want) {
		load();
		again();
		return 1;
	}
	return src_step();
}

/* a line played: its address now (the key and the server in Settings,
   never in the list); a source's line its own */
static int lw_stream(const char *line, long at_ms, char *url, int n)
{
	char id[ML_ID];
	const ML_ADAPTER *p;
	const ML_SOURCE *o = src_of(line);
	if (o)
		return o->stream(line, at_ms, url, n);
	p = ml_line_id(line, id);
	if (!p || !H || p != plat())
		return -1;
	return p->stream(H->account(), id, MM_AUDIO, at_ms, url, n);
}

static int lw_picture(const char *line, int px, char *url, int n)
{
	char id[ML_ID];
	const ML_ADAPTER *p = ml_line_id(line, id);
	const char *pic = id;
	int i;
	if (!p || !H || p != plat())
		return -1;
	for (i = 0; i < LW_PICS; i++)
		if (pics[i].line[0] && seq(pics[i].line, line)) {
			pic = pics[i].pic;
			break;
		}
	return p->picture(H->account(), pic, px, url, n);
}

/* an answer's status as why: 1 for 2xx */
static int status_ok(int status, char *why, int wn)
{
	if (status >= 200 && status < 300)
		return 1;
	if (status == 401 || status == 403)
		ml_s(why, 0, wn, "the server turned the sign-in down");
	else
		ml_n(why, ml_s(why, 0, wn, "the server answered "), wn, status);
	return 0;
}

/* the server as Settings took it, made an address: spaces either side
   and a / at the end gone; with no scheme, http:// before it and, where
   no port is given either, Jellyfin's own 8096 (a bare "192.168.1.x"
   was "not an address EPlay can fetch", 7 Dec 2026). With a scheme it is
   as typed: a server behind a proxy on 80 or 443 is meant so. 0 when the
   address won't fit */
static int server_fix(ML_ACCOUNT *a, const ML_ADAPTER *p)
{
	char t[sizeof(a->server)];
	const char *s = a->server, *g = p->tag;
	int n = 0, b = 0, i, k = 0, scheme = 0, port = 0;
	while (s[b] == ' ')
		b++;
	while (s[b + n])
		n++;
	while (n && (s[b + n - 1] == ' ' || s[b + n - 1] == '/'))
		n--;
	if (!n)
		return 1;
	for (i = 0; i + 2 < n; i++)
		if (s[b + i] == ':' && s[b + i + 1] == '/' && s[b + i + 2] == '/')
			scheme = 1;
	if (!scheme) {
		for (i = 0; i < n && s[b + i] != '/'; i++)
			if (s[b + i] == ':')
				port = 1;
		k = ml_s(t, 0, (int)sizeof(t), "http://");
	}
	if (k < 0 || k + n >= (int)sizeof(t))
		return 0;
	for (i = 0; i < n; i++)
		t[k++] = s[b + i];
	t[k] = 0;
	if (!scheme && !port && g[0] == 'j' && g[1] == 'e' && g[2] == 'l' && g[3] == 'l' && g[4] == 'y' &&
	    g[5] == 'f' && g[6] == 'i' && g[7] == 'n' && !g[8])
		k = ml_s(t, k, (int)sizeof(t), ":8096");
	if (k < 0)
		return 0;
	for (i = 0; i <= k; i++)
		a->server[i] = t[i];
	return 1;
}

static int lw_signin(int pn, ML_ACCOUNT *a, const char *password, char *why, int wn)
{
	const ML_ADAPTER *p = pn > 0 ? ml_adapter(pn - 1) : 0;
	ML_REQ r;
	char *d = 0;
	long len = 0;
	int status = 0, ok, i;
	if (!H || !p) {
		ml_s(why, 0, wn, "no platform chosen");
		return 0;
	}
	if (!server_fix(a, p)) {
		ml_s(why, 0, wn, "the server's address is too long");
		return 0;
	}
	if (!a->server[0] || !a->user[0]) {
		ml_s(why, 0, wn, "give the server and the user");
		return 0;
	}
	a->token[0] = a->uid[0] = 0;
	if (p->signin(a, password, &r) < 0) {
		ml_s(why, 0, wn, "the name or password is too long");
		return 0;
	}
	H->busy(1);
	ok = H->http(a->server, &r, 16384, &d, &len, &status, why, wn);
	H->busy(0);
	for (i = 0; i < (int)sizeof(r.body); i++)
		r.body[i] = 0;			/* (the password not left in memory) */
	if (!ok)
		return 0;
	if (status == 401 || status == 403)
		ml_s(why, 0, wn, "the name or password is wrong");
	else if (status != 200) {
		int k = ml_s(why, 0, wn, "the server answered ");
		ml_n(why, k, wn, status);
	} else if (!p->signed_in(a, d, len)) {
		int k = ml_s(why, 0, wn, "the server's answer isn't one ");
		k = ml_s(why, k, wn, ml_app_name);
		ml_s(why, k, wn, " reads");
	}
	H->release(d);
	if (!a->token[0])
		return 0;
	if (open_) {
		depth = 0;
		ask(H->tabs[tab].what, 0, 0, 0);
		slider();
		again();
	}
	return 1;
}

/* a source's line in the app's list heard to ms (-1: to its end), its
   bytes a second (0 not known): kept by the source, and its row changed if
   it is shown */
static void lw_heard(const char *line, long ms, long rate)
{
	const ML_SOURCE *o = src_of(line);
	if (!o)
		return;
	o->heard(line, ms, rate, open_ && src() == o && cache ? cache : 0, (int)have);
	if (open_ && src() == o)
		again();
}

/* where a source's line stopped (0 none), *rate its bytes a second (0 not
   known) */
static long lw_heard_at(const char *line, long *rate)
{
	const ML_SOURCE *o = src_of(line);
	*rate = 0;
	return o ? o->heard_at(line, rate) : 0;
}

/* where an adapter's line stopped, or that it ended, to its server */
static int lw_report(const char *line, long at_ms, int ended, char *why, int wn)
{
	char id[ML_ID], *d = 0;
	const ML_ADAPTER *p = ml_line_id(line, id);
	ML_REQ r;
	long len = 0;
	int status = 0;
	why[0] = 0;
	if (!p || !H || p != plat() || !p->report || !H->account()->token[0])
		return 0;
	if (p->report(H->account(), id, at_ms, ended, &r) < 0) {
		ml_s(why, 0, wn, "the report is too long");
		return 0;
	}
	if (!H->http(H->account()->server, &r, 4096, &d, &len, &status, why, wn))
		return 0;
	H->release(d);
	return status_ok(status, why, wn);
}

const ML_WINOPS ml_winops = {
	lw_init, lw_open, lw_close, lw_sized, lw_draw, lw_click, lw_key, lw_scroll, lw_step, lw_stream, lw_signin,
	lw_heard, lw_heard_at, lw_picture, lw_report
};
