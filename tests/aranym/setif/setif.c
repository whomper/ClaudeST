/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * SETIF.PRG: an address for a MiNTnet interface, for aranym/run.py --inet
 * (FreeMiNT's archive has inet4.xdd and nfeth.xif but no ifconfig):
 *
 *   SETIF IFACE ADDRESS NETMASK [PEER]
 *
 * the address and netmask set (SIOCSIFADDR, SIOCSIFNETMASK), the peer's for
 * a point-to-point link (SIOCSIFDSTADDR), then the interface up
 * (SIOCSIFFLAGS), and the route to the link's own network (SIOCADDRT: MiNTnet
 * adds none with the address, and a packet to the far end had no way out).
 * MINT.CNF runs it ("exec u:\c\setif.prg eth0 ..."), before GEM. Its lines
 * go to NatFeats: "SETIF eth0 192.168.78.20 up", or what failed. No default
 * route: a test's far end is on the link (the tap's host side).
 */
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "tos.h"

long nf_on = 1;

/* MiNTnet's (FreeMiNT sys/mint/sockio.h, sys/sockets/inet4/if.h) */
#define SIOCGIFFLAGS	(('S' << 8) | 13)
#define SIOCSIFFLAGS	(('S' << 8) | 14)
#define SIOCSIFADDR	(('S' << 8) | 16)
#define SIOCSIFDSTADDR	(('S' << 8) | 18)
#define SIOCSIFNETMASK	(('S' << 8) | 22)
#define SIOCADDRT	(('S' << 8) | 30)
#define RTF_UP		0x0001
#define IFF_UP		0x0001

struct sin {			/* sockaddr_in: 16 bytes */
	unsigned short family, port;
	unsigned long addr;
	char zero[8];
};

struct ifreq {			/* the name, then a union whose members all start here */
	char name[16];
	union {
		struct sin in;
		short flags;
		char pad[64];	/* (the union's largest is ifstat's) */
	} u;
};

struct rtentry {		/* sys/sockets/inet4/route.h: the kernel reads dst, gateway, flags, metric */
	unsigned long hash;
	struct sin dst, gateway;
	short flags;
	unsigned long metric;
	short refcnt;
	unsigned long use;
	void *ifp;
} __attribute__((packed));

static void say(const char *s)
{
	char l[120];
	snprintf(l, sizeof(l), "SETIF %s\n", s);
	nf_debug(l);
	Cconws(l);
	Cconws("\r");
}

static int ip(const char *s, unsigned long *a)
{
	unsigned long v = 0;
	int i;
	char *e;
	for (i = 0; i < 4; i++) {
		unsigned long b = strtoul(s, &e, 10);
		if (e == s || b > 255 || (i < 3 && *e != '.'))
			return 0;
		v = v << 8 | b;
		s = e + 1;
	}
	*a = v;
	return 1;
}

static int set(long fd, struct ifreq *r, int cmd, const char *what)
{
	char l[80];
	long e = Fcntl(fd, r, cmd);
	if (e < 0) {
		snprintf(l, sizeof(l), "%s %s failed: %ld", r->name, what, e);
		say(l);
		return 0;
	}
	return 1;
}

int main(void)
{
	char w[4][32], l[100];
	const char *cl = cmd_line();
	int n = 0;
	unsigned long a[3] = {0, 0, 0};
	struct ifreq r;
	long fd;
	while (n < 4) {
		size_t k = 0;
		while (*cl == ' ')
			cl++;
		if (!*cl)
			break;
		while (*cl && *cl != ' ' && k < sizeof(w[0]) - 1)
			w[n][k++] = *cl++;
		w[n++][k] = 0;
	}
	if (n < 3 || !ip(w[1], &a[0]) || !ip(w[2], &a[1]) || (n > 3 && !ip(w[3], &a[2]))) {
		say("usage: SETIF IFACE ADDRESS NETMASK [PEER]");
		return 1;
	}
	fd = Fsocket(2, 2, 0);		/* AF_INET, SOCK_DGRAM: any socket takes the interface's ioctls */
	if (fd < 0) {
		snprintf(l, sizeof(l), "no socket (%ld): inet4.xdd not loaded?", fd);
		say(l);
		return 1;
	}
	memset(&r, 0, sizeof(r));
	strncpy(r.name, w[0], sizeof(r.name) - 1);
	r.u.in.family = 2;
	r.u.in.addr = a[0];
	if (!set(fd, &r, SIOCSIFADDR, "address"))
		return 1;
	r.u.in.addr = a[1];
	if (!set(fd, &r, SIOCSIFNETMASK, "netmask"))
		return 1;
	if (n > 3) {
		r.u.in.addr = a[2];
		if (!set(fd, &r, SIOCSIFDSTADDR, "peer"))
			return 1;
	}
	memset(&r.u, 0, sizeof(r.u));
	if (!set(fd, &r, SIOCGIFFLAGS, "flags"))
		return 1;
	r.u.flags |= IFF_UP;
	if (!set(fd, &r, SIOCSIFFLAGS, "up"))
		return 1;
	{
		struct rtentry rt;
		long e;
		memset(&rt, 0, sizeof(rt));
		rt.dst.family = 2;
		rt.dst.addr = a[0] & a[1];
		rt.flags = RTF_UP;
		e = Fcntl(fd, &rt, SIOCADDRT);
		if (e < 0) {
			snprintf(l, sizeof(l), "%s route failed: %ld", w[0], e);
			say(l);
			return 1;
		}
	}
	Fclose((short)fd);
	snprintf(l, sizeof(l), "%s %s up", w[0], w[1]);
	say(l);
	return 0;
}
