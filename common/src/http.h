/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * http.h - the family's HTTP/1.1 client, on common's connections (conn.c)
 * and TLS (tls.c). From EUpdate's (its base: redirects, chunked answers,
 * gzip, two connections kept open between requests, as a handshake costs
 * a Falcon a second or more; a key sent only to its own host and never on
 * past a redirect; the Gateway's proxy form) with EPlay's library's
 * (POST with a body, for a media server's sign-in and reports; a document
 * handed on in pieces as it comes, which the reader may stop when it has
 * enough). Every wait in it is conn.c's, which calls pf_idle: an app that
 * plays keeps its sound fed there.
 */
#ifndef AERA_HTTP_H
#define AERA_HTTP_H

#include "util.h"

/* flags */
#define HTTP_GZIP  1	/* ask for the answer packed (an API's JSON) */
#define HTTP_OCTET 2	/* Accept: application/octet-stream (a release's file) */
#define HTTP_ANY   4	/* Accept: any (a podcast's feed, a picture); neither: application/json */
#define HTTP_UPLOAD 8	/* uploads follow on this connection: a new one is opened with http_upload_buf's output buffer, as a
			   big POST's, so the first upload after this request doesn't open it again (EBackup's manifest and begin) */

typedef struct {
	int status;		/* 200, 404 ... */
	long rate_left;		/* X-RateLimit-Remaining, -1 when not said */
	/* a ranged request's answer: 1 when the server sent the range asked
	   for (206, its Content-Range checked against it); 0 when it sent the
	   whole document (a 200: the server keeps no ranges) */
	int ranged;
	/* Content-Range's: the bytes sent, first and last, and the document's
	   whole length (-1 each when not said; a 416's "bytes * /n" gives the
	   length alone) */
	long range_first, range_last, range_total;
} HTTPRESP;

typedef struct {
	const char *url;	/* http: or https: */
	int flags;		/* HTTP_* */
	/* the value of an Authorization header, sent to auth_host only, and
	   not on to where a redirect leads; or 0 */
	const char *auth, *auth_host;
	/* a POST's body (0: a GET), sent as ctype (0: application/json); a
	   redirect after it is followed with a GET, but for 307 and 308 */
	const char *post;
	const char *ctype;
	/* the most a wait for the server may take, ms (0: conn.c's 60 s; a
	   media library's 15 s, its server on the LAN) */
	long timeout_ms;
	/* a part of the document (a video's MP4, read where it is played):
	   the bytes range_from to range_to, both counted; range_to -1: to its
	   end. Both 0: the whole of it (so bytes 0 to 0 alone can't be asked;
	   0 to -1 asks for all of it as a range, to learn whether the server
	   keeps ranges and the length). Asked in a GET with Range:, kept
	   across redirects, never packed (no Accept-Encoding with it) */
	long range_from, range_to;
	/* the POST body's length: 0, strlen(post) (a text, as before); else
	   that many bytes, sent as they are, NULs and all (EBackup's pieces of
	   a file, application/octet-stream) */
	long post_len;
	/* http_send only (read nowhere else): of post_len's bytes, how many post holds now (0: all of them); the rest
	   follows with http_send_more on the same connection, as the caller has them (EBackup's file sent whole) */
	long post_now;
} HTTPREQ;

/* the request, its answer's body appended to body, unpacked, at most max
   bytes. 1: an answer came (rs->status says which); 0: none, err says
   why ("stopped" after conn_stop) */
int  http_request(const HTTPREQ *q, SBUF *body, long max, HTTPRESP *rs, char *err, int errlen);
/* a GET: http_request with url, flags, auth and auth_host alone */
int  http_get(const char *url, int flags, const char *auth, const char *auth_host,
	      SBUF *body, long max, HTTPRESP *rs, char *err, int errlen);
void http_close_all(void);	/* close the kept connections */
/* pipelining on the kept connection to a server: http_send hands a request to the network and returns (1 sent);
   http_recv reads the oldest answer not yet read, in the order sent (1 when it came). For a server that answers
   what it is asked, as the Gateway's services: no redirect is followed, no retry made, no auth sent. A failure
   drops the connection and every answer pending on it; the caller sends them again. An ordinary request never
   takes a connection with answers pending (EBackup's pieces, one sent while the last one's answer comes) */
int  http_send(const HTTPREQ *q, char *err, int errlen);
/* an upload's output buffer (STinG's; a POST of bytes over one write): 16 KB, up to 32000. With two pieces in
   flight a piece's whole fits: the next is read while the stack sends this one */
extern long http_upload_buf;
int  http_recv(const HTTPREQ *q, SBUF *body, long max, HTTPRESP *rs, char *err, int errlen);
/* the next n bytes of the body http_send began with post_now short of post_len (q: its server); 1 when they went.
   Its answer is read with http_recv once the body's last byte went (http_recv refuses it before; an earlier request's
   answer is read meanwhile); http_send to that
   server meanwhile is refused. More than is left, or a failure, drops the connection */
int  http_send_more(const HTTPREQ *q, const char *p, long n, char *err, int errlen);
/* the bodies of 2xx answers to fn as they come, in pieces of up to 16 KB
   (HTTP_SINK_PIECE), not kept in body (a download to the disk, a feed
   read as it comes), until http_sink(0, 0). fn gives 0 to go on,
   HTTP_SINK_ENOUGH to stop with the request done (the reader has what it
   wants: the connection is closed), anything else to stop with "can't be
   written" */
#define HTTP_SINK_ENOUGH 2
#define HTTP_SINK_PIECE 16384L
void http_sink(int (*fn)(void *u, const char *p, long n), void *u);

/* through the Gateway (an Atari without a Direct connection, the
   guidelines 7.3): its address, "" for none, and its service's port. Set,
   every request goes to it in plain HTTP in proxy form ("GET
   https://api.github.com/... HTTP/1.1"), and it makes the HTTPS request */
extern char http_gate[64];
extern unsigned short http_gate_port;

/* how the app names itself to servers ("EPlay/1.72 (Atari)"; GitHub
   wants one); its name, up to the '/', is the app's in what err says */
extern char http_user_agent[48];
/* told as the body comes: bytes so far, and how many there will be (-1
   when the server didn't say); or 0 */
extern void (*http_progress)(long got, long total);

#endif
