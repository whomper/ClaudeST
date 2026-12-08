/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * test_pod.c - the podcasts and what has been heard of them (src/pod.c; from EPlay's tests/lib):
 * the two files read and written back the same, an episode's state as it
 * is heard, the podcasts added (once each) and removed, the oldest heard
 * going when full, and files that aren't quite right, under
 * AddressSanitizer.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pod.h"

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

static POD p, q;
static char out[1 << 16], out2[1 << 16];

static RSS_EP ep(const char *url, long date)
{
	RSS_EP e;
	memset(&e, 0, sizeof(e));
	snprintf(e.url, sizeof(e.url), "%s", url);
	snprintf(e.guid, sizeof(e.guid), "guid-%s", url);	/* (not the key: the address is) */
	e.date = date;
	return e;
}

int main(void)
{
	static const char shows[] = "https://a.test/feed.xml\t20780\tRetro Talk\r\n"
				    "garbage line\n"
				    "http://b.test/rss\t0\tB\n"
				    "\n"
				    "https://c.test/x\tnot-a-number\tC with no end";
	static const char heard[] = "0000000a\tP\r\n00000b0b\t61000\t24000\r\nzz\n\tP\n000000cc\t0\n";
	long n, m;
	RSS_EP a, b;
	int i;
	pod_read(&p, shows, (long)strlen(shows), heard, (long)strlen(heard));
	check("three podcasts", p.nshow == 3);
	check("the first's fields", !strcmp(p.show[0].url, "https://a.test/feed.xml") && p.show[0].seen == 20780 &&
					   !strcmp(p.show[0].title, "Retro Talk") && p.show[0].fresh == -1);
	check("LF only, a bad day, no line end", !strcmp(p.show[1].title, "B") && p.show[2].seen == 0 &&
						     !strcmp(p.show[2].title, "C with no end"));
	check("four heard (the bad line passed over)", p.nheard == 4);
	check("a rate where given", p.heard[1].ms == 61000 && p.heard[1].rate == 24000 && p.heard[0].rate == 0);
	ok("the files read, leniently");
	n = pod_write_shows(&p, out, sizeof(out));
	m = pod_write_heard(&p, out2, sizeof(out2));
	memset(&q, 0, sizeof(q));
	pod_read(&q, out, n, out2, m);
	check("written and read back the same", q.nshow == p.nshow && q.nheard == p.nheard &&
						      !memcmp(q.show, p.show, sizeof(p.show[0]) * (size_t)p.nshow) &&
						      !memcmp(q.heard, p.heard, sizeof(p.heard[0]) * (size_t)p.nheard));
	check("too small: -1", pod_write_shows(&p, out, 20) < 0 && pod_write_heard(&p, out, 5) < 0);
	ok("written back the same; -1 when it won't fit");

	a = ep("ep-112", 20784);
	b = ep("ep-100", 20700);
	check("newer than the day: new", pod_state(&p, &a, 20780) == PE_NEW);
	check("older: not heard", pod_state(&p, &b, 20780) == PE_UNHEARD);
	pod_set(&p, "ep-112", 1200000, 16000);
	check("part played, where", pod_state(&p, &a, 20780) == PE_PART && pod_heard_ms(&p, &a) == 1200000);
	{
		long r;
		check("where and its rate, by the address", pod_heard_at(&p, "ep-112", &r) == 1200000 && r == 16000);
		pod_set(&p, "ep-112", 1300000, 0);
		check("a rate not known keeps the one kept", pod_heard_at(&p, "ep-112", &r) == 1300000 && r == 16000);
		check("none for another", pod_heard_at(&p, "ep-999", &r) == 0 && r == 0);
	}
	pod_set(&p, "ep-112", -1, 0);
	check("played", pod_state(&p, &a, 20780) == PE_PLAYED && pod_heard_ms(&p, &a) == 0 && p.dirty_heard);
	pod_set(&p, "ep-112", 0, 0);
	check("from the start again: not new", pod_state(&p, &a, 20780) == PE_UNHEARD);
	ok("an episode new, part played, played, started again");

	check("added once", pod_add(&p, "https://a.test/feed.xml", "Again") == 0 && p.nshow == 3);
	check("a new one", pod_add(&p, "https://d.test/f", "D") == 3 && p.nshow == 4 && p.dirty_shows);
	pod_remove(&p, 1);
	check("removed", p.nshow == 3 && !strcmp(p.show[1].url, "https://c.test/x"));
	for (i = 0; i < POD_MAX + 5; i++) {
		char u[32];
		snprintf(u, sizeof(u), "https://e.test/%d", i);
		pod_add(&p, u, "E");
	}
	check("at most POD_MAX", p.nshow == POD_MAX && pod_add(&p, "https://f.test/", "F") == -1);
	ok("podcasts added once, removed, no more than POD_MAX");

	for (i = 0; i < POD_HEARD + 10; i++) {
		char g[16];
		snprintf(g, sizeof(g), "g%d", i);
		pod_set(&p, g, i + 1, 0);
	}
	{
		RSS_EP first = ep("g0", 0), last = ep("g1033", 0);
		check("full: the oldest gone", p.nheard == POD_HEARD && pod_heard_ms(&p, &first) == 0 &&
						       pod_heard_ms(&p, &last) == 1034);
	}
	ok("the heard list full: the oldest go first");

	srand(5);
	for (i = 0; i < 20000; i++) {
		char t[300];
		int k, len = rand() % 300;
		for (k = 0; k < len; k++)
			t[k] = (char)(rand() % 4 ? "h\t\n0P9ab:/"[rand() % 10] : rand() % 256);
		pod_read(&q, t, len, t, len);
		check("its strings ended", q.nshow <= POD_MAX && q.nheard <= POD_HEARD &&
						   (q.nshow == 0 || memchr(q.show[0].title, 0, RSS_TEXT)));
	}
	ok("20000 files of rubbish read");
	return bad;
}
