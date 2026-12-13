/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * sttest.c - STTEST.PRG, run from AUTO after STING.PRG: STinG's TCP and
 * UDP against wire.py's servers on the other end of the Ethernet card,
 * through whichever driver STinG loaded (ENEC.STX or AERANEC.STX).
 * It sets the port's address (STinG's CPX would, on a real machine),
 * turns it on, then: TCP from here, TCP to here, UDP echo, and the
 * driver's own count of its time where it has one ('AT'). Every line goes
 * to the emulator's console (NatFeats) and the screen.
 *
 * Then TCP in and out again with a tick on MFP Timer A at 997 Hz, as EPlay
 * keeps its sound fed: each tick's start is timed two ways. By the card's
 * model in Hatari (a read of the card's register $1E, which the model
 * times in the emulated machine's cycles; a read of $1D makes it print
 * the longest gap since the last), and by the clock EPlay reads (the
 * 200 Hz count and Timer C's, with its pending bit): what EPlay's log
 * would call "the tick's longest gap". The driver's own record of how
 * long it held interrupts off ('AH', AERANEC 01.06 on) is printed beside.
 */
#include <string.h>
#include "tos.h"

long sting_call(void *fn, const short *args, long nwords);
long nf_on = 1;

#define PI      0xc0a84d0aUL	/* 192.168.77.10, wire.py's TAP */
#define FALCON  0xc0a84d14UL	/* 192.168.77.20, the Atari */
#define MASK    0xffffff00UL

enum { T_KRMALLOC, T_KRFREE, T_KRGETFREE, T_KRREALLOC, T_GET_ERR_TEXT, T_GETVSTR,
	T_CARRIER_DETECT, T_TCP_OPEN, T_TCP_CLOSE, T_TCP_SEND, T_TCP_WAIT_STATE,
	T_TCP_ACK_WAIT, T_UDP_OPEN, T_UDP_CLOSE, T_UDP_SEND, T_CNKICK,
	T_CNBYTE_COUNT, T_CNGET_CHAR, T_CNGET_NDB, T_CNGET_BLOCK, T_HOUSEKEEP,
	T_RESOLVE, T_SER_DISABLE, T_SER_ENABLE, T_SET_FLAG, T_CLEAR_FLAG,
	T_CNGETINFO, T_ON_PORT, T_OFF_PORT, T_SETVSTR, T_QUERY_PORT, T_CNGETS,
	T_ICMP_SEND, T_ICMP_HANDLER, T_ICMP_DISCARD, T_TCP_INFO, T_CNTRL_PORT };

typedef struct { char magic[10]; void *get_dftab, *etm_exec, *cfg, *basepage; } DRV_LIST;
typedef struct { const char *module, *author, *version; void *fn[48]; } TPL;
static TPL *tpl;

static void put_long(short *a, u32 v)
{
	a[0] = (short)(v >> 16);
	a[1] = (short)(v & 0xffff);
}

static long call(int f, const short *a, long n)
{
	return sting_call(tpl->fn[f], a, n);
}

static char line[260];

static void say(const char *s)
{
	nf_debug(s);
	nf_debug("\n");
	Cconws(s);
	Cconws("\r\n");
}

static char *num(char *p, unsigned long v)
{
	char t[12];
	int n = 0;
	do t[n++] = (char)('0' + v % 10); while ((v /= 10) != 0);
	while (n)
		*p++ = t[--n];
	*p = 0;
	return p;
}

static void sayn(const char *a, unsigned long v, const char *b)
{
	char *p = line;
	strcpy(p, a);
	p = num(p + strlen(p), v);
	strcpy(p, b);
	say(line);
}

static short cntrl(const char *port, u32 arg, short code)
{
	short a[5];
	put_long(a, (u32)port);
	put_long(a + 2, arg);
	a[4] = code;
	return (short)call(T_CNTRL_PORT, a, 5);
}

static short tcp_open(u32 ip, u16 port, short obuf)
{
	short a[5];
	put_long(a, ip);
	a[2] = (short)port;
	a[3] = 0;
	a[4] = obuf;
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

static short count(short cn)
{
	short a[1] = { cn };
	return (short)call(T_CNBYTE_COUNT, a, 1);
}

static short get_block(short cn, void *b, short len)
{
	short a[4];
	a[0] = cn;
	put_long(a + 1, (u32)b);
	a[3] = len;
	return (short)call(T_CNGET_BLOCK, a, 4);
}

static short udp_open(u32 ip, u16 port)
{
	short a[3];
	put_long(a, ip);
	a[2] = (short)port;
	return (short)call(T_UDP_OPEN, a, 3);
}

static short udp_send(short cn, const void *b, short len)
{
	short a[4];
	a[0] = cn;
	put_long(a + 1, (u32)b);
	a[3] = len;
	return (short)call(T_UDP_SEND, a, 4);
}

/* the driver's own timing ('AT'): calls and 1/38400 s in receive and send */
typedef struct { u32 rx_calls, rx_time, tx_calls, tx_time, frames_in, frames_out, sent_per_poll_max, lost, rdc_late, tx_spins; } AT;
static AT at0, at1;
static short have_at;

static void at_take(AT *a)
{
	have_at = cntrl("EtherNet", (u32)a, ('A' << 8) | 'T') == 0;
}

static void at_say(const char *what, u32 ticks)
{
	u32 rx, tx, t;
	char *p;
	if (!have_at || !ticks)
		return;
	rx = at1.rx_time - at0.rx_time;
	tx = at1.tx_time - at0.tx_time;
	t = ticks * 192;	/* 200 Hz ticks in 1/38400 s */
	p = line;
	strcpy(p, what);
	p += strlen(p);
	strcpy(p, " in the driver: receive ");
	p = num(p + strlen(p), rx * 1000 / t);
	strcpy(p, " per mille, send ");
	p = num(p + strlen(p), tx * 1000 / t);
	strcpy(p, " per mille of the time; polls ");
	p = num(p + strlen(p), at1.rx_calls - at0.rx_calls);
	strcpy(p, ", most frames sent in one ");
	p = num(p + strlen(p), at1.sent_per_poll_max);
	strcpy(p, ", frames in ");
	p = num(p + strlen(p), at1.frames_in - at0.frames_in);
	strcpy(p, " out ");
	p = num(p + strlen(p), at1.frames_out - at0.frames_out);
	strcpy(p, ", send calls ");
	p = num(p + strlen(p), at1.tx_calls - at0.tx_calls);
	strcpy(p, ", overruns ");
	p = num(p + strlen(p), at1.lost - at0.lost);
	strcpy(p, ", late ");
	p = num(p + strlen(p), at1.rdc_late - at0.rdc_late);
	strcpy(p, ", spins ");
	p = num(p + strlen(p), at1.tx_spins - at0.tx_spins);
	say(line);
}

static char buf[4096];

/* ---- the tick: MFP Timer A, 2457600 / 16 / 154 = 997 Hz, at level 5 inside
   as EPlay's (its feed.c and play.c's fine_now) ---- */
#define MFP(o)	(*(volatile unsigned char *)(0xfffffa00L + (o)))
#define TA_VEC	(*(void * volatile *)0x134L)
#define HZ200V	(*(volatile u32 *)0x4baL)
void tick_isr(void);
__asm__(
"	.text\n"
"	.globl	tick_isr\n"
"tick_isr:\n"
"	movem.l	%d0-%d2/%a0-%a1,-(%sp)\n"
"	move.w	#0x2500,%sr\n"
"	jsr	tick_c\n"
"	movem.l	(%sp)+,%d0-%d2/%a0-%a1\n"
"	move.b	#0xdf,0xfffffa0f\n"		/* Timer A's in-service bit cleared */
"	rte\n");
static volatile u32 tk_last, tk_gap, tk_n;
static volatile short tk_on;
static void *tk_old;
static unsigned char tk_cr, tk_ier, tk_imr;

#pragma GCC diagnostic ignored "-Warray-bounds"	/* fixed hardware addresses */
static u32 fine_now(void)
{
	u32 h, h2;
	unsigned c, c2, p;
	do {
		h = HZ200V;
		c = MFP(0x23);
		p = MFP(0x0d) & 0x20;
		c2 = MFP(0x23);
		h2 = HZ200V;
	} while (h != h2 || c2 > c);
	if (p)
		h++;
	return h * 192 + (192 - (c ? c : 192));
}

void tick_c(void);
void tick_c(void)
{
	u32 t;
	(void)*(volatile unsigned char *)(0xfa0000L + 0x1e * 512);	/* the model times it */
	t = fine_now();
	if (tk_n++ && (long)(t - tk_last) > (long)tk_gap)
		tk_gap = t - tk_last;
	tk_last = t;
}

static long tick_take(void)
{
	unsigned short sr;
	__asm__ volatile("move.w %%sr,%0\n\tori.w #0x0700,%%sr" : "=d"(sr));
	tk_old = TA_VEC;
	tk_cr = MFP(0x19);
	tk_ier = MFP(0x07) & 0x20;
	tk_imr = MFP(0x13) & 0x20;
	MFP(0x19) = 0;
	TA_VEC = (void *)tick_isr;
	MFP(0x1f) = 154;
	MFP(0x0b) = (unsigned char)~0x20;
	MFP(0x07) |= 0x20;
	MFP(0x13) |= 0x20;
	MFP(0x19) = 3;				/* delay mode, / 16 */
	__asm__ volatile("move.w %0,%%sr" : : "d"(sr));
	return 0;
}

static long tick_give(void)
{
	unsigned short sr;
	__asm__ volatile("move.w %%sr,%0\n\tori.w #0x0700,%%sr" : "=d"(sr));
	MFP(0x19) = 0;
	MFP(0x07) = (unsigned char)((MFP(0x07) & ~0x20) | tk_ier);
	MFP(0x13) = (unsigned char)((MFP(0x13) & ~0x20) | tk_imr);
	MFP(0x0b) = (unsigned char)~0x20;
	TA_VEC = tk_old;
	MFP(0x19) = tk_cr;
	__asm__ volatile("move.w %0,%%sr" : : "d"(sr));
	return 0;
}

static long tick_report(void)
{
	(void)*(volatile unsigned char *)(0xfa0000L + 0x1d * 512);	/* the model's line */
	return 0;
}

/* the driver's longest stretch with interrupts held off ('AH', AERANEC 01.06):
   the longest, in microseconds, and where (1 the timer's hook, 2 receive,
   3 send), STinG's IPL at its calls (the highest seen), the hook's longest
   time with Timer C's interrupt held, its work's after TOS's handler and the
   most frames it took */
typedef struct { u32 held_us, where, ipl_rx, ipl_tx, hook_us, work_us, frames, spare; } AH;

static void tick_say(const char *what)
{
	char *p = line;
	AH ah;
	u32 g = tk_gap * 5000UL / 192;
	strcpy(p, what);
	p += strlen(p);
	strcpy(p, ": the tick's longest gap by EPlay's clock ");
	p = num(p + strlen(p), g / 1000);
	*p++ = '.';
	p = num(p, g % 1000 / 100);
	strcpy(p, " ms, ticks ");
	p = num(p + strlen(p), tk_n);
	memset(&ah, 0, sizeof(ah));
	if (cntrl("EtherNet", (u32)&ah, ('A' << 8) | 'H') == 0) {
		strcpy(p, "; AERANEC: the longest time with interrupts held off ");
		p = num(p + strlen(p), ah.held_us);
		strcpy(p, " us (");
		p = num(p + strlen(p), ah.where);
		strcpy(p, "), STinG's IPL at receive ");
		p = num(p + strlen(p), ah.ipl_rx);
		strcpy(p, ", at send ");
		p = num(p + strlen(p), ah.ipl_tx);
		strcpy(p, ", the timer's hook at most ");
		p = num(p + strlen(p), ah.hook_us);
		strcpy(p, " us, its work after TOS's ");
		p = num(p + strlen(p), ah.work_us);
		strcpy(p, " us (");
		p = num(p + strlen(p), ah.frames);
		strcpy(p, " frames at most)");
	}
	say(line);
	Supexec(tick_report);
}

static void tick_on(void)
{
	tk_gap = tk_n = 0;
	Supexec(tick_take);
	Supexec(tick_report);	/* (the model's count from here) */
	tk_on = 1;
}

static void tick_off(const char *what)
{
	Supexec(tick_give);
	tk_on = 0;
	tick_say(what);
}

static u32 kbs(u32 bytes, u32 ticks)
{
	return ticks ? bytes * 200 / 1024 / ticks : 0;
}

/* TCP to wire.py's sink: N bytes, timed until it says it has them all */
static void tcp_out(u32 total)
{
	short cn = tcp_open(PI, 5001, 16000), r;
	u32 sent = 0, t0, t1, got = 0;
	char hdr[4];
	if (cn < 0) {
		sayn("TCP out: TCP_open failed ", (u32)-cn, "");
		return;
	}
	if (tcp_wait(cn, 4, 10) < 0) {
		say("TCP out: no connection");
		tcp_close(cn);
		return;
	}
	for (r = 0; r < (short)sizeof(buf); r++)
		buf[r] = (char)r;
	memcpy(hdr, &total, 4);
	while (tcp_send(cn, hdr, 4) == -1)
		;
	at_take(&at0);
	t0 = tos_hz200();
	while (sent < total) {
		short n = total - sent > 2048 ? 2048 : (short)(total - sent);
		r = tcp_send(cn, buf, n);
		if (r == 0)
			sent += n;
		else if (r != -1) {
			sayn("TCP out: TCP_send ", (u32)-r, "");
			break;
		}
		if (tos_hz200() - t0 > 200 * 120)
			break;
	}
	while (got < 4 && tos_hz200() - t0 < 200 * 120) {
		short c = count(cn);
		if (c > 0)
			got += get_block(cn, hdr + got, (short)(4 - got));
		else if (c < -2)
			break;
	}
	t1 = tos_hz200();
	at_take(&at1);
	tcp_close(cn);
	{
		u32 back;
		memcpy(&back, hdr, 4);
		sayn("TCP out: bytes the other end got ", got == 4 ? back : 0, "");
	}
	sayn("TCP out: KB/s ", kbs(sent, t1 - t0), "");
	sayn("TCP out: ticks ", t1 - t0, "");
	at_say("TCP out", t1 - t0);
}

/* TCP from wire.py's source: N bytes asked for, timed until all are here */
static void tcp_in(u32 total)
{
	short cn = tcp_open(PI, 5002, 2000);
	u32 got = 0, t0, t1, bad = 0, i;
	if (cn < 0 || tcp_wait(cn, 4, 10) < 0) {
		say("TCP in: no connection");
		return;
	}
	while (tcp_send(cn, &total, 4) == -1)
		;
	at_take(&at0);
	t0 = tos_hz200();
	while (got < total && tos_hz200() - t0 < 200 * 120) {
		short c = count(cn);
		if (c > 0) {
			short n = get_block(cn, buf, c > (short)sizeof(buf) ? (short)sizeof(buf) : c);
			if (n > 0) {
				for (i = 0; i < (u32)n; i++)
					if ((unsigned char)buf[i] != (unsigned char)((got + i) * 7))
						bad++;
				got += n;
			}
		} else if (c < -2)
			break;
	}
	t1 = tos_hz200();
	at_take(&at1);
	tcp_close(cn);
	sayn("TCP in: bytes ", got, "");
	sayn("TCP in: wrong bytes ", bad, "");
	sayn("TCP in: KB/s ", kbs(got, t1 - t0), "");
	sayn("TCP in: ticks ", t1 - t0, "");
	at_say("TCP in", t1 - t0);
}

/* TCP to here as EFTP takes it while a download runs (its ui/main.c idle()):
   between reads the program spins on the 200 Hz clock, each read of it a
   Supexec, so the machine is mostly in supervisor mode inside the XBIOS;
   at each step of the clock one count and one read of up to 8 KB. Only
   STinG's own poll from its timer, and the driver's timer, move frames
   meanwhile. */
#ifdef EFTPLIKE
static char big[8192];
static void tcp_in_eftp(u32 total)
{
	short cn = tcp_open(PI, 5002, 2000);
	u32 got = 0, t0, t1, bad = 0, i, last;
	if (cn < 0 || tcp_wait(cn, 4, 10) < 0) {
		say("TCP in, EFTP's way: no connection");
		return;
	}
	while (tcp_send(cn, &total, 4) == -1)
		;
	at_take(&at0);
	t0 = last = tos_hz200();
	while (got < total && tos_hz200() - t0 < 200 * 120) {
		short c;
		while (tos_hz200() == last)
			;
		last = tos_hz200();
		c = count(cn);
		if (c > 0) {
			short n = get_block(cn, big, c > (short)sizeof(big) ? (short)sizeof(big) : c);
			if (n > 0) {
				for (i = 0; i < (u32)n; i++)
					if ((unsigned char)big[i] != (unsigned char)((got + i) * 7))
						bad++;
				got += n;
			}
		} else if (c < -2)
			break;
	}
	t1 = tos_hz200();
	at_take(&at1);
	tcp_close(cn);
	sayn("TCP in, EFTP's way: bytes ", got, "");
	sayn("TCP in, EFTP's way: wrong bytes ", bad, "");
	sayn("TCP in, EFTP's way: KB/s ", kbs(got, t1 - t0), "");
	at_say("TCP in, EFTP's way", t1 - t0);
}
#endif

/* UDP to wire.py's echo: each answered? */
static void udp_echo(int n)
{
	short cn = udp_open(PI, 5003), i;
	u32 back = 0, t0;
	if (cn < 0) {
		say("UDP: no handle");
		return;
	}
	for (i = 0; i < n; i++) {
		memset(buf, i, 512);
		udp_send(cn, buf, 512);
		t0 = tos_hz200();
		while (tos_hz200() - t0 < 40) {
			short c = count(cn);
			if (c > 0) {
				get_block(cn, buf, c);
				back++;
				break;
			}
		}
	}
	{
		short a[1] = { cn };
		call(T_UDP_CLOSE, a, 1);
	}
	sayn("UDP: answered ", back, "");
	sayn("UDP: sent ", (u32)n, "");
}

int main(void)
{
	DRV_LIST *d = (DRV_LIST *)get_cookie(0x5354694bL);
	short a[2];
	u32 t0, what;
	if (!d || memcmp(d->magic, "STiKmagic", 10)) {
		say("STTEST: no STinG");
		return 1;
	}
	put_long(a, (u32)"TRANSPORT_TCPIP");
	tpl = (TPL *)sting_call(d->get_dftab, a, 2);
	if (!tpl) {
		say("STTEST: no TCP/IP layer");
		return 1;
	}
	say("STTEST: STinG found");
	sayn("STTEST: text at ", (u32)_BasePage + 256, "");
	sayn("STTEST: tpl at ", (u32)tpl, "");
	sayn("STTEST: cntrl_port at ", (u32)tpl->fn[T_CNTRL_PORT], "");
	sayn("STTEST: set IP ", (u32)-cntrl("EtherNet", FALCON, ('G' << 8) | 'H'), "");
	sayn("STTEST: set mask ", (u32)-cntrl("EtherNet", MASK, ('G' << 8) | 'L'), "");
	put_long(a, (u32)"EtherNet");
	if (!(short)call(T_ON_PORT, a, 2)) {
		say("STTEST: the port didn't come on");
		return 1;
	}
	at_take(&at0);
	say(have_at ? "STTEST: driver AERANEC" : "STTEST: driver without 'AT' (ENEC)");
	/* wait for wire.py: "ready" on UDP 5004 every half second until it answers */
	t0 = tos_hz200();
	{
		short u = udp_open(PI, 5004), c = 0;
		u32 t = 0;
		while (tos_hz200() - t0 < 200 * 60 && (c = count(u)) <= 0) {
			if (tos_hz200() - t >= 100) {
				udp_send(u, "ready", 5);
				t = tos_hz200();
			}
		}
		if (c > 0)
			get_block(u, buf, c);
		a[0] = u;
		call(T_UDP_CLOSE, a, 1);
		if (c <= 0) {
			say("STTEST: wire.py never answered");
			for (;;)
				;
		}
	}
	what = 512UL * 1024;
	say("STTEST: go");
#ifdef EFTPLIKE
	{
		int r;
		cntrl("EtherNet", 0, ('A' << 8) | 'H');
		tcp_in(what);
		for (r = 0; r < 3; r++) {
			if (r == 2)
				tick_on();
			tcp_in_eftp(what);
			if (r == 2)
				tick_off("ticking, TCP in, EFTP's way");
		}
		say("STTEST done");
		for (;;)
			;
	}
#endif
	tcp_out(what);
	tcp_in(what);
	udp_echo(50);
	tcp_out(what);
	tcp_in(what);
	{	/* the driver's record from here: 'AH' with an argument of 0 clears it */
		AH ah;
		cntrl("EtherNet", 0, ('A' << 8) | 'H');
		(void)ah;
	}
	tick_on();
	tcp_in(what);
	tick_off("ticking, TCP in");
	tick_on();
	tcp_out(what);
	tick_off("ticking, TCP out");
	say("STTEST done");
	for (;;)
		;
	return 0;
}
