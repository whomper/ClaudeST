/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * test_medialib.c - the media library (src/medialib.c), its Jellyfin
 * adapter (src/libjf.c) and its JSON reader (src/json.c): the table of
 * adapters with a stand-in beside Jellyfin, the requests Jellyfin is sent
 * for music, series, films and the places stopped, its answers read (made
 * up here in Jellyfin's shape: nesting, escapes, accents, null, kinds not
 * shown), list lines, then every answer cut short at every length and
 * changed at random, under AddressSanitizer. From EPlay's tests/lib.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "charset.h"
#include "json.h"
#include "libjf.h"

static int bad;

static void same(const char *what, const char *got, const char *want)
{
	if (strcmp(got, want)) {
		printf("FAIL %s:\n  got  \"%s\"\n  want \"%s\"\n", what, got, want);
		bad = 1;
	}
}

static void same_n(const char *what, long got, long want)
{
	if (got != want) {
		printf("FAIL %s: %ld, wanted %ld\n", what, got, want);
		bad = 1;
	}
}

static void ok(const char *what)
{
	if (!bad)
		printf("ok   %s\n", what);
}

#define UID "0a1b2c3d4e5f60718293a4b5c6d7e8f9"
#define TOK "f00dfeedf00dfeedf00dfeedf00dfeed"
#define ALB "11112222333344445555666677778888"

static const char signin_ans[] =
	"{\"User\":{\"Name\":\"listener\",\"ServerId\":\"abc\",\"Id\":\"" UID "\",\"HasPassword\":true,"
	"\"Configuration\":{\"OrderedViews\":[],\"GroupedFolders\":[\"x\",{\"y\":[1,2,{}]}]},"
	"\"Policy\":{\"IsAdministrator\":false}},"
	"\"SessionInfo\":{\"Id\":\"s1\",\"UserId\":\"" UID "\",\"PlayState\":{\"CanSeek\":false}},"
	"\"AccessToken\":\"" TOK "\",\"ServerId\":\"abc\"}";

static const char albums_ans[] =
	"{\"Items\":[\n"
	" {\"Name\":\"Signals\",\"ServerId\":\"abc\",\"Id\":\"" ALB "\",\"ProductionYear\":2025,"
	"  \"RunTimeTicks\":13000000000,\"ChildCount\":5,\"Type\":\"MusicAlbum\",\"IsFolder\":true,"
	"  \"AlbumArtist\":\"Test Card\",\"AlbumArtists\":[{\"Name\":\"Test Card\",\"Id\":\"aa\"}],"
	"  \"ImageTags\":{\"Primary\":\"1f2e\"},\"BackdropImageTags\":[],\"LocationType\":\"FileSystem\"},\n"
	" {\"Name\":\"Caf\\u00e9 \\\"Nights\\\"\",\"Id\":\"99998888777766665555444433332222\",\"Type\":\"MusicAlbum\","
	"  \"ProductionYear\":null,\"AlbumArtist\":\"B\\u00e4nd\",\"ImageTags\":{}},\n"
	" {\"Name\":\"A box set\",\"Id\":\"12341234123412341234123412341234\",\"Type\":\"BoxSet\"},\n"
	" {\"Name\":\"\",\"Id\":\"43214321432143214321432143214321\",\"Type\":\"MusicAlbum\"}\n"
	"],\"TotalRecordCount\":23,\"StartIndex\":0}";

static const char songs_ans[] =
	"{\"Items\":[{\"Name\":\"Night Shift\",\"Id\":\"abcdefabcdefabcdefabcdefabcdef01\",\"Type\":\"Audio\","
	"\"RunTimeTicks\":2380000000,\"IndexNumber\":2,\"ProductionYear\":2025,\"Album\":\"Signals\","
	"\"AlbumId\":\"" ALB "\",\"AlbumPrimaryImageTag\":\"1f2e\",\"Artists\":[\"Test Card\",\"Guest\"],"
	"\"ArtistItems\":[{\"Name\":\"Test Card\",\"Id\":\"aa\"}],\"AlbumArtist\":\"\",\"ImageTags\":{},"
	"\"MediaType\":\"Audio\",\"NormalizationGain\":-7.25},"
	"{\"Name\":\"Long \\ud83c\\udfb5 Wave\",\"Id\":\"abcdefabcdefabcdefabcdefabcdef02\",\"Type\":\"Audio\","
	"\"RunTimeTicks\":4.2E9,\"Artists\":[]}],"
	"\"TotalRecordCount\":2}";

