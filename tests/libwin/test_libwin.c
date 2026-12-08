/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * test_libwin.c - the media library window's logic (ui/libwin.c) and the
 * podcasts' source (ui/libpod.c) against a made-up host and a made-up
 * Jellyfin server, with EPlay's tabs: what it draws, the paging, the
 * double click on each kind, the buttons, Find, Back, the server's
 * refusals, the podcasts; then a video viewer's tabs (Continue watching,
 * Movies, Shows: a series, its seasons, an episode played with its place,
 * the place reported); a stand-in adapter that lists songs only; then
 * clicks, keys and scrolls at random over servers of every size, under
 * AddressSanitizer. From EPlay's tests/lib/test_libwin.c.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "libwin.h"
#include "libpod.h"
#include "libjf.h"

static const ML_WINOPS *L = &ml_winops;

static int bad;
static void check(const char *what, int yes)
{
	if (!yes) {
		printf("FAIL %s\n", what);
		bad = 1;
	}
}
static void ok(const char *what)
{
	if (!bad)
		printf("ok   %s\n", what);
}

/* ---- the made-up server ---- */

static int n_artists = 130, n_albums = 3, n_songs = 120, n_playlists = 2, n_resume = 4, n_movies = 25, n_series = 6;
static int status_now = 200, fail_now;
static char last_path[640], last_body[400];
static int requests;

static long arg(const char *path, const char *name, long dflt)
{
	const char *p = strstr(path, name);
	return p ? atol(p + strlen(name)) : dflt;
}

static void id_of(char *o, int kind, long i)
{
	sprintf(o, "%02d%030ld", kind, i);
}

static char *answer(const char *path, long *len)
{
	long start = arg(path, "&StartIndex=", 0), lim = arg(path, "&Limit=", 50), total, i;
	int kind;
	const char *type;
	size_t cap = 4096 + (size_t)lim * 400;
	char *o = malloc(cap), *p = o;
	if (strstr(path, "/UserItems/Resume"))
		kind = MK_SHOW, total = n_resume, type = "Episode";
	else if (strstr(path, "IncludeItemTypes=Movie"))
		kind = MK_MOVIE, total = n_movies, type = "Movie";
	else if (strstr(path, "IncludeItemTypes=Series"))
		kind = MK_SERIES, total = n_series, type = "Series";
	else if (strstr(path, "IncludeItemTypes=Season"))
		kind = MK_SEASON, total = 3, type = "Season";
	else if (strstr(path, "IncludeItemTypes=Episode"))
		kind = MK_SHOW, total = 10, type = "Episode";
	else if (strstr(path, "/Artists/AlbumArtists"))
		kind = MK_ARTIST, total = n_artists, type = "MusicArtist";
	else if (strstr(path, "IncludeItemTypes=MusicAlbum"))
		kind = MK_ALBUM, total = strstr(path, "AlbumArtistIds=") ? n_albums : n_albums * 10, type = "MusicAlbum";
	else if (strstr(path, "IncludeItemTypes=Playlist"))
		kind = MK_PLAYLIST, total = n_playlists, type = "Playlist";
	else
		kind = MK_SONG, total = strstr(path, "IncludeItemTypes=Audio&SortBy=SortName") ? n_songs * 3 : n_songs,
		type = "Audio";
	if (strstr(path, "searchTerm="))
		total = total > 7 ? 7 : total;
	p += sprintf(p, "{\"Items\":[");
	for (i = start; i < total && i < start + lim; i++) {
		char id[40];
		id_of(id, kind, i);
		/* (a song: no picture of its own, its album's, as Jellyfin
		   gives most; the rest their own) */
		p += sprintf(p, "%s{\"Name\":\"%s %03ld\",\"Id\":\"%s\",\"Type\":\"%s\",\"AlbumArtist\":\"Test Card\","
			     "\"Album\":\"Signals\",\"RunTimeTicks\":%ld0000,\"ChildCount\":%d,\"ProductionYear\":2025,"
			     "%s%s}",
			     i > start ? "," : "", type, i, id, type, 60000 + i * 1000, 12,
			     kind == MK_SONG ? "\"AlbumId\":\"01000000000000000000000000000001\",\"AlbumPrimaryImageTag\":\"2a\"" :
			     "\"ImageTags\":{\"Primary\":\"1f\"}",
			     kind == MK_SHOW ? ",\"SeriesName\":\"The Long Wave\",\"SeasonName\":\"Season 1\","
					       "\"ParentIndexNumber\":1,\"UserData\":{\"PlaybackPositionTicks\":300000000,\"Played\":false}" :
			     kind == MK_MOVIE && i == 1 ? ",\"UserData\":{\"PlaybackPositionTicks\":0,\"Played\":true}" : "");
	}
	p += sprintf(p, "],\"TotalRecordCount\":%ld,\"StartIndex\":%ld}", total, start);
	*len = (long)(p - o);
	return o;
}

/* ---- the made-up host ---- */

static ML_ACCOUNT acct = { "http://192.168.1.x:8096", "listener", "0a1b2c3d4e5f60718293a4b5c6d7e8f9",
			    "f00dfeedf00dfeedf00dfeedf00dfeed", "atari-test", 192, 0 };
static char screen[64][200];		/* the text drawn, by row of characters */
static int redraws, shut_, alerts, busy_;
static char alert_text[200];
static long sl_top, sl_shown, sl_total;
static int set_calls, set_replace_first, set_total;
static char set_first[80];

