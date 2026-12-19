/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * libplace.h - the Library (the family's Document Repository on the Pi) as a
 * place in the file dialogs (filepick.h's FP_PLACE), for every app that has
 * GATE= set (from EPDF's src/gem/libcli.c, 20 Dec 2026). One session with the
 * Library a run, opened in turns the first time the dialog asks whether it is
 * there (ready(): never waiting), kept while it answers, opened again after
 * a dropped line or ten minutes idle, tried again 10 s after a failure.
 *
 * Every exchange runs on a small stack of its own (atari/coro.h): conn.c's
 * waits call pf_idle, which hands the machine back when a slice is up. The
 * dialog's calls (a folder, a search, a store) are slices in a loop under the
 * busy bee (busy.h), and Esc or Undo stops them (guideline 7.1); an app's own
 * requests (EPDF's fetch, edit and window) are libplace_begin/libplace_slice
 * turns of its main loop on the same session through the job hook.
 *
 *	static const LIBPLACE lp = { "192.168.1.x", 2121, "", "C:\\APP\\LIB\\", 0, 0, 0, 0, 0, 0 };
 *	libplace_setup(&lp);
 *	filepick_place = libplace();		(0 where no host is set: no place, as before)
 *	...
 *	libplace_store("C:\\MAIL\\a.zip", "LIB:\\Mail\\a.zip", err, sizeof err);	(any file)
 *
 * all_files: the place lists plain files too (a file with no AERA.id: the
 * Gateway keeps any file as it is, type=file in MLSD, no pages), as an open
 * dialog of EMail or EFTP wants; EPDF's (0) hides them, a plain file isn't a
 * document it can open. Needs the dialog built with -DFP_PLACES.
 */
#ifndef AERA_LIBPLACE_H
#define AERA_LIBPLACE_H

#include "filepick.h"
#include "repo.h"

typedef struct {
	const char *host;	/* the Gateway's; "" or 0: no place (libplace() answers 0) */
	unsigned short port;	/* 0: 2121 */
	const char *pass;	/* the Library's password, "" none */
	const char *cache;	/* the folder the session's copies are cached in, with its '\' */
	int all_files;		/* list plain files too */
	/* run on the job's stack after each connect, before any request: the app's SITE VARIANT lines
	   (repo_variant). 1 done; else the session is failed, *err says why. 0: none */
	int (*variant)(REPO *r, char *err, int errlen);
	/* the app's own request kinds (LIBPLACE_APP and up): run on the job's stack with the session; the
	   request's arguments are the app's. The result as a repo_ call's (1 done). 0: none */
	int (*job)(REPO *r, int kind, void *arg);
	const char *(*note)(void);	/* save mode: the line under the list; 0: none */
	const char *(*propose)(void);	/* save mode: the name proposed; 0: the one given */
	/* a UTF-8 name as the dialog shows it (EPDF's Hebrew reordering); 0: converted to the Atari set */
	void (*shown)(const char *utf8, char *out, int n);
	void (*log)(const char *what, const char *a, const char *b);	/* the rigs' lines; 0: none */
} LIBPLACE;

#define LIBPLACE_APP 16		/* the first request kind that is the app's (16..255) */
#define LIBPLACE_READ 0x100	/* or'd into a kind: a read, made once more on a session opened again when the line
				   dropped under it (the hook is given the kind with it) */

/* the setup (copied: the strings and the struct must stay); again with another host closes the session */
void libplace_setup(const LIBPLACE *lp);

/* the place for filepick_place, 0 where no host is set */
const FP_PLACE *libplace(void);

/* the file local (any file) stored at the dialog's path ("LIB:\Mail\a.zip") under the busy bee; Esc stops it.
   1 stored (*kept: what the Library did with it, "plain" for a file it keeps as it is), 0 not (err says why),
   -1 stopped. An existing name is replaced by a new version of it */
int libplace_store(const char *local, const char *path, char *err, int errlen);

/* a request of the app's own in the main loop's turns: begin starts one (kind LIBPLACE_APP or more, the
   job hook given arg, which stays valid till the end), slice runs it for up to ms and says 1 once it has
   ended with its result in *rc; at most one at a time (begin answers 0 while one is under way) */
int libplace_begin(int kind, void *arg);
int libplace_slice(int ms, int *rc);

/* the session, for the app's hooks only (on the job's stack) */
REPO *libplace_repo(void);

/* the session's state for the rigs and the app: 1 there, 0 connecting, -1 none */
int libplace_ready(void);

/* the session closed (the app's exit) */
void libplace_close(void);

/* for an app that runs its own requests (EPDF's window): the last failure's words; Esc's stop for the one
   under way; the session's state (0 not asked, 1 connecting, 2 there, 3 failed, no side effects); the kind
   under way (0 none); the session's variant stale, to be set again before the next ask (state 2 -> 0); the
   session closed after a failed request when its line is dead (state 3, or 0 after a stop) */
const char *libplace_err(void);
void libplace_stop(void);
int libplace_state(void);
int libplace_kind(void);
void libplace_stale(void);
void libplace_lost(void);

#endif
