/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * libplace.c - the Library as a place in the file dialogs (libplace.h), from EPDF's libcli.c.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tos.h"
#include "gem.h"
#include "plat.h"
#include "conn.h"
#include "ftp.h"
#include "repo.h"
#include "coro.h"
#include "charset.h"
#include "ctime.h"
#include "dirlist.h"
#include "alert.h"
#include "busy.h"
#include "libplace.h"

#define LP_STACK (12L * 1024)
#define LP_PREFIX "LIB:"
#define LP_AGAIN_MS 10000UL	/* a failed session tried again after this */
#define LP_FRESH_MS 600000UL	/* a session idle this long is opened again before a request */
#define LP_REPLY_S 10		/* the opening waits this for each reply (the session's commands keep ftp_timeout) */

enum { K_NONE, K_CONNECT, K_LIST, K_FIND, K_STORE };

static LIBPLACE cfg;
static char host[64], pass[64], cache[160];
static unsigned short port = 2121;
static REPO *rp;
static int state;		/* 0 not asked, 1 connecting, 2 there, 3 failed */
static unsigned long failed_at, last_ok, slice_end;
static char *stack;
static int started, job_live;
static int q, q_done, q_rc;
static void *q_arg;
static char q_path[400], q_words[200], q_local[256], q_kept[24], q_err[200];
static int q_from;
static long q_total, q_id, q_ver;
static DLIST *q_dl;

static void note(const char *a, const char *b, const char *c)
{
	if (cfg.log)
		cfg.log(a, b, c);
}

static void ent(const REPO_ENT *e, void *u)
{
	DT t;
	unsigned short date = 0, time = 0;
	(void)u;
	if (!e->dir && e->id <= 0 && !cfg.all_files)	/* (listed but not in the index: not a document this app can open) */
		return;
	if (e->mtime != CT_NONE) {
		ct_split(e->mtime, &t);
		date = (unsigned short)((t.year - 1980) << 9 | t.mon << 5 | t.day);
		time = (unsigned short)(t.hour << 11 | t.min << 5);
	}
	/* the name as the Library keeps it (UTF-8): a folder is asked for by it; shown() is for display only */
	dl_add_doc(q_dl, e->name, e->pages, 0, date, time, e->dir);
}

static void hit(const REPO_HIT *h, void *u)
{
	char p[400], *s;
	(void)u;
	snprintf(p, sizeof p, "%s", h->path);
	for (s = p; *s; s++)
		if (*s == '/')
			*s = '\\';
	dl_add_doc(q_dl, p, h->pages, h->hit, 0, 0, 0);
}

/* the dialog's path ("LIB:\Manuals\x.pdf", "\Manuals\") as the Library's ("/Manuals/x.pdf"); the last part
   in the Atari's set when atari_last (a name typed to save as) goes to UTF-8 */
static void to_path(const char *in, char *out, int n, int atari_last)
{
	const char *p = !strncmp(in, LP_PREFIX, 4) ? in + 4 : in, *last = strrchr(p, '\\');
	int k = 0;
	for (; *p && k < n - 1; p++) {
		if (atari_last && last && p == last + 1) {
			long len;
			char *u = atari_to_utf8(p, (long)strlen(p), &len);
			if (u) {
				snprintf(out + k, (size_t)(n - k), "%s", u);
				free(u);
				return;
			}
		}
		out[k++] = *p == '\\' ? '/' : *p;
	}
	out[k] = 0;
	if (k > 1 && out[k - 1] == '/')
		out[k - 1] = 0;
	if (!out[0])
		snprintf(out, (size_t)n, "/");
}

static int connect_now(void)
{
	int rc;
	short was = ftp_timeout;
	if (rp)
		repo_close(rp);
	ftp_timeout = LP_REPLY_S;
	rp = repo_open(host, port, pass, q_err, sizeof q_err);
	rc = rp ? 1 : 0;
	if (rp) {
		snprintf(rp->cache, sizeof rp->cache, "%s", cache);
		if (cfg.variant)
			rc = cfg.variant(rp, q_err, sizeof q_err);
		if (rc != 1 && !q_err[0])
			snprintf(q_err, sizeof q_err, "%s", rp->err);
	}
	ftp_timeout = was;
	if (rp && rp->f && rp->f->c)
		rp->f->c->timeout_ms = (long)was * 1000L;
	return rc;
}

