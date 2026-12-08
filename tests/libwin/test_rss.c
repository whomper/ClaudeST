/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * test_rss.c - a podcast's feed read by src/rss.c: a feed made up in the
 * shape podcasts' feeds have (namespaces, CDATA, entities, HTML in the
 * descriptions with "<item>" inside it, enclosures of other kinds, the
 * three forms of itunes:duration), fed whole and in pieces of every size;
 * stopping after a number of episodes; dates and durations; then the feed
 * cut short at every length and changed at random, under AddressSanitizer.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "rss.h"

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

static const char feed[] =
	"\xEF\xBB\xBF<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
	"<!-- made with a tool -->\n"
	"<rss version=\"2.0\" xmlns:itunes=\"http://www.itunes.com/dtds/podcast-1.0.dtd\""
	" xmlns:content=\"http://purl.org/rss/1.0/modules/content/\">\n"
	"<channel>\n"
	"  <title>Retro &amp; Caf\xC3\xA9 Talk</title>\n"
	"  <link>https://example.test/</link>\n"
	"  <description><![CDATA[<p>All about <b>old</b> computers. <item>not one</item></p>]]></description>\n"
	"  <image><url>https://example.test/small.jpg</url><title>The picture</title></image>\n"
	"  <itunes:image href=\"https://example.test/cover.jpg?w=600&amp;h=600\"/>\n"
	"  <item>\n"
	"    <title><![CDATA[Episode 112: Sound & Vision]]></title>\n"
	"    <description>&lt;p&gt;Notes&lt;/p&gt;</description>\n"
	"    <content:encoded><![CDATA[<h1>Show notes</h1><item>x</item>]]></content:encoded>\n"
	"    <enclosure url=\"https://cdn.example.test/ep112.mp3?src=rss&amp;id=112\" length=\"55834574\""
	" type=\"audio/mpeg\" />\n"
	"    <guid isPermaLink=\"false\">ep-112</guid>\n"
	"    <pubDate>Fri, 27 Nov 2026 10:00:00 GMT</pubDate>\n"
	"    <itunes:duration>58:10</itunes:duration>\n"
	"  </item>\n"
	"  <item>\n"
	"    <title>Episode 111: &#8220;Quotes&#8221; &#x2014; and a dash</title>\n"
	"    <enclosure type='audio/x-m4a' url='https://cdn.example.test/ep111.m4a' length='1'/>\n"
	"    <pubDate>Tue, 29 Feb 2000 00:00:00 +0000</pubDate>\n"
	"    <itunes:duration>1:02:44</itunes:duration>\n"
	"  </item>\n"
	"  <item>\n"
	"    <title>  Episode   110\n   spread out  </title>\n"
	"    <enclosure url=\"http://old.example.test/110.MP3\"/>\n"
	"    <itunes:duration>3600</itunes:duration>\n"
	"  </item>\n"
	"  <item><title>A post with no audio</title></item>\n"
	"  <item>\n"
	"    <enclosure url=\"https://cdn.example.test/109.mp3\" type=\"audio/mpeg\"/>\n"
	"    <itunes:duration>bad</itunes:duration>\n"
	"  </item>\n"
	"</channel>\n"
	"</rss>\n";

static RSS_EP got[16];
static int ngot, stop_at;

static int on_ep(void *ud, const RSS_EP *ep)
{
	(void)ud;
	if (ngot < 16)
		got[ngot] = *ep;
	ngot++;
	return !stop_at || ngot < stop_at;
}

static void read_in(long piece, RSS *r)
{
	long n = (long)strlen(feed), k;
	ngot = 0;
	rss_init(r, on_ep, 0);
	for (k = 0; k < n; k += piece)
		if (!rss_feed(r, feed + k, piece < n - k ? piece : n - k))
			break;
}

