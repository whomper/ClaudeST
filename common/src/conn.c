/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * conn.c - buffered TCP connection on top of plat.h's net_*, with TLS
 * when Falcon mode talks to the server itself: EMail's cipher retries
 * (ChaCha20 alone first, then every cipher; RSA certificates first, then
 * ECDSA), ECal's handshake timing in the log, EFTP's Stop and raw reads.
 */
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include "plat.h"
#include "conn.h"
#include "tls.h"

char conn_logfile[200];
char conn_cacert[200];
int conn_tls_retry;

/* servers that only have ECDSA certificates, and servers that refused
   ChaCha20 alone: later connections offer that at once. Kept across
   sessions in conn_hosts_path, or beside SIGS.DAT (hosts_path; a line
   "ecdsa HOST" or "aes HOST" each, read at the first handshake, written
   only when a host is added): without it every session's first
   connection to such a host was refused twice before the hello that
   works, 2.0 s on atari-home.de on a stock Falcon (EWeb, 14 Nov 2026) */
#define NHOSTS 32
char conn_hosts_path[200];
/* taken at the first handshake, not in BSS: 4 KB a 68000 program that
   never does TLS kept for nothing (EContact on a 1 MB ST lost 6 of its
   350 contacts at first boot to them, 17 Nov 2026); 0 if memory was short */
static char (*ecdsa_hosts)[64], (*aes_hosts)[64];
static int next_ecdsa, next_aes, hosts_read;

static int listed(char (*list)[64], const char *host)
{
	int i;
	if (!list)
		return 0;
	for (i = 0; i < NHOSTS; i++)
		if (!strcmp(list[i], host))
			return 1;
	return 0;
}

static int add_host(char (*list)[64], int *next, const char *host)
{
	if (!list || !host[0] || listed(list, host))
		return 0;
	str_copy(list[*next], host, 64);
	*next = (*next + 1) % NHOSTS;
	return 1;
}

#define HOSTS_MAX (2L * NHOSTS * 72)	/* the file at its longest */

/* conn_hosts_path, or else tlshosts.dat in SIGS.DAT's folder, where every
   program with TLS keeps what TLS learns: no program has to name it (a
   line added to EWeb's main.c moved what it links after and cost its
   page rows 10-15 ms on a stock Falcon, 14 Nov 2026); "" if neither */
static const char *hosts_path(void)
{
	static char p[200];
	const char *s;
	long n;
	if (conn_hosts_path[0])
		return conn_hosts_path;
	if (!p[0] && tls_sigs_path[0]) {
		for (s = tls_sigs_path + strlen(tls_sigs_path); s > tls_sigs_path && s[-1] != '\\' && s[-1] != '/'; s--)
			;
		n = (long)(s - tls_sigs_path);
		if (n + 13 < (long)sizeof(p)) {
			memcpy(p, tls_sigs_path, (size_t)n);
			strcpy(p + n, "tlshosts.dat");
		}
	}
	return p;
}

/* through pf_open/pf_read/pf_write only, which every program's plat has */
static void hosts_read_once(void)
{
	char *f, *p, *e;
	long len = 0, got;
	int h;
	if (hosts_read)
		return;
	hosts_read = 1;
	if ((ecdsa_hosts = calloc(2 * NHOSTS, 64)) != 0)
		aes_hosts = ecdsa_hosts + NHOSTS;
	if (!hosts_path()[0] || (h = pf_open(hosts_path(), PF_READ)) < 0)
		return;
	f = malloc(HOSTS_MAX + 1);
	while (f && len < HOSTS_MAX && (got = pf_read(h, f + len, HOSTS_MAX - len)) > 0)
		len += got;
	pf_close(h);
	if (!f)
		return;
	for (p = f; p < f + len; p = e + 1) {
		e = memchr(p, '\n', (size_t)(f + len - p));
		if (!e)
			e = f + len;
		*e = 0;
		if (e > p && e[-1] == '\r')
			e[-1] = 0;
		if (!strncmp(p, "ecdsa ", 6))
			add_host(ecdsa_hosts, &next_ecdsa, p + 6);
		else if (!strncmp(p, "aes ", 4))
			add_host(aes_hosts, &next_aes, p + 4);
	}
	free(f);
}