#define SER "5e5e5e5e5e5e5e5e5e5e5e5e5e5e5e5e"
#define SEA "5ea5015ea5015ea5015ea5015ea50101"
#define EP1 "e0000000000000000000000000000001"
#define FLM "f1100000000000000000000000000001"

static const char episodes_ans[] =
	"{\"Items\":[\n"
	" {\"Name\":\"Pilot\",\"Id\":\"" EP1 "\",\"Type\":\"Episode\",\"IndexNumber\":1,"
	"  \"ParentIndexNumber\":1,\"SeriesName\":\"The Long Wave\",\"SeriesId\":\"" SER "\","
	"  \"SeasonName\":\"Season 1\",\"SeasonId\":\"" SEA "\",\"SeriesPrimaryImageTag\":\"9a9a\","
	"  \"RunTimeTicks\":26000000000,\"ImageTags\":{},\"MediaType\":\"Video\","
	"  \"UserData\":{\"PlaybackPositionTicks\":6150000000,\"PlayCount\":0,\"IsFavorite\":false,"
	"  \"Played\":false,\"Key\":\"x\"}},\n"
	" {\"Name\":\"Second\",\"Id\":\"e0000000000000000000000000000002\",\"Type\":\"Episode\","
	"  \"IndexNumber\":2,\"ParentIndexNumber\":1,\"SeriesName\":\"The Long Wave\",\"SeriesId\":\"" SER "\","
	"  \"ImageTags\":{\"Primary\":\"77\"},"
	"  \"UserData\":{\"PlaybackPositionTicks\":99990000,\"Played\":true}},\n"
	" {\"Name\":\"A film\",\"Id\":\"" FLM "\",\"Type\":\"Movie\",\"ProductionYear\":2024,"
	"  \"RunTimeTicks\":72000000000,\"ImageTags\":{\"Primary\":\"1\"},\"UserData\":{\"Played\":false}},\n"
	" {\"Name\":\"Season 2\",\"Id\":\"" SEA "\",\"Type\":\"Season\",\"IndexNumber\":2,"
	"  \"SeriesName\":\"The Long Wave\",\"SeriesId\":\"" SER "\",\"ChildCount\":8,\"ImageTags\":{}},\n"
	" {\"Name\":\"The Long Wave\",\"Id\":\"" SER "\",\"Type\":\"Series\",\"ChildCount\":3,"
	"  \"ProductionYear\":2019,\"ImageTags\":{\"Primary\":\"9a9a\"}}\n"
	"],\"TotalRecordCount\":5}";

static const char film_ans[] =
	"{\"Name\":\"A film\",\"Id\":\"" FLM "\",\"Type\":\"Movie\",\"ProductionYear\":2024,"
	"\"Overview\":\"A radio operator hears a signal from \\\"nowhere\\\".\\nShe follows it \\u00e0 pied.\","
	"\"Genres\":[\"Drama\"],\"People\":[{\"Name\":\"Someone\",\"Role\":\"Lead\"}],"
	"\"RunTimeTicks\":72000000000,\"UserData\":{\"PlaybackPositionTicks\":0,\"Played\":false}}";

/* a stand-in adapter: the table and the lines know no adapter by name */
static int st_signin(const ML_ACCOUNT *a, const char *password, ML_REQ *r)
{
	(void)a, (void)password;
	memset(r, 0, sizeof(*r));
	return 0;
}
static int st_signed_in(ML_ACCOUNT *a, const char *text, long len)
{
	(void)a, (void)text, (void)len;
	return 1;
}
static int st_list(const ML_ACCOUNT *a, const ML_QUERY *q, ML_REQ *r)
{
	(void)a, (void)q, (void)r;
	return -1;
}
static int st_items(const char *text, long len, ML_ITEM *it, int max, long *total)
{
	(void)text, (void)len, (void)it, (void)max;
	*total = 0;
	return 0;
}
static int st_stream(const ML_ACCOUNT *a, const char *id, int media, long at_ms, char *out, int n)
{
	(void)a, (void)media, (void)at_ms;
	return ml_s(out, ml_s(out, 0, n, "file:"), n, id);
}
static const ML_ADAPTER stand_in = { "Stand-in", "stand", 1u << MQ_SONGS, st_signin, st_signed_in, st_list, st_items,
				     0, 0, st_stream, 0, 0 };
