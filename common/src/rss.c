/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * rss.c - a podcast's feed, a byte at a time (rss.h). Only what a feed's
 * channel and items say of themselves is read: titles, the picture, each
 * item's enclosure, guid, pubDate and itunes:duration; everything else
 * (descriptions, HTML, other namespaces) is passed over as it comes,
 * however deep. A name or a value too long is cut, never written past.
 */
#include "charset.h"
#include "rss.h"

enum { S_TEXT, S_LT, S_NAME, S_ATTRS, S_ANAME, S_AEQ, S_AVAL, S_BANG, S_CDATA, S_SKIP, S_COMMENT };
enum { F_NONE, F_CTITLE, F_IURL, F_TITLE, F_GUID, F_DATE, F_DUR };

static int eq(const char *a, const char *b)
{
	while (*a && *a == *b)
		a++, b++;
	return *a == *b;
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

static void clear(void *p, long n)
{
	char *c = p;
	while (n-- > 0)
		*c++ = 0;
}

void rss_init(RSS *r, RSS_EPISODE episode, void *ud)
{
	clear(r, (long)sizeof(*r));
	r->episode = episode;
	r->ud = ud;
}

/* ---- what goes into val ---- */

static int raw_field(const RSS *r)
{
	return r->field == F_IURL || r->field == F_GUID || r->aval != 0;
}

static void put(RSS *r, char c)
{
	if (r->vn < (int)sizeof(r->val) - 1)
		r->val[r->vn++] = c;
}

/* a code point: as Atari text, or (an address's) as UTF-8 */
static void put_cp(RSS *r, unsigned long u)
{
	if (raw_field(r)) {
		if (u < 0x80)
			put(r, (char)u);
		else if (u < 0x800)
			put(r, (char)(0xC0 | (u >> 6))), put(r, (char)(0x80 | (u & 0x3F)));
		else if (u < 0x10000)
			put(r, (char)(0xE0 | (u >> 12))), put(r, (char)(0x80 | ((u >> 6) & 0x3F))),
			    put(r, (char)(0x80 | (u & 0x3F)));
		else
			put(r, (char)(0xF0 | (u >> 18))), put(r, (char)(0x80 | ((u >> 12) & 0x3F))),
			    put(r, (char)(0x80 | ((u >> 6) & 0x3F))), put(r, (char)(0x80 | (u & 0x3F)));
		return;
	}
	if (u == '\r' || u == '\n' || u == '\t')
		u = ' ';
	if (u == ' ' && (!r->vn || r->val[r->vn - 1] == ' '))
		return;			/* (spaces run together, none at the start) */
	{
		char b[8];
		int n = uni_to_atari(u, b), k;
		for (k = 0; k < n && k < 8; k++)
			put(r, b[k]);
	}
}

/* a byte of text (outside an entity): UTF-8 put together */
static void put_byte(RSS *r, unsigned char c)
{
	if (raw_field(r) && c >= 0x80) {
		put(r, (char)c);	/* (an address's bytes as they are) */
		return;
	}
	if (c < 0x80) {
		r->u8left = 0;
		put_cp(r, c);
	} else if (c >= 0xC0 && c < 0xF8) {
		r->u8left = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : 1;
		r->u8 = c & (c >= 0xF0 ? 0x07 : c >= 0xE0 ? 0x0F : 0x1F);
	} else if (c < 0xC0 && r->u8left > 0) {
		r->u8 = r->u8 << 6 | (c & 0x3F);
		if (!--r->u8left)
			put_cp(r, r->u8);
	} else
		r->u8left = 0;		/* (not UTF-8: passed over) */
}

/* an entity's name, in ent: its character put */
static void entity(RSS *r)
{
	unsigned long u = 0;
	const char *e = r->ent;
	if (eq(e, "amp"))
		u = '&';
	else if (eq(e, "lt"))
		u = '<';
	else if (eq(e, "gt"))
		u = '>';
	else if (eq(e, "quot"))
		u = '"';
	else if (eq(e, "apos"))
		u = '\'';
	else if (e[0] == '#') {
		int k = 1, hex = e[1] == 'x' || e[1] == 'X';
		for (k += hex; e[k]; k++) {
			char c = e[k];
			int d = c >= '0' && c <= '9' ? c - '0' : hex && c >= 'a' && c <= 'f' ? c - 'a' + 10 :
				hex && c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
			if (d < 0 || u > 0x10FFFF)
				return;
			u = u * (hex ? 16 : 10) + (unsigned long)d;
		}
	} else
		return;			/* (a named one of HTML's: passed over) */
	if (u && u <= 0x10FFFF)
		put_cp(r, u);
}

/* a character of text or of a value: "&...;" undone (en: 0 outside an
   entity, else 1 + the characters of its name so far) */
static void text_char(RSS *r, unsigned char c)
{
	if (r->en > 0) {
		if (c == ';') {
			r->ent[r->en - 1] = 0;
			entity(r);
			r->en = 0;
		} else if (r->en - 1 < (int)sizeof(r->ent) - 1)
			r->ent[r->en++ - 1] = (char)c;
		else
			r->en = 0;	/* (no entity is that long: passed over) */
		return;
	}
	if (c == '&') {
		r->en = 1;
		return;
	}
	put_byte(r, c);
}

/* ---- the elements ---- */

static void trim(char *s)
{
	int n = 0;
	while (s[n])
		n++;
	while (n && s[n - 1] == ' ')
		s[--n] = 0;
}

static long num(const char *s)
{
	long v = 0;
	while (*s == ' ')
		s++;
	for (; *s >= '0' && *s <= '9'; s++)
		v = v > 214748363L ? 2147483647L : v * 10 + (*s - '0');
	return v;
}

static int ends_mp3(const char *u)
{
	int n = 0;
	while (u[n] && u[n] != '?')
		n++;
	return n >= 4 && u[n - 4] == '.' && (u[n - 3] | 0x20) == 'm' && (u[n - 2] | 0x20) == 'p' && u[n - 1] == '3';
}

/* an attribute of the element just named, its value in val */
static void attribute(RSS *r)
{
	r->val[r->vn] = 0;
	if (r->in_item && eq(r->tag, "enclosure")) {
		if (eq(r->attr, "url"))
			cpy(r->ep.url, r->val, RSS_URL);
		else if (eq(r->attr, "length"))
			r->ep.bytes = num(r->val);
		else if (eq(r->attr, "type"))
			r->ep.mp3 = eq(r->val, "audio/mpeg") || eq(r->val, "audio/mp3") || eq(r->val, "audio/x-mpeg");
	} else if (!r->in_item && eq(r->tag, "itunes:image") && eq(r->attr, "href"))
		cpy(r->show.pic, r->val, RSS_URL);
}

static void start(RSS *r)
{
	const char *t = r->tag;
	r->field = F_NONE;
	if (eq(t, "item")) {
		r->in_item = 1;
		clear(&r->ep, (long)sizeof(r->ep));
	} else if (eq(t, "image") && !r->in_item)
		r->in_image = 1;
	else if (eq(t, "title"))
		r->field = r->in_item ? F_TITLE : !r->in_image && !r->show.title[0] ? F_CTITLE : F_NONE;
	else if (eq(t, "url") && r->in_image && !r->show.pic[0])
		r->field = F_IURL;
	else if (r->in_item && eq(t, "guid"))
		r->field = F_GUID;
	else if (r->in_item && eq(t, "pubDate"))
		r->field = F_DATE;
	else if (r->in_item && eq(t, "itunes:duration"))
		r->field = F_DUR;
	r->vn = 0;
	r->u8left = 0;
}

static void end(RSS *r)
{
	const char *t = r->tag;
	if (r->field != F_NONE) {
		r->val[r->vn] = 0;
		trim(r->val);
		switch (r->field) {
		case F_CTITLE:
			cpy(r->show.title, r->val, RSS_TEXT);
			break;
		case F_IURL:
			cpy(r->show.pic, r->val, RSS_URL);
			break;
		case F_TITLE:
			cpy(r->ep.title, r->val, RSS_TEXT);
			break;
		case F_GUID:
			cpy(r->ep.guid, r->val, RSS_URL);
			break;
		case F_DATE:
			r->ep.date = rss_days(r->val);
			break;
		case F_DUR:
			r->ep.len_ms = rss_duration(r->val);
			break;
		}
		r->field = F_NONE;
	}
	if (eq(t, "item") && r->in_item) {
		r->in_item = 0;
		r->items++;
		if (r->ep.url[0]) {
			if (!r->ep.guid[0])
				cpy(r->ep.guid, r->ep.url, RSS_URL);
			if (!r->ep.mp3)
				r->ep.mp3 = ends_mp3(r->ep.url);
			if (!r->ep.title[0])
				cpy(r->ep.title, "(no title)", RSS_TEXT);
			if (r->episode && !r->episode(r->ud, &r->ep))
				r->stopped = 1;
		}
	} else if (eq(t, "image"))
		r->in_image = 0;
}

static int name_char(unsigned char c)
{
	return c > ' ' && c != '>' && c != '/' && c != '=' && c != '"' && c != '\'';
}

int rss_feed(RSS *r, const char *p, long n)
{
	long i;
	if (r->stopped)
		return 0;
	for (i = 0; i < n && !r->stopped; i++) {
		unsigned char c = (unsigned char)p[i];
		switch (r->st) {
		case S_TEXT:
			if (c == '<') {
				r->st = S_LT;
				r->en = 0;
			} else if (r->field != F_NONE)
				text_char(r, c);
			break;
		case S_LT:
			r->tn = 0;
			r->closing = r->selfclose = 0;
			if (c == '/') {
				r->closing = 1;
				r->st = S_NAME;
			} else if (c == '!') {
				r->st = S_BANG;
			} else if (c == '?') {
				r->st = S_SKIP;
			} else if (name_char(c)) {
				r->tag[r->tn++] = (char)c;
				r->tag[r->tn] = 0;
				r->st = S_NAME;
			} else
				r->st = S_TEXT;
			break;
		case S_NAME:
			if (name_char(c)) {
				if (r->tn < (int)sizeof(r->tag) - 1)
					r->tag[r->tn++] = (char)c;
				r->tag[r->tn] = 0;
				break;
			}
			r->tag[r->tn] = 0;
			if (r->closing) {
				end(r);
				r->st = c == '>' ? S_TEXT : S_SKIP;	/* (to its '>') */
				break;
			}
			start(r);
			if (c == '/')
				r->selfclose = 1;
			r->st = c == '>' ? S_TEXT : S_ATTRS;
			break;
		case S_ATTRS:
			if (c == '>') {
				if (r->selfclose)
					end(r);
				r->st = S_TEXT;
			} else if (c == '/')
				r->selfclose = 1;
			else if (name_char(c)) {
				r->selfclose = 0;
				r->an = 0;
				r->attr[r->an++] = (char)c;
				r->attr[r->an] = 0;
				r->st = S_ANAME;
			}
			break;
		case S_ANAME:
			if (name_char(c)) {
				if (r->an < (int)sizeof(r->attr) - 1)
					r->attr[r->an++] = (char)c;
				r->attr[r->an] = 0;
			} else if (c == '=')
				r->st = S_AEQ;
			else if (c == '>') {
				r->st = S_TEXT;
			} else if (c == '/')
				r->selfclose = 1, r->st = S_ATTRS;
			break;
		case S_AEQ:
			if (c == '"' || c == '\'') {
				r->aq = c;
				r->vn = 0;
				r->en = 0;
				r->aval = r->val;
				r->st = S_AVAL;
			} else if (c == '>')
				r->st = S_TEXT;
			break;
		case S_AVAL:
			if (c == (unsigned char)r->aq) {
				attribute(r);
				r->aval = 0;
				r->vn = 0;
				r->st = S_ATTRS;
			} else
				text_char(r, c);
			break;
		case S_BANG:
			/* "<!" then "[CDATA[", "--", or a declaration to its '>' */
			if (r->tn < (int)sizeof(r->tag) - 1)
				r->tag[r->tn++] = (char)c;
			r->tag[r->tn] = 0;
			if (r->tn == 2 && r->tag[0] == '-' && r->tag[1] == '-')
				r->st = S_COMMENT, r->tn = 0;
			else if (r->tn == 7 && eq(r->tag, "[CDATA["))
				r->st = S_CDATA, r->tn = 0;
			else if (c == '>' || (r->tn >= 2 && !(r->tag[0] == '-' || r->tag[0] == '[')))
				r->st = c == '>' ? S_TEXT : S_SKIP;
			break;
		case S_CDATA:
			/* to "]]>": its text as it is (no entities) */
			if (c == ']')
				r->tn++;
			else if (c == '>' && r->tn >= 2) {
				r->st = S_TEXT;
				r->tn = 0;
			} else {
				if (r->field != F_NONE) {
					for (; r->tn > 0; r->tn--)
						put_byte(r, ']');
					put_byte(r, c);
				}
				r->tn = 0;
			}
			break;
		case S_COMMENT:
			/* to "-->" */
			if (c == '-')
				r->tn++;
			else if (c == '>' && r->tn >= 2)
				r->st = S_TEXT;
			else
				r->tn = 0;
			break;
		case S_SKIP:
			if (c == '>')
				r->st = S_TEXT;
			break;
		}
	}
	return !r->stopped;
}

/* ---- dates and durations ---- */

static long days_from_civil(long y, int m, int d)
{
	long era, yoe, doy, doe;
	y -= m <= 2;
	era = (y >= 0 ? y : y - 399) / 400;
	yoe = y - era * 400;
	doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
	doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
	return era * 146097 + doe - 719468;
}

long rss_days(const char *s)
{
	static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
	long day = 0, year = 0;
	int m, k;
	while (*s && !(*s >= '0' && *s <= '9'))
		s++;			/* ("Wed, ") */
	for (; *s >= '0' && *s <= '9'; s++)
		day = day * 10 + (*s - '0');
	while (*s == ' ')
		s++;
	for (m = 0; m < 12; m++)
		if (s[0] == months[3 * m] && s[1] == months[3 * m + 1] && s[2] == months[3 * m + 2])
			break;
	if (m == 12 || day < 1 || day > 31)
		return 0;
	s += 3;
	while (*s == ' ')
		s++;
	for (k = 0; k < 4 && *s >= '0' && *s <= '9'; k++, s++)
		year = year * 10 + (*s - '0');
	if (k == 2)
		year += 2000;
	if (year < 1970 || year > 2200)
		return 0;
	return days_from_civil(year, m + 1, (int)day);
}

long rss_duration(const char *s)
{
	long part[3] = { 0, 0, 0 };
	int n = 0, digits = 0;
	while (*s == ' ')
		s++;
	for (; *s; s++) {
		if (*s >= '0' && *s <= '9') {
			if (part[n] < 100000000L)
				part[n] = part[n] * 10 + (*s - '0');
			digits++;
		} else if (*s == ':' && n < 2)
			n++;
		else
			break;		/* ("3600.5": the seconds) */
	}
	if (!digits)
		return 0;
	if (n == 0)
		return part[0] < 2147483L ? part[0] * 1000 : 0;
	if (n == 1)
		return (part[0] * 60 + part[1]) * 1000;
	return ((part[0] * 60 + part[1]) * 60 + part[2]) * 1000;
}