static void hosts_save(void)
{
	char *b, *q;
	int i, h;
	if (!ecdsa_hosts || !hosts_path()[0] || !(b = malloc(HOSTS_MAX + 1)))
		return;
	q = b;
	for (i = 0; i < NHOSTS; i++) {
		if (ecdsa_hosts[i][0])
			q += sprintf(q, "ecdsa %s\n", ecdsa_hosts[i]);
		if (aes_hosts[i][0])
			q += sprintf(q, "aes %s\n", aes_hosts[i]);
	}
	if ((h = pf_open(hosts_path(), PF_WRITE)) >= 0) {
		pf_write(h, b, q - b);
		pf_close(h);
	}
	free(b);
}

static void note_host(char (*list)[64], int *next, const char *host)
{
	if (add_host(list, next, host))
		hosts_save();
}

static int log_hold;
static void log_out(void);
/* a step of a handshake; or a time after it, written with the next
   milestone (" .. "): written out at once, it would add the disk's time */
static void log_tls_step(const char *msg)
{
	conn_log("TLS", log_hold ? " -- " : " .. ", msg, strlen(msg));
}

/* what TLS reads from the disk (TLS.OVL, the root certificates, the
   seed, SIGS.DAT), once a session: done before a connection is opened,
   as a server waiting for the hello hangs up (seconds on a real Atari
   disk: demozoo.org, Cloudflare's, on a stock Falcon, 26 Oct 2026); and
   with TLS.OVL in, the first hello knows what the DSP does fast */
static int tls_ready(const char *name, char *err, int errlen)
{
	char msg[80];
	unsigned long t0;
	int n;
	if (tls_anchor_count())
		return 1;
	t0 = pf_ms();
	n = tls_load_anchors(conn_cacert, err, errlen);
	if (!n) {
		conn_log(name, " !! ", err, strlen(err));
		return 0;
	}
	snprintf(msg, sizeof(msg), "%d root certificates read in %lu ms", n, pf_ms() - t0);
	conn_log("TLS", " -- ", msg, strlen(msg));
	return 1;
}

/* TLS on the open socket of c; host names the server for its
   certificate and for the session kept to resume */
static int handshake(CONN *c, const char *host, char *err, int errlen)
{
	TLS *t;
	int retry = 0;
	char msg[200];
	unsigned long t0;
	conn_tls_retry = 0;
	if (!tls_ready(c->name, err, errlen))
		return 0;
	hosts_read_once();
	t0 = pf_ms();
	/* RSA certificates first, as the DSP checks them fast, even where it
	   does the elliptic curves too: a stock Falcon's DSP took 5.5 s for
	   GitHub's ECDSA P-256 signature and the handshake 10.8 s, past the
	   10 to 11 s GitHub waits, so every connection failed (an
	   EUPDATE.LOG, 1 Nov 2026; the RSA-2048 signature is some 0.1 to 0.5 s
	   there). ECDSA only for a host that refused RSA (ecdsa_hosts) */
	t = tls_start(c->h, host, (listed(ecdsa_hosts, host) ? 0 : TLS_RSA_ONLY) |
		      (listed(aes_hosts, host) ? 0 : TLS_CHACHA_ONLY), &retry, err, errlen);
	c->tls_ms = pf_ms() - t0;
	if (!t) {
		if (retry == TLS_RETRY_68030) {
			conn_log(c->name, " !! ", err, strlen(err));
			conn_log(c->name, " -- ", "the DSP gave a wrong result: again on the 68030",
				 strlen("the DSP gave a wrong result: again on the 68030"));
			conn_tls_retry = 1;
		} else if (retry == TLS_RETRY_ANY_CIPHER) {
			conn_log(c->name, " -- ", "no ChaCha20 here: again with every cipher", 41);
			note_host(aes_hosts, &next_aes, host);
			conn_tls_retry = 1;
		} else {
			conn_log(c->name, " !! ", err, strlen(err));
			if (retry) {
				note_host(ecdsa_hosts, &next_ecdsa, host);
				conn_tls_retry = 1;
			}
		}
		return 0;
	}
	c->tls = t;
	snprintf(msg, sizeof(msg), "secure: %s (%lu ms)", tls_describe(t), c->tls_ms);
	conn_log(c->name, " -- ", msg, strlen(msg));
	return 1;
}

