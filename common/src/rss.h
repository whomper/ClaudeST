/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * rss.h - a podcast's feed (RSS 2.0 with iTunes' tags, as every podcast
 * has it) read a piece at a time as it comes (rss.c): its title and
 * picture, and each episode with an audio enclosure, to a callback, the
 * newest first as feeds list them. A feed is often megabytes; nothing of
 * it is kept but the episode being read, and the reader can be told to
 * stop. Text comes out as Atari text (common's charset.c), entities and
 * CDATA undone. No C library (EPlay's LIBRARY.OVL has none). From EPlay's
 * (1.71).
 */
#ifndef RSS_H
#define RSS_H

#define RSS_TEXT 96
#define RSS_URL 320

typedef struct {
	char title[RSS_TEXT];
	char url[RSS_URL];		/* the enclosure: the audio */
	char guid[RSS_URL];		/* its id (the enclosure's address if it gives none) */
	long len_ms;			/* itunes:duration; 0 unknown */
	long bytes;			/* the enclosure's length; 0 unknown */
	long date;			/* pubDate as days since 1 Jan 1970; 0 unknown */
	int mp3;			/* audio/mpeg (or an .mp3 address) */
} RSS_EP;

typedef struct {
	char title[RSS_TEXT];		/* the podcast's */
	char pic[RSS_URL];		/* itunes:image href, else image/url */
} RSS_SHOW;

/* each episode as it is read; return 0 to stop the reading */
typedef int (*RSS_EPISODE)(void *ud, const RSS_EP *ep);

typedef struct {
	RSS_SHOW show;
	RSS_EP ep;			/* the item being read */
	RSS_EPISODE episode;
	void *ud;
	int stopped;			/* the callback said stop */
	int items;			/* <item>s seen */
	/* the tokenizer's */
	int st, depth, in_item, in_image, field, cdata;
	char tag[48];
	int tn;
	char attr[24], *aval;
	int an, avn, aq;
	char val[RSS_URL];
	int vn;
	char ent[12];
	int en;
	unsigned long u8;		/* a UTF-8 sequence's code point so far */
	int u8left;
	int closing, selfclose;
} RSS;

void rss_init(RSS *r, RSS_EPISODE episode, void *ud);
/* the next n bytes of the feed; 0 once the reading is to stop (the
   callback said so) */
int rss_feed(RSS *r, const char *p, long n);

/* "Wed, 27 Nov 2026 10:00:00 GMT" as days since 1 Jan 1970; 0 if not */
long rss_days(const char *s);
/* itunes:duration ("3600", "58:10", "1:02:44") in ms; 0 if not */
long rss_duration(const char *s);

#endif
