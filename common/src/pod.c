/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * pod.c - the podcasts and what has been heard of them (pod.h). The
 * files are read leniently (a line that isn't one is passed over, a
 * field too long is cut) and written in the same form.
 */
#include "pod.h"
#include "medialib.h"

static int eq(const char *a, const char *b)
{
	while (*a && *a == *b)
		a++, b++;
	return *a == *b;
}

/* FNV-1a, 32 bits: an episode's id in 8 hex digits */
unsigned long pod_hash(const char *s)
{
	unsigned long h = 2166136261UL;
	for (; *s; s++)
		h = ((h ^ (unsigned char)*s) * 16777619UL) & 0xFFFFFFFFUL;
	return h;
}

/* a field of a line up to a tab or its end, into out (n bytes, cut) */
static long field(const char *t, long a, long b, char *out, int n)
{
	int k = 0;
	while (a < b && t[a] != '\t') {
		if (k < n - 1 && (unsigned char)t[a] >= ' ')
			out[k++] = t[a];
		a++;
	}
	out[k] = 0;
	return a < b ? a + 1 : b;
}

static long dec(const char *s)
{
	long v = 0;
	int neg = *s == '-';
	for (s += neg; *s >= '0' && *s <= '9'; s++)
		if (v < 100000000L)
			v = v * 10 + (*s - '0');
	return neg ? -v : v;
}

static unsigned long hex(const char *s)
{
	unsigned long v = 0;
	int k;
	for (k = 0; k < 8 && s[k]; k++) {
		char c = s[k];
		int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 :
			c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
		if (d < 0)
			break;
		v = v << 4 | (unsigned long)d;
	}
	return v & 0xFFFFFFFFUL;
}

void pod_read(POD *p, const char *shows, long sn, const char *heard, long hn)
{
	long a = 0, b;
	char f[RSS_URL];
	p->nshow = p->nheard = 0;
	p->dirty_shows = p->dirty_heard = 0;
	while (shows && a < sn && p->nshow < POD_MAX) {
		POD_SHOW *s = &p->show[p->nshow];
		long c;
		for (b = a; b < sn && shows[b] != '\n'; b++)
			;
		c = field(shows, a, b, s->url, RSS_URL);
		c = field(shows, c, b, f, 16);
		s->seen = dec(f);
		field(shows, c, b, s->title, RSS_TEXT);
		{
			int n = 0;
			while (s->title[n])
				n++;
			if (n && s->title[n - 1] == '\r')
				s->title[n - 1] = 0;
		}
		s->fresh = -1;
		if ((s->url[0] == 'h' || s->url[0] == 'H') && s->url[1])
			p->nshow++;
		a = b + 1;
	}
	a = 0;
	while (heard && a < hn && p->nheard < POD_HEARD) {
		long c;
		for (b = a; b < hn && heard[b] != '\n'; b++)
			;
		c = field(heard, a, b, f, 12);
		if (f[0]) {
			POD_HEARD_T *h = &p->heard[p->nheard];
			h->id = hex(f);
			c = field(heard, c, b, f, 16);
			h->ms = f[0] == 'P' ? -1 : dec(f);
			field(heard, c, b, f, 16);
			h->rate = dec(f) > 0 ? dec(f) : 0;
			if (h->ms >= -1)
				p->nheard++;
		}
		a = b + 1;
	}
}

long pod_write_shows(const POD *p, char *out, long n)
{
	int i, k = 0;
	for (i = 0; i < p->nshow; i++) {
		k = ml_s(out, k, (int)n, p->show[i].url);
		k = ml_s(out, k, (int)n, "\t");
		k = ml_n(out, k, (int)n, p->show[i].seen);
		k = ml_s(out, k, (int)n, "\t");
		k = ml_s(out, k, (int)n, p->show[i].title);
		k = ml_s(out, k, (int)n, "\r\n");
	}
	if (!p->nshow && n > 0)
		out[0] = 0;
	return k;
}

long pod_write_heard(const POD *p, char *out, long n)
{
	static const char hx[] = "0123456789abcdef";
	int i, k = 0, j;
	for (i = 0; i < p->nheard; i++) {
		char h[9];
		for (j = 0; j < 8; j++)
			h[j] = hx[(p->heard[i].id >> (28 - 4 * j)) & 15];
		h[8] = 0;
		k = ml_s(out, k, (int)n, h);
		k = ml_s(out, k, (int)n, "\t");
		k = p->heard[i].ms < 0 ? ml_s(out, k, (int)n, "P") : ml_n(out, k, (int)n, p->heard[i].ms);
		if (p->heard[i].rate > 0) {
			k = ml_s(out, k, (int)n, "\t");
			k = ml_n(out, k, (int)n, p->heard[i].rate);
		}
		k = ml_s(out, k, (int)n, "\r\n");
	}
	if (!p->nheard && n > 0)
		out[0] = 0;
	return k;
}

static void cpy(char *d, const char *s, int n)
{
	int i = 0;
	while (s[i] && i < n - 1) {
		d[i] = s[i];
		i++;
	}
	d[i] = 0;
}

int pod_add(POD *p, const char *url, const char *title)
{
	int i;
	for (i = 0; i < p->nshow; i++)
		if (eq(p->show[i].url, url))
			return i;
	if (p->nshow >= POD_MAX)
		return -1;
	cpy(p->show[i].url, url, RSS_URL);
	cpy(p->show[i].title, title, RSS_TEXT);
	p->show[i].seen = 0;
	p->show[i].fresh = -1;
	p->nshow++;
	p->dirty_shows = 1;
	return i;
}

void pod_remove(POD *p, int i)
{
	if (i < 0 || i >= p->nshow)
		return;
	for (; i + 1 < p->nshow; i++)
		p->show[i] = p->show[i + 1];
	p->nshow--;
	p->dirty_shows = 1;
}

static const POD_HEARD_T *find(const POD *p, unsigned long id)
{
	int i;
	for (i = p->nheard - 1; i >= 0; i--)
		if (p->heard[i].id == id)
			return &p->heard[i];
	return 0;
}

int pod_state(const POD *p, const RSS_EP *ep, long seen)
{
	const POD_HEARD_T *h = find(p, pod_hash(ep->url));
	if (h)
		return h->ms < 0 ? PE_PLAYED : h->ms > 0 ? PE_PART : PE_UNHEARD;
	return ep->date > seen ? PE_NEW : PE_UNHEARD;
}

long pod_heard_ms(const POD *p, const RSS_EP *ep)
{
	const POD_HEARD_T *h = find(p, pod_hash(ep->url));
	return h && h->ms > 0 ? h->ms : 0;
}

long pod_heard_at(const POD *p, const char *url, long *rate)
{
	const POD_HEARD_T *h = find(p, pod_hash(url));
	*rate = h ? h->rate : 0;
	return h && h->ms > 0 ? h->ms : 0;
}

void pod_set(POD *p, const char *url, long ms, long rate)
{
	unsigned long id = pod_hash(url);
	int i;
	for (i = 0; i < p->nheard && p->heard[i].id != id; i++)
		;
	if (i == p->nheard) {
		if (p->nheard >= POD_HEARD) {
			/* (full: the oldest goes) */
			for (i = 0; i + 1 < p->nheard; i++)
				p->heard[i] = p->heard[i + 1];
			i = p->nheard - 1;
		} else
			p->nheard++;
		p->heard[i].id = id;
		p->heard[i].rate = 0;
	}
	p->heard[i].ms = ms < 0 ? -1 : ms;
	if (rate > 0)
		p->heard[i].rate = rate;
	p->dirty_heard = 1;
}