/* the handshake's lines stay in the log's buffer until it ends: written
   out one at a time, they cost about half a second each on an Atari disk,
   and the times in them would be the disk's */
static void conn_turn(void);

static int start_tls(CONN *c, const char *host, char *err, int errlen)
{
	int ok;
	conn_turn();	/* the connect and the handshake's start were one
			   stretch (EUpdate, 26 Oct 2026) */
	log_hold = 1;
	tls_log = log_tls_step;
	ok = handshake(c, host, err, errlen);
	log_hold = 0;
	log_out();	/* (on the disk's handle; closed at the next idle: not here,
			   inside the server's wait for the request) */
	return ok;
}

int conn_starttls(CONN *c, const char *host, char *err, int errlen)
{
	return start_tls(c, host, err, errlen);
}

const char *conn_security(CONN *c)
{
	return c && c->tls ? tls_describe(c->tls) : "";
}

long conn_bytes, conn_bytes_out;
int conn_stop;
void (*conn_tick)(void);
void (*conn_phase)(int phase, long bytes);

/* the log is written in blocks: opening the file for every line made a
   big download crawl on an Atari disk. Milestones (" -- ", " !! ")
   write it out at once, so a crash loses little; but not those of a TLS
   handshake (start_tls) */
/* The buffer is taken from the heap at the first line logged and given
   back when the log is switched off (conn_logfile empty): an app that
   logs nothing carries no 4 KB of BSS (EMail, 7 Nov 2026: translation
   needed those 4 KB on a 1 MB ST). Where the heap has no 4 KB the lines
   are written out one at a time, as the unbuffered log always was. */
#define LOG_SMALL 4096
/* the buffer's size: an app short of heap (an accessory on a 1 MB ST,
   whose first boot has a few KB to spare: EContact 10 Nov 2026, 8 of 350
   contacts left out) sets it to 1024 before it logs; the log is then
   written in smaller pieces, not lost */
long conn_log_small = LOG_SMALL;
static char *logbuf;
static int loglen, logcap, job_hold, logbig;

/* a job's milestones (" -- ") stay in the buffer too until it ends (the
   guidelines, 6.5: a sync that wrote each one opened the log 30 times),
   in conn_log_hold_bytes (16 KB) while it is held when the memory is
   there (a sync's headers fill 4 KB fast); errors (" !! ") are still
   written out at once. An app short of heap (an accessory on a 1 MB ST)
   sets it to 0 and keeps the 4 KB buffer */
long conn_log_hold_bytes = 16384;

/* STinG's output buffer for each connection (net_tos.c): what may be in
   flight unacknowledged. 4 KB caps an upload at about 40 KB/s on a LAN
   (EFTP measured 34 KB/s); an app sending bulk raises it before it
   connects */
long net_sendbuf = 4096;
long net_sendbuf_got;

void conn_log_hold(int on)
{
	/* (kept for the apps that call it; conn_log writes each line at
	   once now, so nothing is held: the big buffer is never taken) */
	if (0 && on && !job_hold && conn_logfile[0] && !logbig &&
	    conn_log_hold_bytes > conn_log_small) {
		char *b = malloc(conn_log_hold_bytes);
		if (b) {
			if (logbuf) {
				memcpy(b, logbuf, loglen);
				free(logbuf);
			}
			logbuf = b;
			logcap = (int)conn_log_hold_bytes;
			logbig = 1;
		}
	}
	job_hold = on;
	if (!on) {
		conn_log_flush();
		if (logbig) {
			free(logbuf);
			logbuf = 0;
			logcap = 0;
			logbig = 0;
		}
	}
}