static const ML_ADAPTER stand_in2 = { "Another", "stand", 0, st_signin, st_signed_in, st_list, st_items,
				      0, 0, st_stream, 0, 0 };

static void t_table(void)
{
	static ML_ADAPTER more[4];
	int i;
	same_n("empty table", ml_adapter(0) == 0, 1);
	same_n("Jellyfin in", ml_register(&ml_jellyfin), 0);
	same_n("stand-in in", ml_register(&stand_in), 0);
	same_n("Jellyfin again", ml_register(&ml_jellyfin), -1);
	same_n("a tag taken", ml_register(&stand_in2), -1);
	same_n("by tag", ml_by_tag("stand", 5) == &stand_in, 1);
	same_n("by part of a tag", ml_by_tag("stan", 4) == 0, 1);
	for (i = 0; i < 4; i++) {
		static char tags[4][4];
		more[i] = stand_in;
		tags[i][0] = (char)('a' + i);
		more[i].tag = tags[i];
	}
	same_n("third in", ml_register(&more[0]), 0);
	same_n("fourth in", ml_register(&more[1]), 0);
	same_n("a fifth: full", ml_register(&more[2]), -1);
	same_n("beyond the table", ml_adapter(ML_MAX) == 0 && ml_adapter(-1) == 0, 1);
	ok("the table of adapters");
}

