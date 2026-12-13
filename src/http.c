/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * http.c - the family's HTTP/1.1 client (http.h): EUpdate's, with EPlay's
 * library's POST and pieces that may stop early. What each brought:
 * EUpdate's the base (addresses, the kept connections, the status line,
 * headers, Content-Length, chunks and their trailer, gzip, redirects with
 * the key kept to its own host, a request made once more on a new
 * connection when the kept one had closed, the Gateway's proxy form, the
 * download to a sink, the rate limit); EPlay's the POST (a media server's
 * sign-in and reports, with Content-Type and Content-Length), Accept for
 * any document, and a sink's HTTP_SINK_ENOUGH (a podcast's feed read only
 * as far as its newest episodes). Everything a server sends is checked
 * before it is used (the guidelines, 7.1): the status line, a header
 * line's length and their number, Content-Length, every chunk's size, the
 * body against the caller's limit, a redirect's address. A part of a
 * document (Range: for EVideo's MP4s, 8 Dec 2026): a 206 is taken only
 * with a Content-Range that is the part asked for, a 200 is the whole
 * document from a server that keeps no ranges.
 */
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>
#include <strings.h>
#include "plat.h"
#include "conn.h"
#include "inflate.h"
#include "http.h"

char http_user_agent[48] = "AERA";
void (*http_progress)(long got, long total);
char http_gate[64];
unsigned short http_gate_port = 8680;

#define MAXHOST   64
#define MAXPATH   4096		/* GitHub's signed download addresses are 900 and more */
#define MAXLINE   8192		/* a header line, a chunk's size line */
#define MAXHDRS   100
#define REDIRECTS 5
/* a redirect's own body, read so the connection can be used again */
#define SKIPBODY  65536L

typedef struct {
	int tls;
	char host[MAXHOST];
	unsigned short port;
	char path[MAXPATH];
} URLP;

/* ---------------- addresses ---------------- */

static long want_buf(const HTTPREQ *q, int post);

static int host_char(int c)
{
	return isalnum(c) || c == '.' || c == '-';
}

/* "https://host[:port]/path?query"; the fragment goes. 0 when it isn't
   one that can be fetched */
static int url_parse(const char *u, URLP *p)
{
	const char *h, *e;
	long n;
	if (!strncasecmp(u, "https://", 8)) {
		p->tls = 1;
		p->port = 443;
		h = u + 8;
	} else if (!strncasecmp(u, "http://", 7)) {
		p->tls = 0;
		p->port = 80;
		h = u + 7;
	} else {
		return 0;
	}
	for (e = h; host_char((unsigned char)*e); e++)
		;
	n = e - h;
	if (n < 1 || n >= MAXHOST)
		return 0;
	memcpy(p->host, h, n);
	p->host[n] = 0;
	for (n = 0; p->host[n]; n++)
		p->host[n] = (char)tolower((unsigned char)p->host[n]);
	if (*e == ':') {
		long port = 0;
		for (e++; isdigit((unsigned char)*e) && port <= 65535; e++)
			port = port * 10 + (*e - '0');
		if (port < 1 || port > 65535)
			return 0;
		p->port = (unsigned short)port;
	}
	if (*e && *e != '/' && *e != '?' && *e != '#')
		return 0;		/* user@host, or something else after the name */
	n = 0;
	if (*e != '/')
		p->path[n++] = '/';
	for (; *e && *e != '#'; e++) {
		if ((unsigned char)*e <= ' ' || (unsigned char)*e >= 0x7f || n >= MAXPATH - 1)
			return 0;
		p->path[n++] = *e;
	}
	p->path[n] = 0;
	return 1;
}

#define MAXURL (MAXPATH + MAXHOST + 16)

/* the app's name, as its User-Agent starts, for what err says */
static const char *app(void)
{
	static char n[24];
	int i;
	for (i = 0; http_user_agent[i] && http_user_agent[i] != '/' && http_user_agent[i] != ' ' && i < 23; i++)
		n[i] = http_user_agent[i];
	n[i] = 0;
	return n;
}

/* "the answer is bigger than <app> takes" */
static void too_big(char *err, int errlen)
{
	snprintf(err, (size_t)errlen, "the answer is bigger than %s takes", app());
}

/* where a redirect leads, from the address it came from; abs: MAXURL
   bytes to build it in */
static int url_follow(URLP *p, const char *loc, char *abs)
{
	int n = MAXURL;
	if (loc[0] == '/' && loc[1] == '/')
		n = snprintf(abs, MAXURL, "%s:%s", p->tls ? "https" : "http", loc);
	else if (loc[0] == '/')
		n = snprintf(abs, MAXURL, "%s://%s:%u%s", p->tls ? "https" : "http", p->host, p->port, loc);
	else if ((long)strlen(loc) < MAXURL)
		n = (int)strlen(loc), str_copy(abs, loc, MAXURL);
	return n >= 0 && n < MAXURL && url_parse(abs, p);	/* (never cut short) */
}

/* ---------------- kept connections ---------------- */

#define KEEP 2
static struct {
	CONN *c;
	char host[MAXHOST];
	unsigned short port;
	int tls;
	unsigned long used;
	long sendbuf;		/* the output buffer asked for at its opening (net_sendbuf) */
	int pending;		/* requests sent with http_send whose answers http_recv has still to read */
	long more;		/* the bytes of the last one's body still to come (http_send_more) */
} http_kept[KEEP];

/* an upload's output buffer: STinG's 4 KB put out two full segments and a short one, and a receiver that holds
   its ACK of an odd one held each 4 KB back (EBackup's 32 KB pieces to the Gateway: 420 ms each from a Falcon on a
   NetUSBee, 78 KB/s, 9 Dec 2026; EFTP's FTP uploads, ftp.c, 19 Oct 2026) */
long http_upload_buf = 16384;

static void drop(int i)
{
	conn_close(http_kept[i].c);
	http_kept[i].c = 0;
	http_kept[i].pending = 0;
	http_kept[i].more = 0;
}

void http_close_all(void)
{
	int i;
	for (i = 0; i < KEEP; i++)
		if (http_kept[i].c)
			drop(i);
}

/* a connection to p's server: one kept open, if the server hasn't
   closed it meanwhile, else a new one. *reused says which. sendbuf: the
   output buffer the request wants (http_upload_buf for an upload, 0 the
   stack's own): a kept connection opened with less is opened again */
static int take(const URLP *p, int *reused, long sendbuf, int pipelined, char *err, int errlen)
{
	long was;
	int i, k = 0;
	/* through the Gateway: every connection is to it, plain (its update
	   service makes the HTTPS one); else to the server itself */
	const char *host = http_gate[0] ? http_gate : p->host;
	unsigned short port = http_gate[0] ? http_gate_port : p->port;
	int tls = http_gate[0] ? 0 : p->tls;
	*reused = 0;
	for (i = 0; i < KEEP; i++)
		if (http_kept[i].c && http_kept[i].port == port && http_kept[i].tls == tls && !strcmp(http_kept[i].host, host)) {
			/* with answers still to read (http_send), what waits is theirs: kept for the next
			   http_send, and passed over by any other request, which would read them */
			if (http_kept[i].pending) {
				if (!pipelined)
					continue;
			} else if (conn_pending(http_kept[i].c) || sendbuf > http_kept[i].sendbuf) {
				/* anything waiting on a quiet line is its end; one opened
				   with a smaller output buffer than an upload wants, opened
				   again with it (once: it is kept with that one) */
				drop(i);
				k = i;
				break;
			}
			http_kept[i].used = pf_ms();
			*reused = 1;
			return i;
		}
	if (i == KEEP) {
		/* a free place, else the one used longest ago: never one with answers pending */
		k = -1;
		for (i = 0; i < KEEP; i++) {
			if (http_kept[i].pending)
				continue;
			if (!http_kept[i].c) {
				k = i;
				break;
			}
			if (k < 0 || http_kept[i].used < http_kept[k].used)
				k = i;
		}
		if (k < 0) {
			str_copy(err, "every connection is waiting for answers", errlen);
			return -1;
		}
	}
	if (http_kept[k].c)
		drop(k);
	was = net_sendbuf;
	if (sendbuf > was)
		net_sendbuf = sendbuf;
	net_sendbuf_got = 0;
	http_kept[k].c = conn_open("HTTP", host, port, 0, tls ? SEC_TLS : SEC_PLAIN, err, errlen);
	net_sendbuf = was;
	http_kept[k].sendbuf = sendbuf > was ? sendbuf : was;
	if (http_kept[k].c && sendbuf > was) {
		/* what STinG gave: less when its pool (ALLOCMEM) hadn't the room */
		char m[100];
		if (net_sendbuf_got && net_sendbuf_got < sendbuf)
			snprintf(m, sizeof(m), "send buffer: %ld asked, %ld got (STinG's ALLOCMEM)", sendbuf, net_sendbuf_got);
		else
			snprintf(m, sizeof(m), "send buffer: %ld", net_sendbuf_got ? net_sendbuf_got : sendbuf);
		conn_log("HTTP", " -- ", m, (long)strlen(m));
	}
	if (!http_kept[k].c) {
		if (http_gate[0])	/* (7.3's words) */
			snprintf(err, errlen, "The Gateway doesn't answer: is it on? (%s:%u)", host, port);
		return -1;
	}
	str_copy(http_kept[k].host, host, sizeof(http_kept[k].host));
	http_kept[k].port = port;
	http_kept[k].tls = tls;
	http_kept[k].used = pf_ms();
	return k;
}

/* ---------------- reading the answer ---------------- */

/* one line, without CR LF, at most MAXLINE bytes; -1 on a closed line,
   a timeout, a stop or a line too long */
static long get_line(CONN *c, SBUF *b)
{
	char ch;
	sb_reset(b);
	for (;;) {
		long r = conn_read(c, &ch, 1);
		if (r <= 0) {
			if (!r)
				str_copy(c->err, "the server closed the connection", sizeof(c->err));
			return -1;
		}
		if (ch == '\n')
			break;
		if (b->len >= MAXLINE) {
			str_copy(c->err, "a line of the answer is too long", sizeof(c->err));
			return -1;
		}
		if (!sb_addc(b, ch)) {
			str_copy(c->err, "out of memory", sizeof(c->err));
			return -1;
		}
	}
	if (b->len && b->s[b->len - 1] == '\r')
		b->s[--b->len] = 0;
	if (!b->s)
		sb_add(b, "", 0);
	return b->len;
}

/* a whole decimal number; -1 if it isn't one or is too big */
static long number(const char *s)
{
	long v = 0;
	while (*s == ' ' || *s == '\t')
		s++;
	if (!isdigit((unsigned char)*s))
		return -1;
	for (; isdigit((unsigned char)*s); s++) {
		if (v > (0x7fffffffL - 9) / 10)
			return -1;
		v = v * 10 + (*s - '0');
	}
	while (*s == ' ' || *s == '\t')
		s++;
	return *s ? -1 : v;
}

static void progress(long got, long total)
{
	if (http_progress)
		http_progress(got, total);
}

/* a download to the disk (http_sink): a 2xx answer's body to the sink as
   it comes, 16 KB at a time, in place of body, which only holds what has
   yet to go */
#define SINK_PIECE 16384L
static int (*sink_fn)(void *u, const char *p, long n);
static void *sink_u;
static SBUF *sink_to;		/* the body being sent on, while it comes */
static long sink_done;		/* what the sink has had of it */
static int sink_enough;		/* the sink said HTTP_SINK_ENOUGH */

void http_sink(int (*fn)(void *u, const char *p, long n), void *u)
{
	sink_fn = fn;
	sink_u = u;
}

static int drain(char *err, int errlen, SBUF *out)
{
	if (!out->len)
		return 1;
	{
		int r = sink_fn(sink_u, out->s, out->len);
		if (r == HTTP_SINK_ENOUGH) {
			sink_enough = 1;	/* (done: the rest isn't read) */
			out->len = 0;		/* (the sink has had it) */
			out->s[0] = 0;
			str_copy(err, "enough", errlen);
			return 0;
		}
		if (r) {
			str_copy(err, "the download can't be written: is the disk full?", errlen);
			return 0;
		}
	}
	sink_done += out->len;
	out->len = 0;
	out->s[0] = 0;
	return 1;
}

/* n bytes of the body (n < 0: until the server closes the line) into
   out, which may hold max; *closed when it did */
static int body_bytes(CONN *c, SBUF *out, long n, long max, long total, int *closed)
{
	while (n) {
		long room = n > 0 ? n : 16384, r;
		if (room > 16384)
			room = 16384;
		if (out->len + room > max)
			room = max - out->len;
		if (room <= 0) {
			too_big(c->err, (int)sizeof(c->err));
			return 0;
		}
		if (!sb_room(out, room)) {
			str_copy(c->err, "out of memory", sizeof(c->err));
			return 0;
		}
		r = conn_read(c, out->s + out->len, room);
		if (r < 0)
			return 0;
		if (!r) {
			if (n < 0) {
				*closed = 1;
				return 1;
			}
			str_copy(c->err, "the server closed the connection", sizeof(c->err));
			return 0;
		}
		out->len += r;
		out->s[out->len] = 0;
		if (n > 0)
			n -= r;
		if (out == sink_to && out->len >= SINK_PIECE && !drain(c->err, sizeof(c->err), out))
			return 0;
		progress(out->len + (out == sink_to ? sink_done : 0), total);
	}
	return 1;
}

/* a chunked body (RFC 9112, 7.1) */
static int body_chunked(CONN *c, SBUF *out, long max, SBUF *line)
{
	for (;;) {
		long size = 0;
		const char *s;
		int digits = 0, closed = 0;
		if (get_line(c, line) < 0)
			return 0;
		for (s = line->s; isxdigit((unsigned char)*s); s++, digits++) {
			if (size > 0x7ffffffL) {
				digits = 0;
				break;
			}
			size = size * 16 + (isdigit((unsigned char)*s) ? *s - '0' : (tolower((unsigned char)*s) - 'a' + 10));
		}
		if (!digits || (*s && *s != ';' && *s != ' ' && *s != '\t')) {
			str_copy(c->err, "a chunk's size is wrong", sizeof(c->err));
			return 0;
		}
		if (!size)
			break;
		if (size > max - out->len) {
			too_big(c->err, (int)sizeof(c->err));
			return 0;
		}
		if (!body_bytes(c, out, size, max, -1, &closed))
			return 0;
		if (get_line(c, line) != 0) {
			str_copy(c->err, "a chunk doesn't end where it said", sizeof(c->err));
			return 0;
		}
	}
	/* the trailer, up to its empty line */
	do {
		if (get_line(c, line) < 0)
			return 0;
	} while (line->len);
	return 1;
}

typedef struct {
	long length;		/* Content-Length, -1 none */
	int chunked, gzip, close;
	long cr_first, cr_last, cr_total;	/* Content-Range: -1 each when not said */
	int cr_bad;		/* a Content-Range there, but not one */
	char location[MAXURL];
} HEAD;

/* Content-Range's "bytes A-B/N", its N a star when the length isn't
   known, or a 416's "bytes" star "/N"; 0 when it isn't one */
static int content_range(const char *v, HEAD *h)
{
	char a[16], b[16], n[16];
	const char *s = v, *dash, *slash;
	if (strncasecmp(s, "bytes", 5) || (s[5] != ' ' && s[5] != '\t'))
		return 0;
	for (s += 5; *s == ' ' || *s == '\t'; s++)
		;
	slash = strchr(s, '/');
	if (!slash || strlen(slash + 1) >= sizeof(n))
		return 0;
	str_copy(n, slash + 1, sizeof(n));
	h->cr_total = !strcmp(n, "*") ? -1 : number(n);
	if (h->cr_total < 0 && strcmp(n, "*"))
		return 0;
	if (*s == '*' && s + 1 == slash)
		return h->cr_total >= 0;	/* (a 416's: the length alone) */
	dash = strchr(s, '-');
	if (!dash || dash > slash || dash - s >= (long)sizeof(a) || slash - dash - 1 >= (long)sizeof(b))
		return 0;
	memcpy(a, s, (size_t)(dash - s));
	a[dash - s] = 0;
	memcpy(b, dash + 1, (size_t)(slash - dash - 1));
	b[slash - dash - 1] = 0;
	h->cr_first = number(a);
	h->cr_last = number(b);
	return h->cr_first >= 0 && h->cr_last >= h->cr_first &&
	       (h->cr_total < 0 || h->cr_last < h->cr_total);
}

static int headers(CONN *c, SBUF *line, HEAD *h, HTTPRESP *rs)
{
	int n;
	memset(h, 0, sizeof(*h));
	h->length = -1;
	h->cr_first = h->cr_last = h->cr_total = -1;
	for (n = 0;; n++) {
		char *v;
		if (get_line(c, line) < 0)
			return 0;
		if (!line->len)
			return 1;
		if (n >= MAXHDRS) {
			str_copy(c->err, "too many header lines", sizeof(c->err));
			return 0;
		}
		v = strchr(line->s, ':');
		if (!v)
			continue;
		*v++ = 0;
		while (*v == ' ' || *v == '\t')
			v++;
		if (!strcasecmp(line->s, "Content-Length")) {
			h->length = number(v);
			if (h->length < 0) {
				str_copy(c->err, "Content-Length is wrong", sizeof(c->err));
				return 0;
			}
		} else if (!strcasecmp(line->s, "Transfer-Encoding")) {
			h->chunked = str_istr(v, "chunked") != 0;
		} else if (!strcasecmp(line->s, "Content-Encoding")) {
			h->gzip = str_istr(v, "gzip") != 0;
		} else if (!strcasecmp(line->s, "Connection")) {
			h->close = str_istr(v, "close") != 0;
		} else if (!strcasecmp(line->s, "Location")) {
			if (strlen(v) >= sizeof(h->location)) {	/* never cut short */
				str_copy(c->err, "a redirect to an address too long", sizeof(c->err));
				return 0;
			}
			str_copy(h->location, v, sizeof(h->location));
		} else if (!strcasecmp(line->s, "Content-Range")) {
			if (!content_range(v, h)) {
				h->cr_first = h->cr_last = h->cr_total = -1;
				h->cr_bad = 1;
			}
		} else if (!strcasecmp(line->s, "X-RateLimit-Remaining")) {
			rs->rate_left = number(v);
		}
	}
}

/* a POST body's length: post_len's bytes, or the text's */
static long post_size(const HTTPREQ *q)
{
	return q->post_len > 0 ? q->post_len : (long)strlen(q->post);
}

static int is_redirect(int s)
{
	return s == 301 || s == 302 || s == 303 || s == 307 || s == 308;
}

/* one request and its answer on http_kept[k]; 1 when an answer came. *again
   (only when may_again) when the line failed before anything came: a
   kept one closed meanwhile, or a new one's first request lost */
/* a request on http_kept[k]: its head and body sent; 1 when they went. *again: the line had gone (a kept
   connection the server closed), worth once more on a new one */
/* a body given in parts (http_send_more): set only while http_send sends, so post_now is read nowhere else and an
   HTTPREQ another caller didn't clear can't cut its body short */
static int send_parts;

static long send_now(const HTTPREQ *q)
{
	if (send_parts && q->post_len > 0 && q->post_now > 0 && q->post_now < q->post_len)
		return q->post_now;
	return q->post_len;
}

static int send_request(int k, const URLP *p, const HTTPREQ *q, int post, const char *auth, int may_again,
			int *again, char *err, int errlen)
{
	CONN *c = http_kept[k].c;
	SBUF req;
	int ok = 0, flags = q->flags;
	long lead, now;
	int ranged = !post && (q->range_from > 0 || q->range_to != 0);
	c->timeout_ms = q->timeout_ms > 0 ? q->timeout_ms : 60000;
	if (ranged)
		flags &= ~HTTP_GZIP;	/* (a part of the packed document is no use) */
	*again = 0;
	sb_init(&req);
	/* the path by itself, not through sb_printf, whose 512 bytes would cut
	   it short: GitHub sends a file's download to a signed address of 900
	   characters and more, and its server answered half of one with 400 */
	sb_adds(&req, post ? "POST " : "GET ");
	if (http_gate[0]) {	/* to the Gateway in proxy form: the whole address */
		char hp[MAXHOST + 16];
		if ((p->tls && p->port != 443) || (!p->tls && p->port != 80))
			snprintf(hp, sizeof(hp), "%s://%s:%u", p->tls ? "https" : "http", p->host, p->port);
		else
			snprintf(hp, sizeof(hp), "%s://%s", p->tls ? "https" : "http", p->host);
		sb_adds(&req, hp);
	}
	sb_adds(&req, p->path);
	sb_adds(&req, " HTTP/1.1");
	conn_log("HTTP", " >> ", req.s, req.len > 200 ? 200 : req.len);
	if ((p->tls && p->port != 443) || (!p->tls && p->port != 80))
		sb_printf(&req, "\r\nHost: %s:%u", p->host, p->port);
	else
		sb_printf(&req, "\r\nHost: %s", p->host);
	sb_printf(&req, "\r\nUser-Agent: %s\r\nAccept: %s\r\n%s", http_user_agent,
		  flags & HTTP_OCTET ? "application/octet-stream" : flags & HTTP_ANY ? "*/*" : "application/json",
		  flags & HTTP_GZIP ? "Accept-Encoding: gzip\r\n" : "");
	if (auth)
		sb_printf(&req, "Authorization: %s\r\n", auth);
	if (ranged && q->range_to >= 0)
		sb_printf(&req, "Range: bytes=%ld-%ld\r\n", q->range_from, q->range_to);
	else if (ranged)
		sb_printf(&req, "Range: bytes=%ld-\r\n", q->range_from);
	if (post)
		sb_printf(&req, "Content-Type: %s\r\nContent-Length: %ld\r\n", q->ctype ? q->ctype : "application/json",
			  post_size(q));
	sb_adds(&req, "\r\n");
	/* the body after the head, in the same write when it is a text; bytes
	   (post_len) not copied whole (a 32 KB piece is some 10 ms of an 8 MHz
	   ST's memory), but their first ones fill the head's write to
	   conn_write's 4 KB: the head alone in a write of its own, then the body,
	   waited for the server's delayed ACK under Nagle on every POST
	   (EBackup's pieces to the Gateway, 9 Dec 2026) */
	if (post && !q->post_len)
		sb_adds(&req, q->post);	/* (not logged: a sign-in's password) */
	lead = 0;
	now = post ? send_now(q) : 0;
	if (post && now > 0 && req.s && req.len < CONN_PIECE) {
		lead = now < CONN_PIECE - req.len ? now : CONN_PIECE - req.len;
		if (!sb_add(&req, q->post, lead))
			lead = 0;
	}
	if (!req.s || !conn_write(c, req.s, req.len) ||
	    (post && now > lead && !conn_write(c, q->post + lead, now - lead)))
		*again = req.s && may_again && !conn_stop;	/* the line had gone */
	else
		ok = 1;
	if (req.s)
		memset(req.s, 0, (size_t)(req.len - lead));	/* (the key, a password, not left in memory: the head's) */
	if (!ok) {
		str_copy(err, c->err[0] ? c->err : "out of memory", errlen);
		drop(k);
	}
	sb_free(&req);
	return ok;
}

/* the answer to a request sent on http_kept[k] (send_request), into body (max bytes) and rs; 1 when it came */
static int read_answer(int k, const HTTPREQ *q, int post, SBUF *body, long max, HTTPRESP *rs, HEAD *h,
		       int may_again, int *again, char *err, int errlen)
{
	CONN *c = http_kept[k].c;
	SBUF line, packed;
	int ok = 0, closed = 0, tries;
	int ranged = !post && (q->range_from > 0 || q->range_to != 0);
	long status = -1;
	c->timeout_ms = q->timeout_ms > 0 ? q->timeout_ms : 60000;
	*again = 0;
	sb_init(&line);
	sb_init(&packed);
	/* the status line; 1xx answers are passed over */
	for (tries = 0; tries < 4; tries++) {
		if (get_line(c, &line) < 0) {
			*again = may_again && !tries && !conn_stop;
			goto out;
		}
		if (strncmp(line.s, "HTTP/1.", 7) || line.len < 12 || line.s[8] != ' ' ||
		    !isdigit((unsigned char)line.s[9]) || !isdigit((unsigned char)line.s[10]) ||
		    !isdigit((unsigned char)line.s[11]) || (line.s[12] && line.s[12] != ' ')) {
			str_copy(c->err, "not an HTTP answer", sizeof(c->err));
			goto out;
		}
		status = (line.s[9] - '0') * 100 + (line.s[10] - '0') * 10 + (line.s[11] - '0');
		if (!headers(c, &line, h, rs))
			goto out;
		if (status >= 200)
			break;
	}
	if (status < 200) {
		str_copy(c->err, "no answer after its 1xx lines", sizeof(c->err));
		goto out;
	}
	rs->status = (int)status;
	/* a turn between the head and the body: the head's lines come a byte at a time (get_line), and with the
	   body after them in the same slice an answer's tail took a stock Falcon 40-80 ms between event calls,
	   over a 68030's 50 (EBackup, 8 Dec 2026) */
	conn_rest();
	rs->range_first = h->cr_first;
	rs->range_last = h->cr_last;
	rs->range_total = h->cr_total;
	rs->ranged = 0;
	if (status == 206) {
		/* only the part asked for: its first byte where it was asked, its
		   last no further, and never one when none was asked */
		if (!ranged || h->cr_bad || h->cr_first != q->range_from ||
		    (q->range_to >= 0 && h->cr_last > q->range_to) ||
		    (h->length >= 0 && h->length != h->cr_last - h->cr_first + 1)) {
			str_copy(c->err, "the server sent another part than the one asked for", sizeof(c->err));
			goto out;
		}
		rs->ranged = 1;
	}
	if (status == 204 || status == 304) {
		ok = 1;
	} else {
		/* a redirect's own body is read and dropped; a packed one is
		   unpacked at the end */
		int skip = is_redirect((int)status) && h->location[0];
		SBUF *to = skip || h->gzip ? &packed : body;
		long lim = skip ? SKIPBODY : max;
		long before = to->len;
		int sinking = sink_fn && !skip && status / 100 == 2;
		sink_to = sinking && to == body ? body : 0;
		sink_done = 0;
		sink_enough = 0;
		if (h->chunked)
			ok = body_chunked(c, to, before + lim, &line);
		else if (h->length >= 0)
			ok = h->length <= lim ? body_bytes(c, to, h->length, before + lim, h->length, &closed) :
			     (too_big(c->err, (int)sizeof(c->err)), 0);
		else
			ok = body_bytes(c, to, -1, before + lim, -1, &closed);
		if (ok && h->gzip && !skip && packed.len) {	/* an empty body is empty, packed or not */
			int r = inflate_gzip((const unsigned char *)packed.s, packed.len, body, body->len + max);
			if (r <= 0) {
				if (r < 0)
					too_big(c->err, (int)sizeof(c->err));
				else
					str_copy(c->err, "the packed answer is damaged", sizeof(c->err));
				ok = 0;
			}
		}
		if (ok && sinking)		/* what is left, or all of a packed one */
			ok = drain(c->err, sizeof(c->err), body);
		if (!ok && sink_enough) {
			ok = 1;			/* (the reader has what it wants: the line closed) */
			closed = 1;
		}
		sink_to = 0;
	}
out:
	if (!ok)
		str_copy(err, c->err[0] ? c->err : "out of memory", errlen);
	if (!ok || closed || h->close)
		drop(k);
	sb_free(&line);
	sb_free(&packed);
	return ok;
}

/* one request and its answer on http_kept[k]; 1 when an answer came. *again: worth once more on a new connection */
static int exchange(int k, const URLP *p, const HTTPREQ *q, int post, const char *auth, SBUF *body, long max,
		    HTTPRESP *rs, HEAD *h, int may_again, int *again, char *err, int errlen)
{
	return send_request(k, p, q, post, auth, may_again, again, err, errlen) &&
	       read_answer(k, q, post, body, max, rs, h, may_again, again, err, errlen);
}

/* what a GET works in: 12 KB for the addresses, not on the stack,
   which is part of the program's own memory and so taken before the VDI
   opens its workstation (NVDI and accessories in 4 MB); nor in the heap,
   which takes its memory in blocks that double and keeps them, and would
   grow by 128 KB or more for these 12 and leave the unzip no room. A
   block of its own, given back at the GET's end */
typedef struct {
	URLP p;
	HEAD h;
	char abs[MAXURL];
} GETW;

static void retry_log(const char *err)
{
	char m[160];
	snprintf(m, sizeof(m), "%s: once more, on a new connection", err);
	conn_log("HTTP", " -- ", m, strlen(m));
}

static int get(GETW *w, const HTTPREQ *q, SBUF *body, long max, HTTPRESP *rs, char *err, int errlen)
{
	URLP *p = &w->p;
	HEAD *h = &w->h;
	int hops, post = q->post != 0;
	const char *auth = q->auth, *auth_host = q->auth_host;
	if (!url_parse(q->url, p)) {
		snprintf(err, (size_t)errlen, "not an address %s can fetch", app());
		return 0;
	}
	for (hops = 0;; hops++) {
		int k, reused, again, tries;
		/* the token: to its host, and never on where a redirect leads */
		const char *a = !hops && auth && auth_host && !strcmp(p->host, auth_host) ? auth : 0;
		/* a request that fails before any answer is made once more, on a
		   new connection: the kept one was closed meanwhile, or this
		   one was the first of a job (31 Oct 2026: a check's
		   first row failed on a Falcon, the rows after it came; the
		   first connection is the first to ask STinG for GitHub's
		   address, and its chain is checked in full, not from
		   SIGS.DAT). Not when stopped, nor for a certificate refused */
		for (tries = 0; tries < 2; tries++) {
			k = take(p, &reused, want_buf(q, post), 0, err, errlen);
			if (k < 0) {
				if (tries || conn_stop || strstr(err, "certificate"))
					return 0;
				retry_log(err);
				continue;
			}
			if (exchange(k, p, q, post, a, body, max, rs, h, reused || !tries, &again, err, errlen))
				break;
			if (!again)
				return 0;
			retry_log(err);
		}
		if (tries == 2) {
			str_copy(err, "the server closed the connection", errlen);
			return 0;
		}
		if (!is_redirect(rs->status) || !h->location[0])
			return 1;
		if (rs->status != 307 && rs->status != 308)
			post = 0;		/* (a POST's redirect: a GET, but for 307 and 308) */
		if (hops >= REDIRECTS) {
			str_copy(err, "too many redirects", errlen);
			return 0;
		}
		if (!url_follow(p, h->location, w->abs)) {
			snprintf(err, (size_t)errlen, "a redirect to an address %s can't fetch", app());
			return 0;
		}
	}
}

#ifdef HTTP_BIG_ALLOC		/* (EUpdate's: pf_big_alloc, a block of its own) */
#define get_alloc(n) pf_big_alloc(n)
#define get_free(p) pf_big_free(p)
#else
#define get_alloc(n) malloc((size_t)(n))
#define get_free(p) free(p)
#endif

int http_request(const HTTPREQ *q, SBUF *body, long max, HTTPRESP *rs, char *err, int errlen)
{
	GETW *w = get_alloc(sizeof(GETW));
	int ok;
	memset(rs, 0, sizeof(*rs));
	rs->rate_left = -1;
	if (!w) {
		str_copy(err, "not enough memory", errlen);
		return 0;
	}
	ok = get(w, q, body, max, rs, err, errlen);
	get_free(w);
	return ok;
}

/* ---------------- pipelining (http.h): http_send now, http_recv later ---------------- */

/* the kept connection to q's server with answers pending, -1 none */
static int pipe_kept(const URLP *p)
{
	const char *host = http_gate[0] ? http_gate : p->host;
	unsigned short port = http_gate[0] ? http_gate_port : p->port;
	int tls = http_gate[0] ? 0 : p->tls, i;
	for (i = 0; i < KEEP; i++)
		if (http_kept[i].c && http_kept[i].pending && http_kept[i].port == port && http_kept[i].tls == tls &&
		    !strcmp(http_kept[i].host, host))
			return i;
	return -1;
}

int http_send(const HTTPREQ *q, char *err, int errlen)
{
	GETW *w = get_alloc(sizeof(GETW));
	int k, reused, again, ok = 0, post = q->post != 0;
	if (!w) {
		str_copy(err, "not enough memory", errlen);
		return 0;
	}
	if (!url_parse(q->url, &w->p))
		snprintf(err, (size_t)errlen, "not an address %s can fetch", app());
	else if ((k = pipe_kept(&w->p)) >= 0 && http_kept[k].more > 0)
		str_copy(err, "the last request's body isn't all sent", errlen);
	else if ((k = take(&w->p, &reused, want_buf(q, post), 1, err, errlen)) >= 0) {
		send_parts = 1;
		ok = send_request(k, &w->p, q, post, 0, 0, &again, err, errlen);
		if (ok) {
			http_kept[k].pending++;
			http_kept[k].more = post ? q->post_len - send_now(q) : 0;
			if (http_kept[k].more < 0)
				http_kept[k].more = 0;
		}
		send_parts = 0;
	}
	get_free(w);
	return ok;
}

int http_send_more(const HTTPREQ *q, const char *p, long n, char *err, int errlen)
{
	URLP u;
	int k;
	if (!url_parse(q->url, &u)) {
		snprintf(err, (size_t)errlen, "not an address %s can fetch", app());
		return 0;
	}
	if ((k = pipe_kept(&u)) < 0 || n < 0 || n > http_kept[k].more) {
		str_copy(err, k < 0 ? "the server closed the connection" : "more than the body's length", errlen);
		if (k >= 0)
			drop(k);
		return 0;
	}
	if (n > 0 && !conn_write(http_kept[k].c, p, n)) {
		str_copy(err, http_kept[k].c->err[0] ? http_kept[k].c->err : "the connection failed", errlen);
		drop(k);
		return 0;
	}
	http_kept[k].more -= n;
	return 1;
}

int http_recv(const HTTPREQ *q, SBUF *body, long max, HTTPRESP *rs, char *err, int errlen)
{
	GETW *w = get_alloc(sizeof(GETW));
	int k, again, ok = 0;
	memset(rs, 0, sizeof(*rs));
	rs->rate_left = -1;
	if (!w) {
		str_copy(err, "not enough memory", errlen);
		return 0;
	}
	if (!url_parse(q->url, &w->p))
		snprintf(err, (size_t)errlen, "not an address %s can fetch", app());
	else if ((k = pipe_kept(&w->p)) < 0)
		str_copy(err, "the server closed the connection", errlen);
	else if (http_kept[k].more > 0 && http_kept[k].pending <= 1)
		/* the oldest answer is the one whose body isn't all sent; with more pending it is an earlier one's,
		   whose body went whole (http_send refuses a new request while one is short) */
		str_copy(err, "the request's body isn't all sent", errlen);
	else {
		http_kept[k].pending--;
		ok = read_answer(k, q, q->post != 0, body, max, rs, &w->h, 0, &again, err, errlen);
	}
	get_free(w);
	return ok;
}

int http_get(const char *url, int flags, const char *auth, const char *auth_host,
	     SBUF *body, long max, HTTPRESP *rs, char *err, int errlen)
{
	HTTPREQ q;
	memset(&q, 0, sizeof(q));
	q.url = url;
	q.flags = flags;
	q.auth = auth;
	q.auth_host = auth_host;
	return http_request(&q, body, max, rs, err, errlen);
}

/* the output buffer a request's connection is opened with: http_upload_buf for a big POST or when uploads follow
   (HTTP_UPLOAD), else 0 (the stack's own). Last in the file, as a new function in common goes (90b1bbd) */
static long want_buf(const HTTPREQ *q, int post)
{
	return (post && q->post_len > CONN_PIECE) || (q->flags & HTTP_UPLOAD) ? http_upload_buf : 0;
}