/* The log's size is capped (guidelines 6.5, 7.3): EMAIL.LOG and the others
   were appended to across runs without end. A write that would take the
   file over conn_log_max (256 KB) moves it to NAME.OLD, replacing an older
   NAME.OLD, and starts a new NAME.LOG: the last 256 to 512 KB are always
   there. The size comes from the handle that is open for the write anyway
   (conn_log_size, which an app sets to its pf_handle_size: one Fseek, no
   look at the folder); without the hook the file is looked at once a run
   (pf_size) and the bytes written are counted from there. A flush is one
   open; a roll-over is a second. */
#ifndef LOG_MAX
#define LOG_MAX (256L * 1024)
#endif
long conn_log_max = LOG_MAX;
long (*conn_log_size)(int h);
static long log_known = -1;
static unsigned long log_known_for;	/* a sum of the name the size is for */

/* "C:\APP\EMAIL.LOG" -> "C:\APP\EMAIL.OLD" (a dot in a folder's name is not
   an extension) */
static void log_old_name(char *old)
{
	size_t i, n = strlen(conn_logfile), dot = n;
	for (i = 0; i < n; i++) {
		char c = conn_logfile[i];
		if (c == '.')
			dot = i;
		else if (c == PF_SEP || c == '/' || c == '\\')
			dot = n;
	}
	memcpy(old, conn_logfile, dot);
	/* the log's own case (6.6: apps write lowercase names): "ecal.log" -> "ecal.old" */
	strcpy(old + dot, dot + 1 < n && conn_logfile[dot + 1] >= 'a' && conn_logfile[dot + 1] <= 'z' ? ".old" : ".OLD");
}

/* The log is kept open between lines (decided 17 Nov 2026: the middle
   way): each line a write to the open file, about 1.4 ms on an
   accelerated Falcon's IDE, where the close after it (GEMDOS writing the FAT and the
   directory) was 140 ms of every line's 143 (common/tests/slowdisk), and
   30 lines of a TLS connect ate laut.fm's 5 s wait for the request. The
   file is closed, so the disk has what was written, at most a second
   after a line, in the event wait (conn_log_idle, from gem.c), never
   inside a TLS handshake; at once before a connection (open_plain), at an
   error (" !! "), at a crash's report, at conn_log_flush (an app's own
   sync points: a save, the quit) and at appl_exit. A freeze loses at most
   the last second's lines, none from before a connection */
static int log_h = -1;
static int log_dirty;
static unsigned long log_closed_at;
static unsigned long log_h_for;	/* a sum of the name the open file is for */

static unsigned long name_sum(void)
{
	unsigned long sum = 1;
	const char *p;
	for (p = conn_logfile; *p; p++)
		sum = sum * 31 + (unsigned char)*p;
	return sum;
}

static void log_close(void)
{
	if (log_h >= 0) {
		pf_close(log_h);
		log_h = -1;
	}
	log_dirty = 0;
	log_closed_at = pf_ms();
}

static void log_write(const char *s, long n)
{
	long size = 0;
	if (!conn_logfile[0] || n <= 0)
		return;
	if (log_h >= 0 && name_sum() != log_h_for)
		log_close();	/* (the app named another file: this one finished) */
	if (log_h < 0 && conn_log_max > 0 && !conn_log_size) {
		unsigned long sum = name_sum();
		if (sum != log_known_for) {
			size = pf_size(conn_logfile);
			log_known = size < 0 ? 0 : size;
			log_known_for = sum;
		}
	}
	if (log_h < 0) {
		if ((log_h = pf_open(conn_logfile, PF_APPEND)) < 0)
			return;
		log_h_for = name_sum();
		if (conn_log_max > 0 && conn_log_size) {
			size = conn_log_size(log_h);
			if (size < 0)
				size = 0;
			else
				pf_seek(log_h, size);	/* the hook may leave the place at the start */
			log_known = size;
		}
	}
	if (conn_log_max > 0) {
		size = log_known < 0 ? 0 : log_known;
		if (size > 0 && size + n > conn_log_max) {
			char old[sizeof(conn_logfile) + 4];
			pf_close(log_h);
			log_h = -1;
			log_old_name(old);
			pf_remove(old);		/* TOS doesn't rename over a file */
			if (pf_rename(conn_logfile, old) != 0)
				pf_remove(conn_logfile);	/* the cap holds even so */
			if ((log_h = pf_open(conn_logfile, PF_APPEND)) < 0) {
				log_known = 0;
				return;
			}
			log_h_for = name_sum();
			size = 0;
		}
		log_known = size + n;
	}
	pf_write(log_h, s, n);
	log_dirty = 1;
}