static void *h_alloc(long n) { return malloc((size_t)n); }
static void h_release(void *p) { free(p); }
static int plat_now = 1;
static int h_adapter(void) { return plat_now; }
static ML_ACCOUNT *h_account(void) { return &acct; }
static int saved_;
static void h_saved(void) { saved_++; }
static char last_server[160];
static int signing;
static int h_http(const char *server, const ML_REQ *r, long max, char **data, long *len, int *status, char *why,
		  int wn)
{
	(void)max;
	requests++;
	snprintf(last_server, sizeof(last_server), "%s", server);
	snprintf(last_path, sizeof(last_path), "%s", r->path);
	snprintf(last_body, sizeof(last_body), "%s", r->body);
	if (!signing && !strstr(r->auth, "Token=\"f00dfeed"))
		check("every request carries the key", 0);
	if (fail_now) {
		snprintf(why, (size_t)wn, "no route to the server");
		return 0;
	}
	*status = status_now;
	*data = answer(r->path, len);
	return 1;
}
static void h_title(const char *s) { (void)s; }
static void h_slider(long t, long s, long n) { sl_top = t, sl_shown = s, sl_total = n; }
static void h_redraw(short x, short y, short w, short h) { (void)x, (void)y, (void)w, (void)h; redraws++; }
static void h_fill(short x, short y, short w, short h, int b)
{
	int r;
	(void)b;
	if (x < 0 || y < 0 || w < 0 || h < 0 || x + w > 2000 || y + h > 2000)
		check("fill inside the window", 0);
	for (r = 0; r < 64; r++)
		if (x == 0 && r * 16 + 8 >= y && r * 16 + 8 < y + h)
			screen[r][0] = 0;
}
static void h_frame(short x, short y, short w, short h) { (void)x, (void)y, (void)w, (void)h; }
static void h_line(short a, short b, short c, short d) { (void)a, (void)b, (void)c, (void)d; }
static int content_texts, small_texts;
static char greyed[512];		/* the texts drawn greyed since the last paint, "|"-led */
static void h_text(short x, short y, const char *s, short most, int style)
{
	int r = (y + 4) / 16, n = (int)strlen(s);
	(void)x;
	if ((style & LT_GREY) && strlen(greyed) + strlen(s) + 2 < sizeof(greyed))
		strcat(greyed, "|"), strcat(greyed, s);
	content_texts += (style & LT_CONTENT) != 0;
	small_texts += (style & LT_SMALL) != 0;
	if (most && n > most)
		n = most;
	if (r >= 0 && r < 64 && strlen(screen[r]) + (size_t)n + 2 < sizeof(screen[r])) {
		strcat(screen[r], "|");
		strncat(screen[r], s, (size_t)n);
	}
}
static int h_picture(const char *url, short x, short y, short px)
{
	(void)x, (void)y, (void)px;
	check("a picture's address", strstr(url, "/Images/Primary?") != 0);
	return 0;
}
static ML_ITEM set_item;		/* the first item handed over */
static int h_play(const char *const *lines, const ML_ITEM *const *items, int n, int how)
{
	int i;
	if (!set_calls) {
		set_replace_first = how == ML_REPLACE;
		set_item = *items[0];
		snprintf(set_first, sizeof(set_first), "%s", lines[0]);
	}
	for (i = 0; i < n; i++)
		check("each line is the song's", (!strncmp(lines[i], "jellyfin:", 9) && !strcmp(lines[i] + 9, items[i]->id)) ||
						      (!strncmp(lines[i], "stand:", 6) && !strcmp(lines[i] + 6, items[i]->id)) ||
						      (!strncmp(lines[i], "podcast:http", 12) && items[i]->kind == MK_EPISODE));
	set_calls++;
	set_total += n;
	return 1;
}
static void h_shut(void) { shut_ = 1; }
/* the files beside EPlay, in memory */
static char f_shows[8192], f_heard[8192];
static long n_shows = -1, n_heard = -1;
static int fetches;
static char last_fetch[400];

static long h_load(const char *name, char **data)
{
	const char *t = !strcmp(name, "PODCASTS.TXT") ? f_shows : f_heard;
	long n = !strcmp(name, "PODCASTS.TXT") ? n_shows : n_heard;
	*data = 0;
	if (n < 0)
		return -1;
	*data = malloc((size_t)n + 1);
	memcpy(*data, t, (size_t)n);
	(*data)[n] = 0;
	return n;
}

static int h_save(const char *name, const char *data, long n)
{
	char *t = !strcmp(name, "PODCASTS.TXT") ? f_shows : f_heard;
	if (n >= 8192)
		return 0;
	memcpy(t, data, (size_t)n);
	t[n] = 0;
	if (!strcmp(name, "PODCASTS.TXT"))
		n_shows = n;
	else
		n_heard = n;
	return 1;
}

static const char feed_txt[] =
	"<rss><channel><title>Retro Talk</title>"
	"<item><title>Episode 2</title><enclosure url=\"https://cdn.test/e2.mp3\" type=\"audio/mpeg\"/>"
	"<guid>g2</guid><pubDate>Fri, 27 Nov 2026 10:00:00 GMT</pubDate><itunes:duration>58:10</itunes:duration></item>"
	"<item><title>A video</title><enclosure url=\"https://cdn.test/v.mp4\" type=\"video/mp4\"/></item>"
	"<item><title>Episode 1</title><enclosure url=\"https://cdn.test/e1.mp3\" type=\"audio/mpeg\"/>"
	"<guid>g1</guid><pubDate>Fri, 20 Nov 2026 10:00:00 GMT</pubDate></item>"
	"</channel></rss>";
static const char found_txt[] =
	"[{\"url\":\"https://found.test/feed\",\"title\":\"Found One\",\"subscribers\":12},"
	"{\"url\":\"ftp://no.test/x\",\"title\":\"Not one\"},{\"title\":\"No address\"}]";