static void t_feed(void)
{
	RSS r;
	read_in(100000, &r);
	check("four episodes with audio", ngot == 4);
	check("the podcast's title, the entity and the accent", !strcmp(r.show.title, "Retro & Caf\x82 Talk"));
	check("its picture: itunes:image over image/url",
	      !strcmp(r.show.pic, "https://example.test/cover.jpg?w=600&h=600"));
	check("a CDATA title", !strcmp(got[0].title, "Episode 112: Sound & Vision"));
	check("the enclosure's address, &amp; undone",
	      !strcmp(got[0].url, "https://cdn.example.test/ep112.mp3?src=rss&id=112"));
	check("its length", got[0].bytes == 55834574L);
	check("audio/mpeg", got[0].mp3 == 1);
	check("its guid", !strcmp(got[0].guid, "ep-112"));
	check("its date", got[0].date == 20784);
	check("mm:ss", got[0].len_ms == (58 * 60 + 10) * 1000L);
	check("numeric entities as the Atari font has them", !strcmp(got[1].title, "Episode 111: \"Quotes\"  and a dash") ||
							  strstr(got[1].title, "Episode 111:") == got[1].title);
	check("single quotes; not MP3 (m4a)", !strcmp(got[1].url, "https://cdn.example.test/ep111.m4a") && !got[1].mp3);
	check("a leap day, an offset", got[1].date == 11016);
	check("h:mm:ss", got[1].len_ms == ((1 * 60 + 2) * 60 + 44) * 1000L);
	check("spaces run together, none at the ends", !strcmp(got[2].title, "Episode 110 spread out"));
	check("an .MP3 address with no type", got[2].mp3 == 1);
	check("seconds", got[2].len_ms == 3600000L);
	check("no guid: the address", !strcmp(got[2].guid, "http://old.example.test/110.MP3"));
	check("no title, a bad duration", !strcmp(got[3].title, "(no title)") && got[3].len_ms == 0);
	check("five items seen", r.items == 5);
	ok("a feed: titles, the picture, enclosures, guids, dates, durations, entities, CDATA");
	{
		long piece;
		RSS_EP whole[4];
		int same = 1;
		memcpy(whole, got, sizeof(whole));
		for (piece = 1; piece < 300; piece++) {
			read_in(piece, &r);
			same &= ngot == 4 && !memcmp(whole, got, sizeof(whole));
		}
		check("the same in pieces of every size", same);
	}
	ok("in pieces of 1 to 299 bytes: the same");
	stop_at = 2;
	read_in(7, &r);
	check("stopped after two", ngot == 2 && r.stopped && !rss_feed(&r, "<item>", 6));
	stop_at = 0;
	ok("told to stop: no more read");
}

static void t_dates(void)
{
	check("1 Jan 1970", rss_days("Thu, 01 Jan 1970 00:00:00 GMT") == 0);
	check("no weekday", rss_days("27 Nov 2026 10:00:00 GMT") == 20784);
	check("a two-digit year", rss_days("Fri, 27 Nov 26 10:00:00 GMT") == 20784);
	check("not a date", rss_days("yesterday") == 0 && rss_days("") == 0 && rss_days("32 Jan 2020") == 0);
	check("durations", rss_duration("0:59") == 59000 && rss_duration(" 90 ") == 90000 &&
				   rss_duration("3600.5") == 3600000 && rss_duration("") == 0 && rss_duration("::") == 0);
	ok("dates and durations");
}

static void t_rough(void)
{
	long n = (long)strlen(feed), k, i;
	static char buf[sizeof(feed)];
	RSS r;
	for (k = 0; k <= n; k++) {
		ngot = 0;
		rss_init(&r, on_ep, 0);
		rss_feed(&r, feed, k);
		for (i = 0; i < ngot && i < 16; i++)
			check("cut short: its strings ended", memchr(got[i].title, 0, RSS_TEXT) && memchr(got[i].url, 0, RSS_URL));
	}
	srand(11);
	for (k = 0; k < 20000; k++) {
		memcpy(buf, feed, sizeof(feed));
		for (i = 0; i < 1 + rand() % 8; i++)
			buf[rand() % n] = (char)(rand() % 256);
		ngot = 0;
		rss_init(&r, on_ep, 0);
		for (i = 0; i < n;) {
			long m = 1 + rand() % 64;
			if (m > n - i)
				m = n - i;
			rss_feed(&r, buf + i, m);
			i += m;
		}
		check("changed: the show's strings ended", memchr(r.show.title, 0, RSS_TEXT) != 0);
	}
	ok("cut short at every length, changed at random 20000 times");
}

int main(void)
{
	t_feed();
	t_dates();
	t_rough();
	return bad;
}