/* the log's file closed when a line has waited a second (the app's event
   wait: gem.c calls it); not inside a TLS handshake */
void conn_log_idle(void)
{
	if (log_h >= 0 && log_dirty && !log_hold && pf_ms() - log_closed_at >= 1000)
		log_close();
}

/* one line at the start of a run, for an app to call once: "EMail 1.23,
   2026-11-09 14:05:31" (the date only where the clock has one) */
void conn_log_start(const char *app_version)
{
	char line[96];
	PFTIME t;
	int n;
	if (!conn_logfile[0])
		return;
	memset(&t, 0, sizeof(t));
	pf_now(&t);
	n = snprintf(line, sizeof(line), "%s", app_version ? app_version : "");
	if (t.year >= 1980 && n >= 0 && n < (int)sizeof(line) - 24)
		snprintf(line + n, sizeof(line) - n, ", %04d-%02d-%02d %02d:%02d:%02d", t.year, t.mon,
			 t.day, t.hour, t.min, t.sec);
	conn_log("start", " -- ", line, (long)strlen(line));
}

/* what is buffered, onto the open file (not closed) */
static void log_out(void)
{
	if (!loglen)
		return;
	log_write(logbuf, loglen);
	loglen = 0;
}

/* an app's sync point (a save, the quit): written and closed */
void conn_log_flush(void)
{
	log_out();
	log_close();
}

void conn_log_append(const char *text, long n)
{
	log_out();
	log_write(text, n);
	log_close();
}

static void log_add(const char *s, long n)
{
	if (!logbuf) {
		long n = conn_log_small >= 256 && conn_log_small <= LOG_SMALL ? conn_log_small : LOG_SMALL;
		logbuf = malloc(n);
		if (logbuf)
			logcap = (int)n;
	}
	if (!logbuf) {			/* no room: this piece goes straight out */
		log_write(s, n);
		return;
	}
	while (n > 0) {
		long k = (long)logcap - loglen;
		if (k > n)
			k = n;
		memcpy(logbuf + loglen, s, k);
		loglen += (int)k;
		s += k;
		n -= k;
		if (loglen == logcap)
			log_out();
	}
}

/* "14:05:31.27 ": the time of day once (the Atari's clock counts in
   2-second steps), the 200 Hz timer from there on */
static void log_stamp(void)
{
	static unsigned long base_ms, base_s;
	static int have;
	unsigned long t;
	char st[16];
	if (!have) {
		PFTIME now;
		pf_now(&now);
		base_s = now.hour * 3600UL + now.min * 60UL + now.sec;
		base_ms = pf_ms();
		have = 1;
	}
	t = base_s * 100UL + (pf_ms() - base_ms) / 10;
	snprintf(st, sizeof(st), "%02lu:%02lu:%02lu.%02lu ", t / 360000UL % 24, t / 6000UL % 60,
		 t / 100UL % 60, t % 100UL);
	log_add(st, strlen(st));
}

