/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * repo.c - the Library's client (repo.h; the protocol is EPDF's
 * docs/LIBRARY.md), on ftp.c.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "repo.h"
#include "charset.h"
#include "util.h"

static void wipe(void *p, long n)
{
	volatile char *v = p;
	while (n-- > 0)
		*v++ = 0;
}

static int failed(REPO *r, const char *what)
{
	if (conn_stop)
		return REPO_STOPPED;
	snprintf(r->err, sizeof(r->err), "%.40s%s%.150s", what, r->f->err[0] || r->f->reply[0] ? ": " : "",
		 r->f->err[0] ? r->f->err : r->f->reply);
	return 0;
}

/* a path, name or words going into a command line: a CR or LF in it would
   end the command early and start another, so it is refused here */
static int line_safe(REPO *r, const char *s)
{
	if (s && strpbrk(s, "\r\n")) {
		snprintf(r->err, sizeof(r->err), "A name with a line break in it can't be sent");
		return 0;
	}
	return 1;
}

/* the 450 answers' kinds (their words are the Pi's: LIBRARY.md) */
static int answer450(REPO *r, long *ver)
{
	const char *t = r->f->reply;
	if (r->f->code != 450)
		return 0;
	if (!strncmp(t, "the PDF needs a password", 24))
		return REPO_PASSWORD;
	if (!strncmp(t, "changed elsewhere", 17)) {
		if (ver)
			*ver = atol(t + 17);
		return REPO_CHANGED;
	}
	if (!strncmp(t, "already there", 13)) {
		if (ver)
			*ver = atol(t + 13);
		return REPO_THERE;
	}
	return 0;
}

REPO *repo_open(const char *host, unsigned short port, const char *pass, char *err, int errlen)
{
	REPO *r = calloc(1, sizeof(REPO));
	if (!r) {
		snprintf(err, errlen, "out of memory");
		return 0;
	}
	r->f = ftp_open(host, port, "library", pass && pass[0] ? pass : "-", FTP_PLAIN, err, errlen);
	if (!r->f) {
		free(r);
		return 0;
	}
	r->sort = -1;
	r->cache_max = 4L * 1024 * 1024;
	return r;
}

static void copy_name(REPO *r, const struct repo_copy *c, char *out, int n)
{
	if (c->id)
		snprintf(out, n, "%sl%ldv%ld.pdf", r->cache, c->id, c->ver);
	else
		snprintf(out, n, "%slt%ld.pdf", r->cache, c->ver);
}

static void forget(REPO *r, int i)
{
	char p[200];
	copy_name(r, &r->copy[i], p, sizeof(p));
	pf_remove(p);
	memmove(&r->copy[i], &r->copy[i + 1], (size_t)(r->ncopy - i - 1) * sizeof(r->copy[0]));
	r->ncopy--;
}

void repo_close(REPO *r)
{
	if (!r)
		return;
	while (r->ncopy)
		forget(r, 0);
	ftp_close(r->f);
	free(r);
}

/* ---- the parsers ---- */

/* "WORD N N ..." (the Library's final replies): after the word, up to n numbers into v; how many there were.
   (No sscanf: the Atari's libc has none) */
static int numbers(const char *s, const char *word, long *v, int n, const char **rest)
{
	size_t k = strlen(word);
	int i;
	if (strncmp(s, word, k) || s[k] != ' ')
		return 0;
	s += k;
	for (i = 0; i < n; i++) {
		char *e;
		while (*s == ' ')
			s++;
		v[i] = strtol(s, &e, 10);
		if (e == s)
			break;
		s = e;
	}
	while (*s == ' ')
		s++;
	if (rest)
		*rest = s;
	return i;
}

/* YYYYMMDDHHMM[SS...] (UTC) */
static CTIME stamp(const char *p)
{
	int v[5], i;
	static const char w[5] = { 4, 2, 2, 2, 2 };
	if (strlen(p) < 12)
		return CT_NONE;
	for (i = 0; i < 5; i++) {
		char b[5];
		memcpy(b, p, (size_t)w[i]);
		b[(int)w[i]] = 0;
		v[i] = atoi(b);
		p += w[i];
	}
	return ct_make(v[0], v[1], v[2], v[3], v[4]);
}

