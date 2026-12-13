/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * test_urlhist.c - src/urlhist.c on the build machine, with
 * AddressSanitizer: the front, the move up, the end falling off, the gaps
 * an INF can leave, the lengths at the edge, forgetting (make test)
 */
#include <stdio.h>
#include <string.h>
#include "urlhist.h"

static int failed, checks;

static void check(int ok, const char *what)
{
	checks++;
	if (!ok)
		failed++;
	printf("%s %s\n", ok ? "ok  " : "FAIL", what);
}

/* the list as "a,b,c" */
static const char *list(const URLHIST *h)
{
	static char s[512];
	int i;
	s[0] = 0;
	for (i = 0; i < h->n && uh_get(h, i)[0]; i++) {
		if (i)
			strcat(s, ",");
		strcat(s, uh_get(h, i));
	}
	return s;
}

int main(void)
{
	static char buf[4][8];
	char edge[16];
	URLHIST h;
	uh_init(&h, &buf[0][0], 4, 8);
	check(uh_count(&h) == 0 && !strcmp(list(&h), "") && !strcmp(uh_get(&h, 9), ""), "empty at the start");
	check(uh_used(&h, "a") && uh_used(&h, "b") && uh_used(&h, "c") && !strcmp(list(&h), "c,b,a"),
	      "the newest first");
	check(!uh_used(&h, "c") && !strcmp(list(&h), "c,b,a"), "the first opened again: no change, 0");
	check(uh_used(&h, "a") && !strcmp(list(&h), "a,c,b"), "one further down: moved to the front, once");
	check(uh_used(&h, "d") && uh_used(&h, "e") && !strcmp(list(&h), "e,d,a,c") && uh_count(&h) == 4,
	      "full: the oldest falls off the end");
	check(uh_used(&h, "c") && !strcmp(list(&h), "c,e,d,a"), "the last moved to the front, nothing lost");
	memset(edge, 'x', 7);
	edge[7] = 0;
	check(uh_used(&h, edge) && !strcmp(uh_get(&h, 0), edge), "an address of size-1 characters kept");
	edge[6] = 0;
	strcat(edge, "yz");
	check(!uh_used(&h, edge) && !uh_used(&h, "") && !uh_used(&h, NULL) && uh_count(&h) == 4,
	      "too long, empty or none: not taken, 0");
	uh_init(&h, &buf[0][0], 4, 8);
	uh_set(&h, 0, "p");
	uh_set(&h, 2, "q");
	uh_set(&h, 3, "waytoolong");
	uh_set(&h, 7, "r");
	check(uh_count(&h) == 2 && !strcmp(list(&h), "p,q"), "read with a gap and a long one: p,q, in order");
	check(uh_used(&h, "q") && !strcmp(list(&h), "q,p"), "and used after: the gap closed first");
	check(uh_used(&h, "s") && uh_forget(&h, 1) && !strcmp(list(&h), "s,p") && !uh_forget(&h, 3),
	      "one forgotten, the rest moved up; an empty one: 0");
	printf("urlhist: %s, %d of %d checks\n", failed ? "FAILED" : "all passed", checks - failed, checks);
	return failed != 0;
}
