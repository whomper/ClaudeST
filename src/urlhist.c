/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * urlhist.c - the last addresses opened (urlhist.h): EPlay's last stations
 * (its prefs.c, settings_url_used), shared with EVideo's last videos.
 */
#include <string.h>
#include "urlhist.h"

#define AT(h, i) ((h)->buf + (long)(i) * (h)->size)

/* the entries that hold an address moved up over the empty ones, in order */
static void close_gaps(URLHIST *h)
{
	int i, to = 0;
	for (i = 0; i < h->n; i++)
		if (AT(h, i)[0]) {
			if (i != to)
				memcpy(AT(h, to), AT(h, i), (size_t)h->size);
			to++;
		}
	for (; to < h->n; to++)
		AT(h, to)[0] = 0;
}

void uh_init(URLHIST *h, char *buf, int n, int size)
{
	h->buf = buf;
	h->n = n;
	h->size = size;
	memset(buf, 0, (size_t)n * (size_t)size);
}

void uh_set(URLHIST *h, int i, const char *url)
{
	if (i < 0 || i >= h->n)
		return;
	if (!url || strlen(url) >= (size_t)h->size)
		url = "";
	strcpy(AT(h, i), url);
}

const char *uh_get(const URLHIST *h, int i)
{
	return i >= 0 && i < h->n ? AT(h, i) : "";
}

int uh_count(const URLHIST *h)
{
	int i, c = 0;
	close_gaps((URLHIST *)h);
	for (i = 0; i < h->n; i++)
		c += AT(h, i)[0] != 0;
	return c;
}

int uh_used(URLHIST *h, const char *url)
{
	int i, at;
	size_t l = url ? strlen(url) : 0;
	if (!l || l >= (size_t)h->size || h->n < 1)
		return 0;
	close_gaps(h);
	if (!strcmp(AT(h, 0), url))
		return 0;
	at = h->n - 1;		/* (not there: the last falls off) */
	for (i = 1; i < h->n; i++)
		if (!strcmp(AT(h, i), url)) {
			at = i;
			break;
		}
	memmove(AT(h, 1), AT(h, 0), (size_t)at * (size_t)h->size);
	strcpy(AT(h, 0), url);
	return 1;
}

int uh_forget(URLHIST *h, int i)
{
	close_gaps(h);
	if (i < 0 || i >= h->n || !AT(h, i)[0])
		return 0;
	AT(h, i)[0] = 0;
	close_gaps(h);
	return 1;
}