static void t_video(void)
{
	ML_ACCOUNT a;
	ML_REQ r;
	ML_QUERY q;
	ML_ITEM it[8];
	const ML_ADAPTER *jf = &ml_jellyfin;
	char url[400], about[48];
	long total;
	int n;
	memset(&a, 0, sizeof(a));
	strcpy(a.server, "http://192.168.1.x:8096");
	strcpy(a.device, "e1a2");
	strcpy(a.uid, UID);
	strcpy(a.token, TOK);
	ml_app("EVideo", "0.4");
	memset(&q, 0, sizeof(q));
	q.what = MQ_SERIES;
	same_n("series", jf->list(&a, &q, &r), 0);
	same("series path", r.path,
	     "/Items?Recursive=true&IncludeItemTypes=Series&SortBy=SortName&userId=" UID
	     "&Fields=ChildCount&EnableUserData=true&EnableImageTypes=Primary&ImageTypeLimit=1&StartIndex=0&Limit=50");
	same("the app's name", r.auth,
	     "MediaBrowser Client=\"EVideo\", Device=\"Atari\", DeviceId=\"e1a2\", Version=\"0.4\", Token=\"" TOK "\"");
	q.what = MQ_MOVIES;
	q.find = "nuit";
	jf->list(&a, &q, &r);
	same("films path", r.path,
	     "/Items?Recursive=true&IncludeItemTypes=Movie&SortBy=SortName&userId=" UID
	     "&Fields=ChildCount&EnableUserData=true&EnableImageTypes=Primary&ImageTypeLimit=1&searchTerm=nuit"
	     "&StartIndex=0&Limit=50");
	q.find = 0;
	q.what = MQ_IN;
	q.parent = SER;
	q.parent_kind = MK_SERIES;
	jf->list(&a, &q, &r);
	same("seasons path", r.path,
	     "/Items?IncludeItemTypes=Season&SortBy=IndexNumber,SortName&ParentId=" SER "&userId=" UID
	     "&Fields=ChildCount&EnableUserData=true&EnableImageTypes=Primary&ImageTypeLimit=1&StartIndex=0&Limit=50");
	q.parent = SEA;
	q.parent_kind = MK_SEASON;
	jf->list(&a, &q, &r);
	same("episodes path", r.path,
	     "/Items?IncludeItemTypes=Episode&SortBy=IndexNumber,SortName&ParentId=" SEA "&userId=" UID
	     "&Fields=ChildCount&EnableUserData=true&EnableImageTypes=Primary&ImageTypeLimit=1&StartIndex=0&Limit=50");
	q.parent = "../x";
	same_n("a season that isn't an id", jf->list(&a, &q, &r), -1);
	q.what = MQ_RESUME;
	q.media = MM_VIDEO;
	q.count = 12;
	jf->list(&a, &q, &r);
	same("resume path", r.path,
	     "/UserItems/Resume?MediaTypes=Video&userId=" UID
	     "&Fields=ChildCount&EnableUserData=true&EnableImageTypes=Primary&ImageTypeLimit=1&StartIndex=0&Limit=12");
	q.media = MM_AUDIO;
	jf->list(&a, &q, &r);
	same("audio resume path", r.path,
	     "/UserItems/Resume?MediaTypes=Audio&userId=" UID
	     "&Fields=ChildCount&EnableUserData=true&EnableImageTypes=Primary&ImageTypeLimit=1&StartIndex=0&Limit=12");
	q.media = MM_NONE;
	same_n("resume of nothing", jf->list(&a, &q, &r), -1);
	ok("video lists asked");

	n = jf->items(episodes_ans, (long)strlen(episodes_ans), it, 8, &total);
	same_n("video items", n, 5);
	same_n("video total", total, 5);
	same("episode", it[0].name, "Pilot");
	same_n("episode kind", it[0].kind, MK_SHOW);
	same_n("episode media", it[0].media, MM_VIDEO);
	same("episode series", it[0].artist, "The Long Wave");
	same("episode season", it[0].album, "Season 1");
	same_n("episode number", it[0].track, 1);
	same_n("episode season number", it[0].season, 1);
	same_n("episode length", it[0].len_ms, 2600000);
	same_n("episode stopped at", it[0].resume_ms, 615000);
	same_n("episode not played", it[0].played, 0);
	same("episode picture is its series'", it[0].pic, SER);
	same_n("played: no place", it[1].resume_ms, 0);
	same_n("played", it[1].played, 1);
	same("own picture", it[1].pic, "e0000000000000000000000000000002");
	same_n("film kind", it[2].kind, MK_MOVIE);
	same_n("film media", it[2].media, MM_VIDEO);
	same_n("film year", it[2].year, 2024);
	same_n("film from the start", it[2].resume_ms, 0);
	same_n("season kind", it[3].kind, MK_SEASON);
	same_n("season media", it[3].media, MM_NONE);
	same_n("season number", it[3].track, 2);
	same_n("season episodes", it[3].count, 8);
	same_n("season no season number", it[3].season, 0);
	same("season picture is its series'", it[3].pic, SER);
	same_n("series kind", it[4].kind, MK_SERIES);
	same_n("series seasons", it[4].count, 3);
	ok("episodes, a film, a season and a series read");

	same_n("details", jf->details(&a, FLM, &r), 0);
	same_n("details get", r.post, 0);
	same("details path", r.path, "/Items/" FLM "?userId=" UID);
	same_n("details of no id", jf->details(&a, "a/b", &r), -1);
	same_n("detailed", jf->detailed(film_ans, (long)strlen(film_ans), it, about, sizeof(about)), 1);
	same("detailed name", it[0].name, "A film");
	same_n("detailed kind", it[0].kind, MK_MOVIE);
	same("about", about, "A radio operator hears a signal from \"nowhere\".");
	jf->detailed(film_ans, (long)strlen(film_ans), it, about, 12);
	same("about, cut to fit", about, "A radio ope");
	ok("a film's details");

	same_n("report", jf->report(&a, EP1, 1061500L, 0, &r), 0);
	same_n("report post", r.post, 1);
	same("report path", r.path, "/Sessions/Playing/Stopped");
	same("report body", r.body, "{\"ItemId\":\"" EP1 "\",\"MediaSourceId\":\"" EP1 "\",\"PositionTicks\":10615000000}");
	same("report auth", r.auth,
	     "MediaBrowser Client=\"EVideo\", Device=\"Atari\", DeviceId=\"e1a2\", Version=\"0.4\", Token=\"" TOK "\"");
	jf->report(&a, EP1, 0, 0, &r);
	same("report at the start", r.body, "{\"ItemId\":\"" EP1 "\",\"MediaSourceId\":\"" EP1 "\",\"PositionTicks\":0}");
	same_n("ended", jf->report(&a, EP1, 2600000L, 1, &r), 0);
	same_n("ended post", r.post, 1);
	same("ended path", r.path, "/UserPlayedItems/" EP1 "?userId=" UID);
	same("ended no body", r.body, "");
	same_n("report of no id", jf->report(&a, "../x", 0, 0, &r), -1);
	ok("places reported");

	same_n("a video has no address (the key in none)", jf->stream(&a, FLM, MM_VIDEO, 0, url, sizeof(url)), -1);
	same_n("a stream of nothing", jf->stream(&a, FLM, MM_NONE, 0, url, sizeof(url)), -1);
	ok("no video address");
}

