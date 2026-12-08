/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * libjf.c - Jellyfin as a media library adapter (medialib.h): music,
 * series, films and where each was stopped. Every call carries the
 * Authorization header Jellyfin's own clients send ("MediaBrowser
 * Client=..., Token=..."), the client the app's (ml_app); the stream's URL
 * carries the key as ApiKey, as the player fetches it with no header of
 * ours. Lists ask for the few fields shown, and for the user's data (the
 * place stopped, played) only where it is shown, so the answers stay
 * small. The paths are Jellyfin 10.9's and later's. From EPlay's (1.71).
 */
#include <string.h>
#include "json.h"
#include "libjf.h"

static int auth(const ML_ACCOUNT *a, ML_REQ *r)
{
	int n = sizeof(r->auth), k;
	k = ml_s(r->auth, 0, n, "MediaBrowser Client=\"");
	k = ml_s(r->auth, k, n, ml_app_name);
	k = ml_s(r->auth, k, n, "\", Device=\"Atari\", DeviceId=\"");
	k = ml_s(r->auth, k, n, a->device);
	k = ml_s(r->auth, k, n, "\", Version=\"");
	k = ml_s(r->auth, k, n, ml_app_version);
	k = ml_s(r->auth, k, n, "\"");
	if (a->token[0]) {
		k = ml_s(r->auth, k, n, ", Token=\"");
		k = ml_s(r->auth, k, n, a->token);
		k = ml_s(r->auth, k, n, "\"");
	}
	return k < 0 ? -1 : 0;
}

static int signin(const ML_ACCOUNT *a, const char *password, ML_REQ *r)
{
	ML_ACCOUNT out = *a;
	int n = sizeof(r->body), k;
	memset(r, 0, sizeof(*r));
	out.token[0] = 0;
	r->post = 1;
	ml_s(r->path, 0, sizeof(r->path), "/Users/AuthenticateByName");
	k = ml_s(r->body, 0, n, "{\"Username\":");
	k = js_put(r->body, k, n, a->user);
	k = ml_s(r->body, k, n, ",\"Pw\":");
	k = js_put(r->body, k, n, password);
	k = ml_s(r->body, k, n, "}");
	return k < 0 || auth(&out, r) < 0 ? -1 : 0;
}

/* an id as Jellyfin gives it: hex and '-', ML_ID at most */
static int good_id(const char *s)
{
	int k = 0;
	for (; *s; s++, k++)
		if (!((*s >= '0' && *s <= '9') || (*s >= 'a' && *s <= 'f') || (*s >= 'A' && *s <= 'F') || *s == '-'))
			return 0;
	return k > 0 && k < ML_ID;
}

static int signed_in(ML_ACCOUNT *a, const char *text, long len)
{
	JS j;
	char key[24], uid[ML_ID], token[sizeof(a->token)];
	uid[0] = token[0] = 0;
	js_init(&j, text, len);
	if (!js_obj(&j))
		return 0;
	while (js_key(&j, key, sizeof(key)))
		if (!strcmp(key, "AccessToken"))
			js_str(&j, token, sizeof(token));
		else if (!strcmp(key, "User") && js_peek(&j) == '{') {
			js_obj(&j);
			while (js_key(&j, key, sizeof(key)))
				if (!strcmp(key, "Id"))
					js_str(&j, uid, sizeof(uid));
				else
					js_skip(&j);
		} else
			js_skip(&j);
	if (j.bad || !good_id(uid) || !good_id(token) || strlen(token) >= sizeof(a->token) - 1)
		return 0;
	strcpy(a->uid, uid);
	strcpy(a->token, token);
	return 1;
}

