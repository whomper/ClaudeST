/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * libpod.c - the podcasts, a source of the library window's (libwin.h's
 * ML_SOURCE), from EPlay's Podcasts tab (Erez, 28 Nov 2026: a tab as the
 * others, one list: the podcasts, a podcast's episodes; Find subscribes to
 * an address or searches for a name; Del unsubscribes). The podcasts and
 * what has been heard of them are two files beside the app (src/pod.h);
 * a feed is read as it comes (src/rss.h); a search asks gpodder.net's open
 * directory. Its lines are "podcast:<the episode's audio's address>". No
 * C library: everything through the window's host.
 */
#include "libwin.h"
#include "libpod.h"
#include "json.h"
#include "rss.h"
#include "pod.h"

#define POD_SEARCH "https://gpodder.net/search.json?q="	/* (open, no key) */
#define POD_FEED_MAX (4L * 1024 * 1024)	/* a feed read no further (its newest come first) */
#define POD_ROWS 48			/* rows at most (the window's LW_CACHE) */

static const ML_HOST *H;
static POD *pod;			/* PODCASTS.TXT, PODHEARD.TXT; 0 until wanted */
static RSS_EP *eps;			/* the rows' episodes or podcasts found (POD_ROWS) */
static int neps;			/* rows held in eps */
static char showname[RSS_TEXT];		/* the podcast opened */

static int starts(const char *s, const char *p)
{
	while (*p && *s == *p)
		s++, p++;
	return !*p;
}