void conn_log(const char *who, const char *dir, const char *text, long n)
{
	if (!conn_logfile[0]) {		/* switched off: the buffer goes back */
		log_close();		/* (the file closed: its name is gone) */
		log_known_for = 0;	/* and the file's size is looked at again */
		if (logbuf) {
			free(logbuf);
			logbuf = 0;
			logcap = loglen = logbig = 0;
		}
		return;
	}
	log_stamp();
	log_add(who, strlen(who));
	log_add(dir, strlen(dir));
	if (n > 400) {
		char tmp[40];
		log_add(text, 200);
		snprintf(tmp, sizeof(tmp), " [... %ld bytes]", n);
		log_add(tmp, strlen(tmp));
	} else {
		log_add(text, n);
	}
	log_add("\r\n", 2);
	/* every line written at once (decided 15 Nov 2026: a log written
	   later is of little use for tracing faults),
	   onto the open file; closed at an error now, else within a second
	   (log_write's note: decided 17 Nov 2026) */
	log_out();
	if (dir[0] == ' ' && dir[1] == '!')
		log_close();
}

/* the receive buffer when conn_open is given 0: 16 KB, or less where
   memory is short (EMail sets 4 KB on a small Atari) */
long conn_bufsize = 16384;

static CONN *open_plain(const char *name, const char *host, unsigned short port, long bufsize,
			char *err, int errlen)
{
	CONN *c;
	int h;
	char msg[200];
	if (bufsize <= 0)
		bufsize = conn_bufsize;
	if (conn_stop) {		/* Stop meant the whole operation */
		str_copy(err, "stopped", errlen);
		return 0;
	}
	snprintf(msg, sizeof(msg), "connecting to %s:%u", host, port);
	conn_log(name, " -- ", msg, strlen(msg));
	conn_log_flush();	/* (closed before the connection: its waits outside a server's) */
	h = net_open(host, port, err, errlen);
	if (h < 0) {
		conn_log(name, " !! ", err, strlen(err));
		return 0;
	}
	c = calloc(1, sizeof(CONN) + bufsize);
	if (!c) {
		net_close(h);
		str_copy(err, "out of memory", errlen);
		return 0;
	}
	c->h = h;
	c->buf = (char *)(c + 1);
	c->bufsize = bufsize;
	c->timeout_ms = 60000;
	c->name = name;
	return c;
}

CONN *conn_open(const char *name, const char *host, unsigned short port, long bufsize, int sec,
		char *err, int errlen)
{
	int attempt;
	unsigned long refused = 0;	/* the handshakes of the tries before */
	if ((sec == SEC_TLS || sec == SEC_STARTTLS) && !tls_ready(name, err, errlen))
		return 0;
	for (attempt = 0; attempt < 3; attempt++) {	/* ChaCha20 alone, then ECDSA */
		CONN *c = open_plain(name, host, port, bufsize, err, errlen);
		if (!c || sec != SEC_TLS)
			return c;
		if (start_tls(c, host, err, errlen)) {
			c->tls_ms += refused;
			c->tls_tries = attempt + 1;
			return c;
		}
		refused += c->tls_ms;
		conn_close(c);
		if (!conn_tls_retry)
			return 0;
	}
	conn_tls_retry = 0;	/* tried every way */
	return 0;
}

void conn_close(CONN *c)
{
	if (!c)
		return;
	conn_log(c->name, " -- ", "closed", 6);
	if (c->tls)
		tls_close(c->tls);
	net_close(c->h);
	free(c);
}

void conn_log_login(const char *who, const char *user, const char *pass)
{
	char line[160];
	const char *p;
	int dashes = 0, spaces = 0, high = 0;
	if (!conn_logfile[0])
		return;
	for (p = pass; *p; p++) {
		dashes += *p == '-';
		spaces += *p == ' ';
		high += (unsigned char)*p >= 0x80;
	}
	snprintf(line, sizeof(line), "logging in: user name %d characters%s, password %d characters"
		 " (%d '-', %d spaces, %d not ASCII)", (int)strlen(user),
		 strchr(user, '@') ? " with @" : " without @", (int)strlen(pass), dashes, spaces, high);
	conn_log(who, " -- ", line, (long)strlen(line));
}