static void idle_turn(void)
{
	if (tos_ms() >= slice_end)
		coro_yield();
}

static void job(void *unused)
{
	(void)unused;
	for (;;) {
		int again = 0;

		q_err[0] = 0;
		if (q != K_CONNECT && (!rp || !ftp_alive(rp->f) || tos_ms() - last_ok > LP_FRESH_MS)) {
			note("library", "again", rp ? "idle" : "closed");
			if (connect_now() != 1) {
				q_rc = 0;
				goto done;
			}
		}
	retry:
		switch (q) {
		case K_CONNECT:
			q_rc = connect_now();
			break;
		case K_LIST:
			q_rc = repo_list(rp, q_path, REPO_BY_NAME, 0, ent, 0);
			break;
		case K_FIND:
			q_rc = repo_search(rp, q_path, q_words, q_from, 50, hit, 0, &q_total);
			break;
		case K_STORE:
			q_rc = repo_store(rp, q_local, q_path, -1, q_kept, sizeof q_kept, &q_id, &q_ver);
			break;
		default:
			q_rc = cfg.job && q >= LIBPLACE_APP ? cfg.job(rp, q, q_arg) : 0;
			break;
		}
		/* a read on a line that dropped under it: the session opened again and the read made once more,
		   before anyone is told */
		if (q_rc != 1 && !again && !conn_stop && (q == K_LIST || q == K_FIND || (q >= LIBPLACE_APP && (q & LIBPLACE_READ))) && rp &&
		    !ftp_alive(rp->f)) {
			again = 1;
			note("library", "again", "dropped");
			if (connect_now() == 1) {
				q_err[0] = 0;
				goto retry;
			}
			q_rc = 0;
		}
	done:
		if (q_rc == 1)
			last_ok = tos_ms();
		if (rp && q_rc != 1 && !q_err[0])
			snprintf(q_err, sizeof q_err, "%s", rp->err);
		q_done = 1;
		coro_yield();
	}
}

static int slice(int ms)
{
	void (*was)(void) = pf_idle;
	if (!q || q_done)
		return 1;
	slice_end = tos_ms() + (unsigned long)ms;
	pf_idle = idle_turn;
	if (!coro_resume())
		started = 0;
	pf_idle = was;
	return q_done;
}

static int begin(int what, void *arg)
{
	if (q && !q_done)
		return 0;
	if (!stack && !(stack = malloc(LP_STACK)))
		return 0;
	if (!started) {
		if (!coro_start(job, 0, stack, LP_STACK))
			return 0;
		started = 1;
	}
	q = what;
	q_arg = arg;
	q_done = 0;
	q_rc = 0;
	conn_stop = 0;
	job_live = 1;
	return 1;
}

static int run(int what)
{
	if (!begin(what, 0))
		return 0;
	busy_bee(1);
	while (!slice(100))
		if (!conn_stop)
			busy_idle();
	busy_bee(0);
	q = K_NONE;
	return q_rc;
}

static void lost(void)
{
	int stopped = conn_stop;
	if (!rp || !ftp_alive(rp->f)) {
		if (rp)
			repo_close(rp);
		rp = 0;
		state = stopped ? 0 : 3;
		failed_at = tos_ms();
	}
	conn_stop = 0;
	if (!stopped)
		alert(1, "[1][The Library isn't answering.|Check that the Gateway is on.][ OK ]");
}

static int p_ready(void)
{
	if (state == 2)
		return 1;
	if (!host[0])
		return -1;
	if (state == 0 || (state == 3 && tos_ms() - failed_at > LP_AGAIN_MS)) {
		static int net_ready;

		if (q && !q_done)
			return state == 3 ? -1 : 0;
		if (!net_ready && !(net_ready = net_init())) {
			state = 3;
			failed_at = tos_ms();
			note("library", "failed", "no network");
			return -1;
		}
		if (!begin(K_CONNECT, 0))
			return state == 3 ? -1 : 0;
		state = 1;
		note("library", "connecting", host);
	}
	if (state == 1 && q == K_CONNECT && slice(10)) {
		q = K_NONE;
		state = q_rc == 1 ? 2 : 3;
		failed_at = tos_ms();
		note("library", state == 2 ? "there" : "failed", state == 2 ? "" : q_err);
	}
	return state == 2 ? 1 : state == 1 ? 0 : -1;
}