static void t_requests(void)
{
	ML_ACCOUNT a;
	ML_REQ r;
	ML_QUERY q;
	const ML_ADAPTER *jf = &ml_jellyfin;
	char url[400];
	ml_app("EPlay", "1.63");
	memset(&a, 0, sizeof(a));
	strcpy(a.server, "http://192.168.1.x:8096");
	strcpy(a.user, "Ren\x82");		/* (é in Atari text) */
	strcpy(a.device, "e1a2");
	a.kbps = 192;
	same_n("signin", jf->signin(&a, "pa\"ss\\w\x81", &r), 0);
	same_n("signin post", r.post, 1);
	same("signin path", r.path, "/Users/AuthenticateByName");
	same("signin body", r.body, "{\"Username\":\"Ren\xc3\xa9\",\"Pw\":\"pa\\\"ss\\\\w\xc3\xbc\"}");
	same("signin auth", r.auth, "MediaBrowser Client=\"EPlay\", Device=\"Atari\", DeviceId=\"e1a2\", Version=\"1.63\"");
	same_n("signed in", jf->signed_in(&a, signin_ans, (long)strlen(signin_ans)), 1);
	same("uid", a.uid, UID);
	same("token", a.token, TOK);
	ok("sign-in");

	memset(&q, 0, sizeof(q));
	q.what = MQ_ALBUMS;
	q.find = "caf\x82 & co";
	q.start = 50;
	q.count = 25;
	same_n("albums", jf->list(&a, &q, &r), 0);
	same_n("albums get", r.post, 0);
	same("albums path", r.path,
	     "/Items?Recursive=true&IncludeItemTypes=MusicAlbum&SortBy=SortName&userId=" UID
	     "&Fields=ChildCount&EnableUserData=false&EnableImageTypes=Primary&ImageTypeLimit=1"
	     "&searchTerm=caf%C3%A9%20%26%20co&StartIndex=50&Limit=25");
	same("albums auth", r.auth,
	     "MediaBrowser Client=\"EPlay\", Device=\"Atari\", DeviceId=\"e1a2\", Version=\"1.63\", Token=\"" TOK "\"");
	q.what = MQ_ARTISTS;
	q.find = 0;
	q.start = 0;
	q.count = 0;
	jf->list(&a, &q, &r);
	same("artists path", r.path,
	     "/Artists/AlbumArtists?SortBy=SortName&userId=" UID
	     "&Fields=ChildCount&EnableUserData=false&EnableImageTypes=Primary&ImageTypeLimit=1&StartIndex=0&Limit=50");
	q.what = MQ_IN;
	q.parent = ALB;
	q.parent_kind = MK_ALBUM;
	jf->list(&a, &q, &r);
	same("album's songs path", r.path,
	     "/Items?Recursive=true&IncludeItemTypes=Audio&SortBy=ParentIndexNumber,IndexNumber,SortName&ParentId=" ALB
	     "&userId=" UID "&Fields=ChildCount&EnableUserData=false&EnableImageTypes=Primary&ImageTypeLimit=1"
	     "&StartIndex=0&Limit=50");
	q.parent_kind = MK_PLAYLIST;
	jf->list(&a, &q, &r);
	same("playlist's songs path", r.path,
	     "/Playlists/" ALB "/Items?MediaTypes=Audio&userId=" UID
	     "&Fields=ChildCount&EnableUserData=false&EnableImageTypes=Primary&ImageTypeLimit=1&StartIndex=0&Limit=50");
	q.parent_kind = MK_ARTIST;
	jf->list(&a, &q, &r);
	same("artist's albums path", r.path,
	     "/Items?Recursive=true&IncludeItemTypes=MusicAlbum&SortBy=ProductionYear,SortName&AlbumArtistIds=" ALB
	     "&userId=" UID "&Fields=ChildCount&EnableUserData=false&EnableImageTypes=Primary&ImageTypeLimit=1"
	     "&StartIndex=0&Limit=50");
	q.parent = "../../System";
	same_n("a parent that isn't an id", jf->list(&a, &q, &r), -1);
	ok("lists asked");

	jf->stream(&a, "abcdefabcdefabcdefabcdefabcdef01", MM_AUDIO, 0, url, sizeof(url));
	same("stream", url,
	     "http://192.168.1.x:8096/Audio/abcdefabcdefabcdefabcdefabcdef01/universal?UserId=" UID
	     "&Container=mp3&AudioCodec=mp3&TranscodingContainer=mp3&TranscodingProtocol=http&MaxStreamingBitrate=100000000&MaxAudioChannels=2&AudioBitRate=192000&DeviceId=e1a2&ApiKey=" TOK);
	a.kbps = 320;
	jf->stream(&a, "abcdefabcdefabcdefabcdefabcdef01", MM_AUDIO, 61500, url, sizeof(url));
	same("stream from 1:01.5", url,
	     "http://192.168.1.x:8096/Audio/abcdefabcdefabcdefabcdefabcdef01/universal?UserId=" UID
	     "&Container=mp3&AudioCodec=mp3&TranscodingContainer=mp3&TranscodingProtocol=http&MaxStreamingBitrate=100000000&MaxAudioChannels=2&AudioBitRate=320000&StartTimeTicks=615000000&DeviceId=e1a2&ApiKey=" TOK);
	same_n("stream too long", jf->stream(&a, "abcdefabcdefabcdefabcdefabcdef01", MM_AUDIO, 0, url, 60), -1);
	same_n("stream of no id", jf->stream(&a, "x/../y", MM_AUDIO, 0, url, sizeof(url)), -1);
	jf->picture(&a, ALB, 96, url, sizeof(url));
	same("picture", url,
	     "http://192.168.1.x:8096/Items/" ALB "/Images/Primary?format=Jpg&quality=85&maxWidth=96&maxHeight=96");
	ok("stream and picture");
	a.token[0] = 0;
	same_n("no stream signed out", jf->stream(&a, ALB, MM_AUDIO, 0, url, sizeof(url)), -1);
}