static int h_fetch(const char *url, long max, int (*piece)(void *, const char *, long), void *ud, char *why, int wn)
{
	const char *t = strstr(url, "gpodder.net/search.json?q=") ? found_txt : feed_txt;
	long n = (long)strlen(t), k;
	(void)max;
	fetches++;
	snprintf(last_fetch, sizeof(last_fetch), "%s", url);
	if (fail_now) {
		snprintf(why, (size_t)wn, "no route");
		return 0;
	}
	for (k = 0; k < n; k += 7)		/* (in pieces, as it comes) */
		if (!piece(ud, t + k, n - k < 7 ? n - k : 7))
			break;
	return 1;
}

static void h_alert(const char *t) { alerts++; snprintf(alert_text, sizeof(alert_text), "%s", t); }
static void h_busy(int on) { busy_ += on ? 1 : -1; }

/* EPlay's tabs, and a video viewer's */
static const ML_TAB music_tabs[] = { { "Artists", MQ_ARTISTS, 0, 0 }, { "Albums", MQ_ALBUMS, 0, 0 },
				     { "Playlists", MQ_PLAYLISTS, 0, 0 }, { "Songs", MQ_SONGS, 0, 0 },
				     { "Podcasts", 0, 0, &ml_podcasts } };
static const ML_TAB video_tabs[] = { { "Continue watching", MQ_RESUME, MM_VIDEO, 0 }, { "Movies", MQ_MOVIES, 0, 0 },
				     { "Shows", MQ_SERIES, 0, 0 } };

static ML_HOST host = { ML_WIN_MAJOR, sizeof(ML_HOST), 8, 16, "EPlay", "1.62", music_tabs, 5, h_alloc, h_release,
			h_adapter, h_account, h_saved, h_http, h_title, h_slider, h_redraw, h_fill, h_frame, h_line,
			h_text, h_picture, h_play, h_shut, h_load, h_save, h_fetch, h_alert, h_busy, 0, 0, 1, 1 };

static short W, Hh;

static void paint(void)
{
	memset(screen, 0, sizeof(screen));
	greyed[0] = 0;
	L->draw(0, 0, W, Hh);
	if (getenv("LW_SHOW")) {
		int r;
		for (r = 0; r < 64; r++)
			if (screen[r][0])
				printf("  %2d %s\n", r, screen[r]);
		printf("  --- top %ld shown %ld total %ld, %s\n", sl_top, sl_shown, sl_total, last_path);
	}
}

static int shows(const char *s)
{
	int r;
	for (r = 0; r < 64; r++)
		if (strstr(screen[r], s))
			return 1;
	return 0;
}

static void settle(void)
{
	int k = 0;
	while (L->step() || k++ < 2)
		;
	paint();
}

/* where row k's text is, from what libwin drew: the y of a row named s */
static int row_y(const char *s)
{
	int r;
	for (r = 0; r < 64; r++)
		if (strstr(screen[r], s))
			return r * 16 + 12;
	return -1;
}

static void key(int ascii, int scan) { L->key((short)ascii, (short)scan, 0); }

static void t_basics(void)
{
	char url[600];
	check("init", L->init(&host));
	check("the app's name to the server", !strcmp(ml_app_name, "EPlay"));
	L->open(&W, &Hh);
	check("a size", W == 608 && Hh > 200 && Hh < 400);
	check("nothing fetched inside open", requests == 0);
	paint();
	settle();
	check("the first page asked for", strstr(last_path, "/Artists/AlbumArtists") && strstr(last_path, "StartIndex=0"));
	check("the path", shows("Artists  \xAF  all 130"));
	check("the first artist", shows("MusicArtist 000"));
	check("the slider", sl_total == 130 && sl_top == 0 && sl_shown > 3);
	check("the busy bee let go", busy_ == 0);
	check("the buttons greyed with nothing picked", shows("|Open") && shows("|Close"));
	check("a stream address", L->stream("jellyfin:03000000000000000000000000000007", 61000, url, sizeof(url)) > 0 &&
				      strstr(url, "/Audio/03000000000000000000000000000007/universal?") &&
				      strstr(url, "StartTimeTicks=610000000") && strstr(url, "ApiKey=f00dfeed"));
	check("another line isn't the library's", L->stream("C:\\MUSIC\\A.MP3", 0, url, sizeof(url)) < 0);
	check("a podcast's episode: its own address", L->stream("podcast:https://cdn.test/ep.mp3?x=1", 0, url,
								     sizeof(url)) > 0 && !strcmp(url, "https://cdn.test/ep.mp3?x=1"));
	ok("open, the first page, the path, the stream's address");
}

static void t_paging(void)
{
	int i, r0 = requests;
	for (i = 0; i < 40; i++)
		L->scroll(LS_PAGEDOWN, 0);
	settle();
	check("to the end", sl_top == 130 - sl_shown);
	check("the last artist shown", shows("MusicArtist 129"));
	check("asked again for the end", requests > r0 && strstr(last_path, "StartIndex=82"));
	L->scroll(LS_TO, 500);
	settle();
	check("the slider's middle", sl_top == (130 - sl_shown) * 500 / 1000);
	{
		char want[32];
		sprintf(want, "MusicArtist %03ld", sl_top);
		check("its row", shows(want));
	}
	L->scroll(LS_TO, 0);
	settle();
	check("back to the top", sl_top == 0 && shows("MusicArtist 000"));
	r0 = requests;
	L->scroll(LS_DOWN, 0);
	L->step();
	check("a row down needs no request", requests == r0);
	L->scroll(LS_UP, 0);
	settle();
	ok("paging: to the end, the slider, a row at a time");
}

/* the gallery (Erez, 1 Dec 2026): the Gallery button beside Find turns
   the tab's rows into 80-pixel tiles, seven to a line in the 608-wide
   window; a tile picked by a click, opened by a second; Left, Right, Down
   and Return move and open; a page is a screenful of lines; the choice
   kept in the account's views, the tab's own bit */
