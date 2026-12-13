/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * repo.h - the Library's client (the family's Document Repository on the Pi,
 * decided 1 Dec 2026; its protocol is EPDF's docs/LIBRARY.md): eftpgate's
 * Library site over common's FTP client (ftp.c). One session a REPO. Every
 * call waits as ftp.c's do, the screen kept alive by pf_idle and stopped by
 * conn_stop: an app calls them from a job of its own, never from a draw.
 *
 * Paths and names are the Library's: UTF-8, '/' between folders, "/" its
 * top. The app turns them into what the screen shows (charset.c).
 *
 * The password of a protected document is sent only through
 * ftp_quote_secret, in pieces, never logged, and wiped here once sent. A
 * protected document's copy is never kept for another opening.
 */
#ifndef REPO_H
#define REPO_H

#include "ftp.h"

/* what a call gives back, besides 1 (done) and 0 (failed: r->err) */
#define REPO_STOPPED   (-1)	/* conn_stop */
#define REPO_PASSWORD  (-2)	/* 450 the PDF needs a password: none given, or a wrong one */
#define REPO_CHANGED   (-3)	/* 450 changed elsewhere N: the master isn't the version this was based on */
#define REPO_THERE     (-4)	/* 450 already there N: a new document's name is taken */
#define REPO_OLD       (-5)	/* the Gateway can't do it (501 no option password): it needs updating */

typedef struct {
	FTP *f;
	char err[200];
	char cache[160];	/* the copies' folder, its separator at the end ("C:\EPDF\" ...) */
	long cache_max;		/* the most its copies take, bytes (the app's setting) */
	short sort, desc;	/* the order asked for last (REPO_BY_*), -1 none yet */
	short variant;		/* a variant other than the original is set */
	long tmp;		/* the protected copies' numbers, for their names */
	struct repo_copy {	/* this session's copies in the cache, oldest first */
		long id, ver, size;	/* id 0: a protected one, its number in ver */
	} copy[24];
	short ncopy;
} REPO;

#define REPO_BY_NAME   0
#define REPO_BY_MODIFY 1
#define REPO_BY_SIZE   2
#define REPO_BY_PAGES  3	/* the AERA Gateway 1.90 on */
#define REPO_BY_ADDED  4
#define REPO_BY_STATE  5

/* a folder's entry (MLSD with the Library's facts) */
typedef struct {
	const char *name;	/* UTF-8, as the Library keeps it */
	long size;		/* the master's */
	long id, ver;		/* 0 for a folder, or a file the index hasn't reached yet */
	short pages;		/* 0 not known; at most 32767 */
	short dir, locked;	/* a folder; a document that needs a password (AERA.locked=1) */
	CTIME mtime;		/* UTC, CT_NONE not known */
	/* the Library window's facts (LIBRARY.md, the AERA Gateway 1.90; added at the end) */
	CTIME added;		/* AERA.added: when it first came into the Library, UTC; CT_NONE not known */
	short state;		/* AERA.state for the session's variant: REPO_ST_* */
	short word;		/* AERA.kind=word: a Word file, made a PDF when opened */
} REPO_ENT;

#define REPO_ST_NONE   0	/* not said: not made for this Atari yet */
#define REPO_ST_READY  1	/* its copy is made: it opens at once */
#define REPO_ST_MAKING 2	/* being made (PREPARE LATER, or another session's PREPARE) */
#define REPO_ST_LOCKED 3	/* protected: the password comes with PREPARE */

/* a search's result */
typedef struct {
	const char *path;	/* from the top: "/Manuals/Atari ST Internals.pdf" */
	long id, ver;
	short pages, hit;	/* hit: the page of its best match */
	const char *snip;	/* the words round it (UTF-8, each match between STX and ETX), "" none */
} REPO_HIT;

/* a trash item (SITE TRASH LIST) */
typedef struct {
	const char *name;	/* its own name in the trash, for RESTORE and RETR /.aera/trash/NAME */
	const char *path;	/* the path it had */
	long id, ver, size;	/* id 0: an item from before the index kept its row */
	short pages;
	CTIME when;		/* when it went to the trash, UTC */
} REPO_TRASH;

/* log in (USER library) to the Gateway's FTP site at host:port; pass: the
   Library's password, "" when it has none. NULL with err set */
REPO *repo_open(const char *host, unsigned short port, const char *pass, char *err, int errlen);
/* QUIT, and this session's copies deleted from the cache */
void repo_close(REPO *r);

