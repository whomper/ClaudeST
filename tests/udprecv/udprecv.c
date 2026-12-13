/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * UDPRECV.TTP: common's UDP endpoint (atari/netudp.h, net_tos.c) on the
 * Atari, against run.py's sender on this computer through FAKESTNG:
 *
 *   UDPRECV HOST PORT       (or those words in UDPRECV.INF beside it)
 *   UDPRECV TCP HOST PORT   the TCP case (aranym/run.py --inet's check)
 *
 * It opens the endpoint to HOST:PORT, says its own port ("port N") and
 * sends "HELLO"; the sender answers with "COUNT n size", then n datagrams
 * of size bytes, each its number (u32) first, then "END". It reads them
 * as a player would, a turn at a time, and says what came: "got G of N,
 * K out of order, L lost, R wrong lengths". The TCP case connects, reads
 * what comes until the far end closes (byte i is i & 255) and says "tcp got
 * N bytes, W wrong". Its lines go to NatFeats.
 */
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "tos.h"
#include "netudp.h"
#include "src/plat.h"

long nf_on = 1;		/* (a test for the rigs alone: NatFeats on) */
void (*pf_idle)(void);
long net_sendbuf = 4096, net_sendbuf_got;	/* (conn.c's, which net_open reads: the TCP case) */
int conn_stop;
void conn_log(const char *who, const char *dir, const char *text, long n) { (void)who; (void)dir; (void)text; (void)n; }

char *pf_load(const char *path, long *len) { (void)path; (void)len; return 0; }
unsigned long pf_ms(void) { return tos_hz200() * 5; }

void pf_entropy(unsigned char *buf, int n)
{
	while (n-- > 0)
		*buf++ = (unsigned char)(tos_hz200() * 131 + n);
}

static void say(const char *s)
{
	char l[200];
	snprintf(l, sizeof(l), "UDPRECV %s\n", s);
	nf_debug(l);
	Cconws(l);
	Cconws("\r");
}

static unsigned char seen[4096];
static unsigned char buf[2048];

int main(void)
{
	const char *cl = cmd_line();
	static char inf[80];
	char host[64];
	unsigned port;
	char *e;
	char err[80], l[160];
	int u, tcp = 0;
	unsigned long n = 0, size = 0, got = 0, order = 0, wrong = 0, last = 0, i, t0, ended = 0;
	long r;
	if (!*cl) {	/* (started by the rig with no words: UDPRECV.INF's) */
		long fh = Fopen("UDPRECV.INF", 0), n;
		if (fh >= 0) {
			n = Fread((short)fh, (long)sizeof(inf) - 1, inf);
			Fclose((short)fh);
			inf[n > 0 ? n : 0] = 0;
			cl = inf;
		}
	}
	{
		size_t k = 0;
		while (*cl == ' ')
			cl++;
		if (!strncmp(cl, "TCP ", 4)) {
			tcp = 1;
			cl += 4;
			while (*cl == ' ')
				cl++;
		}
		while (*cl && *cl != ' ' && k < sizeof(host) - 1)
			host[k++] = *cl++;
		host[k] = 0;
		port = (unsigned)strtoul(cl, &e, 10);
		if (!k || !port) {
			say("usage: UDPRECV HOST PORT");
			return 1;
		}
	}
	if (!net_init()) {
		say("no network");
		return 1;
	}
	if (tcp) {
		unsigned long all = 0, bad = 0;
		int c = net_open(host, (unsigned short)port, err, sizeof(err));
		if (c < 0) {
			snprintf(l, sizeof(l), "no TCP: %s", err);
			say(l);
			return 1;
		}
		t0 = tos_hz200();
		for (;;) {
			long k;
			r = net_read(c, buf, sizeof(buf));
			if (r < 0)
				break;		/* (the far end closed: all came) */
			if (r == 0) {
				if (tos_hz200() - t0 > 2000)
					break;
				continue;
			}
			for (k = 0; k < r; k++)
				bad += buf[k] != (unsigned char)((all + (unsigned long)k) & 255);
			all += (unsigned long)r;
			t0 = tos_hz200();
		}
		net_close(c);
		snprintf(l, sizeof(l), "tcp got %lu bytes, %lu wrong", all, bad);
		say(l);
		return 0;
	}
	u = net_udp_open(host, (unsigned short)port, err, sizeof(err));
	if (u < 0) {
		snprintf(l, sizeof(l), "no UDP: %s", err);
		say(l);
		return 1;
	}
	snprintf(l, sizeof(l), "port %u", net_udp_port(u));
	say(l);
	t0 = tos_hz200();
	for (;;) {
		if (!n && tos_hz200() - t0 > 100) {	/* HELLO again until COUNT comes */
			net_udp_send(u, "HELLO", 5);
			t0 = tos_hz200();
		}
		r = net_udp_recv(u, buf, sizeof(buf));
		if (r < 0) {
			say("the endpoint went away");
			break;
		}
		if (r == 0) {
			if (n && tos_hz200() - t0 > 2000)	/* 10 s with nothing */
				break;
			if (ended && tos_hz200() - ended > 200)
				break;
			continue;
		}
		if (r >= 5 && !memcmp(buf, "COUNT", 5)) {
			buf[r < (long)sizeof(buf) ? r : (long)sizeof(buf) - 1] = 0;
			n = strtoul((char *)buf + 6, &e, 10);
			size = strtoul(e, &e, 10);
			if (n > sizeof(seen))
				n = sizeof(seen);
			t0 = tos_hz200();
			continue;
		}
		if (r >= 3 && !memcmp(buf, "END", 3)) {
			/* (a datagram held back behind the last may come after END: a second more) */
			if (!ended)
				ended = tos_hz200();
			continue;
		}
		if (n && r >= 4) {
			unsigned long k = (unsigned long)buf[0] << 24 | (unsigned long)buf[1] << 16 |
					  (unsigned long)buf[2] << 8 | buf[3];
			if ((unsigned long)r != size)
				wrong++;
			if (k < n && !seen[k]) {
				seen[k] = 1;
				got++;
				if (got > 1 && k < last)
					order++;
				last = k;
			}
			t0 = tos_hz200();
		}
	}
	for (i = 0; i < n; i++)
		if (!seen[i] && i < 400) {
			snprintf(l, sizeof(l), "lost %lu", i);
			say(l);
		}
	snprintf(l, sizeof(l), "got %lu of %lu, %lu out of order, %lu lost, %lu wrong lengths", got, n, order, n - got, wrong);
	say(l);
	net_udp_close(u);
	return 0;
}
