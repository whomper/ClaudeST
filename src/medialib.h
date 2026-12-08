/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * medialib.h - the family's media library: one interface to the servers
 * that hold music, podcasts and videos (Jellyfin first: libjf.c). An
 * adapter only makes requests and reads the answers; the window, the
 * network and the app's list are the library's and the app's own, the
 * same for every adapter. Text in and out is Atari text; the adapter turns
 * it to and from what its server speaks. From EPlay's lib.h (1.71).
 *
 * The table of adapters names none: each app registers the ones it links
 * (ml_register(&ml_jellyfin)), in the order Settings offers them.
 *
 * An item in an app's list is a line "<tag>:<id>" (jellyfin:4f1c...): the
 * server, the user and the key come from Settings when it plays, so a
 * playlist never carries them.
 */
#ifndef MEDIALIB_H
#define MEDIALIB_H

#define ML_ID 40			/* an item's id, as the server gives it */
#define ML_NAME 96
#define ML_SUB 64
#define ML_MAX 4			/* adapters registered at most */

/* what an item is */
enum { MK_ARTIST, MK_ALBUM, MK_PLAYLIST, MK_SONG,
       MK_PODCAST, MK_EPISODE, MK_FOUND,	/* (a podcast, its episode, one found: the Podcasts tab's) */
       MK_SERIES, MK_SEASON, MK_SHOW,		/* a TV series, its season, an episode of it */
       MK_MOVIE, MK_VIDEO,			/* a film; any other video */
       MK_NKINDS };

/* what it plays as */
enum { MM_NONE, MM_AUDIO, MM_VIDEO };		/* (MM_NONE: a folder of others) */

typedef struct {
	char id[ML_ID];
	char name[ML_NAME];		/* the artist, album, playlist, song, series, season, episode or film */
	char artist[ML_SUB];		/* a song's or an album's artist; an episode's or a season's series */
	char album[ML_SUB];		/* a song's album; an episode's season */
	long len_ms;			/* its length, or an album's or a playlist's in all; 0 unknown */
	long resume_ms;			/* where it was stopped last, to go on from; 0 from the start */
	long day;			/* a podcast's episode's date, days since 1 Jan 1970; 0 unknown */
	int kind;			/* MK_* */
	int count;			/* the songs, episodes or seasons in it; 0 unknown (a podcast:
					   its new episodes; a podcast's episode: 1 new) */
	int year;			/* 0 unknown */
	int track;			/* a song's number on its album, an episode's in its season, a season's; 0 unknown */
	int season;			/* an episode's season number; 0 unknown */
	char media;			/* MM_* */
	char played;			/* 1 watched or heard to the end (resume_ms > 0: part of it) */
	char pic[ML_ID];		/* the item whose picture shows it (a song: its album's); "" none */
} ML_ITEM;

/* who is signed in where; an app keeps it in its INF but for the key,
   which only lives in the INF's own key line and never in a list */
typedef struct {
	char server[128];		/* http://192.168.1.x:8096, no / at the end */
	char user[64];			/* the name signed in with */
	char uid[ML_ID];		/* the server's id for the user */
	char token[72];			/* the key the sign-in gave; "" signed out */
	char device[40];		/* this Atari's id to the server (made once) */
	int kbps;			/* audio as MP3: 128, 192 or 320 */
	int views;			/* the tabs shown as a gallery: bit i tab i */
} ML_ACCOUNT;

/* what to list */
enum { MQ_ARTISTS, MQ_ALBUMS, MQ_PLAYLISTS, MQ_SONGS, MQ_IN,
       MQ_SERIES, MQ_MOVIES,		/* every series, every film */
       MQ_RESUME,			/* those stopped part way, latest first: "Continue" */
       MQ_N };