int repo_parse_mlsd(char *line, REPO_ENT *e)
{
	char *sp = strstr(line, "; "), *fact, *next;
	memset(e, 0, sizeof(*e));
	e->size = -1;
	e->mtime = CT_NONE;
	e->added = CT_NONE;
	if (!sp)
		return 0;
	*sp = 0;
	e->name = sp + 2;
	for (fact = line; fact && *fact; fact = next) {
		char *eq = strchr(fact, '=');
		next = strchr(fact, ';');
		if (next)
			*next++ = 0;
		if (!eq)
			continue;
		*eq++ = 0;
		if (!strcasecmp(fact, "type")) {
			if (!strcasecmp(eq, "cdir") || !strcasecmp(eq, "pdir"))
				return 0;
			e->dir = !strcasecmp(eq, "dir");
		} else if (!strcasecmp(fact, "size"))
			e->size = atol(eq);
		else if (!strcasecmp(fact, "modify"))
			e->mtime = stamp(eq);
		else if (!strcasecmp(fact, "AERA.added"))
			e->added = stamp(eq);
		else if (!strcasecmp(fact, "AERA.state"))
			e->state = !strcasecmp(eq, "ready") ? REPO_ST_READY : !strcasecmp(eq, "making") ? REPO_ST_MAKING :
				   !strcasecmp(eq, "locked") ? REPO_ST_LOCKED : REPO_ST_NONE;
		else if (!strcasecmp(fact, "AERA.kind"))
			e->word = !strcasecmp(eq, "word");
		else if (!strcasecmp(fact, "AERA.id"))
			e->id = atol(eq);
		else if (!strcasecmp(fact, "AERA.ver"))
			e->ver = atol(eq);
		else if (!strcasecmp(fact, "AERA.pages")) {
			long k = atol(eq);
			e->pages = (short)(k > 32767 ? 32767 : k < 0 ? 0 : k);
		} else if (!strcasecmp(fact, "AERA.locked"))
			e->locked = atoi(eq) != 0;
	}
	return e->name[0] != 0;
}

int repo_parse_hit(char *line, REPO_HIT *h)
{
	char *f[5];
	int i;
	long k;
	f[0] = line;
	for (i = 1; i < 5; i++) {
		f[i] = strchr(f[i - 1], '\t');
		if (!f[i])
			return 0;
		*f[i]++ = 0;
	}
	h->id = atol(f[0]);
	h->ver = atol(f[1]);
	k = atol(f[2]);
	h->pages = (short)(k > 32767 ? 32767 : k);
	k = atol(f[3]);
	h->hit = (short)(k > 32767 ? 32767 : k);
	h->snip = "";
	{
		char *tab = strchr(f[4], '\t');	/* the sixth field, a snippet (the AERA Gateway 1.90 on) */
		if (tab) {
			*tab++ = 0;
			h->snip = tab;
			if ((tab = strchr(tab, '\t')) != NULL)	/* (fields after it: a later Gateway's) */
				*tab = 0;
		}
	}
	h->path = f[4];
	return h->id > 0 && h->path[0] == '/';
}

int repo_parse_trash(char *line, REPO_TRASH *t)
{
	char *f[7];
	int i;
	long k;
	f[0] = line;
	for (i = 1; i < 7; i++) {
		f[i] = strchr(f[i - 1], '\t');
		if (!f[i])
			return 0;
		*f[i]++ = 0;
	}
	if ((line = strchr(f[6], '\t')) != NULL)
		*line = 0;
	t->name = f[0];
	t->id = atol(f[1]);
	t->ver = atol(f[2]);
	t->when = stamp(f[3]);
	k = atol(f[4]);
	t->pages = (short)(k > 32767 ? 32767 : k < 0 ? 0 : k);
	t->size = atol(f[5]);
	t->path = f[6];
	return t->name[0] != 0 && !strchr(t->name, '/');
}

int repo_parse_work(const char *reply, long *done, long *of)
{
	const char *p = strstr(reply, "work ");
	if (!p)
		return 0;
	*done = atol(p + 5);
	p = strstr(p, " of ");
	*of = p ? atol(p + 4) : 0;
	return 1;
}

/* ---- browsing and searching ---- */