static void t_gallery(void)
{
	short gx = (short)(W - 8 - 36), gy = 8 + 6, tx, ty = 62 + 30;
	long lines, per = (W - 8) / 80, nl = (130 + per - 1) / per;
	int sv = saved_;
	char want[48];
	check("the Gallery button drawn", shows("|Gallery"));
	L->click(gx, gy, 1, 0);
	settle();
	check("the Artists tab a gallery, kept", acct.views == 1 && saved_ == sv + 1);
	check("its lines on the slider: 130 artists, seven to a line", per == 7 && sl_total == nl && sl_top == 0 &&
	      sl_shown >= 1);
	lines = sl_shown;
	check("the tiles' titles drawn", shows("|MusicArtist"));
	tx = (short)(8 + 2 * 80 + 40);
	L->click(tx, ty, 1, 0);
	L->click(tx, ty, 2, 0);
	settle();
	check("the third tile opened by a double click", shows("Artists  \xAF  MusicArtist 002  \xAF  all"));
	key(27, 1);
	settle();
	check("Esc: back to the gallery", shows("Artists  \xAF  all 130") && acct.views == 1);
	L->click(tx, ty, 1, 0);
	key(0, 0x4d);			/* Right: the next tile */
	key(13, 0x1c);
	settle();
	check("Right, then Return: the fourth", shows("MusicArtist 003  \xAF  all"));
	key(27, 1);
	settle();
	L->click(tx, ty, 1, 0);
	key(0, 0x50);			/* Down: a line on */
	key(13, 0x1c);
	settle();
	sprintf(want, "MusicArtist %03ld  \xAF  all", 2 + per);
	check("Down, then Return: a line on", shows(want));
	key(27, 1);
	settle();
	L->scroll(LS_PAGEDOWN, 0);
	settle();
	check("a page: a screenful of lines", sl_top == lines && sl_total == nl);
	L->scroll(LS_TO, 0);
	settle();
	L->click(gx, gy, 1, 0);
	settle();
	check("the list again: 130 rows", acct.views == 0 && sl_total == 130);
	key(0, 0x4b);
	check("Left in the list is left to EPlay", L->key(0, 0x4b, 0) == 0);
	ok("the gallery: the button, tiles, clicks, keys, a page, the list again");
}

/* a double click as the host hands it over: the press (a row picked),
   then the second press, timed by the host (libhost.c) */
static void dbl(short x, short y)
{
	L->click(x, y, 1, 0);
	L->click(x, y, 2, 0);
}

static void t_open_play(void)
{
	int y;
	paint();
	y = row_y("MusicArtist 003");
	check("row 3 drawn", y >= 0);
	dbl(40, (short)y);
	settle();
	check("an artist opened", shows("Artists  \xAF  MusicArtist 003  \xAF  all 3"));
	check("its albums asked for", strstr(last_path, "AlbumArtistIds=00000000000000000000000000000003") != 0);
	check("Back drawn", shows("\xAE Back"));
	y = row_y("MusicAlbum 001");
	set_calls = set_total = 0;
	dbl(40, (short)y);
	settle();
	/* (Erez, 29 Nov 2026: a double click on an album opens it, its songs listed) */
	check("an album opened, not played", set_calls == 0 &&
	      shows("MusicAlbum 001  \xAF  all 120") && shows("Audio 000"));
	check("its songs asked for", strstr(last_path, "ParentId=01000000000000000000000000000001") != 0);
	key(27, 1);
	settle();
	check("Esc: back to the artist's albums", shows("MusicArtist 003  \xAF  all 3"));
	L->click(40, (short)row_y("MusicAlbum 001"), 1, 0);
	paint();
	/* Play: the album played, EPlay's list replaced */
	{
		int r;
		for (r = 0; r < 64 && !strstr(screen[r], "|Open"); r++)
			;
		set_calls = set_total = 0;
		L->click((short)(W - 8 - 3 * 72 + 8 + 4), (short)(r * 16 + 4), 1, 0);
	}
	check("Play on an album: the list replaced", set_calls == 3 && set_replace_first == 1 && set_total == 120);
	check("its songs from the album", strstr(last_path, "ParentId=01000000000000000000000000000001") &&
					  strstr(last_path, "StartIndex=100"));
	check("its first song first", !strcmp(set_first, "jellyfin:03000000000000000000000000000000"));
	{
		/* the bar's picture of a song handed to the list: its album's */
		char u[400];
		int k = L->picture("jellyfin:03000000000000000000000000000000", 64, u, (int)sizeof(u));
		check("a song's picture: its album's", k > 0 &&
		      strstr(u, "/Items/01000000000000000000000000000001/Images/Primary") && strstr(u, "maxWidth=64"));
		k = L->picture("jellyfin:03000000000000000000000000000999", 64, u, (int)sizeof(u));
		check("a song not handed over: its own", k > 0 &&
		      strstr(u, "/Items/03000000000000000000000000000999/Images/Primary") != 0);
		check("an episode: none", L->picture("podcast:http://x/e.mp3", 64, u, (int)sizeof(u)) < 0);
	}
	settle();
	L->click(40, (short)row_y("MusicAlbum 002"), 1, 0);
	paint();
	set_calls = 0;
	key(13, 0x1c);
	settle();
	check("Return on an album: opened, as a double click", set_calls == 0 &&
	      shows("MusicAlbum 002  \xAF  all 120") && shows("Audio 000"));
	key(27, 1);
	settle();
	L->click(40, (short)row_y("MusicAlbum 002"), 1, 0);
	paint();
	/* Open */
	{
		int r;
		for (r = 0; r < 64 && !strstr(screen[r], "|Open"); r++)
			;
		L->click((short)(W - 8 - 4 * 72 + 8 + 4), (short)(r * 16 + 4), 1, 0);
	}
	settle();
	check("Open on an album", shows("MusicAlbum 002  \xAF  all 120") && shows("Audio 000"));
	set_calls = set_total = 0;
	dbl(40, (short)row_y("Audio 004"));
	check("a song played, as Play does", set_calls == 1 && set_total == 1 && set_replace_first == 1 &&
						   !strcmp(set_first, "jellyfin:03000000000000000000000000000004"));
	key(27, 1);
	settle();
	check("Esc: back to the artist", shows("MusicArtist 003  \xAF  all 3") && !shows("Audio 000"));
	L->click(8 + 4, (short)(row_y("\xAE Back") + 2), 1, 0);
	settle();
	check("Back to the tab", shows("Artists  \xAF  all 130"));
	ok("double clicks: an artist and an album opened, a song played; Play, Open, Back, Esc");
}