static int list(const ML_ACCOUNT *a, const ML_QUERY *q, ML_REQ *r)
{
	char *p = r->path;
	int n = sizeof(r->path), k, user_data = 1;
	memset(r, 0, sizeof(*r));
	if (!good_id(a->uid) || (q->what == MQ_IN && (!q->parent || !good_id(q->parent))))
		return -1;
	if (q->what == MQ_ARTISTS)
		k = ml_s(p, 0, n, "/Artists/AlbumArtists?SortBy=SortName");
	else if (q->what == MQ_IN && q->parent_kind == MK_PLAYLIST) {
		k = ml_s(p, 0, n, "/Playlists/");
		k = ml_s(p, k, n, q->parent);
		k = ml_s(p, k, n, "/Items?MediaTypes=Audio");	/* (in the playlist's order) */
	} else if (q->what == MQ_IN && (q->parent_kind == MK_SERIES || q->parent_kind == MK_SEASON)) {
		/* (a series' seasons, a season's episodes: its own, in their order) */
		k = ml_s(p, 0, n, q->parent_kind == MK_SERIES ? "/Items?IncludeItemTypes=Season&SortBy=IndexNumber,SortName"
							       : "/Items?IncludeItemTypes=Episode&SortBy=IndexNumber,SortName");
		k = ml_s(p, k, n, "&ParentId=");
		k = ml_s(p, k, n, q->parent);
	} else if (q->what == MQ_RESUME) {
		if (q->media != MM_AUDIO && q->media != MM_VIDEO)
			return -1;
		/* (the latest stopped first, as the server sorts them) */
		k = ml_s(p, 0, n, q->media == MM_VIDEO ? "/UserItems/Resume?MediaTypes=Video" : "/UserItems/Resume?MediaTypes=Audio");
	} else {
		k = ml_s(p, 0, n, "/Items?Recursive=true");
		if (q->what == MQ_ALBUMS)
			k = ml_s(p, k, n, "&IncludeItemTypes=MusicAlbum&SortBy=SortName");
		else if (q->what == MQ_PLAYLISTS)
			k = ml_s(p, k, n, "&IncludeItemTypes=Playlist&MediaTypes=Audio&SortBy=SortName");
		else if (q->what == MQ_SONGS)
			k = ml_s(p, k, n, "&IncludeItemTypes=Audio&SortBy=SortName");
		else if (q->what == MQ_SERIES)
			k = ml_s(p, k, n, "&IncludeItemTypes=Series&SortBy=SortName");
		else if (q->what == MQ_MOVIES)
			k = ml_s(p, k, n, "&IncludeItemTypes=Movie&SortBy=SortName");
		else if (q->what == MQ_IN && q->parent_kind == MK_ARTIST) {
			k = ml_s(p, k, n, "&IncludeItemTypes=MusicAlbum&SortBy=ProductionYear,SortName&AlbumArtistIds=");
			k = ml_s(p, k, n, q->parent);
		} else if (q->what == MQ_IN && q->parent_kind == MK_ALBUM) {
			k = ml_s(p, k, n, "&IncludeItemTypes=Audio&SortBy=ParentIndexNumber,IndexNumber,SortName&ParentId=");
			k = ml_s(p, k, n, q->parent);
		} else
			return -1;
	}
	/* (music lists carry no user data: only videos show a place or played) */
	if (q->what <= MQ_SONGS || (q->what == MQ_IN && q->parent_kind <= MK_SONG))
		user_data = 0;
	k = ml_s(p, k, n, "&userId=");
	k = ml_s(p, k, n, a->uid);
	k = ml_s(p, k, n, user_data ? "&Fields=ChildCount&EnableUserData=true&EnableImageTypes=Primary&ImageTypeLimit=1"
				    : "&Fields=ChildCount&EnableUserData=false&EnableImageTypes=Primary&ImageTypeLimit=1");
	if (q->find && q->find[0]) {
		k = ml_s(p, k, n, "&searchTerm=");
		k = ml_enc(p, k, n, q->find);
	}
	k = ml_s(p, k, n, "&StartIndex=");
	k = ml_n(p, k, n, q->start);
	k = ml_s(p, k, n, "&Limit=");
	k = ml_n(p, k, n, q->count > 0 ? q->count : 50);
	return k < 0 || auth(a, r) < 0 ? -1 : 0;
}