/* the lines of a data connection's answer, each (CR LF taken off) to line() */
static void lines(SBUF *b, void (*line)(char *s, void *u), void *u)
{
	char *s = b->s, *e;
	unsigned long t = pf_ms();
	if (!s)
		return;
	for (; *s; s = e) {
		e = strchr(s, '\n');
		if (e)
			*e++ = 0;
		else
			e = s + strlen(s);
		if (*s && s[strlen(s) - 1] == '\r')
			s[strlen(s) - 1] = 0;
		if (*s)
			line(s, u);
		if (pf_idle && pf_ms() - t >= 40) {
			pf_idle();
			t = pf_ms();
		}
	}
}

struct each_ent { void (*each)(const REPO_ENT *e, void *u); void *u; };
static void ent_line(char *s, void *u)
{
	struct each_ent *x = u;
	REPO_ENT e;
	if (repo_parse_mlsd(s, &e))
		x->each(&e, x->u);
}

/* SITE SORT, sent only when it changes */
static int sort(REPO *r, int by, int desc)
{
	static const char *const word[6] = { "name", "modify", "size", "pages", "added", "state" };
	char cmdline[40];
	if (by < 0 || by > 5)
		by = 0;
	if (by != r->sort || desc != r->desc) {
		snprintf(cmdline, sizeof(cmdline), "SITE SORT %s %s", word[by], desc ? "desc" : "asc");
		if (ftp_quote(r->f, cmdline) / 100 != 2)
			return failed(r, "Can't sort");
		r->sort = (short)by;
		r->desc = (short)desc;
	}
	return 1;
}

/* a list over the data connection (cmdline), its lines to line(u); 0 or REPO_STOPPED with r->err */
static int listed(REPO *r, const char *cmdline, const char *what, void (*line)(char *s, void *u), void *u)
{
	SBUF b;
	int code;
	sb_init(&b);
	code = ftp_data(r->f, cmdline, &b, 0, 0, 0);
	if (code / 100 != 2) {
		sb_free(&b);
		return failed(r, what);
	}
	lines(&b, line, u);
	sb_free(&b);
	return 1;
}

/* a number after word in the last reply ("226 found 3 ready 1"), 0 if none */
static long said(REPO *r, const char *word)
{
	const char *p = strstr(r->f->reply, word);
	return p ? atol(p + strlen(word)) : 0;
}

int repo_list(REPO *r, const char *dir, int by, int desc, void (*each)(const REPO_ENT *e, void *u), void *u)
{
	char cmdline[600];
	struct each_ent x;
	SBUF b;
	int code, k;
	if (!line_safe(r, dir))
		return 0;
	if ((k = sort(r, by, desc)) != 1)
		return k;
	snprintf(cmdline, sizeof(cmdline), "MLSD %s", dir);
	sb_init(&b);
	code = ftp_data(r->f, cmdline, &b, 0, 0, 0);
	if (code / 100 != 2) {
		sb_free(&b);
		return failed(r, "Can't list the folder");
	}
	x.each = each;
	x.u = u;
	lines(&b, ent_line, &x);
	sb_free(&b);
	return 1;
}

struct each_hit { void (*each)(const REPO_HIT *h, void *u); void *u; };
static void hit_line(char *s, void *u)
{
	struct each_hit *x = u;
	REPO_HIT h;
	if (repo_parse_hit(s, &h))
		x->each(&h, x->u);
}

int repo_search(REPO *r, const char *dir, const char *words, int from, int count,
		void (*each)(const REPO_HIT *h, void *u), void *u, long *total)
{
	char cmdline[600];
	struct each_hit x;
	SBUF b;
	int code;
	*total = 0;
	if (!line_safe(r, dir) || !line_safe(r, words))
		return 0;
	if (count > 50)
		count = 50;
	snprintf(cmdline, sizeof(cmdline), "CWD %s", dir);
	if (ftp_quote(r->f, cmdline) / 100 != 2)
		return failed(r, "Can't search there");
	snprintf(cmdline, sizeof(cmdline), "SITE SEARCH %d %d %s", from, count, words);
	sb_init(&b);
	code = ftp_data(r->f, cmdline, &b, 0, 0, 0);
	if (code / 100 != 2) {
		sb_free(&b);
		return failed(r, "Can't search");
	}
	{
		const char *p = strstr(r->f->reply, "found ");
		*total = p ? atol(p + 6) : 0;
	}
	x.each = each;
	x.u = u;
	lines(&b, hit_line, &x);
	sb_free(&b);
	return 1;
}

/* ---- the Library window's lists (the AERA Gateway 1.90 on) ---- */