static void t_answers(void)
{
	ML_ITEM it[8];
	long total;
	int n = ml_jellyfin.items(albums_ans, (long)strlen(albums_ans), it, 8, &total);
	same_n("albums given", n, 2);
	same_n("albums in all", total, 23);
	same("album 1", it[0].name, "Signals");
	same("album 1 artist", it[0].artist, "Test Card");
	same_n("album 1 kind", it[0].kind, MK_ALBUM);
	same_n("album 1 year", it[0].year, 2025);
	same_n("album 1 songs", it[0].count, 5);
	same_n("album 1 length", it[0].len_ms, 1300000);
	same("album 1 picture", it[0].pic, ALB);
	same("album 2", it[1].name, "Caf\x82 \"Nights\"");
	same("album 2 artist", it[1].artist, "B\x84nd");
	same_n("album 2 year", it[1].year, 0);
	same("album 2 no picture", it[1].pic, "");
	ok("albums read (a box set and a nameless one left out)");

	n = ml_jellyfin.items(songs_ans, (long)strlen(songs_ans), it, 8, &total);
	same_n("songs given", n, 2);
	same("song 1", it[0].name, "Night Shift");
	same("song 1 artist (from Artists)", it[0].artist, "Test Card");
	same("song 1 album", it[0].album, "Signals");
	same_n("song 1 track", it[0].track, 2);
	same_n("song 1 length", it[0].len_ms, 238000);
	same("song 1 picture is its album's", it[0].pic, ALB);
	same_n("song 1 kind", it[0].kind, MK_SONG);
	same_n("song 2 length (4.2E9: the digits before the E)", it[1].len_ms, 0);
	ok("songs read");

	n = ml_jellyfin.items(songs_ans, (long)strlen(songs_ans), it, 1, &total);
	same_n("max 1", n, 1);
	same_n("max 1 total still read", total, 2);
	ok("a full list leaves the rest");
}