int conn_write(CONN *c, const char *data, long n)
{
	/* in pieces, so a long upload can show how far it got */
	while (n > 0) {
		long k = n > CONN_PIECE ? CONN_PIECE : n;
		if (conn_stop) {
			str_copy(c->err, "stopped", sizeof(c->err));
			conn_log(c->name, " !! ", "stopped", 7);
			return 0;
		}
		if ((c->tls ? tls_write(c->tls, data, k) : net_write(c->h, data, k)) != k) {
			str_copy(c->err, "connection lost while sending", sizeof(c->err));
			return 0;
		}
		data += k;
		n -= k;
		conn_bytes_out += k;
		if (conn_tick)
			conn_tick();
	}
	return 1;
}

int conn_cmd(CONN *c, int secret, const char *fmt, ...)
{
	va_list ap;
	SBUF b;
	char tmp[1024];
	int n, ok;
	va_start(ap, fmt);
	n = vsnprintf(tmp, sizeof(tmp) - 2, fmt, ap);
	va_end(ap);
	if (n > (int)sizeof(tmp) - 3)
		n = sizeof(tmp) - 3;
	if (secret) {
		/* log the command word(s) only */
		char *sp = strchr(tmp, ' ');
		long keep = sp ? sp - tmp : n;
		if (sp && secret > 1) {
			char *sp2 = strchr(sp + 1, ' ');
			if (sp2)
				keep = sp2 - tmp;
		}
		sb_init(&b);
		sb_add(&b, tmp, keep);
		sb_adds(&b, " ********");
		conn_log(c->name, " >> ", b.s, b.len);
		sb_free(&b);
	} else {
		conn_log(c->name, " >> ", tmp, n);
	}
	tmp[n++] = '\r';
	tmp[n++] = '\n';
	ok = conn_write(c, tmp, n);
	return ok;
}

/* a turn for the rest of the machine (an accessory's evnt_timer, the
   program's window and Esc): while waiting for data, and every
   CONN_SLICE_MS while data keeps coming, so a reply that trickles in
   without a pause (a serial link, a slow server) doesn't hold the machine
   until it is whole (EMail's accessory on an 8 MHz ST: 130-215 ms) */
#define CONN_SLICE_MS 40
static unsigned long idle_at;

static void conn_idle(void)
{
	if (pf_idle)
		pf_idle();
	conn_flowing = 0;	/* an app's pf_idle that doesn't look at it */
	idle_at = pf_ms();
}

void conn_rest(void)
{
	conn_idle();
}

static void conn_turn(void)
{
	if (pf_idle && pf_ms() - idle_at >= CONN_SLICE_MS) {
		conn_flowing = 1;	/* data here: a turn, not a wait */
		conn_idle();
	}
}

/* make sure there is buffered data; 0 on timeout or close */
static int fill(CONN *c)
{
	unsigned long start = pf_ms();
	if (c->pos < c->len) {
		conn_turn();	/* lines already here: a turn every 40 ms too (EMail:
				   an EXAMINE's 9 lines in one read, 215 ms on an ST) */
		return 1;
	}
	c->pos = c->len = 0;
	for (;;) {
		long r = c->tls ? tls_read(c->tls, c->buf, c->bufsize) : net_read(c->h, c->buf, c->bufsize);
		if (r > 0) {
			c->len = r;
			conn_bytes += r;
			if (conn_tick)
				conn_tick();
			conn_turn();
			return 1;
		}
		if (r < 0) {
			str_copy(c->err, "the server closed the connection", sizeof(c->err));
			return 0;
		}
		if (conn_stop) {
			str_copy(c->err, "stopped", sizeof(c->err));
			conn_log(c->name, " !! ", "stopped", 7);
			return 0;
		}
		if (pf_ms() - start > (unsigned long)c->timeout_ms) {
			str_copy(c->err, "timed out waiting for the server", sizeof(c->err));
			return 0;
		}
		conn_idle();
	}
}