static int in_dir(REPO *r, const char *dir)
{
	char cmdline[600];
	if (!line_safe(r, dir))
		return 0;
	snprintf(cmdline, sizeof(cmdline), "CWD %s", dir);
	if (ftp_quote(r->f, cmdline) / 100 != 2)
		return failed(r, "Can't go there");
	return 1;
}

int repo_find_title(REPO *r, const char *dir, const char *words, int by, int desc, int from, int count,
		    void (*each)(const REPO_ENT *e, void *u), void *u, long *total, long *ready)
{
	char cmdline[600];
	struct each_ent x;
	int k;
	*total = *ready = 0;
	if (!line_safe(r, words))
		return 0;
	if ((k = in_dir(r, dir)) != 1 || (k = sort(r, by, desc)) != 1)
		return k;
	if (count > 50)
		count = 50;
	snprintf(cmdline, sizeof(cmdline), "SITE FIND TITLE %d %d%s%s", from, count, words[0] ? " " : "", words);
	x.each = each;
	x.u = u;
	if ((k = listed(r, cmdline, "Can't find", ent_line, &x)) != 1)
		return k;
	*total = said(r, "found ");
	*ready = said(r, "ready ");
	return 1;
}

int repo_recent(REPO *r, int from, int count, void (*each)(const REPO_ENT *e, void *u), void *u, long *total)
{
	char cmdline[60];
	struct each_ent x;
	int k;
	*total = 0;
	if (count > 50)
		count = 50;
	snprintf(cmdline, sizeof(cmdline), "SITE FIND RECENT %d %d", from, count);
	x.each = each;
	x.u = u;
	if ((k = listed(r, cmdline, "Can't list the recent documents", ent_line, &x)) != 1)
		return k;
	*total = said(r, "found ");
	return 1;
}

struct each_trash { void (*each)(const REPO_TRASH *t, void *u); void *u; };
static void trash_line(char *s, void *u)
{
	struct each_trash *x = u;
	REPO_TRASH t;
	if (repo_parse_trash(s, &t))
		x->each(&t, x->u);
}

int repo_trash_list(REPO *r, int from, int count, void (*each)(const REPO_TRASH *t, void *u), void *u,
		    long *total)
{
	char cmdline[60];
	struct each_trash x;
	int k;
	*total = 0;
	if (count > 50)
		count = 50;
	snprintf(cmdline, sizeof(cmdline), "SITE TRASH LIST %d %d", from, count);
	x.each = each;
	x.u = u;
	if ((k = listed(r, cmdline, "Can't list the trash", trash_line, &x)) != 1)
		return k;
	*total = said(r, "found ");
	return 1;
}

int repo_trash_restore(REPO *r, const char *name, char *where, int wherelen, long *id, long *ver)
{
	char cmdline[600];
	const char *rest = 0;
	long v[2] = { 0, 0 };
	if (!line_safe(r, name))
		return 0;
	snprintf(cmdline, sizeof(cmdline), "SITE TRASH RESTORE %s", name);
	if (ftp_quote(r->f, cmdline) / 100 != 2)
		return failed(r, "Can't restore it");
	/* "226 restored 318 6 /Manuals/Atari ST Internals.pdf" */
	numbers(r->f->reply, "restored", v, 2, &rest);
	*id = v[0];
	*ver = v[1];
	if (where && wherelen > 0)
		snprintf(where, (size_t)wherelen, "%s", rest && *rest == '/' ? rest : "");
	return 1;
}

int repo_trash_empty(REPO *r, long *n)
{
	long v = 0;
	if (ftp_quote(r->f, "SITE TRASH EMPTY") / 100 != 2)
		return failed(r, "Can't empty the trash");
	numbers(r->f->reply, "emptied", &v, 1, 0);
	*n = v;
	return 1;
}

int repo_prepare_later(REPO *r, const char *path)
{
	char cmdline[600];
	int k;
	if (!line_safe(r, path))
		return 0;
	snprintf(cmdline, sizeof(cmdline), "SITE PREPARE LATER %s", path);
	if (ftp_quote(r->f, cmdline) / 100 == 2)
		return 1;
	if (r->f->code == 450 && !strncmp(r->f->reply, "protected", 9))
		return REPO_PASSWORD;
	k = answer450(r, 0);
	return k ? k : failed(r, "Can't have it made");
}

