/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * test_http.c - common/src/http.c against a scripted network (each
 * connection its own canned answer, read in pieces of 61 bytes): EUpdate's
 * cases (Content-Length, chunks and their trailer, 1xx lines, a redirect
 * and its body, an address as long as GitHub's signed ones, gzip, broken
 * answers, addresses that aren't ones, a kept connection used again and
 * one closed meanwhile) and EPlay's (a POST's body and headers, a POST
 * redirected, the key sent only to its own host and never past a
 * redirect, Accept for any document, a document to a sink in pieces and
 * one stopped when the reader has enough) and EVideo's (a part of a
 * document: Range: asked, a 206 checked against it, a 200 from a server
 * that keeps no ranges, a 416's length, the range kept past a redirect),
 * the idle hook called while a request waits, under AddressSanitizer.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "plat.h"
#include "conn.h"
#include "util.h"
#include "http.h"
#include "hello_gz.h"

static int fails;

static void check(int ok, const char *what)
{
	printf("%s %s\n", ok ? "ok  " : "FAIL", what);
	fails += !ok;
}

/* ---- the stand-in platform: each connection's answer, what was sent ---- */
static unsigned long now;
static char sent[8][20000];	/* what the client wrote to each connection */
static long sentlen[8];
static long opened_buf[8];	/* net_sendbuf when each connection was opened */
static long writes[8], first_write[8];	/* net_write calls on each connection, and the first's length */
static char host_of[8][80];
static const char *answers[8];
static long answer_len[8];
static int nconn, idles;
static long fed[8];
static int seg[8];		/* answers past which a \001 has let it go on */

/* the requests the client has sent on connection i */
static int requests(int i)
{
	int n = 0;
	const char *p = sent[i];
	while ((p = strstr(p, " HTTP/1.1\r\n")) != 0)
		n++, p++;
	return n;
}

long pf_read(int h, void *buf, long n) { (void)h; (void)buf; (void)n; return -1; }
int pf_open(const char *path, int mode) { (void)path, (void)mode; return 7; }
long pf_write(int h, const void *buf, long n) { (void)h, (void)buf; return n; }
void pf_close(int h) { (void)h; }
long pf_size(const char *path) { (void)path; return -1; }
int pf_remove(const char *path) { (void)path; return 0; }
int pf_rename(const char *from, const char *to) { (void)from, (void)to; return 0; }
long pf_seek(int h, long off) { (void)h; return off; }
void pf_now(PFTIME *t) { memset(t, 0, sizeof(*t)); }
unsigned long pf_ms(void) { return now; }
static void idle(void) { idles++; }
void (*pf_idle)(void) = idle;

int net_open(const char *host, unsigned short port, char *err, int errlen)
{
	(void)err, (void)errlen;
	if (nconn >= 8)
		return -1;
	snprintf(host_of[nconn], sizeof(host_of[nconn]), "%s:%u", host, port);
	sentlen[nconn] = 0;
	sent[nconn][0] = 0;
	opened_buf[nconn] = net_sendbuf;
	net_sendbuf_got = net_sendbuf;	/* (as STinG with room in its pool) */
	writes[nconn] = first_write[nconn] = 0;
	fed[nconn] = 0;
	seg[nconn] = 0;
	return 100 + nconn++;
}
long net_write(int h, const void *buf, long n)
{
	int i = h - 100;
	if (!writes[i]++)
		first_write[i] = n;
	if (sentlen[i] + n < (long)sizeof(sent[i])) {
		memcpy(sent[i] + sentlen[i], buf, (size_t)n);
		sentlen[i] += n;
		sent[i][sentlen[i]] = 0;
	}
	return n;
}
long net_read(int h, void *buf, long max)
{
	int i = h - 100;
	long n = answer_len[i] - fed[i];
	now += 20;			/* (time passes while it waits: the idle hook's turn) */
	if (n <= 0)
		return -1;		/* the other side has closed */
	if (answers[i][fed[i]] == 1) {	/* the next answer: only once it is asked */
		if (requests(i) <= seg[i] + 1)
			return 0;
		seg[i]++;
		fed[i]++;
		n--;
	}
	{
		const char *e = memchr(answers[i] + fed[i], 1, (size_t)n);
		if (e)
			n = e - (answers[i] + fed[i]);
	}
	if (n > 61)
		n = 61;
	if (n > max)
		n = max;
	memcpy(buf, answers[i] + fed[i], (size_t)n);
	fed[i] += n;
	return n;
}
void net_close(int h) { (void)h; }
void net_close_wait(int h, int seconds) { (void)h, (void)seconds; }