/* ImageTags: {"Primary":"..."} has a Primary */
static int has_primary(JS *j)
{
	char key[16];
	int yes = 0;
	if (js_peek(j) != '{') {
		js_skip(j);
		return 0;
	}
	js_obj(j);
	while (js_key(j, key, sizeof(key))) {
		if (!strcmp(key, "Primary") && js_peek(j) == '"')
			yes = 1;
		js_skip(j);
	}
	return yes;
}

/* the first string of an array (Artists: ["..."]) */
static void first_text(JS *j, char *out, int n)
{
	out[0] = 0;
	if (js_peek(j) != '[') {
		js_skip(j);
		return;
	}
	js_arr(j);
	while (js_item(j))
		if (!out[0] && js_peek(j) == '"')
			js_text(j, out, n);
		else
			js_skip(j);
}

/* UserData: {"PlaybackPositionTicks":...,"Played":true} */
static void user_data(JS *j, ML_ITEM *it)
{
	char key[24];
	if (js_peek(j) != '{') {
		js_skip(j);
		return;
	}
	js_obj(j);
	while (js_key(j, key, sizeof(key)))
		if (!strcmp(key, "PlaybackPositionTicks"))
			it->resume_ms = js_num(j, 4);
		else if (!strcmp(key, "Played"))
			it->played = (char)js_bool(j);
		else
			js_skip(j);
}

/* Jellyfin's types, as kinds and what they play as */
static const struct {
	const char *type;
	char kind, media;
} types[] = {
	{ "MusicArtist", MK_ARTIST, MM_NONE }, { "MusicAlbum", MK_ALBUM, MM_NONE },
	{ "Playlist", MK_PLAYLIST, MM_NONE }, { "Audio", MK_SONG, MM_AUDIO },
	{ "Series", MK_SERIES, MM_NONE }, { "Season", MK_SEASON, MM_NONE },
	{ "Episode", MK_SHOW, MM_VIDEO }, { "Movie", MK_MOVIE, MM_VIDEO },
	{ "Video", MK_VIDEO, MM_VIDEO }, { "MusicVideo", MK_VIDEO, MM_VIDEO },
};

/* one item (its '{' next) into it, and its Overview into about (n bytes)
   where about isn't 0; 1 if it's one to show */