int repo_delete(REPO *r, const char *path, int dir)
{
	char cmdline[600];
	if (!line_safe(r, path))
		return 0;
	snprintf(cmdline, sizeof(cmdline), "%s %s", dir ? "RMD" : "DELE", path);
	if (ftp_quote(r->f, cmdline) / 100 != 2)
		return failed(r, dir ? "Can't delete the folder" : "Can't delete it");
	return 1;
}

/* ---- the variant ---- */

int repo_variant(REPO *r, const char *const *opt, int n, const char *password)
{
	char cmdline[600];
	int i;
	if (ftp_quote(r->f, "SITE VARIANT RESET") / 100 != 2)
		return failed(r, "Can't set how the documents are made");
	r->variant = 0;
	for (i = 0; i < n; i++) {
		if (!line_safe(r, opt[i]))
			return 0;
		snprintf(cmdline, sizeof(cmdline), "SITE VARIANT %s", opt[i]);
		if (ftp_quote(r->f, cmdline) / 100 != 2)
			return failed(r, "Can't set how the documents are made");
		r->variant = 1;
	}
	if (password && password[0]) {
		/* Base64 in pieces of at most 480 characters, each a line of its own, last of the variant's
		   (LIBRARY.md: joined at PREPARE, dropped after it) */
		long len = 0, at;
		char *b = base64_encode(password, (long)strlen(password), 0, &len);
		int code = 0;
		if (!b)
			return failed(r, "out of memory");
		for (at = 0; at < len; at += 480) {
			long k = len - at > 480 ? 480 : len - at;
			snprintf(cmdline, sizeof(cmdline), "SITE VARIANT password=%.*s", (int)k, b + at);
			code = ftp_quote_secret(r->f, cmdline, 2);
			wipe(cmdline, sizeof(cmdline));
			if (code / 100 != 2)
				break;
		}
		wipe(b, len);
		free(b);
		if (code == 501 && strstr(r->f->reply, "password"))
			return REPO_OLD;
		if (code / 100 != 2)
			return failed(r, "Can't give the password");
	}
	return 1;
}

/* ---- fetching ---- */

static void (*work_fn)(long done, long of);
static long work_of;
static void work_reply(const char *reply)
{
	long d, o;
	if (work_fn && repo_parse_work(reply, &d, &o))
		work_fn(d, o);
}
static void work_bytes(long done)
{
	if (work_fn)
		work_fn(done, work_of);
}

/* room in the cache for want more bytes: the oldest copies go */
static void make_room(REPO *r, long want)
{
	long used = 0;
	int i;
	for (i = 0; i < r->ncopy; i++)
		used += r->copy[i].size;
	for (i = 0; i < r->ncopy && used + want > r->cache_max;)
		if (r->copy[i].id) {
			used -= r->copy[i].size;
			forget(r, i);
		} else
			i++;
	if (r->ncopy == (int)(sizeof(r->copy) / sizeof(r->copy[0])))
		forget(r, 0);
}

int repo_fetch(REPO *r, const char *path, int locked, void (*work)(long done, long of), char *local, int n,
	       long *id, long *ver)
{
	char cmdline[600];
	long bytes = 0;
	int code, i;
	struct repo_copy c;
	if (!line_safe(r, path))
		return 0;
	snprintf(cmdline, sizeof(cmdline), "SITE PREPARE %s", path);
	work_fn = work;
	code = ftp_quote(r->f, cmdline);
	while (code / 100 == 1) {
		work_reply(r->f->reply);
		code = ftp_reply_next(r->f);
	}
	if (code / 100 != 2) {
		int k = answer450(r, 0);
		work_fn = 0;
		return k ? k : failed(r, "Can't make the document");
	}
	{
		long v[3];
		if (numbers(r->f->reply, "ready", v, 3, 0) == 3) {
			*id = v[0];
			*ver = v[1];
			bytes = v[2];
		} else
			bytes = -1;
	}
	if (bytes < 0) {
		work_fn = 0;
		return failed(r, "The Library's answer wasn't understood");
	}
	c.id = locked ? 0 : *id;
	c.ver = locked ? ++r->tmp : *ver;
	c.size = bytes;
	copy_name(r, &c, local, n);
	if (!locked)
		for (i = 0; i < r->ncopy; i++)
			if (r->copy[i].id == c.id && r->copy[i].ver == c.ver && pf_size(local) == bytes) {
				struct repo_copy keep = r->copy[i];	/* (the newest now) */
				memmove(&r->copy[i], &r->copy[i + 1], (size_t)(r->ncopy - i - 1) * sizeof(keep));
				r->copy[r->ncopy - 1] = keep;
				work_fn = 0;
				return 1;
			}
	make_room(r, bytes);
	work_of = bytes;
	ftp_progress = work_bytes;
	code = ftp_get(r->f, path, local, 0, bytes, 0, 0);
	ftp_progress = 0;
	work_fn = 0;
	if (code != 1) {
		pf_remove(local);
		return code < 0 ? REPO_STOPPED : failed(r, "Can't fetch the document");
	}
	r->copy[r->ncopy++] = c;
	return 1;
}