static void t_tabs_find(void)
{
	int r;
	paint();
	r = row_y("|Songs");
	L->click((short)(8 + (9 + 8 + 11) * 8 + 3 * 4 + 8), (short)(r + 2), 1, 0);
	settle();
	check("the Songs tab", shows("Songs  \xAF  all 360") && strstr(last_path, "IncludeItemTypes=Audio&SortBy=SortName"));
	key('0', 0);
	key('7', 0);
	paint();
	check("the find text shown", shows("|07"));
	key(13, 0x1c);
	settle();
	check("Find asked", strstr(last_path, "&searchTerm=07") != 0);
	check("found", shows("Songs  \xAF  found 7"));
	key(8, 0x0e);
	key(8, 0x0e);
	key(13, 0x1c);
	settle();
	check("Find cleared", !strstr(last_path, "searchTerm") && shows("all 360"));
	r = row_y("|Playlists");
	L->click((short)(8 + (9 + 8) * 8 + 2 * 4 + 8), (short)(r + 2), 1, 0);
	settle();
	check("the Playlists tab", shows("Playlists  \xAF  all 2") && shows("12 songs"));
	set_calls = set_total = 0;
	dbl(40, (short)row_y("Playlist 001"));
	settle();
	check("a playlist opened", set_calls == 0 && shows("Playlist 001  \xAF  all"));
	check("from the playlist", strstr(last_path, "/Playlists/02000000000000000000000000000001/Items") != 0);
	key(27, 1);
	settle();
	r = row_y("|Artists");
	L->click(8 + 8, (short)(r + 2), 1, 0);
	settle();
	ok("tabs, Find and its text, a playlist opened");
}

static void t_refusals(void)
{
	status_now = 401;
	key('x', 0);
	key(13, 0x1c);
	settle();
	check("a refused key", shows("turned the sign-in down"));
	status_now = 200;
	fail_now = 1;
	key(8, 0x0e);
	key(13, 0x1c);
	settle();
	check("no answer", shows("didn't answer: no route"));
	fail_now = 0;
	acct.token[0] = 0;
	key('y', 0);
	key(13, 0x1c);
	settle();
	check("signed out", shows("Not signed in"));
	strcpy(acct.token, "f00dfeedf00dfeedf00dfeedf00dfeed");
	key(8, 0x0e);
	key(13, 0x1c);
	settle();
	check("and back", shows("all 130"));
	check("the busy bee let go", busy_ == 0);
	n_artists = 0;
	key('z', 0);
	key(13, 0x1c);
	settle();
	check("an empty answer", shows("Nothing has that name"));
	n_artists = 130;
	key(8, 0x0e);
	key(13, 0x1c);
	settle();
	{
		int r;
		for (r = 0; r < 64 && !strstr(screen[r], "|Close"); r++)
			;
		L->click((short)(W - 8 - 72 + 8 + 4), (short)(r * 16 + 4), 1, 0);
		check("Close", shut_ == 1);
	}
	ok("a refused key, no answer, signed out, nothing found, Close");
}

static void t_rough(void)
{
	int i;
	srand(7);
	for (i = 0; i < 20000; i++) {
		int a = rand() % 12;
		if (i % 500 == 0) {
			n_artists = rand() % 4 ? rand() % 400 : rand() % 3;
			n_albums = rand() % 5;
			n_songs = rand() % 160;
			n_playlists = rand() % 3;
			status_now = rand() % 10 ? 200 : 500;
			fail_now = rand() % 15 == 0;
		}
		if (a < 4)
			L->click((short)(rand() % (W + 20) - 10), (short)(rand() % (Hh + 20) - 10), (short)(1 + rand() % 2), 0);
		else if (a < 7)
			key("ab\r\x1b\x08 0"[rand() % 7], (short)(rand() % 3 ? 0 : 0x48 + (rand() % 2) * 8));
		else if (a < 9)
			L->scroll(rand() % 5, rand() % 1001);
		else if (a == 9) {
			short w = (short)(100 + rand() % 600), h = (short)(60 + rand() % 400);
			L->sized(w, h);
			W = w, Hh = h;
		} else if (a == 10)
			L->step();
		else
			paint();
	}
	L->close();
	check("the busy bee let go", busy_ == 0);
	ok("20000 clicks, keys, scrolls and sizes at random over servers of every size");
}