static void t_lines(void)
{
	char line[80], id[ML_ID];
	same_n("line", ml_line(&ml_jellyfin, ALB, line, sizeof(line)) > 0, 1);
	same("line text", line, "jellyfin:" ALB);
	same_n("line read", ml_line_id(line, id) == &ml_jellyfin, 1);
	same("line id", id, ALB);
	same_n("a file", ml_line_id("C:\\MUSIC\\A.MP3", id) == 0, 1);
	same_n("http", ml_line_id("http://x/y", id) == 0, 1);
	same_n("an id with a slash", ml_line_id("jellyfin:ab/cd", id) == 0, 1);
	same_n("no id", ml_line_id("jellyfin:", id) == 0, 1);
	same_n("Settings' first", ml_adapter(0) == &ml_jellyfin, 1);
	same_n("Settings' second", ml_adapter(1) == &stand_in, 1);
	same_n("Settings' third (t_table's)", ml_adapter(2) && ml_adapter(2)->tag[0] == 'a', 1);
	same_n("stand-in line", ml_line(&stand_in, "x-1", line, sizeof(line)) > 0, 1);
	same("stand-in line text", line, "stand:x-1");
	same_n("stand-in line read", ml_line_id(line, id) == &stand_in, 1);
	same_n("a tag that is a prefix", ml_line_id("jelly:" ALB, id) == 0, 1);
	ok("song lines");
}

static void t_json(void)
{
	JS j;
	char k[8];
	static const char deep[] = "{\"a\":[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[1]]]]]]]]]]]]]]]]]"
				   "]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]}";
	js_init(&j, deep, (long)strlen(deep));
	js_obj(&j);
	while (js_key(&j, k, sizeof(k)))
		js_skip(&j);
	same_n("deeper than 64: a fault", j.bad, 1);
	js_init(&j, "{\"a\":1 \"b\":2}", 13);
	js_obj(&j);
	while (js_key(&j, k, sizeof(k)))
		js_skip(&j);
	same_n("no comma: a fault", j.bad, 1);
	js_init(&j, "{ } ", 4);
	same_n("empty object", js_obj(&j) && !js_key(&j, k, sizeof(k)) && !j.bad, 1);
	js_init(&j, "99999999999999999999", 20);
	same_n("a big number held", js_num(&j, 0), 0x7fffffffL);
	ok("JSON's edges");
}

/* every answer cut short at every length, then bytes changed at random */
static void t_rough(void)
{
	const char *const ans[] = { signin_ans, albums_ans, songs_ans, episodes_ans, film_ans };
	char about[40];
	unsigned i, seed = 1;
	ML_ITEM it[8];
	ML_ACCOUNT a;
	long total;
	memset(it, 0, sizeof(it));	/* (a list fills only those it gives) */
	for (i = 0; i < 5; i++) {
		long n = (long)strlen(ans[i]), l, r;
		for (l = 0; l <= n; l++) {
			char *c = malloc((size_t)(l ? l : 1));
			memcpy(c, ans[i], (size_t)l);
			memset(&a, 0, sizeof(a));
			ml_jellyfin.signed_in(&a, c, l);
			ml_jellyfin.items(c, l, it, 8, &total);
			ml_jellyfin.detailed(c, l, it, about, sizeof(about));
			free(c);
		}
		for (r = 0; r < 4000; r++) {
			char *c = malloc((size_t)n);
			int m;
			memcpy(c, ans[i], (size_t)n);
			for (m = 0; m < 4; m++) {
				seed = seed * 1103515245u + 12345u;
				c[(seed >> 8) % (unsigned)n] = (char)(seed >> 20);
			}
			memset(&a, 0, sizeof(a));
			ml_jellyfin.signed_in(&a, c, n);
			ml_jellyfin.items(c, n, it, 8, &total);
			for (m = 0; m < 8; m++)
				if (strlen(it[m].name) >= ML_NAME || strlen(it[m].id) >= ML_ID || it[m].resume_ms < 0 ||
				    it[m].season < 0 || it[m].season > 9999)
					bad = 1;
			ml_jellyfin.detailed(c, n, it, about, sizeof(about));
			if (strlen(about) >= sizeof(about))
				bad = 1;
			free(c);
		}
	}
	ok("answers cut short and changed");
}

int main(void)
{
	t_table();
	t_requests();
	t_answers();
	t_video();
	t_lines();
	t_json();
	t_rough();
	if (bad)
		printf("FAILED\n");
	return bad;
}