/* ---- storing ---- */

static int stored(REPO *r, char *kept, int keptlen, long *id, long *ver)
{
	long v[2];
	const char *k = "";
	if (numbers(r->f->reply, "stored", v, 2, &k) < 2)
		return failed(r, "The Library's answer wasn't understood");
	*id = v[0];
	*ver = v[1];
	if (kept)
		snprintf(kept, keptlen, "%.*s", (int)strcspn(k, " "), k);
	return 1;
}

static int base(REPO *r, long b)
{
	char cmdline[40];
	if (b < 0)
		snprintf(cmdline, sizeof(cmdline), "SITE BASE ANY");
	else
		snprintf(cmdline, sizeof(cmdline), "SITE BASE %ld", b);
	return ftp_quote(r->f, cmdline) / 100 == 2;
}

int repo_store(REPO *r, const char *local, const char *path, long b, char *kept, int keptlen, long *id, long *ver)
{
	long size = pf_size(local);
	int code, k;
	if (!line_safe(r, path))
		return 0;
	if (!base(r, b))
		return failed(r, "Can't store it");
	code = ftp_put(r->f, local, path, 0, size, 0);
	if (code < 0)
		return REPO_STOPPED;
	if (code != 1 || r->f->code / 100 != 2) {
		k = answer450(r, ver);
		return k ? k : failed(r, "Can't store it");
	}
	return stored(r, kept, keptlen, id, ver);
}

int repo_edit(REPO *r, const char *path, long b, const char *const *files, int nfiles, const char *list,
	      void (*work)(long done, long of), char *kept, int keptlen, long *id, long *ver)
{
	char cmdline[600], token[64];
	int i, code, k;
	if (!line_safe(r, path))
		return 0;
	if (ftp_quote(r->f, "SITE EDIT BEGIN") / 100 != 2 || !r->f->reply[0])
		return failed(r, "Can't edit the document");
	snprintf(token, sizeof(token), "%.*s", (int)strcspn(r->f->reply, " "), r->f->reply);
	for (i = 0; i < nfiles; i++) {
		snprintf(cmdline, sizeof(cmdline), "/.aera/edit/%s-%d.pdf", token, i + 1);
		code = ftp_put(r->f, files[i], cmdline, 0, pf_size(files[i]), 0);
		if (code < 0)
			return REPO_STOPPED;
		if (code != 1)
			return failed(r, "Can't send an inserted PDF");
	}
	if (!base(r, b))
		return failed(r, "Can't edit the document");
	snprintf(cmdline, sizeof(cmdline), "SITE EDIT %s %s", token, path);
	work_fn = work;
	code = ftp_data(r->f, cmdline, 0, list, (long)strlen(list), work_reply);
	work_fn = 0;
	if (code / 100 != 2) {
		k = answer450(r, ver);
		return k ? k : failed(r, "Can't edit the document");
	}
	return stored(r, kept, keptlen, id, ver);
}

/* a document or folder renamed, or moved to another folder (RNFR, then
   RNTO): the Library keeps its id, its made copies and its index. Last in
   the file, as every new function in common (--gc-sections keeps the rest
   where it was) */
int repo_rename(REPO *r, const char *from, const char *to)
{
	char cmdline[600];
	if (!line_safe(r, from) || !line_safe(r, to))
		return 0;
	snprintf(cmdline, sizeof(cmdline), "RNFR %s", from);
	if (ftp_quote(r->f, cmdline) / 100 != 3)
		return failed(r, "Can't rename it");
	snprintf(cmdline, sizeof(cmdline), "RNTO %s", to);
	if (ftp_quote(r->f, cmdline) / 100 != 2)
		return failed(r, "Can't rename it");
	return 1;
}