static void t_podcasts(void)
{
	int r;
	short pw, ph;
	L->close();
	plat_now = 0;			/* (no platform: Erez's choice, the window opens on Podcasts) */
	L->open(&pw, &ph);
	W = pw, Hh = ph;
	L->sized(W, Hh);
	settle();
	check("no platform: the Podcasts tab", shows("Podcasts") && shows("No podcasts yet"));
	key('h', 0);
	{
		const char *u = "ttps://feed.test/rss";
		for (; *u; u++)
			key(*u, 0);
	}
	key(13, 0x1c);
	settle();
	check("an address subscribed to, written", n_shows > 0 && strstr(f_shows, "https://feed.test/rss\t0\t"));
	check("its row", shows("https://feed.test/rss"));
	set_calls = set_total = 0;
	dbl(40, (short)row_y("https://feed.test/rss"));
	settle();
	check("opened: its feed read", strstr(last_fetch, "https://feed.test/rss") != 0);
	check("its MP3 episodes, the video left out", shows("Episode 2") && shows("Episode 1") && !shows("A video"));
	check("new, its day, its length", shows("new \xFA 27 Nov 2026 \xFA 58:10"));
	check("its title and newest day kept", strstr(f_shows, "\t20784\tRetro Talk") != 0);
	dbl(40, (short)row_y("Episode 2"));
	check("an episode played, as Play does", set_calls == 1 && set_replace_first == 1 &&
						   !strcmp(set_first, "podcast:https://cdn.test/e2.mp3"));
	paint();
	for (r = 0; r < 64 && !strstr(screen[r], "|Played"); r++)
		;
	check("Played on this tab", r < 64);
	L->click((short)(W - 140), (short)(r * 16 + 4), 1, 0);
	paint();
	check("marked played, written", shows("played \xFA 27 Nov") && n_heard > 0 && strstr(f_heard, "\tP"));
	key(27, 1);			/* (back) */
	settle();
	key(27, 1);
	settle();
	check("back to the podcasts, by its title now", shows("Retro Talk"));
	{
		const char *u = "retro";
		for (; *u; u++)
			key(*u, 0);
	}
	key(13, 0x1c);
	settle();
	check("a name searched for", strstr(last_fetch, "gpodder.net/search.json?q=retro") != 0);
	check("one found (an ftp one and one with no address left out)", shows("Found One") && !shows("Not one") &&
										 !shows("No address"));
	dbl(40, (short)row_y("Found One"));
	settle();
	check("subscribed to from the search", strstr(f_shows, "https://found.test/feed") && shows("Found One") &&
							shows("Retro Talk"));
	L->click(40, (short)row_y("Retro Talk"), 1, 0);
	key(0, 0x53);			/* Del */
	settle();
	check("Del: unsubscribed", !strstr(f_shows, "feed.test/rss") && !shows("Retro Talk") && shows("Found One"));
	fail_now = 1;
	dbl(40, (short)row_y("Found One"));
	settle();
	check("a feed that doesn't come", shows("feed didn't come: no route"));
	fail_now = 0;
	L->close();
	L->open(&pw, &ph);
	settle();
	check("the files read again: played kept", n_heard > 0);
	plat_now = 1;
	ok("Podcasts: no platform, subscribed by address and by name, episodes, added, played, Del");
}

/* row k's two lines hold name and then s */
static int row_has(const char *name, const char *s)
{
	int r;
	for (r = 0; r + 1 < 64; r++)
		if (strstr(screen[r], name))
			return strstr(screen[r + 1], s) != 0;
	return 0;
}

/* the podcasts' new episodes counted in the background as the Podcasts
   tab shows them: one feed a step, each once a time */
static void t_fresh(void)
{
	short pw, ph;
	int was;
	L->close();
	plat_now = 0;
	n_shows = (long)sprintf(f_shows, "https://feed.test/rss\t20780\tRetro Talk\r\n"
				   "https://two.test/rss\t20790\tTwo\r\nhttps://new.test/rss\t0\tJust added\r\n");
	n_heard = -1;
	was = fetches;
	L->open(&pw, &ph);
	W = pw, Hh = ph;
	L->sized(W, Hh);
	settle();
	check("each feed read once, in the background", fetches - was == 3 && busy_ == 0);
	check("one newer than when last opened", row_has("Retro Talk", "1 new"));
	check("none newer: no count", shows("Two") && !row_has("Two", "new"));
	check("never opened: no count (all new inside)", shows("Just added") && !row_has("Just added", "new"));
	was = fetches;
	settle();
	check("not again while open", fetches == was);
	L->close();
	L->open(&pw, &ph);
	settle();
	check("looked at again at the next open", fetches == was + 3);
	plat_now = 1;
	ok("Podcasts: new episodes counted in the background, each open");
}

/* Options > Font... (Erez, 1 Dec 2026): a content font of a 10 x 24
   cell makes the rows taller, so fewer show, their text in it; the
   gallery's titles in it too, not the small system font; back to the
   system font's */
static void t_font(void)
{
	long shown;
	key(27, 1);
	key(27, 1);
	L->click(16, 8 + 6, 1, 0);	/* the Artists tab */
	settle();
	shown = sl_shown;
	check("on the Artists tab", shows("Artists  \xAF  all"));
	content_texts = small_texts = 0;
	paint();
	check("the rows' text in the content font", content_texts > 0);
	host.fcw = 10;
	host.fch = 24;
	host.fsys = 0;
	L->sized(W, Hh);
	settle();
	check("taller rows: fewer shown", sl_shown < shown && sl_shown >= 1);
	check("the rows still drawn", shows("MusicArtist"));
	L->click((short)(W - 8 - 36), 8 + 6, 1, 0);	/* Gallery */
	content_texts = small_texts = 0;
	settle();
	check("the gallery's titles in the content font", content_texts > 0 && small_texts == 0);
	L->click((short)(W - 8 - 36), 8 + 6, 1, 0);
	host.fcw = host.fch = 0;
	host.fsys = 1;
	L->sized(W, Hh);
	settle();
	check("the system font's rows again", sl_shown == shown);
	ok("the content font: taller rows, the gallery's titles, the system font again");
}