/* the folder dir's entries, folders first, in the order asked (SITE SORT
   sent only when it changes), each to each() */
int repo_list(REPO *r, const char *dir, int by, int desc, void (*each)(const REPO_ENT *e, void *u), void *u);

/* the documents matching words (titles and full text) in dir and under it,
   from the from'th best, count of them (50 at most), each to each(); *total:
   how many there are in all */
int repo_search(REPO *r, const char *dir, const char *words, int from, int count,
		void (*each)(const REPO_HIT *h, void *u), void *u, long *total);

/* the Library window's lists (the AERA Gateway 1.90 on), each line to each():
   the documents under dir and every folder under it whose titles hold every
   word (the last a prefix; "" all of them), in the order asked, from the
   from'th, count (50 at most); *total how many in all, *ready how many of
   them are made for the session's variant. e->name is the path from dir */
int repo_find_title(REPO *r, const char *dir, const char *words, int by, int desc, int from, int count,
		    void (*each)(const REPO_ENT *e, void *u), void *u, long *total, long *ready);
/* the documents opened last from the Library, newest first (50 at most) */
int repo_recent(REPO *r, int from, int count, void (*each)(const REPO_ENT *e, void *u), void *u, long *total);
/* the trash, newest first; RESTORE: back at its path or as "NAME 2" (*where
   the path it has now, *id, *ver); EMPTY: everything removed (*n how many) */
int repo_trash_list(REPO *r, int from, int count, void (*each)(const REPO_TRASH *t, void *u), void *u,
		    long *total);
int repo_trash_restore(REPO *r, const char *name, char *where, int wherelen, long *id, long *ver);
int repo_trash_empty(REPO *r, long *n);
/* the session's variant of the document at path made while the app goes on
   (SITE PREPARE LATER): 1 queued; REPO_PASSWORD a protected one (its
   password comes with an opening's PREPARE) */
int repo_prepare_later(REPO *r, const char *path);
/* a document or folder to the trash (DELE / RMD) */
int repo_delete(REPO *r, const char *path, int dir);
/* a document or folder from one path to another, in its folder or another
   (RNFR, RNTO): the id, the made copies and the index go with it. 1 done;
   0 not (the name taken or refused: r->err says) */
int repo_rename(REPO *r, const char *from, const char *to);

/* the variant the documents are made in for this Atari: RESET, then each
   of the n option lines ("pages=mono&pictures=screen..."; pens= over
   several), then the password's pieces if password isn't 0 (wiped by the
   caller; its copies here are). REPO_OLD: a Gateway that takes no password */
int repo_variant(REPO *r, const char *const *lines, int n, const char *password);

/* the document at path made in the variant (SITE PREPARE: work(done, of)
   with its pages as they are made) and fetched into the cache (work with
   its bytes as they come); its file's name in local. A copy already in the
   cache for its id and version is used as it is. locked: a protected
   document: made and fetched each time, under a name of its own, and
   deleted by repo_close at the latest (the app deletes it when it closes
   the document). *id and *ver: the document's */
int repo_fetch(REPO *r, const char *path, int locked, void (*work)(long done, long of), char *local, int n,
	       long *id, long *ver);

/* the file local stored at path (a new document: base 0; a document
   opened at version base: base; -1: whatever it is now). kept: what the
   Library kept ("master", "master-pages", "optimised"); *id, *ver: the
   stored version. REPO_CHANGED (*ver: the master's version now) or
   REPO_THERE (a new name taken) */
int repo_store(REPO *r, const char *local, const char *path, long base, char *kept, int keptlen, long *id,
	       long *ver);

/* an edit of the document at path, based on version base: the local PDFs
   inserted (files[0..nfiles-1], each an original) sent first, then the page
   list (LIBRARY.md's "M 1-2", "A1 1-3", "L 77 2-5" lines), the Pi building
   the new master (work: its steps). As repo_store otherwise */
int repo_edit(REPO *r, const char *path, long base, const char *const *files, int nfiles, const char *list,
	      void (*work)(long done, long of), char *kept, int keptlen, long *id, long *ver);

/* the parsers, also for the tests: an MLSD line into e (its name pointing
   into line); a search's line into h; "112 work 12 of 126" */
int repo_parse_mlsd(char *line, REPO_ENT *e);
int repo_parse_hit(char *line, REPO_HIT *h);
int repo_parse_trash(char *line, REPO_TRASH *t);
int repo_parse_work(const char *reply, long *done, long *of);

#endif