static int item(JS *j, ML_ITEM *it, char *about, int n)
{
	char key[24], type[16], album_id[ML_ID], album_tag[4], series_id[ML_ID], series_tag[4], artist2[ML_SUB];
	int own_pic = 0, i;
	long parent_index = 0;
	memset(it, 0, sizeof(*it));
	type[0] = album_id[0] = album_tag[0] = series_id[0] = series_tag[0] = artist2[0] = 0;
	if (about)
		about[0] = 0;
	if (!js_obj(j))
		return 0;
	while (js_key(j, key, sizeof(key))) {
		if (!strcmp(key, "Id"))
			js_str(j, it->id, sizeof(it->id));
		else if (!strcmp(key, "Name"))
			js_text(j, it->name, sizeof(it->name));
		else if (!strcmp(key, "Type"))
			js_str(j, type, sizeof(type));
		else if (!strcmp(key, "AlbumArtist"))
			js_text(j, it->artist, sizeof(it->artist));
		else if (!strcmp(key, "Artists"))
			first_text(j, artist2, sizeof(artist2));
		else if (!strcmp(key, "Album"))
			js_text(j, it->album, sizeof(it->album));
		else if (!strcmp(key, "AlbumId"))
			js_str(j, album_id, sizeof(album_id));
		else if (!strcmp(key, "AlbumPrimaryImageTag"))
			js_str(j, album_tag, sizeof(album_tag));
		else if (!strcmp(key, "RunTimeTicks"))
			it->len_ms = js_num(j, 4);	/* (100 ns: 10^4 to the ms) */
		else if (!strcmp(key, "ChildCount"))
			it->count = (int)js_num(j, 0);
		else if (!strcmp(key, "ProductionYear"))
			it->year = (int)js_num(j, 0);
		else if (!strcmp(key, "IndexNumber"))
			it->track = (int)js_num(j, 0);
		else if (!strcmp(key, "ImageTags"))
			own_pic = has_primary(j);
		else if (!strcmp(key, "SeriesName"))
			js_text(j, it->artist, sizeof(it->artist));
		else if (!strcmp(key, "SeasonName"))
			js_text(j, it->album, sizeof(it->album));
		else if (!strcmp(key, "SeriesId"))
			js_str(j, series_id, sizeof(series_id));
		else if (!strcmp(key, "SeriesPrimaryImageTag"))
			js_str(j, series_tag, sizeof(series_tag));
		else if (!strcmp(key, "ParentIndexNumber"))
			parent_index = js_num(j, 0);
		else if (!strcmp(key, "UserData"))
			user_data(j, it);
		else if (about && !strcmp(key, "Overview"))
			js_text(j, about, n);
		else
			js_skip(j);
	}
	if (j->bad || !good_id(it->id) || !it->name[0])
		return 0;
	it->kind = -1;
	for (i = 0; i < (int)(sizeof(types) / sizeof(types[0])); i++)
		if (!strcmp(type, types[i].type)) {
			it->kind = types[i].kind;
			it->media = types[i].media;
		}
	if (it->kind < 0)
		return 0;
	if (!it->artist[0])
		strcpy(it->artist, artist2);
	if (it->kind == MK_SHOW && parent_index > 0 && parent_index < 10000)
		it->season = (int)parent_index;
	/* (a song shows its album's picture, an episode or a season its series') */
	if (own_pic)
		strcpy(it->pic, it->id);
	else if (album_tag[0] && good_id(album_id))
		strcpy(it->pic, album_id);
	else if ((it->kind == MK_SHOW || it->kind == MK_SEASON) && good_id(series_id) &&
		 (series_tag[0] || it->kind == MK_SEASON))
		strcpy(it->pic, series_id);
	if (it->resume_ms < 0 || it->played)
		it->resume_ms = 0;
	if (it->year < 0 || it->year > 9999)
		it->year = 0;
	if (it->count < 0)
		it->count = 0;
	return 1;
}

static int items(const char *text, long len, ML_ITEM *it, int max, long *total)
{
	JS j;
	char key[24];
	int n = 0;
	*total = -1;
	js_init(&j, text, len);
	if (!js_obj(&j))
		return 0;
	while (js_key(&j, key, sizeof(key)))
		if (!strcmp(key, "Items") && js_peek(&j) == '[') {
			js_arr(&j);
			while (js_item(&j))
				if (n < max && item(&j, &it[n], 0, 0))
					n++;
				else if (j.bad)
					break;
				else if (n >= max)
					js_skip(&j);
		} else if (!strcmp(key, "TotalRecordCount"))
			*total = js_num(&j, 0);
		else
			js_skip(&j);
	return n;
}

/* a song's address: Jellyfin's universal audio (Erez, 2 Dec 2026: MP3
   originals played as they are). The server plays the original where it
   is an MP3 (Container=mp3; no MP3 is too fast for it at 100 Mbit/s), sent
   from its file with its length, its places then asked by their bytes
   (Range); anything else it makes MP3 at the Settings' kbit/s, a play
   session of its own each request, from StartTimeTicks (its ffmpeg's -ss
   before the input: at once). The stream.mp3 address of 1.65 and before
   named no play session, and a place asked of a song it made anew came
   from that song's start (reported 2 Dec 2026) */
static int stream(const ML_ACCOUNT *a, const char *id, int media, long at_ms, char *out, int n)
{
	int k;
	/* (a video plays through the Gateway's video service by its id and
	   the token, which never goes into an address: medialib.h) */
	if (!good_id(id) || !a->token[0] || media != MM_AUDIO)
		return -1;
	k = ml_s(out, 0, n, a->server);
	k = ml_s(out, k, n, "/Audio/");
	k = ml_s(out, k, n, id);
	k = ml_s(out, k, n, "/universal?UserId=");
	k = ml_s(out, k, n, a->uid);
	k = ml_s(out, k, n, "&Container=mp3&AudioCodec=mp3&TranscodingContainer=mp3&TranscodingProtocol=http"
			   "&MaxStreamingBitrate=100000000&MaxAudioChannels=2&AudioBitRate=");
	k = ml_n(out, k, n, (long)(a->kbps == 128 || a->kbps == 320 ? a->kbps : 192) * 1000);
	if (at_ms > 0) {
		k = ml_s(out, k, n, "&StartTimeTicks=");
		k = ml_n(out, k, n, at_ms);
		k = ml_s(out, k, n, "0000");
	}
	k = ml_s(out, k, n, "&DeviceId=");
	k = ml_s(out, k, n, a->device);
	k = ml_s(out, k, n, "&ApiKey=");
	k = ml_s(out, k, n, a->token);
	return k;
}