/* a stand-in adapter: songs only, its own lines */
static int st_list(const ML_ACCOUNT *a, const ML_QUERY *q, ML_REQ *r)
{
	(void)a, (void)q;
	memset(r, 0, sizeof(*r));
	strcpy(r->path, "/stand/songs");
	strcpy(r->auth, "Token=\"f00dfeed\"");
	return 0;
}
static int st_items(const char *text, long len, ML_ITEM *it, int max, long *total)
{
	(void)text, (void)len;
	if (max < 1)
		return 0;
	memset(it, 0, sizeof(*it));
	strcpy(it->id, "s-1");
	strcpy(it->name, "Stand-in song");
	it->kind = MK_SONG;
	it->media = MM_AUDIO;
	*total = 1;
	return 1;
}
static int st_stream(const ML_ACCOUNT *a, const char *id, int media, long at_ms, char *out, int n)
{
	(void)a, (void)media, (void)at_ms;
	return ml_s(out, ml_s(out, 0, n, "file:"), n, id);
}
static const ML_ADAPTER stand_in = { "Stand-in", "stand", 1u << MQ_SONGS, 0, 0, st_list, st_items, 0, 0, st_stream,
				     0, 0 };

static short tab_at(int i, const ML_TAB *t)
{
	short x = 8;
	int k;
	for (k = 0; k < i; k++)
		x = (short)(x + ((int)strlen(t[k].name) + 2) * 8 + 4);
	return (short)(x + 8);
}

/* a video viewer's tabs: Continue watching, Movies, Shows */
static void t_video(void)
{
	char why[100];
	short vw, vh;
	int r;
	L->close();
	host.tabs = video_tabs;
	host.ntabs = 3;
	host.app = "EVideo";
	host.version = "0.4";
	check("init with the video tabs", L->init(&host));
	L->open(&vw, &vh);
	W = vw, Hh = vh;
	L->sized(W, Hh);
	settle();
	check("Continue watching: the videos stopped part way", strstr(last_path, "/UserItems/Resume?MediaTypes=Video") &&
	      strstr(last_path, "EnableUserData=true") && shows("Continue watching  \xAF  all 4"));
	check("an episode's line: its series, season, length and place",
	      row_has("Episode 000", "The Long Wave \xFA Season 1 \xFA 1:00 \xFA part played"));
	set_calls = set_total = 0;
	dbl(40, (short)row_y("Episode 001"));
	check("an episode played with its place", set_calls == 1 && set_replace_first == 1 &&
	      !strcmp(set_first, "jellyfin:09000000000000000000000000000001") && set_item.kind == MK_SHOW &&
	      set_item.media == MM_VIDEO && set_item.resume_ms == 30000);
	r = row_y("|Movies");
	L->click(tab_at(1, video_tabs), (short)(r + 2), 1, 0);
	settle();
	check("the Movies tab", strstr(last_path, "IncludeItemTypes=Movie") && shows("Movies  \xAF  all 25"));
	check("a film watched", row_has("Movie 001", "2025 \xFA 1:01 \xFA played"));
	check("a film not begun", row_has("Movie 000", "2025 \xFA 1:00") && !row_has("Movie 000", "played"));
	L->click(tab_at(2, video_tabs), (short)(r + 2), 1, 0);
	settle();
	check("the Shows tab", strstr(last_path, "IncludeItemTypes=Series") && shows("Shows  \xAF  all 6"));
	set_calls = 0;
	dbl(40, (short)row_y("Series 002"));
	settle();
	check("a series opened, not played: its seasons", set_calls == 0 && shows("Series 002  \xAF  all 3") &&
	      strstr(last_path, "IncludeItemTypes=Season") && strstr(last_path, "ParentId=07000000000000000000000000000002"));
	check("a season's line: its episodes", row_has("Season 000", "12 episodes"));
	dbl(40, (short)row_y("Season 001"));
	settle();
	check("a season opened: its episodes", shows("Season 001  \xAF  all 10") &&
	      strstr(last_path, "IncludeItemTypes=Episode") && strstr(last_path, "ParentId=08000000000000000000000000000001"));
	check("inside a season, no season on the line", row_has("Episode 000", "The Long Wave \xFA 1:00") &&
	      !row_has("Episode 000", "Season 1"));
	key(27, 1);
	settle();
	L->click(40, (short)row_y("Season 001"), 1, 0);
	paint();
	for (r = 0; r < 64 && !strstr(screen[r], "|Open"); r++)
		;
	set_calls = set_total = 0;
	L->click((short)(W - 8 - 3 * 72 + 8 + 4), (short)(r * 16 + 4), 1, 0);
	check("Play on a season: its episodes, the list replaced", set_calls == 1 && set_total == 10 &&
	      set_replace_first == 1);
	key(27, 1);
	settle();
	L->click(40, (short)row_y("Series 002"), 1, 0);
	paint();
	check("a series isn't played whole", shows("|Play"));
	set_calls = 0;
	L->click((short)(W - 8 - 3 * 72 + 8 + 4), (short)(r * 16 + 4), 1, 0);
	check("Play on a series does nothing", set_calls == 0);
	check("a place reported", L->report("jellyfin:09000000000000000000000000000001", 61000, 0, why, sizeof(why)) &&
	      !strcmp(last_path, "/Sessions/Playing/Stopped") && strstr(last_body, "\"PositionTicks\":610000000}"));
	check("an end reported", L->report("jellyfin:09000000000000000000000000000001", 0, 1, why, sizeof(why)) &&
	      strstr(last_path, "/UserPlayedItems/09000000000000000000000000000001?userId="));
	status_now = 500;
	check("a report refused", !L->report("jellyfin:09000000000000000000000000000001", 1000, 0, why, sizeof(why)) &&
	      strstr(why, "500"));
	status_now = 200;
	check("no report for a file", !L->report("C:\\FILM.MP4", 0, 0, why, sizeof(why)));
	L->close();
	host.tabs = music_tabs;
	host.ntabs = 5;
	host.app = "EPlay";
	host.version = "1.62";
	L->init(&host);
	ok("video tabs: resume, films, a series' seasons and episodes, a season played, places reported");
}