long conn_getline(CONN *c, SBUF *b)
{
	sb_reset(b);
	for (;;) {
		char *nl;
		long n;
		if (!fill(c))
			return -1;
		nl = memchr(c->buf + c->pos, '\n', c->len - c->pos);
		n = nl ? nl - (c->buf + c->pos) : c->len - c->pos;
		if (!sb_add(b, c->buf + c->pos, n)) {
			str_copy(c->err, "out of memory", sizeof(c->err));
			return -1;
		}
		c->pos += n;
		if (nl) {
			c->pos++;
			if (b->len && b->s[b->len - 1] == '\r')
				b->s[--b->len] = 0;
			if (!b->s)
				sb_add(b, "", 0);
			conn_log(c->name, " << ", b->s, b->len);
			return b->len;
		}
	}
}

int conn_getbytes(CONN *c, SBUF *b, long n)
{
	while (n > 0) {
		long k;
		if (!fill(c))
			return 0;
		k = c->len - c->pos;
		if (k > n)
			k = n;
		if (!sb_add(b, c->buf + c->pos, k)) {
			str_copy(c->err, "out of memory", sizeof(c->err));
			return 0;
		}
		c->pos += k;
		n -= k;
	}
	return 1;
}

/* the raw bytes of a data connection: what is buffered, or wait for
   more. > 0 bytes, 0 when the other side has closed (the end of a
   download), -1 on a timeout or when the wait was stopped */
long conn_read(CONN *c, char *buf, long max)
{
	unsigned long start = pf_ms();
	long k;
	if (conn_stop) {
		str_copy(c->err, "stopped", sizeof(c->err));
		conn_log(c->name, " !! ", "stopped", 7);
		return -1;
	}
	while (c->pos >= c->len) {
		long r = c->tls ? tls_read(c->tls, c->buf, c->bufsize) : net_read(c->h, c->buf, c->bufsize);
		if (r > 0) {
			c->pos = 0;
			c->len = r;
			conn_bytes += r;
			break;
		}
		if (r < 0)
			return 0;
		if (conn_stop) {
			str_copy(c->err, "stopped", sizeof(c->err));
			conn_log(c->name, " !! ", "stopped", 7);
			return -1;
		}
		if (pf_ms() - start > (unsigned long)c->timeout_ms) {
			str_copy(c->err, "timed out waiting for the server", sizeof(c->err));
			return -1;
		}
		conn_idle();
	}
	k = c->len - c->pos;
	if (k > max)
		k = max;
	memcpy(buf, c->buf + c->pos, k);
	c->pos += k;
	if (conn_tick)
		conn_tick();
	conn_turn();
	return k;
}

/* is a line (or anything) waiting, without waiting for it */
int conn_pending(CONN *c)
{
	long r;
	if (c->pos < c->len)
		return 1;
	r = c->tls ? tls_read(c->tls, c->buf, c->bufsize) : net_read(c->h, c->buf, c->bufsize);
	if (r > 0) {
		c->pos = 0;
		c->len = r;
		conn_bytes += r;
		return 1;
	}
	return r < 0;
}

/* a graceful close for an upload: what is still queued goes out first */
void conn_close_flush(CONN *c)
{
	if (!c)
		return;
	conn_log(c->name, " -- ", "closed", 6);
	if (c->tls)
		tls_close(c->tls);	/* close_notify: the server knows the file is whole */
	net_close_wait(c->h, 30);
	free(c);
}

/* the bytes come and not yet read (conn.h). net_avail is atari/net_tos.c's,
   weak: a program or test with a network of its own and no net_avail
   links as before, and the stack's bytes count none */
extern long net_avail(int slot) __attribute__((weak));
long conn_waiting(CONN *c)
{
	long n, w;
	if (!c)
		return -1;
	n = c->len - c->pos;
	if (c->tls && (w = tls_waiting(c->tls)) > 0)
		n += w;
	if (net_avail && (w = net_avail(c->h)) > 0)
		n += w;
	return n;
}

/* conn.h; last in the file, as everything added here (the apps link
   with --gc-sections) */
int conn_flowing;
