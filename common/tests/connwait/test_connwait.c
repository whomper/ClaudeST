/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * test_connwait.c - conn_waiting on a plain connection: what conn.c's
 * buffer holds unread, and the stack's bytes as net_avail counts them,
 * without reading any (a program behind what the network brings sees
 * them grow: EPlay's station, 1.74). The stand-in stack holds what the
 * server sent; net_read takes up to a segment of it. Built with NO_AVAIL,
 * the program has no net_avail (conn.c's reference is weak): the
 * buffer's bytes alone, and it links.
 */
#include <stdio.h>
#include <string.h>
#include "plat.h"
#include "conn.h"

static unsigned long now;
static int fails;
static long sent, taken;	/* the server's bytes, and those net_read gave */

long pf_read(int h, void *buf, long n) { (void)h; (void)buf; (void)n; return -1; }
int pf_open(const char *path, int mode) { return -1; }
long pf_write(int h, const void *buf, long n) { return n; }
void pf_close(int h) { }
long pf_size(const char *path) { return -1; }
int pf_remove(const char *path) { return 0; }
int pf_rename(const char *from, const char *to) { return 0; }
long pf_seek(int h, long off) { return off; }
void pf_now(PFTIME *t) { memset(t, 0, sizeof(*t)); }
unsigned long pf_ms(void) { return now++; }
void (*pf_idle)(void);

int net_open(const char *host, unsigned short port, char *err, int errlen) { return 5; }
long net_write(int h, const void *buf, long n) { return n; }
long net_read(int h, void *buf, long max)
{
	long n = sent - taken;
	if (n <= 0)
		return 0;
	if (n > 1460)
		n = 1460;	/* (a segment, as STinG's) */
	if (n > max)
		n = max;
	memset(buf, 'x', (size_t)n);
	taken += n;
	return n;
}
#ifndef NO_AVAIL
static int avail_calls;
long net_avail(int h)
{
	avail_calls++;
	return h == 5 ? sent - taken : -1;
}
#endif
void net_close(int h) { }
void net_close_wait(int h, int seconds) { }

static void check(int ok, const char *what)
{
	printf("%s %s\n", ok ? "ok  " : "FAIL", what);
	fails += !ok;
}

int main(void)
{
	char err[80], buf[600];
	CONN *c;
	long w, r;
#ifdef NO_AVAIL
	printf("== conn_waiting without net_avail\n");
#else
	printf("== conn_waiting\n");
#endif
	check(conn_waiting(0) == -1, "-1 without a connection");
	c = conn_open("TEST", "server", 80, 0, 0, err, sizeof(err));
	check(c != 0, "a connection to the stand-in server");
	if (!c)
		return 1;
	check(conn_waiting(c) == 0, "0 before anything came");
	sent = 5000;
#ifndef NO_AVAIL
	check(conn_waiting(c) == 5000, "the stack's 5,000 bytes counted, none read");
	check(taken == 0 && avail_calls > 0, "nothing taken from the stack to count it");
#else
	check(conn_waiting(c) == 0, "no net_avail: the stack's bytes not counted, and it links");
#endif
	r = conn_read(c, buf, 500);	/* (a segment into the buffer, 500 of it to the app) */
	w = conn_waiting(c);
#ifndef NO_AVAIL
	check(r == 500 && w == 4500, "a read of 500: the buffer's 960 and the stack's 3,540");
#else
	check(r == 500 && w == 960, "a read of 500: the buffer's 960 alone");
#endif
	while (conn_pending(c) && (r = conn_read(c, buf, sizeof(buf))) > 0)
		;
	check(conn_waiting(c) == 0 && taken == sent, "all read: 0");
	sent += 100;
	check(conn_waiting(c) ==
#ifndef NO_AVAIL
	      100,
#else
	      0,
#endif
	      "more comes: counted as it waits");
	conn_close(c);
	printf("%s\n", fails ? "FAILED" : "all passed");
	return fails != 0;
}