static int p_list(const char *dir, DLIST *d)
{
	char b[48];
	to_path(dir, q_path, sizeof q_path, 0);
	q_dl = d;
	if (run(K_LIST) != 1) {
		note("library-list", "failed", q_err);
		lost();
		return -1;
	}
	snprintf(b, sizeof b, "%d", d->n);
	note("library-list", q_path, b);
	return 0;
}

static int p_find(const char *dir, const char *words, int from, DLIST *d, long *total)
{
	char b[48];
	to_path(dir, q_path, sizeof q_path, 0);
	snprintf(q_words, sizeof q_words, "%s", words);
	q_from = from;
	q_dl = d;
	if (run(K_FIND) != 1) {
		note("library-find", "failed", q_err);
		lost();
		return -1;
	}
	*total = q_total;
	snprintf(b, sizeof b, "%d of %ld from %d", d->n, q_total, from);
	note("library-find", q_path, b);
	return 0;
}

static const char *p_note(void)
{
	return cfg.note ? cfg.note() : "";
}

static const char *p_propose(void)
{
	return cfg.propose ? cfg.propose() : 0;
}

static void p_shown(const char *name, char *out, int n)
{
	if (cfg.shown)
		cfg.shown(name, out, n);
	else
		snprintf(out, (size_t)n, "%s", name);
}

static const FP_PLACE place = {
	"Library", "Lib", LP_PREFIX, "Find", "%ld found, best first. Esc: back to %s",
	"\\/:*?\"<>|", "[1][A name in the Library can't|have \\ / : * ? \" < or >.][ OK ]",
	p_ready, p_list, p_find, p_shown, p_note, p_propose, "Library (connecting...)"
};

void libplace_setup(const LIBPLACE *lp)
{
	if (rp && (strcmp(host, lp->host ? lp->host : "") || strcmp(pass, lp->pass ? lp->pass : ""))) {
		repo_close(rp);
		rp = 0;
	}
	cfg = *lp;
	snprintf(host, sizeof host, "%s", lp->host ? lp->host : "");
	snprintf(pass, sizeof pass, "%s", lp->pass ? lp->pass : "");
	snprintf(cache, sizeof cache, "%s", lp->cache ? lp->cache : "");
	if (lp->port)
		port = lp->port;
	if (!rp && state != 1)
		state = 0;	/* (never while it opens: its connect would have no more turns) */
}

const FP_PLACE *libplace(void)
{
	return host[0] ? &place : 0;
}

int libplace_store(const char *local, const char *path, char *err, int errlen)
{
	int rc;
	if (!host[0])
		return 0;
	to_path(path, q_path, sizeof q_path, 1);
	snprintf(q_local, sizeof q_local, "%s", local);
	rc = run(K_STORE);
	if (rc == 1) {
		note("library-store", q_path, q_kept);
		return 1;
	}
	if (conn_stop || (rp && rp->f && !ftp_alive(rp->f))) {
		int stopped = conn_stop;
		lost();
		if (stopped)
			return -1;
	}
	if (err && errlen > 0)
		snprintf(err, (size_t)errlen, "%s", q_err[0] ? q_err : "Can't store it");
	note("library-store", "failed", q_err);
	return 0;
}

int libplace_begin(int kind, void *arg)
{
	return kind >= LIBPLACE_APP && begin(kind, arg);
}

int libplace_slice(int ms, int *rc)
{
	if (!q || !slice(ms))
		return 0;
	q = K_NONE;
	if (rc)
		*rc = q_rc;
	return 1;
}

REPO *libplace_repo(void)
{
	return rp;
}

int libplace_ready(void)
{
	return p_ready();
}

void libplace_close(void)
{
	if (rp)
		repo_close(rp);
	rp = 0;
	state = 0;
}

const char *libplace_err(void)
{
	return q_err;
}

void libplace_stop(void)
{
	if (q && !q_done)
		conn_stop = 1;
}

int libplace_state(void)
{
	return state;
}

int libplace_kind(void)
{
	return q && !q_done ? q : 0;
}

void libplace_stale(void)
{
	if (state == 2)
		state = 0;
}

void libplace_lost(void)
{
	if (rp && !ftp_alive(rp->f)) {
		repo_close(rp);
		rp = 0;
		state = conn_stop ? 0 : 3;
		failed_at = tos_ms();
	}
	conn_stop = 0;
}
