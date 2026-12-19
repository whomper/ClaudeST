/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * NETTEST4.TTP: NETTEST 2's measurements made through STinG and whichever
 * port driver it loaded (ENEC.STX, AERANEC.STX or another), against the
 * same netbench.py on the Pi (port 8799, UDP and TCP). Run it with STinG
 * loaded and the port to the Pi on; it uses STinG's own address and
 * settings and changes none of them. 68000 code, for every machine.
 *
 * What it measures, each on the 200 Hz clock, and writes to the screen and
 * to NETTEST.LOG in its folder:
 *   the machine, STinG, the active ports and their drivers, TCP's MSS and
 *   receive window, STinG's Delay;
 *   1 50 pings to the Pi (ICMP through STinG);
 *   2 the Falcon sending 4 s of UDP to the Pi, 1472 and 512 bytes a
 *     datagram: what was handed to STinG and what the Pi counted;
 *   3 echo: a datagram there and back, as fast as they go;
 *   4 TCP, the Falcon sending 3 s with output buffers of 4380, 8760 and
 *     17520 bytes, timed until the Pi has acknowledged it all;
 *   5 TCP, the Pi sending 3 s, five times, every byte checked, with what
 *     the Pi's Linux saw (segments sent again, its longest wait: netbench 4);
 *   6 last, the Pi sending UDP for 3 s at a row of rates up to past what
 *     arrives: what arrived, what was lost, and whether the Pi still
 *     answers after it (a driver may stop when the card's ring overflows).
 * After each part, and each TCP run of 5, what the driver counted in it:
 * frames in and out, the card's overruns, frames dropped, AERANEC's
 * timer's frames and its queue full (NETTEST 4).
 *
 * NETTEST 10 (16 Dec 2026): at the end, when the Pi's netbench is 5 or
 * later (the Gateway's net service), one REPORT datagram with this side of
 * the run: the driver and STinG's settings, the card's counts over the
 * whole run, the best speeds, and verdict codes (report_send), which the
 * Gateway's dashboard shows. Nothing else is sent; NETTEST.LOG is as before.
 *
 * The Pi's address: the command line (a .TTP), else NETTEST.INF's PI=,
 * asked for with that as the default.
 *
 * NETTEST 7's web mode, for a machine with no Pi: WEB on the command line,
 * or Return alone when the Pi's address is asked for (WEB=1 in NETTEST.INF
 * for the rigs). Five plain HTTP/1.1 downloads of 2,000,000 bytes from
 * speed.cloudflare.com (else ipv4.download.thinkbroadband.com), each on a
 * fresh TCP connection, with AERANEC's counts around each ('AC', 'AP') and
 * the card's duplex ('AD'), then a verdict: bad CRCs with no collisions
 * (or FUDUP set) are a full-duplex card on a half-duplex switch port. NETTEST.INF's FALCON= (NETTEST 2's)
 * is kept. For the test rigs alone: RIG=1 (nothing asked, no key waited
 * for), NATFEATS=1 (lines to the emulator's console), PORTIP= (the port's
 * address set and the port turned on, as STinG's CPX would).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tos.h"

long sting_call(void *fn, const short *args, long nwords);
long nf_on = 0;

/* ---- STinG's structures (Pure C, word aligned: as GCC lays them out on m68k) */
typedef struct { char magic[10]; void *get_dftab, *etm_exec, *cfg, *basepage; } DRV_LIST;
typedef struct { const char *module, *author, *version; void *fn[48]; } TPL;
typedef struct drv_desc {
	void *set_state, *cntrl, *send, *receive;
	const char *name, *version;
	u16 date;
	const char *author;
	struct drv_desc *next;
	void *basepage;
} DRIVER;
typedef struct port_desc {
	const char *name;
	short type, active;
	u32 flags, ip_addr, sub_mask;
	short mtu, max_mtu;
	long stat_sd_data;
	void *send;
	long stat_rcv_data;
	void *receive;
	short stat_dropped;
	DRIVER *driver;
	struct port_desc *next;
} PORT;
typedef struct lay_desc {
	const char *name, *version;
	u32 flags;
	u16 date;
	const char *author;
	short stat_dropped;
	struct lay_desc *next;
	void *basepage;
} LAYER;
typedef struct {			/* TCP.STX's: its LAYER, then these */
	LAYER generic;
	u16 mss, rcv_window, def_rtt;
} TCP_CONF;
typedef struct {
	u32 client_ip;
	u16 ttl;
	char *cv[101];
	short max_num_ports;
	u32 received_data, sent_data;
	short active, thread_rate, frag_ttl;
	PORT *ports;
	DRIVER *drivers;
	LAYER *layers;
} STING_CONFIG;
typedef struct ndb { char *ptr, *ndata; u16 len; struct ndb *next; } NDB;
typedef struct {
	u8 vhl, tos;
	u16 length, ident, frag;
	u8 ttl, protocol;
	u16 csum;
	u32 src, dest;
	void *options;
	short opt_length;
	void *pkt_data;
	short pkt_length;
} IP_DGRAM;

/* the layouts STinG 1.26's headers give (Pure C, word aligned) */
#define AT(t, f, o) _Static_assert(__builtin_offsetof(t, f) == (o), #t "." #f)
AT(DRIVER, name, 16); AT(DRIVER, next, 30); AT(DRIVER, basepage, 34);
AT(PORT, ip_addr, 12); AT(PORT, mtu, 20); AT(PORT, driver, 42); AT(PORT, next, 46);
AT(LAYER, next, 20); AT(TCP_CONF, mss, 28); AT(TCP_CONF, rcv_window, 30);
AT(STING_CONFIG, max_num_ports, 410); AT(STING_CONFIG, thread_rate, 422);
AT(STING_CONFIG, ports, 426); AT(STING_CONFIG, layers, 434);
AT(NDB, len, 8); AT(NDB, next, 10);
AT(IP_DGRAM, pkt_data, 26); AT(IP_DGRAM, pkt_length, 30);

enum { T_KRMALLOC, T_KRFREE, T_KRGETFREE, T_KRREALLOC, T_GET_ERR_TEXT, T_GETVSTR,
	T_CARRIER_DETECT, T_TCP_OPEN, T_TCP_CLOSE, T_TCP_SEND, T_TCP_WAIT_STATE,
	T_TCP_ACK_WAIT, T_UDP_OPEN, T_UDP_CLOSE, T_UDP_SEND, T_CNKICK,
	T_CNBYTE_COUNT, T_CNGET_CHAR, T_CNGET_NDB, T_CNGET_BLOCK, T_HOUSEKEEP,
	T_RESOLVE, T_SER_DISABLE, T_SER_ENABLE, T_SET_FLAG, T_CLEAR_FLAG,
	T_CNGETINFO, T_ON_PORT, T_OFF_PORT, T_SETVSTR, T_QUERY_PORT, T_CNGETS,
	T_ICMP_SEND, T_ICMP_HANDLER, T_ICMP_DISCARD, T_TCP_INFO, T_CNTRL_PORT };

#define E_OBUFFULL	-1
#define E_NODATA	-2
#define E_EOF		-3
#define TESTABLISH	4
#define PORT_NAME	"EtherNet"

static TPL *tpl;
static STING_CONFIG *cfg;
/* NETTEST 10's REPORT: what the parts found, beside best_rx and best_tcp_* */
static u32 best_tx;		/* UDP to the Pi, the fastest the Pi counted (KB/s) */
static u32 echo_ms10;		/* an echo's round trip, in tenths of a ms */
static u32 tcp_wait_ms;		/* TCP from the Pi, the longest wait of the five runs */
static u32 ring_frames, irq_off_us;
static int duplex_full = -1;
static unsigned tcp_mss, tcp_rwin;

static void put_long(short *a, u32 v)
{
	a[0] = (short)(v >> 16);
	a[1] = (short)(v & 0xffff);
}

static long call(int f, const short *a, long n)
{
	return sting_call(tpl->fn[f], a, n);
}

static void kr_free(void *p)
{
	short a[2];
	put_long(a, (u32)p);
	call(T_KRFREE, a, 2);
}

/* STinG's memory free, all of it (its KRmalloc pool: ALLOCMEM) */
static long kr_free_total(void)
{
	short a[1] = { 1 };
	return call(T_KRGETFREE, a, 1);
}

static const char *err_text(short e)
{
	short a[1] = { e };
	const char *s = (const char *)call(T_GET_ERR_TEXT, a, 1);
	return s ? s : "?";
}

static short cntrl(const char *port, u32 arg, short code)
{
	short a[5];
	put_long(a, (u32)port);
	put_long(a + 2, arg);
	a[4] = code;
	return (short)call(T_CNTRL_PORT, a, 5);
}

static short udp_open(u32 ip, u16 port)
{
	short a[3];
	put_long(a, ip);
	a[2] = (short)port;
	return (short)call(T_UDP_OPEN, a, 3);
}

static void udp_close(short cn)
{
	short a[1] = { cn };
	call(T_UDP_CLOSE, a, 1);
}

static short udp_send(short cn, const void *b, short len)
{
	short a[4];
	a[0] = cn;
	put_long(a + 1, (u32)b);
	a[3] = len;
	return (short)call(T_UDP_SEND, a, 4);
}

static short count(short cn)
{
	short a[1] = { cn };
	return (short)call(T_CNBYTE_COUNT, a, 1);
}

static NDB *get_ndb(short cn)
{
	short a[1] = { cn };
	return (NDB *)call(T_CNGET_NDB, a, 1);
}

static short get_block(short cn, void *b, short len)
{
	short a[4];
	a[0] = cn;
	put_long(a + 1, (u32)b);
	a[3] = len;
	return (short)call(T_CNGET_BLOCK, a, 4);
}

static short tcp_open(u32 ip, u16 port, u16 obuf)
{
	short a[5];
	put_long(a, ip);
	a[2] = (short)port;
	a[3] = 0;
	a[4] = (short)obuf;
	return (short)call(T_TCP_OPEN, a, 5);
}

static short tcp_wait(short cn, short state, short secs)
{
	short a[3] = { cn, state, secs };
	return (short)call(T_TCP_WAIT_STATE, a, 3);
}

static short tcp_send(short cn, const void *b, short len)
{
	short a[4];
	a[0] = cn;
	put_long(a + 1, (u32)b);
	a[3] = len;
	return (short)call(T_TCP_SEND, a, 4);
}

static void tcp_close(short cn)
{
	short a[4], r;
	a[0] = cn;
	a[1] = 0;
	put_long(a + 2, (u32)&r);
	call(T_TCP_CLOSE, a, 4);
}

typedef struct { u32 request; u16 state; u32 unacked, srtt; } TCPIB;
AT(TCPIB, unacked, 6); AT(TCPIB, srtt, 10);

static short tcp_info(short cn, TCPIB *ib)
{
	short a[3];
	a[0] = cn;
	put_long(a + 1, (u32)ib);
	ib->request = 0x7;		/* state, unacked, srtt */
	return (short)call(T_TCP_INFO, a, 3);
}

/* ---- the log: everything said, written at the end of each part */
static char logbuf[16384];
static int loglen, logfile_made;
static char line[260];

/* the screen's width in characters: line-A's V_CEL_MX (TOS's console) */
static int cols = 80;

static void cols_find(void)
{
	short mx;
	__asm__ volatile (".dc.w 0xa000\n\tmove.w -44(%%a0),%0" : "=d" (mx) : : "d0", "d1", "d2", "a0", "a1", "a2", "cc", "memory");
	if (mx >= 30 && mx < 200)
		cols = mx + 1;
}

/* s on the screen, each line cut at a space to fit (NETTEST 9): the lines
   go on 3 places in from where they began */
static void screen(const char *s)
{
	char piece[200];
	int w = cols - 1;
	while (*s) {
		const char *e = s;
		int n, ind = 0, first = 1;
		while (*e && *e != '\n')
			e++;
		n = (int)(e - s);
		if (n && s[n - 1] == '\r')
			n--;
		while (ind < n && s[ind] == ' ')
			ind++;
		if (ind > 12)
			ind = 12;
		while (n > 0) {
			int lead = first ? 0 : ind + 3, room = w - lead, cut = n, k;
			if (cut > room) {
				for (cut = room; cut > 0 && s[cut] != ' '; cut--)
					;
				if (cut <= (first ? ind : 0))
					cut = room;	/* one word longer than the line */
			}
			k = 0;
			while (k < lead)
				piece[k++] = ' ';
			memcpy(piece + k, s, (size_t)cut);
			k += cut;
			piece[k++] = '\r';
			piece[k++] = '\n';
			piece[k] = 0;
			Cconws(piece);
			s += cut;
			n -= cut;
			while (n > 0 && *s == ' ') {
				s++;
				n--;
			}
			first = 0;
		}
		if (first && *e == '\n')
			Cconws("\r\n");	/* an empty line */
		s = *e ? e + 1 : e;
	}
}

/* NETTEST.LOG (and the rigs' NatFeats) alone: the detail */
static void note(const char *s)
{
	int n = (int)strlen(s);
	if (nf_on) {
		char b[262];
		int k = 0;
		const char *p;
		for (p = s; *p && k < 260; p++)		/* the console's lines without CR */
			if (*p != '\r')
				b[k++] = *p;
		b[k] = 0;
		nf_debug(b);
	}
	if (loglen + n < (int)sizeof(logbuf)) {
		memcpy(logbuf + loglen, s, (size_t)n);
		loglen += n;
	}
}

/* the screen and the log */
static void say(const char *s)
{
	screen(s);
	note(s);
}

/* short on the screen, whole in the log */
static void two(const char *shown, const char *logged)
{
	screen(shown);
	note(logged);
}

static void log_flush(void)
{
	long h = logfile_made ? Fopen("NETTEST.LOG", 1) : Fcreate("NETTEST.LOG", 0);
	if (h >= 0) {
		if (logfile_made)
			trap1_wlww(0x42, 0, (short)h, 2);	/* Fseek to the end */
		Fwrite((short)h, loglen, logbuf);
		Fclose((short)h);
	}
	logfile_made = 1;
	loglen = 0;
}

static u32 hz(void)
{
	return tos_hz200();
}

/* KB a second from bytes in ticks of the 200 Hz clock, as "123.4" */
static void kbs(char *b, int n, u32 bytes, u32 ticks)
{
	u32 tenths;
	if (!ticks)
		ticks = 1;
	tenths = (bytes / 64) * 2000 / 16 / ticks;
	snprintf(b, (size_t)n, "%lu.%lu", (unsigned long)(tenths / 10), (unsigned long)(tenths % 10));
}

static u32 kbs_whole(u32 bytes, u32 ticks)
{
	return ticks ? bytes / 1024 * 200 / ticks : 0;
}

static void ip_text(char *b, u32 ip)
{
	snprintf(b, 16, "%lu.%lu.%lu.%lu", (unsigned long)(ip >> 24), (unsigned long)((ip >> 16) & 255),
		 (unsigned long)((ip >> 8) & 255), (unsigned long)(ip & 255));
}

/* the numbers in s after its first word, into v (n at most): how many */
static int nums(const char *s, unsigned long *v, int n)
{
	int k = 0;
	while (*s && *s != ' ')
		s++;
	while (*s && k < n) {
		char *e;
		while (*s == ' ')
			s++;
		v[k] = (unsigned long)strtol(s, &e, 10);
		if (e == s)
			break;
		k++;
		s = e;
	}
	return k;
}

static int parse_ip(const char *s, u32 *ip)
{
	unsigned long v[4];
	char *e;
	int i;
	for (i = 0; i < 4; i++) {
		v[i] = strtol(s, &e, 10);
		if (e == s || v[i] > 255 || (i < 3 && *e != '.'))
			return 0;
		s = e + 1;
	}
	*ip = (u32)(v[0] << 24 | v[1] << 16 | v[2] << 8 | v[3]);
	return 1;
}

/* ---- the UDP channel to netbench.py: its commands and the data */
static u32 pi_ip;
static int web;		/* NETTEST 7's web mode: WEB on the command line, Return alone
			   at the Pi's address, or WEB=1 in NETTEST.INF */
static short uc = -1;
static char answer[200];
static u8 rx[2048] __attribute__((aligned(4)));
static u8 buf[4096] __attribute__((aligned(4)));

/* one datagram if there is one: its length, else -1 */
static int udp_recv(void)
{
	NDB *d;
	int n;
	short c = count(uc);
	/* nothing, or an error such as E_NODATA. (CNbyte_count is a 16-bit count: past 32 KB
	   queued it reads negative, and NETTEST 3 up to d8247f8f took that for
	   nothing, so after a flood on an ST it never read again) */
	if (c == 0 || (c < 0 && c > -100))	/* STinG's errors are small */
		return -1;
	d = get_ndb(uc);
	if (!d)
		return -1;
	n = d->len < sizeof(rx) ? d->len : (int)sizeof(rx);
	memcpy(rx, d->ndata, (size_t)n);
	kr_free(d->ptr);
	kr_free(d);
	return n;
}

static int wait_answer(const char *want, u32 ticks)
{
	u32 t0 = hz();
	size_t wl = strlen(want);
	while (hz() - t0 < ticks) {
		int n = udp_recv();
		if (n >= (int)wl && !memcmp(rx, want, wl)) {
			if (n > (int)sizeof(answer) - 1)
				n = (int)sizeof(answer) - 1;
			memcpy(answer, rx, (size_t)n);
			answer[n] = 0;
			return 1;
		}
	}
	return 0;
}

/* a command to the Pi, again until it answers (5 times, 0.5 s each) */
static int ask(const char *cmd, const char *want)
{
	int i, r, err = 0;
	for (i = 0; i < 8; i++) {
		r = udp_send(uc, cmd, (short)strlen(cmd));
		if (r < 0)
			err = r;
		if (wait_answer(want, 100))
			return 1;
	}
	if (err) {	/* STinG refused the command itself: say so */
		snprintf(line, sizeof(line), "   (STinG refused to send \"%s\": %d)\r\n", cmd, err);
		say(line);
	}
	return 0;
}

/* SOURCE: its SOURCING, or the flood itself if that was lost; asked again
   only after a quiet 1.5 s (netbench runs no second flood meanwhile) */
static int flood_first;	/* a 'D' ask_flood read: its length, for the count */

static int ask_flood(const char *cmd)
{
	int i;
	flood_first = 0;
	for (i = 0; i < 3; i++) {
		u32 t0 = hz();
		udp_send(uc, cmd, (short)strlen(cmd));
		while (hz() - t0 < 300) {
			int n = udp_recv();
			if (n >= 8 && !memcmp(rx, "SOURCING", 8))
				return 1;
			if (n > 5 && rx[0] == 'D') {
				flood_first = n;
				return 1;
			}
		}
	}
	return 0;
}

/* what the Pi sent and nobody read, read and let go, until 0.5 s go by
   with nothing; then until STinG's memory is back (what it still had to
   send has gone out), 10 s at most. A test never leaves STinG short */
static long mem0;

static void drain(void)
{
	u32 t0 = hz(), quiet = hz();
	while (hz() - quiet < 100 && hz() - t0 < 2000)
		if (udp_recv() >= 0)
			quiet = hz();
	while (mem0 && kr_free_total() < mem0 - 16384 && hz() - t0 < 2000)
		udp_recv();
}

/* ---- what STinG has */
static PORT *pi_port;

static int sane(const void *p)		/* a structure's address */
{
	u32 a = (u32)p;
	return a >= 0x400 && a < 0x40000000UL && !(a & 1);
}

static const char *str(const char *s)	/* a string's (any byte), or "?" */
{
	u32 a = (u32)s;
	return a >= 0x400 && a < 0x40000000UL ? s : "?";
}

static void part_setup(void)
{
	long mch = get_cookie(0x5F4D4348L), cpuc = get_cookie(0x5F435055L);
	static const char *machines[] = { "ST", "STE", "TT", "Falcon" };
	const char *m = "?";
	char a[16], b[16];
	if (mch >= 0) {
		int k = (int)(mch >> 16);
		m = k >= 0 && k < 4 ? machines[k] : "other";
	}
	snprintf(line, sizeof(line), "The machine: %s, a 680%02ld\r\n", m, cpuc > 0 ? cpuc : 0L);
	say(line);
	snprintf(line, sizeof(line), "STinG: %s %s\r\n", tpl->module ? tpl->module : "?", tpl->version ? tpl->version : "?");
	say(line);
	if (!cfg || !sane(cfg) || cfg->max_num_ports < 1 || cfg->max_num_ports > 64) {
		say("   its ports couldn't be read\r\n");
		return;
	}
	snprintf(line, sizeof(line), "   Delay: %d ms (STinG's thread rate)\r\n", cfg->thread_rate * 5);
	note(line);
	{
		LAYER *l;
		int n = 0;
		for (l = cfg->layers; l && sane(l) && n < 16; l = l->next, n++)
			if (str(l->name)[0] != '?' && !strcmp(l->name, "TCP")) {
				TCP_CONF *t = (TCP_CONF *)l;
				tcp_mss = t->mss;
				tcp_rwin = t->rcv_window;
				snprintf(line, sizeof(line), "   TCP.STX %s: MSS %u, receive window %u\r\n",
					 str(l->version), t->mss, t->rcv_window);
				say(line);
			}
	}
	{
		PORT *p;
		int n = 0;
		for (p = cfg->ports; p && sane(p) && n < 32; p = p->next, n++) {
			if (!p->active)
				continue;
			ip_text(a, p->ip_addr);
			ip_text(b, p->sub_mask);
			if (p->driver && sane(p->driver))
				snprintf(line, sizeof(line), "   port %s on: %s, mask %s, MTU %u; driver %s %s by %s\r\n", str(p->name), a,
					 b, (unsigned)(u16)p->mtu, str(p->driver->name), str(p->driver->version), str(p->driver->author));
			else
				snprintf(line, sizeof(line), "   port %s on: %s, mask %s, MTU %u\r\n", str(p->name), a, b, (unsigned)(u16)p->mtu);
			say(line);
			if (p->ip_addr && p->sub_mask && p->sub_mask != 0xffffffffUL &&
			    (p->ip_addr & p->sub_mask) == (pi_ip & p->sub_mask) && !pi_port)
				pi_port = p;
		}
	}
	if (web)
		;
	else if (pi_port) {
		snprintf(line, sizeof(line), "   to the Pi through port %s\r\n", str(pi_port->name));
		say(line);
	} else
		say("   no port on the Pi's network is on: STinG's routing decides\r\n");
}

/* the port's counts (STinG's, every driver) and AERANEC's own ('AT') */
typedef struct { u32 rx_calls, rx_time, tx_calls, tx_time, frames_in, frames_out, sent_per_poll_max, lost, rdc_late, tx_spins; } AT_STATS;

static void port_counts(const char *when)
{
	long st[3] = { 0, 0, 0 };
	AT_STATS at;
	if (cntrl(PORT_NAME, (u32)st, ('G' << 8) | 'S') == 0) {
		snprintf(line, sizeof(line), "   (port %s %s: %ld dropped, %ld KB sent, %ld KB received)\r\n", PORT_NAME, when,
			 st[0], st[1] / 1024, st[2] / 1024);
		note(line);
	}
	{	/* the driver's statistics (ENEC's table: ENEC.STX's and AERANEC's) */
		u16 *t = 0;
		if (cntrl(PORT_NAME, (u32)&t, ('E' << 8) | 'S') == 0 && t && sane(t)) {
			snprintf(line, sizeof(line), "   (driver %s: rx %u, tx %u, rx errors %u, tx errors %u, rx dropped %u, tx dropped %u, length %u, overruns %u, frame %u)\r\n",
				 when, t[0], t[1], t[2], t[3], t[4], t[5], t[8], t[9], t[11]);
			note(line);
		}
	}
	memset(&at, 0, sizeof(at));
	if (cntrl(PORT_NAME, (u32)&at, ('A' << 8) | 'T') == 0) {
		snprintf(line, sizeof(line), "   (AERANEC %s: frames in %lu out %lu, ring overruns %lu, late %lu)\r\n", when,
			 (unsigned long)at.frames_in, (unsigned long)at.frames_out, (unsigned long)at.lost, (unsigned long)at.rdc_late);
		note(line);
	}
	{	/* AERANEC 01.03 on: the card's ring, as the driver found its memory ('AC') */
		u32 ac[7] = { 0, 0, 0, 0, 0, 0, 0 };
		if (cntrl(PORT_NAME, (u32)ac, ('A' << 8) | 'C') == 0 && ac[6] > 0x47) {
			snprintf(line, sizeof(line), "   (AERANEC %s: the card's ring %lu pages, %lu full frames)\r\n", when,
				 (unsigned long)(ac[6] - 0x47), (unsigned long)((ac[6] - 0x47 - 1) / 6));
			note(line);
		}
	}
	{	/* AERANEC 01.02 on: frames its timer took off the card between polls ('AQ') */
		u32 aq[2] = { 0, 0 };
		if (cntrl(PORT_NAME, (u32)aq, ('A' << 8) | 'Q') == 0) {
			snprintf(line, sizeof(line), "   (AERANEC's timer %s: %lu frames taken between polls, the queue full %lu times)\r\n", when,
				 (unsigned long)aq[0], (unsigned long)aq[1]);
			note(line);
		}
	}
	{	/* AERANEC 01.06 on: the longest stretch it held interrupts off ('AH') */
		u32 ah[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
		static const char *const where[4] = { "-", "its timer", "receiving", "sending" };
		if (cntrl(PORT_NAME, (u32)ah, ('A' << 8) | 'H') == 0) {
			irq_off_us = ah[0];
			snprintf(line, sizeof(line), "   (AERANEC %s: the longest time with interrupts held off: %lu us, %s; its timer's work %lu us)\r\n",
				 when, (unsigned long)ah[0], where[ah[1] & 3], (unsigned long)ah[5]);
			note(line);
		}
	}
}

/* what the driver counted in one part: a snapshot before and after (NETTEST 4) */
typedef struct { int gs, es, at, aq, ac, ap; long dropped; u16 rx, tx, rxdrop, ovr; u32 fin, fout, lost, aqf, aqfull, acv[7], apv[4]; } SNAP;

/* 'AP' (AERANEC 01.05 on): what the port's start found on the card's page 3
   and in its EEPROM, and the carrier (RSR's DFR) at each send */
typedef struct {
	u8 ver, cr0, cr3, e_before, e_c0, cfg[5], cfg2_t, cfg2_r, cfg3_w, e_00, id0, id1;
	u16 ee[5];
	u8 ee_dummy, e_80;
	u32 sends, dfr, reserved[2];
	u8 want_full, spare[3];
	u8 p0[4];	/* page 0's registers 1, 3, 5, 6 */
} AP_BLOCK;

static int ap_get(AP_BLOCK *b)
{
	memset(b, 0, sizeof(*b));
	return cntrl(PORT_NAME, (u32)b, ('A' << 8) | 'P') == 0 && b->ver == 1;
}

static void snap(SNAP *n)
{
	long st[3] = { 0, 0, 0 };
	u16 *t = 0;
	AT_STATS at;
	u32 aq[2] = { 0, 0 };
	memset(n, 0, sizeof(*n));
	if ((n->gs = cntrl(PORT_NAME, (u32)st, ('G' << 8) | 'S') == 0) != 0)
		n->dropped = st[0];
	if ((n->es = cntrl(PORT_NAME, (u32)&t, ('E' << 8) | 'S') == 0 && t && sane(t)) != 0) {
		n->rx = t[0];
		n->tx = t[1];
		n->rxdrop = t[4];
		n->ovr = t[9];
	}
	memset(&at, 0, sizeof(at));
	if ((n->at = cntrl(PORT_NAME, (u32)&at, ('A' << 8) | 'T') == 0) != 0) {
		n->fin = at.frames_in;
		n->fout = at.frames_out;
		n->lost = at.lost;
	}
	if ((n->aq = cntrl(PORT_NAME, (u32)aq, ('A' << 8) | 'Q') == 0) != 0) {
		n->aqf = aq[0];
		n->aqfull = aq[1];
	}
	n->ac = cntrl(PORT_NAME, (u32)n->acv, ('A' << 8) | 'C') == 0;	/* AERANEC 01.03 on */
	{
		AP_BLOCK b;
		if ((n->ap = ap_get(&b)) != 0) {	/* AERANEC 01.05 on */
			n->apv[0] = b.sends;
			n->apv[1] = b.dfr;
		}
	}
}

/* what went wrong in a part, for the screen: "" when nothing did */
static char trouble[120];

static void trouble_add(const char *what, unsigned long n)
{
	int k = (int)strlen(trouble);
	if (n)
		snprintf(trouble + k, sizeof(trouble) - (size_t)k, "%s%lu %s", k ? ", " : "", n, what);
}

/* the driver's counts in a part: all of them to the log, and in trouble
   what went wrong (NETTEST 9) */
static void delta_quiet(const char *what, const SNAP *a)
{
	SNAP b;
	int k = 0;
	trouble[0] = 0;
	snap(&b);
	if (b.es) {
		trouble_add("overruns", (u16)(b.ovr - a->ovr));
		trouble_add("dropped by the driver", (u16)(b.rxdrop - a->rxdrop));
	} else if (b.at)
		trouble_add("overruns", (unsigned long)(b.lost - a->lost));
	if (b.gs)
		trouble_add("dropped by STinG", (unsigned long)(b.dropped - a->dropped));
	if (b.ac) {
		trouble_add("bad CRC", (unsigned long)(b.acv[0] - a->acv[0]));
		trouble_add("missed", (unsigned long)(b.acv[2] - a->acv[2]));
		trouble_add("sends given up", (unsigned long)(b.acv[4] - a->acv[4]));
	}
	k = snprintf(line, sizeof(line), "   (%s:", what);
	if (b.es)
		k += snprintf(line + k, sizeof(line) - k, " frames in %u out %u, overruns %u, rx dropped %u",
			      (u16)(b.rx - a->rx), (u16)(b.tx - a->tx), (u16)(b.ovr - a->ovr), (u16)(b.rxdrop - a->rxdrop));
	else if (b.at)
		k += snprintf(line + k, sizeof(line) - k, " frames in %lu out %lu, overruns %lu",
			      (unsigned long)(b.fin - a->fin), (unsigned long)(b.fout - a->fout), (unsigned long)(b.lost - a->lost));
	if (b.gs)
		k += snprintf(line + k, sizeof(line) - k, ", STinG dropped %ld", b.dropped - a->dropped);
	if (b.aq)
		k += snprintf(line + k, sizeof(line) - k, ", the timer took %lu, its queue full %lu",
			      (unsigned long)(b.aqf - a->aqf), (unsigned long)(b.aqfull - a->aqfull));
	snprintf(line + k, sizeof(line) - k, ")\r\n");
	note(line);
	if (b.ac) {
		snprintf(line, sizeof(line), "   (the card in it: %lu bad CRC, %lu misaligned, %lu missed; sending, %lu collisions, %lu given up, %lu late)\r\n",
			 (unsigned long)(b.acv[0] - a->acv[0]), (unsigned long)(b.acv[1] - a->acv[1]), (unsigned long)(b.acv[2] - a->acv[2]),
			 (unsigned long)(b.acv[3] - a->acv[3]), (unsigned long)(b.acv[4] - a->acv[4]), (unsigned long)(b.acv[5] - a->acv[5]));
		note(line);
	}
	if (b.ap) {
		int k2 = snprintf(line, sizeof(line), "   (the carrier: heard at %lu of %lu sends",
				  (unsigned long)(b.apv[1] - a->apv[1]), (unsigned long)(b.apv[0] - a->apv[0]));
		snprintf(line + k2, sizeof(line) - k2, ")\r\n");
		note(line);
	}
}

/* the same, with a line on the screen when something went wrong */
static void delta(const char *what, const SNAP *a)
{
	delta_quiet(what, a);
	if (trouble[0]) {
		char t[160];
		snprintf(t, sizeof(t), "   the driver: %s\r\n", trouble);
		screen(t);
	}
}

/* AERANEC 01.05: the card's page 3 and EEPROM, as the port's start found
   them ('AP'). FUDUP (CONFIG3 bit 6) is read only on an RTL8019AS: it comes
   from the EEPROM's CONFIG3 byte */
static void ap_report(void)
{
	AP_BLOCK b;
	u8 mac[6];
	int i, order = 0;	/* the EEPROM's byte order: 1 high byte first, 2 low */
	if (!ap_get(&b))
		return;
	snprintf(line, sizeof(line), "   AERANEC: page 3: CR $%02x (in page 0 $%02x), 9346CR $%02x, after $C0 $%02x, after $00 $%02x\r\n",
		 b.cr3, b.cr0, b.e_before, b.e_c0, b.e_00);
	note(line);
	snprintf(line, sizeof(line), "   AERANEC: page 3: CONFIG0 $%02x, CONFIG1 $%02x, CONFIG2 $%02x, CONFIG3 $%02x, CONFIG4 $%02x\r\n",
		 b.cfg[0], b.cfg[1], b.cfg[2], b.cfg[3], b.cfg[4]);
	note(line);
	snprintf(line, sizeof(line), "   AERANEC: page 0 at the same offsets: 1 $%02x, 3 $%02x, 5 $%02x, 6 $%02x; ID at $0A-$0B $%02x $%02x\r\n",
		 b.p0[0], b.p0[1], b.p0[2], b.p0[3], b.id0, b.id1);
	note(line);
	{	/* the page select over the cartridge port: what page 3 must read */
		int ok_cr = (b.cr3 & 0xc0) == 0xc0,	/* its other bits as the chip has them ($e3 seen) */ ok_e = (b.e_c0 & 0xc0) == 0xc0 && (b.e_00 & 0xc0) == 0,
		    ok_c0 = (b.cfg[0] & 0x03) == 0, ok_c2 = (u8)(b.cfg2_t ^ b.cfg[2]) == 0x20 && b.cfg2_r == b.cfg[2];
		snprintf(line, sizeof(line), "   AERANEC: page 3 reached: CR %s, 9346CR %s, CONFIG0 %s, CONFIG2's write %s: %s\r\n",
			 ok_cr ? "ok" : "NO", ok_e ? "ok" : "NO", ok_c0 ? "ok" : "NO", ok_c2 ? "ok" : "NO",
			 ok_cr && ok_e && ok_c0 && ok_c2 ? "CONFIG3 is CONFIG3" : "page 3 NOT shown to be reached");
		note(line);
	}
	snprintf(line, sizeof(line), "   AERANEC: page 3: at EEM 11: CONFIG2 $%02x -> $%02x -> $%02x (BSELB written over and back), CONFIG3 $%02x\r\n",
		 b.cfg[2], b.cfg2_t, b.cfg2_r, b.cfg3_w);
	note(line);
	snprintf(line, sizeof(line), "   AERANEC: page 3: %s, %s mode, ID '%c%c' ($%02x $%02x)\r\n",
		 (b.cfg[0] & 0xc0) == 0xc0 ? "an RTL8019" : "an RTL8019A or AS",
		 (b.cfg[0] & 0x08) ? "jumper" : (b.cfg[3] & 0x80) ? "Plug and Play" : "jumperless",
		 b.id0 >= 0x20 && b.id0 < 0x7f ? b.id0 : '?', b.id1 >= 0x20 && b.id1 < 0x7f ? b.id1 : '?', b.id0, b.id1);
	note(line);
	snprintf(line, sizeof(line), "   AERANEC: page 3: EEPROM words 0-4 $%04x $%04x $%04x $%04x $%04x (9346CR at EEM 10 $%02x, the READ's 0 %s)\r\n",
		 b.ee[0], b.ee[1], b.ee[2], b.ee[3], b.ee[4], b.e_80, b.ee_dummy ? "missing" : "there");
	note(line);
	if (cntrl(PORT_NAME, (u32)mac, ('E' << 8) | 'N') == 0) {
		for (i = 0; i < 3; i++)
			if (b.ee[2 + i] != (u16)(mac[2 * i] << 8 | mac[2 * i + 1]))
				break;
		if (i == 3)
			order = 1;
		for (i = 0; i < 3 && !order; i++)
			if (b.ee[2 + i] != (u16)(mac[2 * i + 1] << 8 | mac[2 * i]))
				break;
		if (i == 3 && !order)
			order = 2;
	}
	if (order) {
		u8 c3 = order == 1 ? (u8)(b.ee[1] >> 8) : (u8)b.ee[1];
		snprintf(line, sizeof(line), "   AERANEC: the EEPROM holds the card's address (%s byte first): its CONFIG3 byte $%02x, %s duplex\r\n",
			 order == 1 ? "high" : "low", c3, (c3 & 0x40) ? "full" : "half");
	} else
		snprintf(line, sizeof(line), "   AERANEC: the EEPROM's words don't hold the card's address: no EEPROM, or not read\r\n");
	note(line);
}

/* ---- 1 ping, through STinG's ICMP */
static volatile short ping_seq_back = -1, icmp_seen, icmp_what;

static short icmp_in(IP_DGRAM *d)
{
	u16 *p = (u16 *)d->pkt_data;
	short a[2];
	icmp_seen++;
	icmp_what = (short)p[0];
	if (d->pkt_length < 8 || p[0] != 0 || p[2] != 0xae7a)
		return 0;
	ping_seq_back = (short)p[3];
	put_long(a, (u32)d);
	call(T_ICMP_DISCARD, a, 2);
	return 1;
}

static void part_ping(void)
{
	short a[7];
	u16 data[32];
	u32 t0, t, n = 0, lost = 0, i;
	say("\r\n1. Ping (50)\r\n");
	put_long(a, (u32)icmp_in);
	a[2] = 0;			/* HNDLR_SET */
	if (!tpl->fn[T_ICMP_SEND] || !(short)call(T_ICMP_HANDLER, a, 3)) {
		say("   STinG takes no ICMP handler here: no pings\r\n");
		return;
	}
	t0 = hz();
	for (i = 0; i < 50; i++) {
		u32 tp = hz();
		short r;
		memset(data, 0x5a, sizeof(data));
		data[0] = 0xae7a;
		data[1] = (u16)i;
		ping_seq_back = -1;
		put_long(a, pi_ip);
		a[2] = 8 << 8;		/* echo request (a byte argument: move.b to -(sp), its word's high byte) */
		a[3] = 0;		/* its code */
		put_long(a + 4, (u32)data);
		a[6] = 56;
		r = (short)call(T_ICMP_SEND, a, 7);
		if (r < 0) {
			snprintf(line, sizeof(line), "   ICMP_send: %s\r\n", err_text(r));
			say(line);
			break;
		}
		while (ping_seq_back != (short)i && hz() - tp < 200)
			;
		if (ping_seq_back == (short)i)
			n++;
		else
			lost++;
	}
	t = hz() - t0;
	put_long(a, (u32)icmp_in);
	a[2] = 2;			/* HNDLR_REMOVE */
	call(T_ICMP_HANDLER, a, 3);
	snprintf(line, sizeof(line), "   50 pings: %lu answered, %lu lost, %lu.%lu ms a round trip on average\r\n",
		 (unsigned long)n, (unsigned long)lost, (unsigned long)(t / 10), (unsigned long)(t % 10));
	say(line);
	if (!n) {
		snprintf(line, sizeof(line), "   (%d ICMP messages came back, the last %04X)\r\n", icmp_seen, (unsigned)(u16)icmp_what);
		say(line);
	}
}

/* ---- 2 the Falcon sends UDP */
static void part_send(void)
{
	static const int sizes[2] = { 1472, 512 };
	int k;
	say("\r\n2. UDP to the Pi (4 s each)\r\n");
	for (k = 0; k < 2; k++) {
		u32 seq = 0, t0, t, sent = 0;
		u8 *d = buf;
		char a[16], b[16];
		short r = 0;
		drain();
		if (!ask("SINK", "SINKING")) {
			say("   the Pi's netbench.py doesn't answer (is it running?)\r\n");
			return;
		}
		memset(d, 0x5a, (size_t)sizes[k]);
		d[0] = 'D';
		t0 = hz();
		do {
			d[1] = (u8)(seq >> 24);
			d[2] = (u8)(seq >> 16);
			d[3] = (u8)(seq >> 8);
			d[4] = (u8)seq;
			if (kr_free_total() < mem0 / 2)	/* half of STinG's memory queued: wait */
				continue;
			r = udp_send(uc, d, (short)sizes[k]);
			if (r >= 0) {
				seq++;
				sent += (u32)sizes[k];
			}
		} while ((t = hz() - t0) < 800);
		kbs(a, sizeof(a), sent, t);
		/* what STinG still holds goes out before SINKEND, which waits for it */
		if (ask("SINKEND", "SINKSTAT")) {
			unsigned long v[3] = { 0, 0, 1 };
			nums(answer, v, 3);
			kbs(b, sizeof(b), (u32)v[0], (u32)(v[2] / 5 ? v[2] / 5 : 1));
			char t[100];
			snprintf(line, sizeof(line), "   %4d bytes: handed to STinG %s KB/s (%lu datagrams); the Pi got %lu (%lu lost), %s KB/s\r\n",
				 sizes[k], a, (unsigned long)seq, v[1],
				 (unsigned long)(seq > v[1] ? seq - v[1] : 0), b);
			snprintf(t, sizeof(t), "   %4d bytes: %s KB/s sent, the Pi got %s KB/s, %lu lost\r\n", sizes[k], a, b,
				 (unsigned long)(seq > v[1] ? seq - v[1] : 0));
			two(t, line);
			{
				u32 v2 = kbs_whole((u32)v[0], (u32)(v[2] / 5 ? v[2] / 5 : 1));
				if (v2 > best_tx)
					best_tx = v2;
			}
		} else {
			snprintf(line, sizeof(line), "   %4d bytes: handed to STinG %s KB/s; no count from the Pi\r\n", sizes[k], a);
			say(line);
		}
		log_flush();
	}
}

/* ---- 3 the Pi sends UDP */
static u32 best_rx;

static void part_receive(void)
{
	static const int rates[] = { 50, 100, 150, 200, 300, 400, 600, 800 };
	unsigned k;
	int bad = 0;
	say("\r\n6. UDP from the Pi, 1472 bytes (3 s at each rate)\r\n");
	for (k = 0; k < sizeof(rates) / sizeof(rates[0]) && bad < 2; k++) {
		char cmd[60], a[16];
		u32 got = 0, n = 0, t0, t1 = 0, first = 1;
		unsigned long sent = 0;
		int r;
		drain();
		snprintf(cmd, sizeof(cmd), "SOURCE %d 3000 1472", rates[k]);
		if (!ask_flood(cmd)) {
			say("   the Pi's netbench.py doesn't answer\r\n");
			port_counts("then");
			return;
		}
		t0 = hz();
		if (flood_first) {
			t0 = hz();
			first = 0;
			got = (u32)flood_first;
			n = 1;
			t1 = t0;
		}
		for (;;) {
			r = udp_recv();
			if (r > 5 && rx[0] == 'D') {
				if (first) {
					t0 = hz();
					first = 0;
				}
				got += (u32)r;
				n++;
				t1 = hz();
			} else if (r >= 9 && !memcmp(rx, "SOURCEEND", 9)) {
				unsigned long v[2] = { 0, 0 };
				memcpy(answer, rx, (size_t)(r < 199 ? r : 199));
				answer[r < 199 ? r : 199] = 0;
				nums(answer, v, 2);
				sent = v[0];
				break;
			}
			if (hz() - t0 > 1800)	/* the flood's 3 s and its SOURCEEND's second, and room */
				break;
		}
		kbs(a, sizeof(a), got, t1 > t0 ? t1 - t0 : 1);
		{
			u32 lost = sent > n ? (u32)sent - n : 0;
			u32 pct = sent ? lost * 1000 / (u32)sent : 0;
			snprintf(line, sizeof(line), "   %4d KB/s asked: %s KB/s arrived, %lu of %lu lost (%lu.%lu%%)\r\n", rates[k], a,
				 (unsigned long)lost, sent, (unsigned long)(pct / 10), (unsigned long)(pct % 10));
			say(line);
			if (sent && lost == 0) {
				u32 v = kbs_whole(got, t1 > t0 ? t1 - t0 : 1);
				if (v > best_rx)
					best_rx = v;
			}
			if (!sent || pct > 600)	/* far past what this machine takes: the ladder ends */
				bad = 2;
		}
		log_flush();
	}
}

/* ---- 4 echo */
static void part_echo(void)
{
	AT_STATS at0, at1;
	int have_at;
	u32 t0, t, n = 0, lost = 0, seq = 0;
	u8 *d = buf;
	char a[16];
	say("\r\n3. Echo: 1472 bytes there and back (3 s)\r\n");
	drain();
	if (!ask("ECHO", "ECHOING")) {
		say("   the Pi's netbench.py doesn't answer\r\n");
		port_counts("then");
		return;
	}
	memset(d, 0x33, 1472);
	memset(&at0, 0, sizeof(at0));
	have_at = cntrl(PORT_NAME, (u32)&at0, ('A' << 8) | 'T') == 0;
	t0 = hz();
	do {
		u32 tp;
		int ok = 0;
		d[0] = 'E';
		d[1] = (u8)(seq >> 24);
		d[2] = (u8)(seq >> 16);
		d[3] = (u8)(seq >> 8);
		d[4] = (u8)seq;
		udp_send(uc, d, 1472);
		tp = hz();
		while (hz() - tp < 40) {
			int r = udp_recv();
			if (r == 1472 && rx[0] == 'E' && rx[1] == d[1] && rx[2] == d[2] && rx[3] == d[3] && rx[4] == d[4]) {
				ok = 1;
				break;
			}
		}
		if (ok)
			n++;
		else
			lost++;
		seq++;
	} while ((t = hz() - t0) < 600);
	ask("ECHOEND", "ECHOSTOP");
	if (n)
		echo_ms10 = t * 50 / n;
	kbs(a, sizeof(a), n * 1472, t);
	snprintf(line, sizeof(line), "   %lu round trips (%lu lost), %lu a second: %s KB/s each way\r\n", (unsigned long)n,
		 (unsigned long)lost, (unsigned long)(n * 200 / (t ? t : 1)), a);
	say(line);
	if (have_at && cntrl(PORT_NAME, (u32)&at1, ('A' << 8) | 'T') == 0) {
		u32 rc = at1.rx_calls - at0.rx_calls, tc = at1.tx_calls - at0.tx_calls;
		u32 rt = (at1.rx_time - at0.rx_time) * 10 / 384, tt = (at1.tx_time - at0.tx_time) * 10 / 384;
		snprintf(line, sizeof(line), "   (AERANEC in it: %lu receive calls, %lu ms; %lu send calls, %lu ms)\r\n",
			 (unsigned long)rc, (unsigned long)rt, (unsigned long)tc, (unsigned long)tt);
		note(line);
	}
}

/* ---- 5 TCP, the Falcon sends */
static u32 best_tcp_tx, best_tcp_rx;

static int tcp_connect(u16 obuf, const char *cmd)
{
	short cn = tcp_open(pi_ip, 8799, obuf), r;
	u32 t0;
	if (cn < 0) {
		snprintf(line, sizeof(line), "   TCP_open: %s\r\n", err_text(cn));
		say(line);
		return -1;
	}
	r = tcp_wait(cn, TESTABLISH, 10);
	if (r < 0) {
		snprintf(line, sizeof(line), "   no TCP connection to the Pi's port 8799 (netbench running there?): %s\r\n", err_text(r));
		say(line);
		tcp_close(cn);
		return -1;
	}
	t0 = hz();
	while ((r = tcp_send(cn, cmd, (short)strlen(cmd))) == E_OBUFFULL && hz() - t0 < 1000)
		;
	return cn;
}

static void part_tcp_send(void)
{
	static const u16 obufs[3] = { 4380, 8760, 17520 };
	int k;
	unsigned long seen = 0;
	say("\r\n4. TCP to the Pi (3 s each)\r\n");
	for (k = 0; k < (int)sizeof(buf); k++)
		buf[k] = (u8)k;
	drain();
	if (ask("TCPSTAT", "TCPSTAT")) {
		unsigned long v[3] = { 0, 0, 0 };
		nums(answer, v, 3);
		seen = v[2];
	}
	for (k = 0; k < 3; k++) {
		u32 t0, t1 = 0, sent = 0, full = 0;
		TCPIB ib;
		char a[16], b[16], t[100];
		short cn, r;
		drain();
		cn = tcp_connect(obufs[k], "SINK\n");
		if (cn < 0)
			break;
		t0 = hz();
		while (hz() - t0 < 600) {
			r = tcp_send(cn, buf, 1460);
			if (r == 0)
				sent += 1460;
			else if (r == E_OBUFFULL || r == -6)	/* full, or STinG's memory short: wait */
				full++;
			else {
				snprintf(line, sizeof(line), "   TCP_send: %s\r\n", err_text(r));
				say(line);
				break;
			}
		}
		/* timed until the Pi has acknowledged it all */
		ib.unacked = 1;
		while (hz() - t0 < 600 + 2000) {
			if (tcp_info(cn, &ib) < 0 || ib.unacked == 0)
				break;
		}
		t1 = hz();
		tcp_info(cn, &ib);
		tcp_close(cn);
		kbs(a, sizeof(a), sent, t1 - t0);
		{
			unsigned long v[3] = { 0, 1, 0 };
			int tries;
			for (tries = 0; tries < 10; tries++) {
				u32 tw = hz();
				while (hz() - tw < 100)
					;
				drain();
				if (ask("TCPSTAT", "TCPSTAT")) {
					int got = nums(answer, v, 3);
					if (got < 3 || v[2] != seen)	/* (an older netbench: no count) */
						break;
				}
			}
			seen = v[2];
			kbs(b, sizeof(b), (u32)v[0], (u32)(v[1] / 5 ? v[1] / 5 : 1));
			snprintf(line, sizeof(line), "   output buffer %5u: %s KB/s (%lu KB), the Pi got %lu bytes (%s KB/s); round trip %lu ms%s\r\n",
				 (unsigned)obufs[k], a, (unsigned long)(sent / 1024), v[0], b, (unsigned long)ib.srtt,
				 ib.unacked ? ", not all acknowledged in 10 s" : "");
			snprintf(t, sizeof(t), "   buffer %5u: %s KB/s, the Pi %s KB/s, round trip %lu ms%s\r\n",
				 (unsigned)obufs[k], a, b, (unsigned long)ib.srtt, ib.unacked ? ", not all acknowledged" : "");
		}
		two(t, line);
		if (!ib.unacked) {
			u32 v = kbs_whole(sent, t1 - t0);
			if (v > best_tcp_tx)
				best_tcp_tx = v;
		}
		(void)full;
		log_flush();
	}
}

/* ---- 6 TCP, the Pi sends */
static u32 write_kb;	/* WRITEKB=: every that many KB read, that many written to DISK.TMP
			   beside the program (a program saving what it fetched) */
static u32 write_most;	/* the longest such write, in 200 Hz ticks */
static u32 hold_ms;	/* HOLDMS=, with WRITEKB=: in place of the write, every interrupt
			   held off that long (SR $2700), as a disk driver may while it
			   moves a sector run: no 200 Hz tick, no STinG, no driver timer */

/* (supervisor) every interrupt off for hold_ms, timed by MFP timer C's count,
   which runs on meanwhile (192 a 5 ms tick, counting down) */
static long hold_fn(void)
{
	volatile u8 *tcdr = (volatile u8 *)0xfffffa23L;
	u32 ticks = 0, want = hold_ms / 5;
	u8 was = *tcdr, now;
	unsigned short sr;
	__asm__ volatile ("move.w %%sr,%0\n\tmove.w #0x2700,%%sr" : "=d" (sr));
	while (ticks < want) {
		now = *tcdr;
		if (now > was)		/* came round: a tick */
			ticks++;
		was = now;
	}
	__asm__ volatile ("move.w %0,%%sr" : : "d" (sr));
	return 0;
}

static u32 read_ticks;	/* the rigs: READMS= in NETTEST.INF, a program busy after each read
			   (writing to a disk) for that long: STinG's window shut meanwhile */
static void part_tcp_receive(void)
{
	int k;
	unsigned long srcn = 0;
	say("\r\n5. TCP from the Pi, read and checked (5 runs of 3 s)\r\n");
	drain();
	if (ask("SRCSTAT", "SRCSTAT")) {
		unsigned long v[1] = { 0 };
		nums(answer, v, 1);
		srcn = v[0];
	}
	for (k = 0; k < 5; k++) {
		u32 t0, tfirst = 0, tlast = 0, got = 0, wrong = 0, stall = 0, wrote_at = 0;
		int eof = 0;
		unsigned long resent = 0;
		char a[16];
		short cn;
		SNAP s0;
		drain();
		snap(&s0);
		cn = tcp_connect(0, "SOURCE 3000\n");
		if (cn < 0)
			break;
		t0 = hz();
		while (hz() - t0 < 2000) {
			short c = count(cn);
			if (c > 0) {
				short n = get_block(cn, buf, c > (short)sizeof(buf) ? (short)sizeof(buf) : c);
				if (n > 0) {
					short i;
					for (i = 0; i < n; i++)
						if (buf[i] != (u8)(got + (u32)i))
							wrong++;
					if (!tfirst)
						tfirst = hz();
					else if (hz() - tlast > stall)
						stall = hz() - tlast;
					tlast = hz();
					got += (u32)n;
					if (read_ticks) {
						u32 tb = hz();
						while (hz() - tb < read_ticks)
							;
					}
					if (write_kb && got - wrote_at >= write_kb * 1024) {
						long h = hold_ms ? -1 : Fcreate("DISK.TMP", 0);
						u32 tw = hz(), left = write_kb * 1024;
						wrote_at = got;
						if (hold_ms)
							Supexec(hold_fn);
						if (h >= 0) {
							while (left) {
								u32 k = left > sizeof(buf) ? sizeof(buf) : left;
								if (Fwrite((short)h, (long)k, buf) != (long)k)
									break;
								left -= k;
							}
							Fclose((short)h);
						}
						if (hz() - tw > write_most)
							write_most = hz() - tw;
					}
				}
			} else if (c == E_EOF || (c < 0 && c != E_NODATA)) {
				eof = c == E_EOF;
				break;
			}
		}
		tcp_close(cn);
		kbs(a, sizeof(a), got, tlast > tfirst ? tlast - tfirst : 1);
		snprintf(line, sizeof(line), "   run %d: %s KB/s (%lu KB), %lu wrong, the longest wait %lu ms%s\r\n", k + 1, a,
			 (unsigned long)(got / 1024), (unsigned long)wrong, (unsigned long)stall * 5, eof ? "" : " (no end from the Pi)");
		note(line);
		{	/* the Pi's side (netbench 4): its Linux's count of segments sent again */
			int tries;
			resent = 0;
			for (tries = 0; tries < 10; tries++) {
				unsigned long v[6] = { 0, 0, 0, 0, 0, 0 };
				u32 tw = hz();
				while (hz() - tw < 40)
					;
				drain();
				if (!ask("SRCSTAT", "SRCSTAT"))
					break;
				if (nums(answer, v, 6) == 6 && v[0] != srcn) {
					srcn = v[0];
					resent = v[2];
					snprintf(line, sizeof(line), "      the Pi: %lu bytes, %lu segments sent again, its longest wait %lu ms, rto %lu ms\r\n",
						 v[1], v[2], v[3], v[4]);
					note(line);
					break;
				}
			}
		}
		if (write_kb) {
			if (hold_ms)
				snprintf(line, sizeof(line), "      every interrupt held off %lu ms every %lu KB\r\n",
					 (unsigned long)hold_ms, (unsigned long)write_kb);
			else
				snprintf(line, sizeof(line), "      writing %lu KB to the disk every %lu KB: the longest write %lu ms\r\n",
					 (unsigned long)write_kb, (unsigned long)write_kb, (unsigned long)write_most * 5);
			note(line);
			write_most = 0;
		}
		delta_quiet("the driver in it", &s0);
		{	/* the screen: one line a run, what went wrong on it */
			char t[200];
			int n = snprintf(t, sizeof(t), "   run %d: %s KB/s, the longest wait %lu ms", k + 1, a, (unsigned long)stall * 5);
			if (wrong)
				n += snprintf(t + n, sizeof(t) - (size_t)n, ", %lu bytes WRONG", (unsigned long)wrong);
			if (!eof)
				n += snprintf(t + n, sizeof(t) - (size_t)n, ", no end from the Pi");
			if (resent)
				n += snprintf(t + n, sizeof(t) - (size_t)n, ", %lu sent again", resent);
			if (trouble[0])
				n += snprintf(t + n, sizeof(t) - (size_t)n, "; %s", trouble);
			snprintf(t + n, sizeof(t) - (size_t)n, "\r\n");
			screen(t);
		}
		if ((u32)stall * 5 > tcp_wait_ms)
			tcp_wait_ms = (u32)stall * 5;
		if (got && tlast > tfirst) {
			u32 v = kbs_whole(got, tlast - tfirst);
			if (v > best_tcp_rx)
				best_tcp_rx = v;
		}
		log_flush();
	}
}

/* ---- NETTEST 7's web mode: no Pi needed. Plain HTTP/1.1 downloads from a
   speed test server on the internet, each on a fresh TCP connection, with
   the card's own counts around each: whether the card's duplex matches the
   switch's port shows in them */
typedef struct { const char *host, *path; u32 want; } WEBSRV;
static const WEBSRV web_servers[] = {
	{ "speed.cloudflare.com", "/__down?bytes=2000000", 2000000 },
	{ "ipv4.download.thinkbroadband.com", "/5MB.zip", 2000000 },	/* 5,242,880 bytes: 2,000,000 read */
};
#define WEB_RUNS	5

static short resolve(const char *name, u32 *ip)
{
	short a[7];
	if (parse_ip(name, ip))
		return 1;
	put_long(a, (u32)name);
	put_long(a + 2, 0);		/* no real name wanted */
	put_long(a + 4, (u32)ip);
	a[6] = 1;			/* one address */
	return (short)call(T_RESOLVE, a, 7);
}

/* the header's value for name (a "Name: value" line), or NULL */
static const char *hdr_value(const char *h, const char *name)
{
	size_t n = strlen(name);
	const char *p = h;
	while ((p = strstr(p, "\r\n")) != NULL) {
		p += 2;
		if (!strncasecmp(p, name, n) && p[n] == ':') {
			p += n + 1;
			while (*p == ' ')
				p++;
			return p;
		}
	}
	return NULL;
}

/* one download: 1 done (its figures in *got, *ticks, *stall), 0 the server
   didn't answer as it should (*why says how), -1 the connection failed */
static char why[100];

static int web_get(const WEBSRV *s, u32 ip, u32 *got, u32 *ticks, u32 *stall)
{
	static char hdr[8192];	/* Cloudflare's answer has some 1.5 KB of header lines */
	char req[200];
	int hn = 0, inbody = 0, status = 0;
	u32 tfirst = 0, tlast = 0, t0, len = 0xffffffffUL, want = s->want;
	short cn, r;
	*got = *ticks = *stall = 0;
	why[0] = 0;
	cn = tcp_open(ip, 80, 4380);
	if (cn < 0) {
		snprintf(why, sizeof(why), "TCP_open: %s", err_text(cn));
		return -1;
	}
	r = tcp_wait(cn, TESTABLISH, 15);
	if (r < 0) {
		snprintf(why, sizeof(why), "no connection to port 80: %s", err_text(r));
		tcp_close(cn);
		return -1;
	}
	snprintf(req, sizeof(req), "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: NETTEST/7\r\nAccept: */*\r\n"
		 "Connection: close\r\n\r\n", s->path, s->host);
	t0 = hz();
	while ((r = tcp_send(cn, req, (short)strlen(req))) == E_OBUFFULL && hz() - t0 < 1000)
		;
	if (r < 0) {
		snprintf(why, sizeof(why), "TCP_send: %s", err_text(r));
		tcp_close(cn);
		return -1;
	}
	t0 = tlast = hz();
	for (;;) {
		short c = count(cn);
		if (c > 0) {
			short n = get_block(cn, buf, c > (short)sizeof(buf) ? (short)sizeof(buf) : c);
			short off = 0;
			if (n <= 0)
				continue;
			if (!inbody) {	/* the header: up to its blank line */
				while (off < n && hn < (int)sizeof(hdr) - 1) {
					hdr[hn++] = (char)buf[off++];
					if (hn >= 4 && !memcmp(hdr + hn - 4, "\r\n\r\n", 4))
						break;
				}
				hdr[hn] = 0;
				if (hn < 4 || memcmp(hdr + hn - 4, "\r\n\r\n", 4)) {
					if (hn >= (int)sizeof(hdr) - 1) {
						snprintf(why, sizeof(why), "a header too long");
						break;
					}
					continue;
				}
				if (strncmp(hdr, "HTTP/1.", 7) || hn < 12)
					status = -1;
				else
					status = atoi(hdr + 9);
				if (status != 200) {
					char *e = strstr(hdr, "\r\n");
					if (e)
						*e = 0;
					snprintf(why, sizeof(why), "the server answered \"%.60s\"", hdr);
					break;
				}
				{
					const char *v = hdr_value(hdr, "Content-Length");
					if (v)
						len = (u32)strtol(v, NULL, 10);
				}
				if (len < want)
					want = len;
				inbody = 1;
				tfirst = tlast = hz();
			} else if (hz() - tlast > *stall)
				*stall = hz() - tlast;
			if (n > off) {
				*got += (u32)(n - off);
				tlast = hz();
			}
			if (*got >= want)
				break;
		} else if (c == E_EOF || (c < 0 && c != E_NODATA)) {
			if (!inbody)
				snprintf(why, sizeof(why), "the connection closed before an answer");
			break;
		}
		if (hz() - tlast > 6000) {	/* 30 s with nothing */
			snprintf(why, sizeof(why), "nothing came for 30 s");
			break;
		}
	}
	tcp_close(cn);
	*ticks = tlast > tfirst ? tlast - tfirst : 1;
	if (!inbody)
		return 0;
	if (*got < want && !why[0])
		snprintf(why, sizeof(why), "the connection ended at %lu bytes", (unsigned long)*got);
	return 1;
}

/* the downloads' sums */
static u32 w_crc, w_coll, w_missed, w_best, w_worst = 0xffffffffUL, w_stall;
static int w_runs, w_have_ac;

/* run k (0 first) from s: web_get's answer. A server's first run is its
   probe: it says nothing when the server didn't answer as it should */
static int web_run(const WEBSRV *s, u32 ip, int k)
{
	SNAP s0;
	u32 g, t, st;
	char a[16];
	int got;
	snap(&s0);
	got = web_get(s, ip, &g, &t, &st);
	if (got < 0 && k) {	/* a connection refused once (a port still closing): once more */
		u32 tw = hz();
		snprintf(line, sizeof(line), "   run %d: %s; again\r\n", k + 1, why);
		say(line);
		while (hz() - tw < 200)
			;
		got = web_get(s, ip, &g, &t, &st);
	}
	if (got <= 0) {
		if (k) {
			snprintf(line, sizeof(line), "   run %d: %s\r\n", k + 1, why);
			say(line);
			if (w_have_ac)
				delta("the driver in it", &s0);
		}
		return got;
	}
	if (!k) {
		char t[120];
		snprintf(line, sizeof(line), "   downloading http://%s%s, %lu bytes, %d times, a new connection each\r\n",
			 s->host, s->path, (unsigned long)s->want, WEB_RUNS);
		snprintf(t, sizeof(t), "   %s, %lu KB, %d runs\r\n", s->host, (unsigned long)(s->want / 1024), WEB_RUNS);
		two(t, line);
	}
	kbs(a, sizeof(a), g, t);
	snprintf(line, sizeof(line), "   run %d: %s KB/s (%lu KB), the longest wait between reads %lu ms%s%s\r\n", k + 1, a,
		 (unsigned long)(g / 1024), (unsigned long)st * 5, why[0] ? "; " : "", why);
	note(line);
	trouble[0] = 0;
	if (w_have_ac)		/* (another driver's table isn't ENEC's: its counts would mislead) */
		delta_quiet("the driver in it", &s0);
	{
		char sh[200];
		snprintf(sh, sizeof(sh), "   run %d: %s KB/s, the longest wait %lu ms%s%s%s%s\r\n", k + 1, a, (unsigned long)st * 5,
			 why[0] ? "; " : "", why, trouble[0] ? "; " : "", trouble);
		screen(sh);
	}
	if (w_have_ac) {
		SNAP s1;
		snap(&s1);
		w_crc += s1.acv[0] - s0.acv[0];
		w_missed += s1.acv[2] - s0.acv[2];
		w_coll += s1.acv[3] - s0.acv[3];
	}
	if (g) {
		u32 v = kbs_whole(g, t);
		w_runs++;
		if (v > w_best)
			w_best = v;
		if (v < w_worst)
			w_worst = v;
	}
	if (st > w_stall)
		w_stall = st;
	log_flush();
	return got;
}

static void web_main(void)
{
	const WEBSRV *s = 0;
	u32 ip = 0;
	int k, fudup = -1;
	say("\r\nThe web test: downloads from a speed test server on the internet (no Pi)\r\n");
	{
		u32 ad[3] = { 0, 0, 0 };
		if (cntrl(PORT_NAME, (u32)ad, ('A' << 8) | 'D') == 0)
			fudup = (ad[1] & 0x40) != 0;
	}
	{
		u32 ac[7];
		w_have_ac = cntrl(PORT_NAME, (u32)ac, ('A' << 8) | 'C') == 0;
	}
	if (!w_have_ac)
		say("   The driver isn't AERANEC: only the speed is measured.\r\n");
	/* the first server that resolves and answers */
	for (k = 0; k < (int)(sizeof(web_servers) / sizeof(web_servers[0])) && !s; k++) {
		char b[16];
		short r = resolve(web_servers[k].host, &ip);
		if (r <= 0) {
			snprintf(line, sizeof(line), "   %s: not found (%s)\r\n", web_servers[k].host, err_text(r));
			say(line);
			continue;
		}
		ip_text(b, ip);
		snprintf(line, sizeof(line), "   %s: %s\r\n", web_servers[k].host, b);
		note(line);
		if (web_run(&web_servers[k], ip, 0) > 0)
			s = &web_servers[k];
		else {
			snprintf(line, sizeof(line), "   %s doesn't answer as it should: %s\r\n", web_servers[k].host, why);
			say(line);
		}
	}
	log_flush();
	if (!s) {
		say("\r\nNo speed test server answered. Check that STinG reaches the internet: its "
		    "port's address, the gateway in ROUTE.TAB and the NAMESERVER in DEFAULT.CFG.\r\n");
		return;
	}
	for (k = 1; k < WEB_RUNS; k++)
		web_run(s, ip, k);
	snprintf(line, sizeof(line), "\r\nThe web test: %d runs, %lu to %lu KB/s, the longest wait %lu ms.\r\n",
		 w_runs, (unsigned long)(w_runs ? w_worst : 0), (unsigned long)w_best, (unsigned long)w_stall * 5);
	say(line);
	if (fudup >= 0) {
		snprintf(line, sizeof(line), "The card is in %s duplex.\r\n", fudup ? "full" : "half");
		say(line);
	}
	if (!w_have_ac)
		say("Run it with AERANEC.STX to see whether the card's duplex matches the switch.\r\n");
	else {
		snprintf(line, sizeof(line), "The card counted %lu bad CRC, %lu collisions, %lu missed.\r\n",
			 (unsigned long)w_crc, (unsigned long)w_coll, (unsigned long)w_missed);
		say(line);
		if (w_crc && (w_coll == 0 || fudup == 1))
			say("Verdict: the card is in full duplex and the switch port in half duplex (a duplex mismatch): run NECDUPLX HALF.\r\n");
		else if (w_crc)
			say("Verdict: bad CRCs with collisions and the card in half duplex: look at the cable and the switch port.\r\n");
		else
			say("Verdict: the link is clean: no bad CRC.\r\n");
		if (w_missed)
			say("Frames were missed: the card's ring filled while the machine was busy.\r\n");
	}
	say("The speed also depends on the internet line and the server's distance.\r\n");
}

/* ---- NETTEST.INF */
static char inf_fal[16], inf_pi[16], inf_portip[16], inf_readms[16];
static int rig;

static void inf_val(const char *b, const char *key, char *v)
{
	const char *p = strstr(b, key);
	int n = 0;
	if (!p)
		return;
	p += strlen(key);
	while (n < 15 && ((*p >= '0' && *p <= '9') || *p == '.'))
		v[n++] = *p++;
	v[n] = 0;
}

static void inf_read(void)
{
	char b[300];
	long h = Fopen("NETTEST.INF", 0), n;
	n = h >= 0 ? Fread((short)h, sizeof(b) - 1, b) : -1;
	if (h >= 0)
		Fclose((short)h);
	if (n <= 0)
		return;
	b[n] = 0;
	inf_val(b, "FALCON=", inf_fal);
	inf_val(b, "PI=", inf_pi);
	inf_val(b, "PORTIP=", inf_portip);
	inf_val(b, "READMS=", inf_readms);
	read_ticks = (u32)atoi(inf_readms) / 5;
	{
		char w[16] = "";
		inf_val(b, "WRITEKB=", w);
		write_kb = (u32)atoi(w);
		w[0] = 0;
		inf_val(b, "HOLDMS=", w);
		hold_ms = (u32)atoi(w);
	}
	rig = strstr(b, "RIG=1") != NULL;
	if (strstr(b, "WEB=1"))
		web = 1;
	nf_on = strstr(b, "NATFEATS=1") != NULL;
}

static void inf_write(void)
{
	char b[100];
	long h;
	int n;
	if (rig)
		return;
	n = snprintf(b, sizeof(b), "FALCON=%s\r\nPI=%s\r\n", inf_fal, inf_pi);
	h = Fcreate("NETTEST.INF", 0);
	if (h >= 0) {
		Fwrite((short)h, n, b);
		Fclose((short)h);
	}
}

static void ask_line(const char *prompt, char *v, int max)
{
	int n = (int)strlen(v);
	Cconws(prompt);
	Cconws(v);
	for (;;) {
		long k = Bconin(2);
		int c = (int)(k & 0xff);
		if (c == '\r')
			break;
		if (c == 8 && n > 0) {
			v[--n] = 0;
			Cconws("\b \b");
		} else if (((c >= '0' && c <= '9') || c == '.') && n < max - 1) {
			char s[2] = { (char)c, 0 };
			v[n++] = (char)c;
			v[n] = 0;
			Cconws(s);
		}
	}
	Cconws("\r\n");
}

static void key_wait(void)
{
	if (rig) {
		say("NETTEST4 done\r\n");
		for (;;)
			;
	}
	Cconws("Press a key.\r\n");
	Bconin(2);
}

/* a word for REPORT: [A-Za-z0-9.+-] only, at most 32 (netbench's rule) */
static void report_word(char *o, const char *s)
{
	int k = 0;
	for (; *s && k < 32; s++)
		if ((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || *s == '.' || *s == '+' || *s == '-')
			o[k++] = *s;
	if (!k)
		o[k++] = '-';
	o[k] = 0;
}

/* NETTEST 10: this side of the run to the Gateway's net service (netbench
   5 on), one datagram: the counts over the run (a, a snapshot from before
   part 2) and the verdict codes the dashboard turns into words:
     ring_full     frames missed or overruns, with a TCP wait of 250 ms
     dup_mismatch  bad CRCs with no collisions, or the card in full duplex
     slow_irq      interrupts held off over 1 ms
     mss_bad       MSS 512 or 1024 (TCP.STX 01.35 stops for good)
     ok            none of these */
static void report_send(const SNAP *a, const char *drv, const char *ver)
{
	SNAP b;
	char d[40], v[40], verdict[80];
	unsigned long missed = 0, overruns = 0, badcrc = 0, colls = 0;
	int n, tries;
	snap(&b);
	if (b.es)
		overruns = (u16)(b.ovr - a->ovr);
	else if (b.at)
		overruns = (unsigned long)(b.lost - a->lost);
	if (b.ac) {
		badcrc = (unsigned long)(b.acv[0] - a->acv[0]);
		missed = (unsigned long)(b.acv[2] - a->acv[2]);
		colls = (unsigned long)(b.acv[3] - a->acv[3]);
	}
	verdict[0] = 0;
	if ((missed || overruns) && tcp_wait_ms >= 250)
		strcat(verdict, "ring_full,");
	if ((badcrc && !colls) || duplex_full == 1)
		strcat(verdict, "dup_mismatch,");
	if (irq_off_us > 1000)
		strcat(verdict, "slow_irq,");
	if (tcp_mss == 512 || tcp_mss == 1024)
		strcat(verdict, "mss_bad,");
	if (!verdict[0])
		strcpy(verdict, "ok,");
	verdict[strlen(verdict) - 1] = 0;
	report_word(d, drv);
	report_word(v, ver);
	n = snprintf((char *)buf, sizeof(buf),
		     "REPORT netest=10 driver=%s drv_ver=%s mss=%u rwin=%u delay=%d missed=%lu overruns=%lu badcrc=%lu colls=%lu",
		     d, v, tcp_mss, tcp_rwin, cfg ? cfg->thread_rate * 5 : 0, missed, overruns, badcrc, colls);
	if (ring_frames)
		n += snprintf((char *)buf + n, sizeof(buf) - (size_t)n, " ring=%lu", (unsigned long)ring_frames);
	if (irq_off_us)
		n += snprintf((char *)buf + n, sizeof(buf) - (size_t)n, " irq_off_us=%lu", (unsigned long)irq_off_us);
	if (duplex_full >= 0)
		n += snprintf((char *)buf + n, sizeof(buf) - (size_t)n, " duplex=%s", duplex_full ? "full" : "half");
	n += snprintf((char *)buf + n, sizeof(buf) - (size_t)n,
		      " cpu=%ld tcp_in_kbs=%lu tcp_out_kbs=%lu udp_in_kbs=%lu udp_out_kbs=%lu echo_ms=%lu.%lu wait_ms=%lu verdict=%s",
		      68000L + get_cookie(0x5F435055L) / 10 * 10,
		      (unsigned long)best_tcp_tx, (unsigned long)best_tcp_rx, (unsigned long)best_tx, (unsigned long)best_rx,
		      (unsigned long)(echo_ms10 / 10), (unsigned long)(echo_ms10 % 10), (unsigned long)tcp_wait_ms, verdict);
	snprintf(line, sizeof(line), "   %s\r\n", (char *)buf);
	note(line);
	drain();
	for (tries = 0; tries < 3; tries++) {
		udp_send(uc, buf, (short)n);
		if (wait_answer("REPORTED", 100)) {
			say("   the Gateway keeps this run's report\r\n");
			return;
		}
	}
	note("   no answer to REPORT\r\n");
}

int main(void)
{
	DRV_LIST *d = (DRV_LIST *)get_cookie(0x5354694bL);
	short a[2];
	char ip[16];
	inf_read();
	{	/* the command line: the Pi's address */
		const u8 *cl = (const u8 *)_BasePage + 0x80;
		int n = cl[0] < 15 ? cl[0] : 15, i = 0, k = 0;
		char t[16];
		while (i < n && cl[1 + i] == ' ')
			i++;
		while (i < n && cl[1 + i] > ' ' && k < 15)
			t[k++] = (char)cl[1 + i++];
		t[k] = 0;
		if (parse_ip(t, &pi_ip))
			strcpy(inf_pi, t);
		else if (!strcasecmp(t, "WEB"))
			web = 1;
	}
	cols_find();
	say("NETTEST 10: the network through STinG and its driver\r\n");
	if (!d || memcmp(d->magic, "STiKmagic", 10)) {
		say("STinG isn't loaded. Boot with STinG and the port to the Pi on, then run NETTEST4 again.\r\n");
		key_wait();
		return 1;
	}
	put_long(a, (u32)"TRANSPORT_TCPIP");
	tpl = (TPL *)sting_call(d->get_dftab, a, 2);
	if (!tpl) {
		say("STinG has no TCP/IP layer here.\r\n");
		key_wait();
		return 1;
	}
	cfg = (STING_CONFIG *)d->cfg;
	if (rig && inf_portip[0]) {	/* the rigs: the port's address, as the CPX would set it */
		u32 v;
		if (parse_ip(inf_portip, &v)) {
			cntrl(PORT_NAME, v, ('G' << 8) | 'H');
			cntrl(PORT_NAME, 0xffffff00UL, ('G' << 8) | 'L');
			put_long(a, (u32)PORT_NAME);
			call(T_ON_PORT, a, 2);
		}
	}
	while (!web && !parse_ip(inf_pi, &pi_ip)) {
		if (rig) {
			say("no PI= in NETTEST.INF\r\n");
			key_wait();
			return 1;
		}
		Cconws("No Pi? Press Return alone for the web test.\r\n");
		ask_line("The Pi's address: ", inf_pi, 16);
		if (!inf_pi[0])
			web = 1;
		else if (!parse_ip(inf_pi, &pi_ip))
			Cconws("Not an address such as 192.168.1.10: again.\r\n");
	}
	if (web) {
		pi_ip = 0;
		say("The web test: no Pi\r\n");
	} else {
		inf_write();
		ip_text(ip, pi_ip);
		snprintf(line, sizeof(line), "The Pi: %s\r\n", ip);
		say(line);
	}
	part_setup();
	mem0 = kr_free_total();
	snprintf(line, sizeof(line), "   STinG's memory: %ld KB free\r\n", mem0 / 1024);
	say(line);
	{	/* the card's ring, as AERANEC 01.03 found the card's memory */
		u32 ac[7] = { 0, 0, 0, 0, 0, 0, 0 };
		if (cntrl(PORT_NAME, (u32)ac, ('A' << 8) | 'C') == 0 && ac[6] > 0x47) {
			ring_frames = (ac[6] - 0x47 - 1) / 6;
			snprintf(line, sizeof(line), "   AERANEC: the card's receive ring %lu pages (%lu full frames)\r\n",
				 (unsigned long)(ac[6] - 0x47), (unsigned long)((ac[6] - 0x47 - 1) / 6));
			note(line);
		}
	}
	{	/* AERANEC 01.04 on: the card's duplex, CONFIG3 as found and as left ('AD') */
		u32 ad[3] = { 0, 0, 0 };
		if (cntrl(PORT_NAME, (u32)ad, ('A' << 8) | 'D') == 0) {
			duplex_full = (ad[1] & 0x40) != 0;
			snprintf(line, sizeof(line), "   AERANEC: the card in %s duplex%s (CONFIG3 $%02lx, was $%02lx)\r\n",
				 (ad[1] & 0x40) ? "full" : "half", ad[2] ? ", DEFAULT.CFG asks for full" : "",
				 (unsigned long)(ad[1] & 0xff), (unsigned long)(ad[0] & 0xff));
			{
				char t[80];
				snprintf(t, sizeof(t), "   AERANEC: the card in %s duplex\r\n", (ad[1] & 0x40) ? "full" : "half");
				two(t, line);
			}
		}
	}
	ap_report();
	log_flush();
	if (web) {
		web_main();
		port_counts("at the end");
		goto done;
	}
	part_ping();
	log_flush();
	uc = udp_open(pi_ip, 8799);
	if (uc < 0) {
		snprintf(line, sizeof(line), "UDP_open: %s\r\n", err_text(uc));
		say(line);
	} else if (ask("HELLO", "HELLO")) {
		const char *drv = pi_port && pi_port->driver && sane(pi_port->driver) ? str(pi_port->driver->name) : "?";
		const char *ver = pi_port && pi_port->driver && sane(pi_port->driver) ? str(pi_port->driver->version) : "?";
		const char *by = pi_port && pi_port->driver && sane(pi_port->driver) ? str(pi_port->driver->author) : "?";
		int pi_ver = 0;
		SNAP all;
		{
			const char *q = strstr(answer, "netbench ");
			if (q)
				pi_ver = atoi(q + 9);
		}
		snprintf(line, sizeof(line), "   the Pi: %s\r\n", answer);
		say(line);
		snap(&all);
		{
			SNAP s0;
			snap(&s0);
			part_send();
			delta("the driver in it", &s0);
			snap(&s0);
			part_echo();
			delta("the driver in it", &s0);
			snap(&s0);
			part_tcp_send();
			delta("the driver in it", &s0);
			part_tcp_receive();	/* each run's own */
			snap(&s0);
			part_receive();		/* last: past what it can take, a driver may stop */
			delta("the driver in it", &s0);
		}
		drain();
		say(ask("HELLO", "HELLO") ? "   after it, the Pi still answers\r\n"
			: "   after it, the Pi no longer answers: the driver stopped receiving or sending\r\n");

		port_counts("at the end");
		if (pi_ver >= 5)
			report_send(&all, drv, ver);
		snprintf(line, sizeof(line), "\r\nThrough STinG and the driver %s %s by %s:\r\n"
			 "UDP from the Pi, the fastest with nothing lost: %lu KB/s.\r\n"
			 "TCP, the fastest: the Falcon sending %lu KB/s, the Pi sending %lu KB/s.\r\n",
			 drv, ver, by, (unsigned long)best_rx, (unsigned long)best_tcp_tx, (unsigned long)best_tcp_rx);
		say(line);
	} else
		say("\r\nThe Pi's netbench.py doesn't answer on port 8799: start it on the Pi, then run NETTEST4 again.\r\n"
		    "Without a Pi, run NETTEST4 WEB: downloads from a speed test server on the internet.\r\n");
	if (uc >= 0) {
		drain();
		udp_close(uc);
	}
done:
	snprintf(line, sizeof(line), "STinG's memory at the end: %ld KB free (%ld at the start)\r\n", kr_free_total() / 1024, mem0 / 1024);
	say(line);
	say("Done: the results, with the detail, are in NETTEST.LOG.\r\n");
	log_flush();
	key_wait();
	return 0;
}