static int picture(const ML_ACCOUNT *a, const char *id, int px, char *out, int n)
{
	int k;
	if (!good_id(id))
		return -1;
	k = ml_s(out, 0, n, a->server);
	k = ml_s(out, k, n, "/Items/");
	k = ml_s(out, k, n, id);
	k = ml_s(out, k, n, "/Images/Primary?format=Jpg&quality=85&maxWidth=");
	k = ml_n(out, k, n, px);
	k = ml_s(out, k, n, "&maxHeight=");
	k = ml_n(out, k, n, px);
	return k;
}

/* one item and its words about it: /Items/{id}, the user's */
static int details(const ML_ACCOUNT *a, const char *id, ML_REQ *r)
{
	char *p = r->path;
	int n = sizeof(r->path), k;
	memset(r, 0, sizeof(*r));
	if (!good_id(a->uid) || !good_id(id))
		return -1;
	k = ml_s(p, 0, n, "/Items/");
	k = ml_s(p, k, n, id);
	k = ml_s(p, k, n, "?userId=");
	k = ml_s(p, k, n, a->uid);
	return k < 0 || auth(a, r) < 0 ? -1 : 0;
}

static int detailed(const char *text, long len, ML_ITEM *it, char *about, int n)
{
	JS j;
	js_init(&j, text, len);
	return item(&j, it, about, n);
}

/* where play stopped: Jellyfin's "playback stopped" with the place, which
   it keeps for Resume (and counts as played past 90 per cent); one that
   ended is marked played, which clears the place */
static int report(const ML_ACCOUNT *a, const char *id, long at_ms, int ended, ML_REQ *r)
{
	int n = sizeof(r->body), k;
	memset(r, 0, sizeof(*r));
	if (!good_id(a->uid) || !good_id(id))
		return -1;
	r->post = 1;
	if (ended) {
		k = ml_s(r->path, 0, sizeof(r->path), "/UserPlayedItems/");
		k = ml_s(r->path, k, sizeof(r->path), id);
		k = ml_s(r->path, k, sizeof(r->path), "?userId=");
		k = ml_s(r->path, k, sizeof(r->path), a->uid);
	} else {
		ml_s(r->path, 0, sizeof(r->path), "/Sessions/Playing/Stopped");
		k = ml_s(r->body, 0, n, "{\"ItemId\":\"");
		k = ml_s(r->body, k, n, id);
		k = ml_s(r->body, k, n, "\",\"MediaSourceId\":\"");
		k = ml_s(r->body, k, n, id);
		k = ml_s(r->body, k, n, "\",\"PositionTicks\":");
		k = ml_n(r->body, k, n, at_ms > 0 ? at_ms : 0);
		/* (ms to 100 ns by its digits: a long can't hold the ticks) */
		k = ml_s(r->body, k, n, at_ms > 0 ? "0000}" : "}");
	}
	return k < 0 || auth(a, r) < 0 ? -1 : 0;
}

const ML_ADAPTER ml_jellyfin = {
	"Jellyfin", "jellyfin",
	1u << MQ_ARTISTS | 1u << MQ_ALBUMS | 1u << MQ_PLAYLISTS | 1u << MQ_SONGS | 1u << MQ_IN |
	1u << MQ_SERIES | 1u << MQ_MOVIES | 1u << MQ_RESUME,
	signin, signed_in, list, items, details, detailed, stream, picture, report
};