typedef struct {
	int what;			/* MQ_*; MQ_IN: what is in parent */
	const char *parent;		/* MQ_IN: an artist (its albums), album or playlist (their songs),
					   series (its seasons) or season (its episodes) */
	int parent_kind;		/* MK_* of parent */
	int media;			/* MQ_RESUME: MM_AUDIO or MM_VIDEO */
	const char *find;		/* names with this in them; 0 or "" for all */
	long start;			/* the first to give, from 0 */
	int count;			/* at most this many */
} ML_QUERY;

/* a request: the app's network code sends it to account.server */
typedef struct {
	int post;			/* POST with body, else GET */
	char path[640];			/* from the server's root: /Users/... */
	char auth[320];			/* the Authorization header's value */
	char body[384];			/* POST: JSON ("" none) */
} ML_REQ;

typedef struct {
	const char *name;		/* as Settings shows it: "Jellyfin" */
	const char *tag;		/* a list line's prefix: "jellyfin" */
	unsigned lists;			/* bit MQ_x: it can list x */
	/* 0, or -1 if it won't fit */
	int (*signin)(const ML_ACCOUNT *a, const char *password, ML_REQ *r);
	/* the answer to signin: uid and token into a; 1 when signed in */
	int (*signed_in)(ML_ACCOUNT *a, const char *text, long len);
	int (*list)(const ML_ACCOUNT *a, const ML_QUERY *q, ML_REQ *r);
	/* the answer to list: up to max into it; the number given; *total
	   the number there is in all (-1 unknown) */
	int (*items)(const char *text, long len, ML_ITEM *it, int max, long *total);
	/* one item with its words about it (a film's story): the request,
	   then its answer into it and about (Atari text, n bytes); 1 if read.
	   Both 0 where a server has no such words */
	int (*details)(const ML_ACCOUNT *a, const char *id, ML_REQ *r);
	int (*detailed)(const char *text, long len, ML_ITEM *it, char *about, int n);
	/* an item's address to play, from at_ms on: audio as MP3 at a->kbps.
	   The length, or -1 if it won't fit. A video has none (-1): it plays
	   through the Gateway's video service by its id and the account's
	   token (jf=), never by an address, so the key never sits in one */
	int (*stream)(const ML_ACCOUNT *a, const char *id, int media, long at_ms, char *out, int n);
	/* an item's picture, px wide at most, as JPEG */
	int (*picture)(const ML_ACCOUNT *a, const char *id, int px, char *out, int n);
	/* where play stopped (at_ms), or that it ended: the server keeps it
	   for MQ_RESUME. 0 where a server keeps no place */
	int (*report)(const ML_ACCOUNT *a, const char *id, long at_ms, int ended, ML_REQ *r);
} ML_ADAPTER;

/* the app's name and version, as the adapters tell the server ("EPlay",
   "1.72"); the app sets them once at its start */
void ml_app(const char *name, const char *version);
extern const char *ml_app_name, *ml_app_version;

/* an adapter into the table, after those before: 0, or -1 when full or
   one with its tag is there */
int ml_register(const ML_ADAPTER *a);
/* the adapters, for Settings; 0 after the last */
const ML_ADAPTER *ml_adapter(int i);
/* by tag (a list line's prefix up to its ':'); 0 for none */
const ML_ADAPTER *ml_by_tag(const char *tag, int n);

/* an item's line "<tag>:<id>" into out; -1 if it won't fit */
int ml_line(const ML_ADAPTER *p, const char *id, char *out, int n);
/* a list line's adapter and id (into id, ML_ID bytes); 0 if it isn't one */
const ML_ADAPTER *ml_line_id(const char *line, char *id);

/* building text without the C library's printf (an overlay has none):
   each puts onto out at k and gives the new length, or -1 once anything
   didn't fit (and every call after it does nothing) */
int ml_s(char *out, int k, int n, const char *s);	/* as it is */
int ml_n(char *out, int k, int n, long v);		/* a number, v >= 0 */
int ml_enc(char *out, int k, int n, const char *atari);	/* %-encoded UTF-8 */

#endif
