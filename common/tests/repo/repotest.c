/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * repotest.c - src/repo.c, the Library's client, driven by a script on
 * stdin against a server (run.py's stand-in, or eftpgate's --library in
 * EPDF's tests/library.py):
 *   repotest HOST PORT CACHEDIR < script
 * one command a line (its words between spaces, or tabs where a path has
 * spaces), each printing what it gave:
 *   list DIR BY DESC       E name dir id ver pages locked size, then "list RC"
 *   search DIR FROM N WORDS  H id ver pages hit path; "search RC total N"
 *   variant LINE|LINE...   ("-" none) with the password from $REPO_PASSWORD
 *   fetch PATH LOCKED      W done of; "fetch RC LOCAL id ver"
 *   store LOCAL PATH BASE  "store RC kept id ver"
 *   edit PATH BASE LISTFILE [FILE...]  W; "edit RC kept id ver"
 *   copy DEST              the last fetched copy, kept to look at
 *   cachemax BYTES
 * RC: 1 done, 0 failed (the client's words follow), < 0 repo.h's codes.
 * "\\r" or "\\n" in a word is a CR or LF there (the client refuses them).
 * The connection log goes to $REPO_LOG, to check no password reaches it.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "repo.h"

static void ent(const REPO_ENT *e, void *u)
{
	(void)u;
	printf("E %s|%d|%ld|%ld|%d|%d|%ld\n", e->name, e->dir, e->id, e->ver, e->pages, e->locked, e->size);
	if (e->added != CT_NONE || e->state || e->word)
		printf("X %s|%ld|%d|%d\n", e->name, e->added == CT_NONE ? -1L : (long)e->added, e->state, e->word);
}
static void trash(const REPO_TRASH *t, void *u)
{
	(void)u;
	printf("T %s|%ld|%ld|%ld|%d|%ld|%s\n", t->name, t->id, t->ver, t->when == CT_NONE ? -1L : (long)t->when,
	       t->pages, t->size, t->path);
}
static void hit(const REPO_HIT *h, void *u)
{
	(void)u;
	printf("H %ld %ld %d %d %s\n", h->id, h->ver, h->pages, h->hit, h->path);
	if (h->snip[0])
		printf("S %s\n", h->snip);
}
static void work(long done, long of)
{
	printf("W %ld %ld\n", done, of);
}
static char *slurp(const char *p)
{
	FILE *f = fopen(p, "rb");
	long n;
	char *b;
	if (!f)
		return 0;
	fseek(f, 0, SEEK_END);
	n = ftell(f);
	fseek(f, 0, SEEK_SET);
	b = calloc(1, (size_t)n + 1);
	if (fread(b, 1, (size_t)n, f) != (size_t)n)
		n = 0;
	fclose(f);
	return b;
}

int main(int argc, char **argv)
{
	char err[200], line[1200], local[300] = "";
	REPO *r;
	if (argc < 4)
		return 2;
	if (getenv("REPO_LOG"))
		snprintf(conn_logfile, sizeof(conn_logfile), "%s", getenv("REPO_LOG"));
	ftp_timeout = 30;
	r = repo_open(argv[1], (unsigned short)atoi(argv[2]), getenv("REPO_PASS") ? getenv("REPO_PASS") : "", err,
		      sizeof(err));
	if (!r) {
		printf("open 0 %s\n", err);
		return 1;
	}
	printf("open 1\n");
	snprintf(r->cache, sizeof(r->cache), "%s/", argv[3]);
	while (fgets(line, sizeof(line), stdin)) {
		char *w[8], *p = line;
		int n = 0, rc = 0;
		long id = 0, ver = 0, total = 0;
		char kept[24] = "";
		line[strcspn(line, "\r\n")] = 0;
		const char *sep = strchr(line, '\t') ? "\t" : " ";	/* (tabs where a path has spaces) */
		while (n < 8 && (w[n] = strsep(&p, sep)) != 0)
			if (*w[n] || n == 0)
				n++;
		if (n == 0 || !w[0][0])
			continue;
		{	/* "\\r" and "\\n" in a word: a CR or LF, to try the refusal of a line break */
			int j;
			for (j = 1; j < n; j++) {
				char *a = w[j], *b = w[j];
				for (; *a; a++)
					if (a[0] == '\\' && (a[1] == 'r' || a[1] == 'n')) {
						*b++ = a[1] == 'r' ? '\r' : '\n';
						a++;
					} else
						*b++ = *a;
				*b = 0;
			}
		}
		r->err[0] = 0;
		if (!strcmp(w[0], "list") && n >= 4) {
			rc = repo_list(r, w[1], atoi(w[2]), atoi(w[3]), ent, 0);
			printf("list %d %s\n", rc, r->err);
		} else if (!strcmp(w[0], "search") && n >= 5) {
			char words[600] = "";	/* (the rest of the line's words, a space between) */
			int j;
			for (j = 4; j < n; j++)
				snprintf(words + strlen(words), sizeof(words) - strlen(words), "%s%s", j > 4 ? " " : "", w[j]);
			rc = repo_search(r, w[1], words, atoi(w[2]), atoi(w[3]), hit, 0, &total);
			printf("search %d total %ld %s\n", rc, total, r->err);
		} else if (!strcmp(w[0], "find") && n >= 6) {	/* find DIR BY DESC FROM COUNT [words...] */
			char words[600] = "";
			long ready = 0;
			int j;
			for (j = 6; j < n; j++)
				snprintf(words + strlen(words), sizeof(words) - strlen(words), "%s%s", j > 6 ? " " : "", w[j]);
			rc = repo_find_title(r, w[1], words, atoi(w[2]), atoi(w[3]), atoi(w[4]), atoi(w[5]), ent, 0, &total,
					     &ready);
			printf("find %d total %ld ready %ld %s\n", rc, total, ready, r->err);
		} else if (!strcmp(w[0], "recent") && n >= 3) {
			rc = repo_recent(r, atoi(w[1]), atoi(w[2]), ent, 0, &total);
			printf("recent %d total %ld %s\n", rc, total, r->err);
		} else if (!strcmp(w[0], "trash") && n >= 3) {
			rc = repo_trash_list(r, atoi(w[1]), atoi(w[2]), trash, 0, &total);
			printf("trash %d total %ld %s\n", rc, total, r->err);
		} else if (!strcmp(w[0], "restore") && n >= 2) {
			char where[300] = "";
			rc = repo_trash_restore(r, w[1], where, sizeof(where), &id, &ver);
			printf("restore %d %ld %ld %s %s\n", rc, id, ver, where[0] ? where : "-", r->err);
		} else if (!strcmp(w[0], "empty")) {
			rc = repo_trash_empty(r, &total);
			printf("empty %d %ld %s\n", rc, total, r->err);
		} else if (!strcmp(w[0], "later") && n >= 2) {
			rc = repo_prepare_later(r, w[1]);
			printf("later %d %s\n", rc, r->err);
		} else if (!strcmp(w[0], "delete") && n >= 3) {
			rc = repo_delete(r, w[1], atoi(w[2]));
			printf("delete %d %s\n", rc, r->err);
		} else if (!strcmp(w[0], "rename") && n >= 3) {
			rc = repo_rename(r, w[1], w[2]);
			printf("rename %d %s\n", rc, r->err);
		} else if (!strcmp(w[0], "variant") && n >= 2) {
			const char *opt[8];
			int k = 0;
			char *q = w[1], *o;
			while (strcmp(w[1], "-") && k < 8 && (o = strsep(&q, "|")) != 0)
				opt[k++] = o;
			rc = repo_variant(r, opt, k, getenv("REPO_PASSWORD"));
			printf("variant %d %s\n", rc, r->err);
		} else if (!strcmp(w[0], "fetch") && n >= 3) {
			rc = repo_fetch(r, w[1], atoi(w[2]), work, local, sizeof(local), &id, &ver);
			printf("fetch %d %s %ld %ld %s\n", rc, rc == 1 ? local : "-", id, ver, r->err);
		} else if (!strcmp(w[0], "store") && n >= 4) {
			rc = repo_store(r, w[1], w[2], atol(w[3]), kept, sizeof(kept), &id, &ver);
			printf("store %d %s %ld %ld %s\n", rc, kept[0] ? kept : "-", id, ver, r->err);
		} else if (!strcmp(w[0], "edit") && n >= 4) {
			char *list = slurp(w[3]);
			rc = repo_edit(r, w[1], atol(w[2]), (const char *const *)w + 4, n - 4, list ? list : "", work, kept,
				       sizeof(kept), &id, &ver);
			free(list);
			printf("edit %d %s %ld %ld %s\n", rc, kept[0] ? kept : "-", id, ver, r->err);
		} else if (!strcmp(w[0], "copy") && n >= 2) {	/* the last fetched copy to w[1], to look at after */
			char *b = slurp(local);
			FILE *o = fopen(w[1], "wb");
			long k = b ? pf_size(local) : 0;
			rc = b && o && fwrite(b, 1, (size_t)k, o) == (size_t)k;
			if (o)
				fclose(o);
			free(b);
			printf("copy %d\n", rc);
		} else if (!strcmp(w[0], "cachemax") && n >= 2) {
			r->cache_max = atol(w[1]);
			printf("cachemax 1\n");
		} else
			printf("? %s\n", w[0]);
		fflush(stdout);
	}
	repo_close(r);
	conn_log_flush();
	printf("closed\n");
	return 0;
}