/* the stand-in adapter chosen: it lists songs alone */
static void t_stand_in(void)
{
	short sw, sh;
	char url[100];
	plat_now = 2;
	L->open(&sw, &sh);
	W = sw, Hh = sh;
	L->sized(W, Hh);
	L->click(16, 8 + 6, 1, 0);	/* the Artists tab */
	settle();
	check("a list the adapter hasn't", shows("This server doesn't list these."));
	L->click(tab_at(3, music_tabs), 8 + 6, 1, 0);
	settle();
	check("its songs", shows("Songs  \xAF  all 1") && shows("Stand-in song") && !strcmp(last_path, "/stand/songs"));
	set_calls = 0;
	dbl(40, (short)row_y("Stand-in song"));
	check("its line", set_calls == 1 && !strcmp(set_first, "stand:s-1"));
	check("its address", L->stream("stand:s-1", 0, url, sizeof(url)) > 0 && !strcmp(url, "file:s-1"));
	check("Jellyfin's line not its", L->stream("jellyfin:03000000000000000000000000000007", 0, url, sizeof(url)) < 0);
	L->click(16, 8 + 6, 1, 0);
	L->close();
	plat_now = 1;
	ok("a stand-in adapter: its songs, its lines, its addresses");
}

/* an app that plays one item at a time (EVideo's: ML_HOST's list 0): no
   Add; Play greyed on what holds others (a season), a season opened by a
   double click, an episode handed over alone with its place */
static void t_one_item(void)
{
	short vw, vh;
	int r;
	L->close();
	host.tabs = video_tabs;
	host.ntabs = 3;
	host.app = "EVideo";
	host.version = "0.4";
	host.list = 0;
	check("init with no list", L->init(&host));
	L->open(&vw, &vh);
	W = vw, Hh = vh;
	L->sized(W, Hh);
	settle();
	check("no Add", shows("|Open") && shows("|Play") && shows("|Close") && !shows("|Add"));
	r = row_y("|Movies");
	L->click(tab_at(2, video_tabs), (short)(r + 2), 1, 0);
	settle();
	dbl(40, (short)row_y("Series 002"));
	settle();
	L->click(40, (short)row_y("Season 001"), 1, 0);
	paint();
	check("Play greyed on a season, Open not", strstr(greyed, "|Play") && !strstr(greyed, "|Open"));
	for (r = 0; r < 64 && !strstr(screen[r], "|Open"); r++)
		;
	set_calls = 0;
	L->click((short)(W - 8 - 3 * 72 + 8 + 4), (short)(r * 16 + 4), 1, 0);
	check("Play on a season does nothing", set_calls == 0);
	key(13, 0);
	settle();
	check("Return on a season opens it", set_calls == 0 && shows("Season 001  \xAF  all 10"));
	L->click(tab_at(0, video_tabs), (short)(row_y("|Movies") + 2), 1, 0);
	settle();
	set_calls = set_total = 0;
	dbl(40, (short)row_y("Episode 001"));
	check("a double click on an episode: it alone, with its place", set_calls == 1 && set_total == 1 &&
	      set_replace_first == 1 && !strcmp(set_first, "jellyfin:09000000000000000000000000000001") &&
	      set_item.resume_ms == 30000);
	L->click(40, (short)row_y("Episode 001"), 1, 0);
	paint();
	check("Play not greyed on an episode", !strstr(greyed, "|Play"));
	L->close();
	host.list = 1;
	host.tabs = music_tabs;
	host.ntabs = 5;
	host.app = "EPlay";
	host.version = "1.62";
	L->init(&host);
	ok("an app that plays one item: no Add, Play only on what has media, one item handed over");
}

/* the server as typed in Settings, made an address before the sign-in
   asks it (a bare "192.168.1.x" was "not an address EPlay can fetch",
   7 Dec 2026), and kept so */
static void t_server(void)
{
	static const char *const c[][2] = {
		{ "192.168.1.5", "http://192.168.1.5:8096" },
		{ "192.168.1.5:8096", "http://192.168.1.5:8096" },
		{ " 192.168.1.5:8920/ ", "http://192.168.1.5:8920" },
		{ "jellyfin.local", "http://jellyfin.local:8096" },
		{ "http://192.168.1.5", "http://192.168.1.5" },
		{ "http://192.168.1.5:8096/", "http://192.168.1.5:8096" },
		{ "https://jf.example/", "https://jf.example" },
	};
	ML_ACCOUNT a;
	char why[100], what[200];
	unsigned i;
	for (i = 0; i < sizeof(c) / sizeof(c[0]); i++) {
		a = acct;
		snprintf(a.server, sizeof(a.server), "%s", c[i][0]);
		last_server[0] = 0;
		signing = 1;
		L->signin(1, &a, "secret", why, (int)sizeof(why));
		signing = 0;
		snprintf(what, sizeof(what), "the server %s asked as %s and kept so", c[i][0], c[i][1]);
		check(what, !strcmp(last_server, c[i][1]) && !strcmp(a.server, c[i][1]));
	}
	a = acct;
	memset(a.server, 'x', sizeof(a.server) - 1);
	a.server[sizeof(a.server) - 1] = 0;
	requests = 0;
	check("a server too long for http:// before it: refused, nothing asked",
	      !L->signin(1, &a, "secret", why, (int)sizeof(why)) && !requests && strstr(why, "too long"));
}

int main(void)
{
	ml_register(&ml_jellyfin);
	ml_register(&stand_in);
	t_basics();
	t_paging();
	t_gallery();
	t_open_play();
	t_tabs_find();
	t_refusals();
	t_podcasts();
	t_fresh();
	t_font();
	t_video();
	t_one_item();
	t_stand_in();
	t_rough();
	t_server();
	return bad;
}