static int seq(const char *a, const char *b)
{
	while (*a && *a == *b)
		a++, b++;
	return *a == *b;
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

static void item_clear(ML_ITEM *it)
{
	char *c = (char *)it;
	long i;
	for (i = 0; i < (long)sizeof(*it); i++)
		c[i] = 0;
}

static void say(char *msg, int mn, const char *a, const char *b)
{
	int k = ml_s(msg, 0, mn, a);
	if (b)
		ml_s(msg, k, mn, b);
}

static int pod_get(char *msg, int mn)
{
	char *a = 0, *b = 0;
	long an, bn;
	if (pod)
		return 1;
	if (!(pod = H->alloc((long)sizeof(POD)))) {
		if (msg)
			say(msg, mn, "There isn't the memory for the podcasts.", 0);
		return 0;
	}
	an = H->load("PODCASTS.TXT", &a);
	bn = H->load("PODHEARD.TXT", &b);
	pod_read(pod, a, an < 0 ? 0 : an, b, bn < 0 ? 0 : bn);
	H->release(a);
	H->release(b);
	return 1;
}

static void pod_save(void)
{
	long cap = 64L * 1024, n;
	char *t;
	if (!pod || !(pod->dirty_shows || pod->dirty_heard) || !(t = H->alloc(cap)))
		return;
	if (pod->dirty_shows && (n = pod_write_shows(pod, t, cap)) >= 0 && H->save("PODCASTS.TXT", t, n))
		pod->dirty_shows = 0;
	if (pod->dirty_heard && (n = pod_write_heard(pod, t, cap)) >= 0 && H->save("PODHEARD.TXT", t, n))
		pod->dirty_heard = 0;
	H->release(t);
}

/* an episode's state as the window shows it: count 1 new, played, or the
   place heard to */
static void state_of(ML_ITEM *it, const RSS_EP *ep, long seen)
{
	int st = pod_state(pod, ep, seen);
	it->count = st == PE_NEW;
	it->played = (char)(st == PE_PLAYED);
	it->resume_ms = st == PE_PART ? pod_heard_ms(pod, ep) : 0;
	if (st == PE_PART && it->resume_ms <= 0)
		it->resume_ms = 1;		/* (part played, its place not known) */
}

/* a feed's episodes, as they come */
typedef struct {
	RSS rss;
	int n, max;
	long seen, newest;
} FEEDREAD;

static int on_episode(void *ud, const RSS_EP *ep)
{
	FEEDREAD *f = ud;
	if (!ep->mp3)
		return 1;		/* (AAC and video: not played) */
	eps[f->n] = *ep;
	if (ep->date > f->newest)
		f->newest = ep->date;
	return ++f->n < f->max;
}

static int on_piece(void *ud, const char *p, long n)
{
	return rss_feed(&((FEEDREAD *)ud)->rss, p, n);
}

/* a search's answer, collected whole (some KB) */
typedef struct {
	char *b;
	long n, cap;
} TEXTREAD;

static int on_text(void *ud, const char *p, long n)
{
	TEXTREAD *t = ud;
	long k;
	for (k = 0; k < n && t->n < t->cap - 1; k++)
		t->b[t->n++] = p[k];
	t->b[t->n] = 0;
	return t->n < t->cap - 1;
}

static int search(const char *find, ML_ITEM *it, int max, char *msg, int mn)
{
	char url[RSS_URL], why[96], key[16];
	TEXTREAD t;
	JS j;
	int k = ml_s(url, 0, sizeof(url), POD_SEARCH), n = 0;
	k = ml_enc(url, k, sizeof(url), find);
	t.cap = 128L * 1024;
	t.n = 0;
	if (k < 0 || !(t.b = H->alloc(t.cap))) {
		say(msg, mn, "The search is too long.", 0);
		return -1;
	}
	t.b[0] = 0;
	if (!H->fetch(url, t.cap, on_text, &t, why, sizeof(why))) {
		H->release(t.b);
		say(msg, mn, "The podcasts' directory didn't answer: ", why);
		return -1;
	}
	js_init(&j, t.b, t.n);
	if (js_arr(&j))
		while (js_item(&j) && n < max) {
			RSS_EP *e = &eps[n];
			item_clear(&it[n]);
			e->title[0] = e->url[0] = 0;
			if (!js_obj(&j))
				break;
			while (js_key(&j, key, sizeof(key)))
				if (seq(key, "title"))
					js_text(&j, e->title, RSS_TEXT);
				else if (seq(key, "url"))
					js_str(&j, e->url, RSS_URL);
				else
					js_skip(&j);
			if (j.bad)
				break;
			if (starts(e->url, "http") && e->title[0]) {
				it[n].kind = MK_FOUND;
				scpy(it[n].name, e->title, ML_NAME);
				scpy(it[n].album, e->url, ML_SUB);	/* (its feed's address, shown) */
				n++;
			}
		}
	H->release(t.b);
	return n;
}

/* the rows: the podcasts, those found, or one's episodes (all held) */
static int p_rows(int depth, const char *parent, const char *find, ML_ITEM *it, int max, char *msg, int mn)
{
	int i, n;
	neps = 0;
	if (max > POD_ROWS)
		max = POD_ROWS;
	if (!pod_get(msg, mn))
		return -1;
	if (!eps && !(eps = H->alloc((long)POD_ROWS * (long)sizeof(RSS_EP)))) {
		say(msg, mn, "There isn't the memory for the episodes.", 0);
		return -1;
	}
	if (!depth && find[0]) {
		n = search(find, it, max, msg, mn);
		neps = n > 0 ? n : 0;
		return n;
	}
	if (!depth) {
		for (i = 0; i < pod->nshow && i < max; i++) {
			item_clear(&it[i]);
			it[i].kind = MK_PODCAST;
			ml_n(it[i].id, 0, ML_ID, i);	/* (its place in pod: what opens it) */
			it[i].count = pod->show[i].fresh;
			scpy(it[i].name, pod->show[i].title[0] ? pod->show[i].title : pod->show[i].url, ML_NAME);
		}
		if (!i)
			say(msg, mn, "No podcasts yet: type a podcast's name or its feed's address in Find, then Return.",
			    0);
		return i;
	}
	{
		/* a podcast opened: its feed read as far as its newest rows */
		POD_SHOW *sh;
		FEEDREAD *f;
		char why[96];
		int si = 0, k, fresh = 0;
		for (k = 0; parent[k] >= '0' && parent[k] <= '9'; k++)
			si = si * 10 + (parent[k] - '0');
		if (!k || si >= pod->nshow)
			return 0;
		sh = &pod->show[si];
		if (!(f = H->alloc((long)sizeof(FEEDREAD)))) {
			say(msg, mn, "There isn't the memory to read the feed.", 0);
			return -1;
		}
		rss_init(&f->rss, on_episode, f);
		f->n = 0;
		f->max = max;
		f->seen = sh->seen;
		f->newest = 0;
		if (!H->fetch(sh->url, POD_FEED_MAX, on_piece, f, why, sizeof(why)) && !f->n) {
			H->release(f);
			say(msg, mn, "The podcast's feed didn't come: ", why);
			return -1;
		}
		scpy(showname, f->rss.show.title[0] ? f->rss.show.title : sh->title, RSS_TEXT);
		for (i = 0; i < f->n; i++) {
			item_clear(&it[i]);
			it[i].kind = MK_EPISODE;
			it[i].media = MM_AUDIO;
			state_of(&it[i], &eps[i], sh->seen);
			fresh += it[i].count;
			it[i].day = eps[i].date;
			it[i].len_ms = eps[i].len_ms;
			scpy(it[i].name, eps[i].title, ML_NAME);
			scpy(it[i].artist, showname, ML_SUB);
		}
		n = neps = f->n;
		if (f->rss.show.title[0] && !seq(sh->title, f->rss.show.title)) {
			scpy(sh->title, f->rss.show.title, RSS_TEXT);
			pod->dirty_shows = 1;
		}
		if (f->newest > sh->seen) {
			sh->seen = f->newest;	/* (new until it was looked at) */
			pod->dirty_shows = 1;
		}
		sh->fresh = fresh;
		H->release(f);
		pod_save();
		if (!n) {
			int m = ml_s(msg, 0, mn, "No episodes ");
			m = ml_s(msg, m, mn, ml_app_name);
			ml_s(msg, m, mn, " plays (MP3) in this feed.");
		}
		return n;
	}
}

static int p_line(int i, char *out, int n)
{
	if (!eps || i < 0 || i >= neps)
		return -1;
	return ml_s(out, ml_s(out, 0, n, "podcast:"), n, eps[i].url);
}

static int p_act(int what, int i, const char *find, ML_ITEM *it)
{
	if (!pod_get(0, 0))
		return 0;
	if (what == ML_ACT_TAKE) {
		const char *url = i < 0 ? find : eps && i < neps ? eps[i].url : 0;
		if (!url)
			return 0;
		if (pod_add(pod, url, i < 0 ? "" : eps[i].title) < 0)
			H->alert("No more podcasts: remove one first.");
		pod_save();
		return 1;
	}
	if (what == ML_ACT_PLAYED) {
		if (!eps || i < 0 || i >= neps)
			return 0;
		pod_set(pod, eps[i].url, -1, 0);
		it->played = 1;
		it->count = 0;
		it->resume_ms = 0;
		pod_save();
		return 0;
	}
	if (what == ML_ACT_REMOVE && it && it->kind == MK_PODCAST) {
		int si = 0, k;
		for (k = 0; it->id[k] >= '0' && it->id[k] <= '9'; k++)
			si = si * 10 + (it->id[k] - '0');
		if (k)
			pod_remove(pod, si);
		pod_save();
		return 1;
	}
	return 0;
}

/* a podcast's feed looked at for its new episodes (the list's count), as
   far as its newest POD_ROWS */
typedef struct {
	RSS rss;
	long seen, newest;
	int fresh, n;
} FRESHREAD;

static int on_fresh(void *ud, const RSS_EP *ep)
{
	FRESHREAD *f = ud;
	if (!ep->mp3)
		return 1;
	if (ep->date > f->newest)
		f->newest = ep->date;
	f->fresh += ep->date > f->seen;
	return ++f->n < POD_ROWS;
}

static int on_fresh_piece(void *ud, const char *p, long n)
{
	return rss_feed(&((FRESHREAD *)ud)->rss, p, n);
}

/* the next podcast not looked at yet this time (fresh -1): its feed read
   and its count of new episodes set (a podcast never opened has none: all
   of it is new when it is). Each open of the window, once a turn, while
   the list of podcasts is shown: 1 while more are left */
static int p_step(ML_ITEM *it, int n, int *changed)
{
	FRESHREAD *f;
	POD_SHOW *sh;
	char why[96];
	int i;
	*changed = -1;
	if (!pod)
		return 0;
	for (i = 0; i < pod->nshow && pod->show[i].fresh >= 0; i++)
		;
	if (i == pod->nshow)
		return 0;
	sh = &pod->show[i];
	sh->fresh = 0;			/* (looked at, whatever comes: not again this time) */
	if (!(f = H->alloc((long)sizeof(FRESHREAD))))
		return 0;
	rss_init(&f->rss, on_fresh, f);
	f->seen = sh->seen;
	f->newest = 0;
	f->fresh = f->n = 0;
	H->busy(1);
	H->fetch(sh->url, POD_FEED_MAX, on_fresh_piece, f, why, sizeof(why));
	H->busy(0);
	if (sh->seen)
		sh->fresh = f->fresh;	/* (never opened yet: no count, all of it new inside) */
	H->release(f);
	if (i < n && it[i].kind == MK_PODCAST) {
		it[i].count = sh->fresh;
		*changed = i;
	}
	pod_save();
	return 1;
}

/* an episode in the app's list ("podcast:<its audio's address>") heard to
   ms (-1: to its end), its bytes a second (0 not known): PODHEARD.TXT, and
   its row if it is shown */
static void p_heard(const char *line, long ms, long rate, ML_ITEM *it, int n)
{
	const char *u = line + 8;
	int i;
	if (!starts(line, "podcast:") || !pod_get(0, 0))
		return;
	pod_set(pod, u, ms, rate);
	pod_save();
	if (eps && it)
		for (i = 0; i < n && i < neps; i++)
			if (it[i].kind == MK_EPISODE && seq(eps[i].url, u)) {
				it[i].played = (char)(ms < 0);
				it[i].count = 0;
				it[i].resume_ms = ms > 0 ? ms : 0;
			}
}

static long p_heard_at(const char *line, long *rate)
{
	*rate = 0;
	if (!starts(line, "podcast:") || !pod_get(0, 0))
		return 0;
	return pod_heard_at(pod, line + 8, rate);
}

/* an episode's own address (at_ms: from where it stopped, the player's) */
static int p_stream(const char *line, long at_ms, char *url, int n)
{
	(void)at_ms;
	if (!starts(line, "podcast:"))
		return -1;
	return ml_s(url, 0, n, line + 8);
}

static void p_close(void)
{
	pod_save();
	if (pod)
		H->release(pod);	/* (read again at the next open, its feeds looked at again) */
	pod = 0;
	if (eps)
		H->release(eps);
	eps = 0;
	neps = 0;
}

static void p_bind(const ML_HOST *h)
{
	H = h;
}

const ML_SOURCE ml_podcasts = { "podcast", 1, p_bind, p_rows, p_line, p_act, p_step, p_heard, p_heard_at,
				p_stream, p_close };