static void script(int i, const char *a, long n)
{
	answers[i] = a;
	answer_len[i] = n < 0 ? (long)strlen(a) : n;
}
static void reset(void)
{
	http_close_all();
	nconn = 0;
	memset(answers, 0, sizeof(answers));
	memset(answer_len, 0, sizeof(answer_len));
}

static int get(const char *answer, const char *url, int flags, SBUF *b, HTTPRESP *rs, char *err)
{
	reset();
	script(0, answer, -1);
	sb_reset(b);
	return http_get(url, flags, 0, 0, b, 1 << 20, rs, err, 200);
}

/* ---- EUpdate's ---- */
static void t_eupdate(void)
{
	SBUF b;
	HTTPRESP rs;
	char err[200];
	static char ans[12000], loc[5200];
	sb_init(&b);

	check(get("HTTP/1.1 200 OK\r\nContent-Length: 5\r\nX-RateLimit-Remaining: 59\r\n\r\nhello",
		  "http://api.test/x", 0, &b, &rs, err) && rs.status == 200 && b.len == 5 && !strcmp(b.s, "hello") &&
	      rs.rate_left == 59, "Content-Length, the rate limit");
	check(strstr(sent[0], "GET /x HTTP/1.1\r\nHost: api.test\r\n") && strstr(sent[0], "Accept: application/json\r\n") &&
	      strstr(sent[0], "User-Agent: EPlay/1.72 (Atari)\r\n"), "the request's lines");
	check(get("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"
		  "4\r\nWiki\r\n5;ext=1\r\npedia\r\n0\r\nTrailer: x\r\n\r\n", "http://api.test/", 0, &b, &rs, err) &&
	      b.len == 9 && !strcmp(b.s, "Wikipedia"), "chunks and their trailer");

	reset();
	script(0, "HTTP/1.1 302 Found\r\nLocation: /file\r\nContent-Length: 3\r\n\r\nxyz", -1);
	script(1, "HTTP/1.1 100 Continue\r\n\r\nHTTP/1.0 200 OK\r\nConnection: close\r\n\r\nthe file", -1);
	sb_reset(&b);
	/* (the kept line has the redirect's body read and nothing waiting:
	   taken again, it is the stand-in's next connection only when the
	   first closed: here the first has no more, so the GET fails on it and
	   is made once more on a new one) */
	check(http_get("http://api.test/asset", HTTP_OCTET, 0, 0, &b, 1 << 20, &rs, err, sizeof(err)) &&
	      rs.status == 200 && !strcmp(b.s, "the file"), "a redirect, a 1xx, the body to the line's close");
	check(strstr(sent[nconn - 1], "GET /file HTTP/1.1") && strstr(sent[nconn - 1], "Accept: application/octet-stream"),
	      "the redirect followed");

	memset(loc, 'a', sizeof(loc));
	memcpy(loc, "/file?sig=", 10);
	loc[3000] = 0;
	snprintf(ans, sizeof(ans), "HTTP/1.1 302 Found\r\nLocation: %s\r\nConnection: close\r\nContent-Length: 0\r\n\r\n", loc);
	reset();
	script(0, ans, -1);
	script(1, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok", -1);
	sb_reset(&b);
	check(http_get("http://api.test/asset", HTTP_OCTET, 0, 0, &b, 1 << 20, &rs, err, sizeof(err)) && !strcmp(b.s, "ok"),
	      "a redirect to an address of 3000 characters, whole");
	loc[3000] = 'a';
	loc[5100] = 0;
	snprintf(ans, sizeof(ans), "HTTP/1.1 302 Found\r\nLocation: %s\r\nContent-Length: 0\r\n\r\n", loc);
	check(!get(ans, "http://api.test/asset", HTTP_OCTET, &b, &rs, err) && strstr(err, "too long"),
	      "one too long refused, never cut short");

	{
		long h;
		snprintf(ans, sizeof(ans), "HTTP/1.1 200 OK\r\nContent-Encoding: gzip\r\nContent-Length: %ld\r\n\r\n",
			 (long)sizeof(hello_gz));
		h = (long)strlen(ans);
		memcpy(ans + h, hello_gz, sizeof(hello_gz));
		reset();
		script(0, ans, h + (long)sizeof(hello_gz));
		sb_reset(&b);
		check(http_get("http://api.test/gz", HTTP_GZIP, 0, 0, &b, 1 << 20, &rs, err, sizeof(err)) &&
		      b.len == 13 * 50 && !strncmp(b.s, "hello, Atari\n", 13) && strstr(sent[0], "Accept-Encoding: gzip"),
		      "gzip");
		reset();
		script(0, ans, h + (long)sizeof(hello_gz));
		sb_reset(&b);
		check(!http_get("http://api.test/gz", HTTP_GZIP, 0, 0, &b, 100, &rs, err, sizeof(err)) &&
		      !strcmp(err, "the answer is bigger than EPlay takes"), "gzip bigger than the caller takes");
	}

	check(!get("HTTP/1.1 200 OK\r\nContent-Length: 99999999999\r\n\r\n", "http://a.test/", 0, &b, &rs, err),
	      "a length too big");
	check(!get("HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\nshort", "http://a.test/", 0, &b, &rs, err),
	      "a body cut short");
	check(!get("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nfffffffff\r\n", "http://a.test/", 0, &b, &rs, err),
	      "a chunk too big");
	check(!get("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n3\r\nabcd\r\n0\r\n\r\n", "http://a.test/", 0, &b,
		   &rs, err), "a chunk longer than it said");
	check(!get("SSH-2.0-OpenSSH\r\n", "http://a.test/", 0, &b, &rs, err), "not HTTP");
	check(!get("HTTP/1.1 301 Moved\r\nLocation: ftp://x/\r\nContent-Length: 0\r\n\r\n", "http://a.test/", 0, &b, &rs,
		   err) && strstr(err, "EPlay can't fetch"), "a redirect to ftp");
	check(!get("", "http://user@a.test/", 0, &b, &rs, err) && !strcmp(err, "not an address EPlay can fetch"),
	      "user@host");
	check(!get("", "gopher://a.test/", 0, &b, &rs, err), "gopher");
	check(!get("", "http://a.test:99999/", 0, &b, &rs, err), "a port too big");

	/* a kept connection used again: its second answer comes only when asked */
	reset();
	script(0, "HTTP/1.1 200 OK\r\nContent-Length: 1\r\n\r\na\001HTTP/1.1 200 OK\r\nContent-Length: 1\r\n\r\nb", -1);
	sb_reset(&b);
	check(http_get("http://api.test/1", 0, 0, 0, &b, 100, &rs, err, sizeof(err)) && !strcmp(b.s, "a"), "the first");
	sb_reset(&b);
	check(http_get("http://api.test/2", 0, 0, 0, &b, 100, &rs, err, sizeof(err)) && !strcmp(b.s, "b") && nconn == 1,
	      "a kept connection used again");
	/* and one the server closed meanwhile: the request once more, on a new one */
	script(1, "HTTP/1.1 200 OK\r\nContent-Length: 1\r\n\r\nc", -1);
	sb_reset(&b);
	check(http_get("http://api.test/3", 0, 0, 0, &b, 100, &rs, err, sizeof(err)) && !strcmp(b.s, "c") && nconn == 2,
	      "one closed meanwhile: again on a new one");
	sb_free(&b);
}

/* ---- EPlay's ---- */
static int pieces, piece_bytes, stop_after;
static char got[4096];
static int on_piece(void *u, const char *p, long n)
{
	(void)u;
	if (piece_bytes + n < (long)sizeof(got))
		memcpy(got + piece_bytes, p, (size_t)n);
	pieces++;
	piece_bytes += (int)n;
	got[piece_bytes < (int)sizeof(got) ? piece_bytes : 0] = 0;
	return stop_after && piece_bytes >= stop_after ? HTTP_SINK_ENOUGH : 0;
}

static void t_eplay(void)
{
	SBUF b;
	HTTPRESP rs;
	HTTPREQ q;
	char err[200];
	static char big[60000], ans[70000];
	int i0;
	sb_init(&b);

	/* a POST with its body, the key to its host */
	reset();
	script(0, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{}", -1);
	memset(&q, 0, sizeof(q));
	q.url = "http://192.168.1.x:8096/Users/AuthenticateByName";
	q.auth = "MediaBrowser Client=\"EPlay\", Token=\"f00d\"";
	q.auth_host = "192.168.1.x";
	q.post = "{\"Username\":\"listener\",\"Pw\":\"secret\"}";
	check(http_request(&q, &b, 1000, &rs, err, sizeof(err)) && rs.status == 200 && !strcmp(b.s, "{}"),
	      "a POST answered");
	check(strstr(sent[0], "POST /Users/AuthenticateByName HTTP/1.1\r\nHost: 192.168.1.x:8096\r\n") &&
	      strstr(sent[0], "Content-Type: application/json\r\nContent-Length: 37\r\n\r\n{\"Username\"") &&
	      strstr(sent[0], "Authorization: MediaBrowser Client=\"EPlay\", Token=\"f00d\"\r\n"), "a POST's body and headers");

	/* a POST of bytes (post_len): NULs and all, sent as they are (EBackup's pieces) */
	{
		static char bin[3000];
		const char *hd;
		HTTPREQ qb;
		int i;
		for (i = 0; i < (int)sizeof(bin); i++)
			bin[i] = (char)(i * 7);		/* 0 and 255 among them */
		reset();
		script(0, "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nsafe\n", -1);
		memset(&qb, 0, sizeof(qb));
		qb.url = "http://192.168.1.x:8980/v1/put?a=Falcon&p=C%3A%5CX";
		qb.post = bin;
		qb.post_len = sizeof(bin);
		qb.ctype = "application/octet-stream";
		sb_reset(&b);
		check(http_request(&qb, &b, 1000, &rs, err, sizeof(err)) && rs.status == 200 && !strcmp(b.s, "safe\n"),
		      "a POST of bytes answered");
		hd = strstr(sent[0], "\r\n\r\n");
		check(strstr(sent[0], "Content-Type: application/octet-stream\r\nContent-Length: 3000\r\n") && hd &&
		      sentlen[0] == (hd + 4 - sent[0]) + (long)sizeof(bin) && !memcmp(hd + 4, bin, sizeof(bin)),
		      "a POST of bytes: its length, and every byte after the head");

		check(writes[0] == 1, "a POST of bytes, head and body under 4 KB: one write");
	}

	/* a piece of 16 KB: the head and the body's first bytes in one 4 KB write (not the head alone, which
	   waited for a delayed ACK under Nagle on every piece), the rest in 4 KB writes */
	{
		static char big[16384];
		const char *hd;
		HTTPREQ qb;
		int i;
		for (i = 0; i < (int)sizeof(big); i++)
			big[i] = (char)(i * 13 + 1);
		reset();
		script(0, "HTTP/1.1 200 OK\r\nContent-Length: 9\r\n\r\nat 16384\n", -1);
		memset(&qb, 0, sizeof(qb));
		qb.url = "http://192.168.1.x:8980/v1/put?a=Falcon&p=C%3A%5CBIG";
		qb.post = big;
		qb.post_len = sizeof(big);
		qb.ctype = "application/octet-stream";
		sb_reset(&b);
		check(http_request(&qb, &b, 1000, &rs, err, sizeof(err)) && rs.status == 200, "a 16 KB piece answered");
		hd = strstr(sent[0], "\r\n\r\n");
		check(hd && first_write[0] == CONN_PIECE && first_write[0] > hd + 4 - sent[0],
		      "a 16 KB piece: its head and its first bytes in one 4 KB write");
		check(hd && sentlen[0] == (hd + 4 - sent[0]) + (long)sizeof(big) && !memcmp(hd + 4, big, sizeof(big)),
		      "a 16 KB piece: every byte, in order");
		check(writes[0] == 5, "a 16 KB piece: 5 writes (16 KB and the head in 4 KB pieces)");
	}

	/* an upload's output buffer (STinG's: 4 KB held each 4 KB back for the receiver's delayed ACK): a GET on
	   the stack's own 4 KB, then a 16 KB piece to the same server on a connection opened again with 16 KB, then
	   a GET on that one, kept; a small POST asks nothing more */
	{
		static char big[16384];
		HTTPREQ qb, qg;
		memset(big, 'x', sizeof(big));	/* (no NUL: the stand-in counts the requests sent as text) */
		reset();
		script(0, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok", -1);
		script(1, "HTTP/1.1 200 OK\r\nContent-Length: 9\r\n\r\nat 16384\n\001HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok",
		       -1);
		memset(&qg, 0, sizeof(qg));
		qg.url = "http://192.168.1.x:8980/v1/manifest?a=Falcon";
		sb_reset(&b);
		check(http_request(&qg, &b, 1000, &rs, err, sizeof(err)) && rs.status == 200 && nconn == 1 &&
		      opened_buf[0] == 4096, "a GET: the stack's 4 KB output buffer");
		memset(&qb, 0, sizeof(qb));
		qb.url = "http://192.168.1.x:8980/v1/put?a=Falcon&p=C%3A%5CBIG";
		qb.post = big;
		qb.post_len = sizeof(big);
		qb.ctype = "application/octet-stream";
		sb_reset(&b);
		check(http_request(&qb, &b, 1000, &rs, err, sizeof(err)) && rs.status == 200 && nconn == 2 &&
		      opened_buf[1] == 16384 && net_sendbuf == 4096,
		      "an upload: a connection opened again with a 16 KB output buffer, the default as it was");
		sb_reset(&b);
		check(http_request(&qg, &b, 1000, &rs, err, sizeof(err)) && rs.status == 200 && nconn == 2,
		      "a GET after it: the 16 KB connection kept");
		reset();
		script(0, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok", -1);
		qb.post_len = 3000;
		sb_reset(&b);
		check(http_request(&qb, &b, 1000, &rs, err, sizeof(err)) && opened_buf[0] == 4096,
		      "a POST of under 4 KB: no more than the 4 KB");
		/* HTTP_UPLOAD: a GET that uploads follow opens with the upload's buffer, and the upload takes its
		   connection as it is, not opened again */
		reset();
		script(0, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok\001HTTP/1.1 200 OK\r\nContent-Length: 9\r\n\r\nat 16384\n",
		       -1);
		qg.flags = HTTP_UPLOAD;
		qb.post_len = sizeof(big);
		sb_reset(&b);
		check(http_request(&qg, &b, 1000, &rs, err, sizeof(err)) && rs.status == 200 && nconn == 1 &&
		      opened_buf[0] == 16384 && net_sendbuf == 4096,
		      "HTTP_UPLOAD: a GET opened with the 16 KB output buffer, the default as it was");
		sb_reset(&b);
		check(http_request(&qb, &b, 1000, &rs, err, sizeof(err)) && rs.status == 200 && nconn == 1,
		      "HTTP_UPLOAD: the upload after it on the same connection, none opened again");
		qg.flags = 0;
	}

	/* pipelining (http_send, http_recv): two pieces sent before either answer is read, the answers read in
	   order, one connection; an ordinary request meanwhile takes another; a connection lost with two pending:
	   both answers fail, and the next send opens a new one */
	{
		static char p1[6000], p2[6000];
		HTTPREQ a1, a2, g;
		SBUF b2;
		memset(p1, '1', sizeof(p1));
		memset(p2, '2', sizeof(p2));
		reset();
		script(0, "HTTP/1.1 200 OK\r\nContent-Length: 8\r\n\r\nat 6000\n"
			  "HTTP/1.1 200 OK\r\nContent-Length: 9\r\n\r\nat 12000\n", -1);
		script(1, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok", -1);
		memset(&a1, 0, sizeof(a1));
		a1.url = "http://192.168.1.x:8980/v1/put?a=Falcon&off=0";
		a1.post = p1;
		a1.post_len = sizeof(p1);
		a1.ctype = "application/octet-stream";
		a2 = a1;
		a2.url = "http://192.168.1.x:8980/v1/put?a=Falcon&off=6000";
		a2.post = p2;
		check(http_send(&a1, err, sizeof(err)) && http_send(&a2, err, sizeof(err)) && nconn == 1 &&
		      requests(0) == 2, "pipelining: two pieces sent, one connection, before any answer is read");
		memset(&g, 0, sizeof(g));
		g.url = "http://192.168.1.x:8980/v1/manifest?a=Falcon";
		sb_reset(&b);
		check(http_request(&g, &b, 1000, &rs, err, sizeof(err)) && nconn == 2 && !strcmp(b.s, "ok"),
		      "pipelining: an ordinary request meanwhile on a connection of its own");
		sb_reset(&b);
		sb_init(&b2);
		check(http_recv(&a1, &b, 1000, &rs, err, sizeof(err)) && rs.status == 200 && !strcmp(b.s, "at 6000\n") &&
		      http_recv(&a2, &b2, 1000, &rs, err, sizeof(err)) && b2.s && !strcmp(b2.s, "at 12000\n"),
		      "pipelining: the answers read in the order sent");
		check(!memcmp(strstr(sent[0], "\r\n\r\n") + 4, p1, sizeof(p1)) &&
		      strstr(sent[0], "off=6000 HTTP/1.1") != 0, "pipelining: both pieces whole, in order");
		sb_free(&b2);
		/* lost: the server closes after the first answer */
		reset();
		script(0, "HTTP/1.1 200 OK\r\nContent-Length: 8\r\n\r\nat 6000\n", -1);
		script(1, "HTTP/1.1 200 OK\r\nContent-Length: 8\r\n\r\nat 6000\n", -1);
		sb_reset(&b);
		check(http_send(&a1, err, sizeof(err)) && http_send(&a2, err, sizeof(err)) &&
		      http_recv(&a1, &b, 1000, &rs, err, sizeof(err)) && !http_recv(&a2, &b, 1000, &rs, err, sizeof(err)),
		      "pipelining: the line gone after one answer, the other's read fails");
		check(http_send(&a2, err, sizeof(err)) && nconn == 2, "pipelining: sent again, on a new connection");
		/* an app that pipelines asks for a piece's whole: up to 32000 */
		reset();
		script(0, "HTTP/1.1 200 OK\r\nContent-Length: 8\r\n\r\nat 6000\n", -1);
		http_upload_buf = 32000;
		check(http_send(&a1, err, sizeof(err)) && opened_buf[0] == 32000 && net_sendbuf == 4096,
		      "pipelining: http_upload_buf's 32000 asked, the default as it was");
		http_upload_buf = 16384;
		/* a body in parts (post_now, http_send_more): the head and 1000 bytes now, the rest after; a send or a read
		   meanwhile refused; more than is left drops the line; post_now in an ordinary request is never read */
		reset();
		script(0, "HTTP/1.1 200 OK\r\nContent-Length: 8\r\n\r\nat 6000\n", -1);
		script(1, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok", -1);
		a1.post_now = 1000;
		sb_reset(&b);
		check(http_send(&a1, err, sizeof(err)) && !http_send(&a2, err, sizeof(err)) &&
		      !http_recv(&a1, &b, 1000, &rs, err, sizeof(err)),
		      "parts: the head and 1000 bytes sent; another send and the answer refused till the body is all sent");
		check(http_send_more(&a1, p1 + 1000, 3000, err, sizeof(err)) &&
		      http_send_more(&a1, p1 + 4000, 2000, err, sizeof(err)) &&
		      http_recv(&a1, &b, 1000, &rs, err, sizeof(err)) && !strcmp(b.s, "at 6000\n") &&
		      !memcmp(strstr(sent[0], "\r\n\r\n") + 4, p1, sizeof(p1)),
		      "parts: the rest in two calls, the body whole, its answer read");
		g.post = p2;
		g.post_len = 6000;
		g.post_now = 5;			/* not cleared: never read outside http_send */
		sb_reset(&b);
		check(http_request(&g, &b, 1000, &rs, err, sizeof(err)) && !strcmp(b.s, "ok") &&
		      !memcmp(strstr(sent[1], "\r\n\r\n") + 4, p2, sizeof(p2)),
		      "parts: post_now in an ordinary request ignored, its body whole");
		reset();
		script(0, "HTTP/1.1 200 OK\r\nContent-Length: 8\r\n\r\nat 6000\n", -1);
		check(http_send(&a1, err, sizeof(err)) && !http_send_more(&a1, p1, 6000, err, sizeof(err)) &&
		      !http_send_more(&a1, p1 + 1000, 10, err, sizeof(err)),
		      "parts: more than is left refused, the line dropped");
		/* A whole, B in parts: A's answer read while B's body is still being sent; B's refused till it ends */
		reset();
		script(0, "HTTP/1.1 200 OK\r\nContent-Length: 8\r\n\r\nat 6000\n"
			  "HTTP/1.1 200 OK\r\nContent-Length: 9\r\n\r\nat 12000\n", -1);
		a1.post_now = 0;
		a2.post_now = 2000;
		sb_reset(&b);
		check(http_send(&a1, err, sizeof(err)) && http_send(&a2, err, sizeof(err)) &&
		      http_recv(&a1, &b, 1000, &rs, err, sizeof(err)) && !strcmp(b.s, "at 6000\n"),
		      "parts: an earlier request's answer read while the next one's body is still being sent");
		sb_reset(&b);
		check(!http_recv(&a2, &b, 1000, &rs, err, sizeof(err)) &&
		      http_send_more(&a2, p2 + 2000, 4000, err, sizeof(err)) &&
		      http_recv(&a2, &b, 1000, &rs, err, sizeof(err)) && !strcmp(b.s, "at 12000\n"),
		      "parts: its own answer refused till its body ends, then read");
		a2.post_now = 0;
	}

	/* a POST redirected: 302 a GET, without the key on another host */
	reset();
	script(0, "HTTP/1.1 302 Found\r\nLocation: http://other.test/x\r\nContent-Length: 0\r\n\r\n", -1);
	script(1, "HTTP/1.1 200 OK\r\nContent-Length: 1\r\n\r\nz", -1);
	sb_reset(&b);
	check(http_request(&q, &b, 1000, &rs, err, sizeof(err)) && !strcmp(b.s, "z"), "a POST redirected");
	check(!strncmp(sent[1], "GET /x HTTP/1.1", 15) && !strstr(sent[1], "Authorization") && !strstr(sent[1], "secret"),
	      "302: a GET, no key, no body, on the other host");
	reset();
	script(0, "HTTP/1.1 307 Temporary\r\nLocation: /again\r\nConnection: close\r\nContent-Length: 0\r\n\r\n", -1);
	script(1, "HTTP/1.1 204 No Content\r\n\r\n", -1);
	sb_reset(&b);
	check(http_request(&q, &b, 1000, &rs, err, sizeof(err)) && rs.status == 204 &&
	      !strncmp(sent[1], "POST /again HTTP/1.1", 20) && strstr(sent[1], "secret") && !strstr(sent[1], "Authorization"),
	      "307: the POST again, its body, the key not past a redirect even to its host");

	/* Accept any, a sink in pieces */
	for (i0 = 0; i0 < (int)sizeof(big) - 1; i0++)
		big[i0] = (char)('a' + i0 % 26);
	big[sizeof(big) - 1] = 0;
	snprintf(ans, sizeof(ans), "HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n%s", (int)strlen(big), big);
	reset();
	script(0, ans, -1);
	sb_reset(&b);
	pieces = piece_bytes = stop_after = 0;
	http_sink(on_piece, 0);
	check(http_get("http://feed.test/rss", HTTP_ANY, 0, 0, &b, 1L << 20, &rs, err, sizeof(err)) &&
	      piece_bytes == (int)strlen(big) && pieces >= 3 && b.len == 0, "a document to the sink in pieces");
	check(strstr(sent[0], "Accept: */*") != 0, "Accept any");
	reset();
	script(0, ans, -1);
	pieces = piece_bytes = 0;
	stop_after = 1;
	check(http_get("http://feed.test/rss", HTTP_ANY, 0, 0, &b, 1L << 20, &rs, err, sizeof(err)) && pieces == 1 &&
	      fed[0] < (long)strlen(ans) && b.len == 0, "the reader has enough: done, the rest not read, nothing left over");
	script(1, "HTTP/1.1 200 OK\r\nContent-Length: 1\r\n\r\nq", -1);
	pieces = piece_bytes = stop_after = 0;
	i0 = http_get("http://feed.test/rss", HTTP_ANY, 0, 0, &b, 1L << 20, &rs, err, sizeof(err));
	check(i0 && nconn == 2 &&
	      !strcmp(got, "q"), "its connection closed: the next on a new one");
	http_sink(0, 0);

	/* the idle hook while a request waits */
	idles = 0;
	reset();
	script(0, ans, -1);
	sb_reset(&b);
	http_get("http://feed.test/rss", HTTP_ANY, 0, 0, &b, 1L << 20, &rs, err, sizeof(err));
	check(idles > 10 && b.len == (long)strlen(big), "the idle hook called as the answer comes");
	sb_free(&b);
}

/* ---- EVideo's: a part of a document (an MP4 read where it plays) ---- */
static int ranged(const char *answer, long from, long to, int flags, SBUF *b, HTTPRESP *rs, char *err)
{
	HTTPREQ q;
	reset();
	script(0, answer, -1);
	sb_reset(b);
	memset(&q, 0, sizeof(q));
	q.url = "http://media.test/film.mp4";
	q.flags = flags;
	q.range_from = from;
	q.range_to = to;
	return http_request(&q, b, 1 << 20, rs, err, 200);
}

static void t_evideo(void)
{
	SBUF b;
	HTTPRESP rs;
	char err[200];
	HTTPREQ q;
	sb_init(&b);

	check(ranged("HTTP/1.1 206 Partial Content\r\nContent-Range: bytes 1000-1004/123456\r\nContent-Length: 5\r\n\r\nmoov!",
		     1000, 1004, HTTP_ANY | HTTP_GZIP, &b, &rs, err) && rs.status == 206 && rs.ranged &&
	      rs.range_first == 1000 && rs.range_last == 1004 && rs.range_total == 123456 && !strcmp(b.s, "moov!"),
	      "a part: 206, its Content-Range read");
	check(strstr(sent[0], "Range: bytes=1000-1004\r\n") && !strstr(sent[0], "Accept-Encoding"),
	      "Range: asked, never packed");
	check(ranged("HTTP/1.1 206 Partial Content\r\nContent-Range: bytes 4096-4099/*\r\nContent-Length: 4\r\n\r\nmdat",
		     4096, -1, HTTP_ANY, &b, &rs, err) && rs.ranged && rs.range_total == -1 && !strcmp(b.s, "mdat") &&
	      strstr(sent[0], "Range: bytes=4096-\r\n"), "to the end: bytes=N-, a length not known");
	check(ranged("HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\n0123456789", 4, 7, HTTP_ANY, &b, &rs, err) &&
	      rs.status == 200 && !rs.ranged && b.len == 10, "a 200 to a part: the whole, and no ranges said");
	check(ranged("HTTP/1.1 206 Partial Content\r\nContent-Range: bytes 0-4/100\r\nContent-Length: 5\r\n\r\nftyp!",
		     50, 54, HTTP_ANY, &b, &rs, err) == 0 && strstr(err, "another part"), "a 206 from elsewhere refused");
	check(ranged("HTTP/1.1 206 Partial Content\r\nContent-Range: bytes 50-99/100\r\nContent-Length: 50\r\n\r\n"
		     "01234567890123456789012345678901234567890123456789", 50, 59, HTTP_ANY, &b, &rs, err) == 0,
	      "a 206 longer than asked refused");
	check(ranged("HTTP/1.1 206 Partial Content\r\nContent-Range: bytes 50-54/100\r\nContent-Length: 4\r\n\r\nabcd",
		     50, 54, HTTP_ANY, &b, &rs, err) == 0, "a 206 whose length isn't its range's refused");
	check(ranged("HTTP/1.1 206 Partial Content\r\nContent-Range: lines 1-2/3\r\nContent-Length: 2\r\n\r\nab",
		     1, 2, HTTP_ANY, &b, &rs, err) == 0, "a Content-Range that isn't one refused");
	check(get("HTTP/1.1 206 Partial Content\r\nContent-Range: bytes 0-1/9\r\nContent-Length: 2\r\n\r\nab",
		  "http://media.test/x", HTTP_ANY, &b, &rs, err) == 0, "a 206 to a request for the whole refused");
	check(!strstr(sent[0], "Range:"), "no Range: when none is asked");
	check(ranged("HTTP/1.1 416 Range Not Satisfiable\r\nContent-Range: bytes */123456\r\nContent-Length: 0\r\n\r\n",
		     200000, -1, HTTP_ANY, &b, &rs, err) && rs.status == 416 && !rs.ranged && rs.range_total == 123456,
	      "past the end: 416, the length said");
	check(ranged("HTTP/1.1 206 Partial Content\r\nContent-Range: bytes 0-3/77\r\nContent-Length: 4\r\n\r\nftyp",
		     0, -1, HTTP_ANY, &b, &rs, err) == 1 && strstr(sent[0], "Range: bytes=0-\r\n") && rs.range_total == 77,
	      "0 to -1: the whole asked as a part, the length learnt");

	reset();
	script(0, "HTTP/1.1 302 Found\r\nLocation: http://cdn.test/f.mp4\r\nConnection: close\r\nContent-Length: 0\r\n\r\n", -1);
	script(1, "HTTP/1.1 206 Partial Content\r\nContent-Range: bytes 10-12/50\r\nContent-Length: 3\r\n\r\nxyz", -1);
	sb_reset(&b);
	memset(&q, 0, sizeof(q));
	q.url = "http://media.test/f.mp4";
	q.flags = HTTP_ANY;
	q.range_from = 10;
	q.range_to = 12;
	check(http_request(&q, &b, 1 << 20, &rs, err, sizeof(err)) && rs.ranged && !strcmp(b.s, "xyz") &&
	      strstr(sent[1], "Range: bytes=10-12\r\n"), "the range kept past a redirect");
	sb_free(&b);
}

int main(void)
{
	str_copy(http_user_agent, "EPlay/1.72 (Atari)", sizeof(http_user_agent));
	t_eupdate();
	t_eplay();
	t_evideo();
	http_close_all();
	printf(fails ? "FAILED\n" : "all passed\n");
	return fails != 0;
}
