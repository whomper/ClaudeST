/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * netudp.h - a UDP endpoint over MiNTnet or STinG (net_tos.c): datagrams
 * from one far end (a host and its port) to this Atari, and back. For a
 * stream a server sends as datagrams (EVideo's frames, docs/UDP.md):
 *
 *   int u = net_udp_open("192.168.1.20", 8780, err, sizeof(err));
 *   port = net_udp_port(u);           -> tell the server, over TCP
 *   n = net_udp_recv(u, buf, 1500);   -> each turn, until 0
 *   net_udp_close(u);
 *
 * Only the far end's datagrams arrive (a connected socket under MiNTnet,
 * STinG's UDP_open to that host and port). Nothing waits: a receive with
 * nothing come answers 0.
 */
#ifndef NETUDP_H
#define NETUDP_H

/* the slot (>= 0), or -1 with why in err: no stack, no UDP (GlueSTiK, an old
   STiK), the host not found */
int net_udp_open(const char *host, unsigned short port, char *err, int errlen);
/* this end's port, as the far end sends to it; 0 if the stack doesn't say */
unsigned short net_udp_port(int u);
/* one datagram, at most max bytes of it in buf: its length; 0 none has come;
   -1 the endpoint is gone */
long net_udp_recv(int u, void *buf, long max);
/* one datagram to the far end: n, or -1 */
long net_udp_send(int u, const void *buf, long n);
void net_udp_close(int u);

#endif
