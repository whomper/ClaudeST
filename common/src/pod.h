/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * pod.h - the podcasts subscribed to and what has been heard of them
 * (pod.c), for the media library window's Podcasts tab (ui/libpod.c), with
 * no C library (EPlay's LIBRARY.OVL has none). Two text files beside the
 * app, written whole when they change (from EPlay's, 1.71):
 *
 *   PODCASTS.TXT  a podcast a line: its feed's address, a tab, the day
 *                 (rss.h's days) of the newest episode seen when it was
 *                 last looked at, a tab, its title
 *   PODHEARD.TXT  an episode a line: its audio's address's hash (8 hex
 *                 digits), a tab, "P" played or the ms heard so far (part
 *                 played), and where known a tab and its bytes a second
 *                 (for the place's byte when it is played again)
 *
 * An episode not in PODHEARD.TXT is new if it is newer than its podcast's
 * day, else simply not heard. A line of an episode in the app's list is
 * "podcast:<its audio's address>".
 */
#ifndef POD_H
#define POD_H

#include "rss.h"

#define POD_MAX 48			/* podcasts (the window's rows held: LW_CACHE) */
#define POD_HEARD 1024			/* episodes remembered (the oldest go first) */

typedef struct {
	char url[RSS_URL];
	char title[RSS_TEXT];
	long seen;			/* the newest episode's day when last looked at */
	int fresh;			/* new episodes found (-1 not looked yet) */
} POD_SHOW;

typedef struct {
	unsigned long id;		/* pod_hash of the episode's audio's address */
	long ms;			/* -1 played, else heard so far (0: nothing) */
	long rate;			/* its bytes a second; 0 not known */
} POD_HEARD_T;

typedef struct {
	POD_SHOW show[POD_MAX];
	int nshow;
	POD_HEARD_T heard[POD_HEARD];
	int nheard;
	int dirty_shows, dirty_heard;	/* to be written */
} POD;

enum { PE_NEW, PE_UNHEARD, PE_PART, PE_PLAYED };

unsigned long pod_hash(const char *s);

/* the files' texts read into p (either may be 0: none yet) */
void pod_read(POD *p, const char *shows, long sn, const char *heard, long hn);
/* the files' texts made: the length, -1 if it won't fit in n */
long pod_write_shows(const POD *p, char *out, long n);
long pod_write_heard(const POD *p, char *out, long n);

/* a podcast added (its feed's address, its title): its index, -1 full;
   one already there: its index */
int pod_add(POD *p, const char *url, const char *title);
void pod_remove(POD *p, int i);

/* an episode's state (PE_*), its podcast's day given */
int pod_state(const POD *p, const RSS_EP *ep, long seen);
long pod_heard_ms(const POD *p, const RSS_EP *ep);	/* where it stopped, 0 none */
/* the episode at url (its audio's address, as the app's list has it) heard
   to ms (0: from the start again), or played (ms -1); rate its bytes a
   second (0 not known: what was kept is kept) */
void pod_set(POD *p, const char *url, long ms, long rate);
/* where the episode at url stopped (0 none, or played), *rate its bytes a
   second (0 not known) */
long pod_heard_at(const POD *p, const char *url, long *rate);

#endif
