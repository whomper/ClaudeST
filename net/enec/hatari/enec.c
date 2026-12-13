/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * enec.c - an EtherNEC or NetUSBee for Hatari: an RTL8019AS (a DP8390) in
 * 8-bit mode on the cartridge port. A read of $FA0000+reg*512 reads a
 * register; a read of $FB0000+reg*512+val*2 writes val to it (the
 * cartridge port has no write line). Taken from AERA-Atari's
 * common/tests/netbench/model.c, with what a driver under STinG needs
 * besides: the remote DMA wrapping in the receive ring, the transmit taking
 * the wire's time (TXP held, then PTX and TSR), RSR, the overrun bit.
 *
 * On only where HATARI_ENEC=ours,theirs is set: the wire is a UDP socket on
 * 127.0.0.1, one Ethernet frame a datagram, the other end
 * common/net/enec/hatari/wire.py (a TAP interface at 10 Mbit/s). It takes
 * the cartridge's 128 KB, so no GEMDOS hard disk (Hatari's own cartridge
 * code lives there): boot from a floppy.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include "main.h"
#include "sysdeps.h"
#include "hatari-glue.h"
#include "maccess.h"
#include "memory.h"
#include "enec.h"
#include "cycles.h"
#include "newcpu.h"

static uint8_t mem[0x10000];
static uint8_t cr = 0x21, isr, pstart = 0x46, pstop = 0x60, bnry = 0x46, tpsr, rcr, tcr, dcr, imr,
	curr = 0x47, par[6], mar[8], tsr, rsr;
static uint16_t tbcr, rsar, rbcr;
static double tx_until;
static int tx_abort;
/* page 3, after the RTL8019AS's datasheet (Realtek LS003.8, 5.1.1 and
   5.1.2.2): 9346CR (EEM, bits 7-6; at 10 bits 3-0 are the 93C46's pins),
   CONFIG0-4 (CONFIG1's IRQEN, CONFIG2's PL1-0 and BSELB and CONFIG3's SLEEP
   and PWRDN writable at EEM 11; CONFIG3's FUDUP only from the EEPROM's
   CONFIG3 byte, at power-up). HATARI_ENEC_FUDUP=1 puts full duplex in the
   EEPROM.

   HATARI_ENEC_HALFSW=1 puts the card on a half-duplex switch port, with the
   wire's time: a frame from the switch is on the wire for its length at
   10 Mbit/s before it is in the ring (RSR's DFR set meanwhile), the switch
   holding its frames back while the card sends (it hears the carrier). A
   card in full duplex doesn't wait for the carrier: a TXP while the switch's
   frame is past its first 64 bytes is a late collision, the switch cuts the
   frame and doesn't send it again, and the card takes the cut frame in as a
   bad CRC (CNTR1), counting no collision. Earlier in the frame the switch
   sends it again. A card in half duplex waits: no frame lost */
static uint8_t config3, cr9346, config1 = 0x80, config2;
static uint8_t ee_cs, ee_sk, ee_do = 1, ee_bits, ee_out, ee_wen, ee_op;
static uint16_t ee_in, ee_word, ee_rom[64];
static uint32_t ee_data;
static int ee_ready;
static unsigned long n_crc, n_mismatch, n_early;
/* the switch's frames on their way to the card (HATARI_ENEC_HALFSW), each
   with its time on the wire: back to back as they come, after the card's
   own frame while it sends; delivered at their end. In half duplex the
   card's sends wait for them (half_start) */
#define SW_MAX 64
static struct { uint8_t f[1520]; int n, cut; double start, end; } sw[SW_MAX];
static int sw_head, sw_n;
#define SW(i) sw[(sw_head + (i)) % SW_MAX]
static uint8_t ncr;		/* the last frame's collisions (NCR) */
static unsigned long n_defer, n_coll, n_abort;
static double t_defer_max;
static uint32_t rnd_state = 12345;
static int sock = -1;
static struct sockaddr_in them;
static const uint8_t mac[6] = { 0x00, 0x00, 0xe8, 0x12, 0x34, 0x56 };
static unsigned long n_rx, n_tx, n_over, n_loop;
/* the echo's times (HATARI_ENEC_DEBUG): an echo frame in to the next one
   out (the Atari's turnaround), a remote write's start to its TXP */
static double e_in, e_turn, e_wstart, e_write, e_read, e_wait, e_reply;
static int e_n;
static void etrace(const char *what);
void enec_report(void);

bool enec_on(void)
{
	return getenv("HATARI_ENEC") != NULL;
}

static double now(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec + t.tv_nsec * 1e-9;
}

/* the 93C46 (x16, 64 words; the CAT93C46's datasheet): CONFIG1-4 in bytes
   0-3, the Ethernet address in 4-9 (the RTL8019AS's datasheet, 6.3), each
   word's even byte in its low half (as the chip takes them: Ethernut's
   emulation of it shifts CONFIG2 out before CONFIG1). HATARI_ENEC_FUDUP=1:
   CONFIG3 $50 (full duplex), else $10. HATARI_ENEC_EEPROM=FILE: its 128
   bytes in that order, read at the start if the file is there, written
   after each write to the EEPROM. HATARI_ENEC_EEHIGH=1 puts each even byte
   in its word's high half instead (for the tools' other case) */
static int ee_hi(void)
{
	return getenv("HATARI_ENEC_EEHIGH") != NULL;
}

static void ee_save(void);

static void ee_init(void)
{
	uint8_t b[128];
	const char *fn = getenv("HATARI_ENEC_EEPROM");
	FILE *f;
	int i;
	if (ee_ready)
		return;
	ee_ready = 1;
	memset(b, 0xff, sizeof(b));
	b[0] = 0x00;					/* CONFIG1 */
	b[1] = 0x00;					/* CONFIG2: TP/CX auto */
	b[2] = getenv("HATARI_ENEC_FUDUP") ? 0x50 : 0x10;	/* CONFIG3: LEDS0, FUDUP */
	b[3] = 0x00;					/* CONFIG4 */
	for (i = 0; i < 6; i++)
		b[4 + i] = mac[i];
	f = fn ? fopen(fn, "rb") : NULL;
	if (f) {
		if (fread(b, 1, sizeof(b), f) != sizeof(b))
			fprintf(stderr, "enec: %s is short\n", fn);
		fclose(f);
	}
	for (i = 0; i < 64; i++)
		ee_rom[i] = ee_hi() ? (uint16_t)(b[2 * i] << 8 | b[2 * i + 1]) : (uint16_t)(b[2 * i] | b[2 * i + 1] << 8);
	if (fn && !f)
		ee_save();	/* the first contents, for the rigs to compare */
}

static void ee_save(void)
{
	const char *fn = getenv("HATARI_ENEC_EEPROM");
	uint8_t b[128];
	FILE *f;
	int i;
	if (!fn)
		return;
	for (i = 0; i < 64; i++) {
		b[2 * i] = (uint8_t)(ee_hi() ? ee_rom[i] >> 8 : ee_rom[i]);
		b[2 * i + 1] = (uint8_t)(ee_hi() ? ee_rom[i] : ee_rom[i] >> 8);
	}
	if ((f = fopen(fn, "wb")) != NULL) {
		fwrite(b, 1, sizeof(b), f);
		fclose(f);
	}
}

/* power-up or EEM 01: the configuration and the PROM's address from the
   EEPROM (the chip's 6.1: CONFIG3's SLEEP 0, the rest the EEPROM's) */
static void ee_autoload(void)
{
	int i;
	ee_init();
	int e = ee_hi() ? 8 : 0, o = ee_hi() ? 0 : 8;	/* the even byte's shift, the odd one's */
	config1 = (uint8_t)(0x80 | ((ee_rom[0] >> e) & 0x7f));
	config2 = (uint8_t)((ee_rom[0] >> o) & 0xdf);
	config3 = (uint8_t)((ee_rom[1] >> e) & 0xf3);
	for (i = 0; i < 6; i++)
		mem[i * 2] = mem[i * 2 + 1] = (uint8_t)(ee_rom[2 + i / 2] >> (i & 1 ? o : e));
}

/* 9346CR written at EEM 10: the 93C46's pins. Instructions are clocked in
   on SK's rise after a start bit: READ (10 a), WRITE (01 a d), ERASE (11 a),
   EWEN (00 11), EWDS (00 00), ERAL (00 10), WRAL (00 01 d); a write or an
   erase is done when CS falls, and only after EWEN; DO reads 1 (ready)
   while CS is up with nothing shifting out */
static void ee_pins(uint8_t v)
{
	int cs = v & 0x08, sk = v & 0x04, di = (v >> 1) & 1;
	ee_init();
	if (!cs) {
		if (ee_cs && ee_bits == 8 + 16 && ee_wen) {	/* a write's end */
			int a = ee_in & 0x3f;
			if (ee_op == 1)
				ee_rom[a] = (uint16_t)ee_data;
			else if (ee_op == 0 && ((ee_in >> 4) & 3) == 1) {
				int i;
				for (i = 0; i < 64; i++)
					ee_rom[i] = (uint16_t)ee_data;
			}
			ee_save();
		} else if (ee_cs && ee_bits == 8 && ee_wen) {
			if (ee_op == 3) {
				ee_rom[ee_in & 0x3f] = 0xffff;
				ee_save();
			} else if (ee_op == 0 && ((ee_in >> 4) & 3) == 2) {
				int i;
				for (i = 0; i < 64; i++)
					ee_rom[i] = 0xffff;
				ee_save();
			}
		}
		ee_cs = 0;
		ee_do = 1;
		ee_sk = (uint8_t)sk;
		return;
	}
	if (!ee_cs) {
		ee_cs = 1;
		ee_bits = 0xff;	/* waiting for the start bit */
		ee_in = 0;
		ee_out = 0;
		ee_data = 0;
		ee_do = 1;
	}
	if (sk && !ee_sk) {	/* SK's rise */
		if (ee_out) {
			ee_do = (ee_word >> 15) & 1;
			ee_word = (uint16_t)(ee_word << 1);
			ee_out--;
		} else if (ee_bits == 0xff) {
			if (di)
				ee_bits = 0;
		} else if (ee_bits < 8) {
			ee_in = (uint16_t)(ee_in << 1 | di);
			if (++ee_bits == 8) {
				ee_op = (uint8_t)(ee_in >> 6);
				if (ee_op == 2) {	/* READ */
					ee_word = ee_rom[ee_in & 0x3f];
					ee_out = 16;
					ee_do = 0;	/* the dummy 0 */
				} else if (ee_op == 0 && ((ee_in >> 4) & 3) == 3)
					ee_wen = 1;
				else if (ee_op == 0 && ((ee_in >> 4) & 3) == 0)
					ee_wen = 0;
			}
		} else if (ee_bits < 8 + 16 && (ee_op == 1 || (ee_op == 0 && ((ee_in >> 4) & 3) == 1))) {
			ee_data = ee_data << 1 | (uint32_t)di;
			ee_bits++;
		}
	}
	ee_sk = (uint8_t)sk;
}

static void wire(void)
{
	const char *w;
	int a = 47011, b = 47012, i;
	struct sockaddr_in me;
	if (sock >= 0)
		return;
	w = getenv("HATARI_ENEC");
	if (w)
		sscanf(w, "%d,%d", &a, &b);
	sock = socket(AF_INET, SOCK_DGRAM, 0);
	memset(&me, 0, sizeof(me));
	me.sin_family = AF_INET;
	me.sin_port = htons((uint16_t)a);
	me.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	if (bind(sock, (struct sockaddr *)&me, sizeof(me)) < 0)
		perror("enec: bind");
	i = 1 << 20;
	setsockopt(sock, SOL_SOCKET, SO_RCVBUF, &i, sizeof(i));
	fcntl(sock, F_SETFL, O_NONBLOCK);
	them = me;
	them.sin_port = htons((uint16_t)b);
	ee_autoload();
	mem[28] = mem[29] = mem[30] = mem[31] = 0x57;
	atexit(enec_report);
	fprintf(stderr, "enec: the card on the cartridge port, its wire udp %d -> %d\n", a, b);
}

/* up to 8 printable letters of a datagram's start (a trace line) */
static const char *word8(const uint8_t *p)
{
	static char w[9];
	int i;
	for (i = 0; i < 8 && p[i] >= 0x20 && p[i] < 0x7f; i++)
		w[i] = (char)p[i];
	w[i] = 0;
	return w;
}

static int pages_free(void)
{
	int n = pstop - pstart, used = curr - bnry - 1;
	if (used < 0)
		used += n;
	return n - used - 1;
}

/* the transmit done when the wire has had its time */
static void tx_done(void)
{
	if ((cr & 0x04) && now() >= tx_until) {
		cr &= (uint8_t)~0x04;
		if (tx_abort) {
			isr |= 0x08;		/* TXE: 16 collisions */
			tsr = 0x0c;		/* ABT, COL */
			n_abort++;
		} else {
			isr |= 0x02;
			tsr = (uint8_t)(0x01 | (ncr ? 0x04 : 0));
		}
	}
}

/* frames on the wire into the ring: those that don't fit are lost */
static int halfsw(void)
{
	static int h = -1;
	if (h < 0)
		h = getenv("HATARI_ENEC_HALFSW") != NULL;
	return h;
}

static void deliver(const uint8_t *f, ssize_t n);

#define IFG	9.6e-6			/* the gap between frames */
#define SLOT	51.2e-6			/* 512 bit times: a backoff's step */
#define MEET	2e-6			/* starts this close: neither heard the other */
#define WTIME(n) (((n) < 60 ? 60 : (n)) + 24) * 8 / 10e6	/* preamble, CRC, gap */

static void take(void)
{
	uint8_t f[2000];
	ssize_t n;
	wire();
	if (cr & 1)
		return;
	for (;;) {
		if (sw_n > 0) {	/* frames still on the wire */
			if (now() < SW(0).end) {
				if (sw_n == SW_MAX)
					return;
			} else {
				n = SW(0).n;
				if (SW(0).cut) {
					n_crc++;	/* cut by a late collision: CNTR1 */
					n_mismatch++;
				} else
					deliver(SW(0).f, n);
				sw_head = (sw_head + 1) % SW_MAX;
				sw_n--;
				continue;
			}
		}
		if ((n = recv(sock, f, sizeof(f), 0)) <= 0)
			return;
		if (!halfsw()) {
			deliver(f, n);
			continue;
		}
		{	/* on the wire from now, or after the last one's gap, or after
			   the card's own frame (the switch hears its carrier) */
			double t = now(), start = t;
			if (sw_n > 0 && SW(sw_n - 1).end + IFG > start)
				start = SW(sw_n - 1).end + IFG;
			if ((cr & 0x04) && tx_until + IFG > start)
				start = tx_until + IFG;
			if (n > (ssize_t)sizeof(sw[0].f))
				n = sizeof(sw[0].f);
			memcpy(SW(sw_n).f, f, (size_t)n);
			SW(sw_n).n = (int)n;
			SW(sw_n).cut = 0;
			SW(sw_n).start = start;
			SW(sw_n).end = start + WTIME(n);
			sw_n++;
		}
	}
}

/* DFR: a carrier on the wire now (only the switch's frames are modelled) */
static int carrier(void)
{
	double t = now();
	int i;
	for (i = 0; i < sw_n; i++)
		if (t >= SW(i).start && t < SW(i).end)
			return 1;
	return 0;
}

static unsigned rnd(unsigned range)
{
	rnd_state = rnd_state * 1103515245u + 12345u;
	return (rnd_state >> 16) % range;
}

/* the switch's frames from i on moved to start at t at the earliest */
static void sw_after(int i, double t)
{
	for (; i < sw_n; i++) {
		if (SW(i).start < t) {
			double d = t - SW(i).start;
			SW(i).start += d;
			SW(i).end += d;
		}
		t = SW(i).end + IFG;
	}
}

/* a TXP on a half-duplex wire with the card in half duplex: when its frame
   goes. The card defers to a frame on the wire, and where it and the
   switch start within a slot of each other both back off (802.3's
   truncated binary exponential backoff, the switch's as the card's), the
   smaller wait going first; after 16 tries the card gives up (TSR's ABT).
   Returns the card's start; ncr the collisions, *abort set at 16 */
static double half_start(double t, int len, int *abort)
{
	int i = 0, n = 0;
	double t0 = t;
	*abort = 0;
	while (i < sw_n) {
		if (SW(i).end <= t) {
			i++;
			continue;
		}
		if (SW(i).start < t - MEET) {
			t = SW(i).end + IFG;	/* deferred to it */
			i++;
			continue;
		}
		if (SW(i).start <= t + MEET) {	/* both at once: a collision */
			double at = SW(i).start > t ? SW(i).start : t, ct, st;
			unsigned k = 1u << (n + 1 > 10 ? 10 : n + 1);
			n++;
			n_coll++;
			if (n >= 16) {
				*abort = 1;
				t = at + 32 * 8 / 10e6;
				break;
			}
			ct = at + 32 * 8 / 10e6 + IFG + rnd(k) * SLOT;
			st = at + 32 * 8 / 10e6 + IFG + rnd(k) * SLOT;
			t = ct;
			sw_after(i, st);
			SW(i).start = st;	/* (sw_after keeps it at st or later) */
			SW(i).end = st + WTIME(SW(i).n);
			sw_after(i + 1, SW(i).end + IFG);
			continue;	/* the smaller wait goes first, or they meet again */
		}
		break;			/* room before the switch's next frame */
	}
	if (!*abort)
		sw_after(i, t + WTIME(len));	/* the switch hears the card's carrier */
	ncr = (uint8_t)(n > 15 ? 15 : n);
	if (t > t0) {
		n_defer++;
		if (t - t0 > t_defer_max)
			t_defer_max = t - t0;
	}
	return t;
}

static void deliver(const uint8_t *f, ssize_t n)
{
	{
		if (tcr & 0x06) {	/* in loopback the wire's frames don't come in (an overrun's recovery) */
			n_loop++;
			return;
		}
		int len = (int)n, need, p, next, i;
		uint16_t a;
		uint8_t hdr[4];
		if (len < 60)
			len = 60;
		if (memcmp(f, par, 6) && !(f[0] == 0xff && (rcr & 4))) {
			if (getenv("HATARI_ENEC_DEBUG"))
				fprintf(stderr, "enec: not ours: %02x:%02x:%02x:%02x:%02x:%02x (we %02x:%02x:%02x:%02x:%02x:%02x, rcr %02x)\n",
					f[0], f[1], f[2], f[3], f[4], f[5], par[0], par[1], par[2], par[3], par[4], par[5], rcr);
			return;
		}
		need = (len + 8 + 255) / 256;	/* the header, the frame, its CRC */
		if (getenv("HATARI_ENEC_DEBUG") && f[12] == 0x08 && f[13] == 0x06)
			fprintf(stderr, "enec: %.3f ARP %s in for %d.%d.%d.%d, ring free %d of %d%s\n", now(),
				f[21] == 1 ? "question" : "answer", f[38], f[39], f[40], f[41], pages_free(),
				pstop - pstart, need > pages_free() ? ": LOST" : "");
		if (getenv("HATARI_ENEC_DEBUG") && n > 47 && f[12] == 0x08 && f[13] == 0x00 && f[23] == 17 &&
		    n < 120)
			fprintf(stderr, "enec: %.3f UDP in \"%s\", ring free %d%s\n", now(), word8(f + 42),
				pages_free(), need > pages_free() ? ": LOST" : "");
		if (need > pages_free()) {
			isr |= 0x10;
			n_over++;
			return;
		}
		p = curr;
		next = p + need;
		if (next >= pstop)
			next -= pstop - pstart;
		a = (uint16_t)(p << 8);
		hdr[0] = 0x01;
		hdr[1] = (uint8_t)next;
		hdr[2] = (uint8_t)((len + 4) & 0xff);
		hdr[3] = (uint8_t)((len + 4) >> 8);
		for (i = 0; i < len + 8; i++) {
			mem[a] = i < 4 ? hdr[i] : (i - 4 < n ? f[i - 4] : 0);	/* (the CRC as zeros) */
			a++;
			if (a >= (pstop << 8))
				a = (uint16_t)(pstart << 8);
		}
		if (n > 1000 && f[42] == 'E') {
			e_in = now();
			etrace("in");
		}
		curr = (uint8_t)next;
		isr |= 0x01;
		rsr = 0x01;
		n_rx++;
	}
}

/* HATARI_ENEC_8K: a card of 8 KB, as most NetUSBees and EtherNECs: $60-$7F
   the same memory as $40-$5F */
static uint16_t at8k(uint16_t a)
{
	static int k = -1;
	if (k < 0)
		k = getenv("HATARI_ENEC_8K") != NULL;
	return k && a >= 0x6000 && a < 0x8000 ? (uint16_t)(a - 0x2000) : a;
}

static uint8_t dma_rd(void)
{
	uint8_t v = mem[at8k(rsar++)];
	if (rsar == (pstop << 8) && rsar > 32)
		rsar = (uint16_t)(pstart << 8);
	if (rbcr && !--rbcr)
		isr |= 0x40;
	return v;
}

static void dma_wr(uint8_t v)
{
	if (rsar >= 32)
		mem[at8k(rsar)] = v;
	rsar++;
	if (rbcr && !--rbcr)
		isr |= 0x40;
}

static uint8_t rd(int reg)
{
	int page = cr >> 6;
	wire();
	if (reg == 0x10)
		return dma_rd();
	if (reg == 0x1f) {
		isr |= 0x80;
		return 0;
	}
	if (reg == 0) {
		tx_done();
		return cr;
	}
	if (page == 0) {
		switch (reg) {
		case 0x03: return bnry;
		case 0x04: tx_done(); return tsr;
		case 0x05: return ncr;
		case 0x07: tx_done(); take(); return isr;
		case 0x0a: return 0x50;
		case 0x0b: return 0x70;
		case 0x0c: return (uint8_t)(rsr | (carrier() ? 0x80 : 0));
		case 0x0e: { uint8_t c = n_crc > 255 ? 255 : (uint8_t)n_crc; n_crc = 0; return c; }
		}
		return 0;
	}
	if (page == 3) {
		ee_init();
		switch (reg) {
		case 0x01: return (cr9346 & 0xc0) == 0x80 ? (uint8_t)(cr9346 | ee_do) : (uint8_t)(cr9346 & 0xc0);
		case 0x03: return 0x00;		/* CONFIG0: an RTL8019AS, jumperless, TP */
		case 0x04: return config1;
		case 0x05: return config2;
		case 0x06: return config3;
		case 0x0d: return 0x00;		/* CONFIG4 */
		}
		return 0;
	}
	if (page == 1) {
		if (reg >= 1 && reg <= 6)
			return par[reg - 1];
		if (reg == 7) {
			take();
			return curr;
		}
		if (reg >= 8)
			return mar[reg - 8];
	}
	return 0;
}

static void wr(int reg, uint8_t v)
{
	int page = cr >> 6;
	wire();
	if (reg == 0x10) {
		dma_wr(v);
		return;
	}
	if (reg == 0x1f) {	/* reset */
		cr = 0x21;
		isr |= 0x80;
		return;
	}
	if (reg == 0) {
		int busy = cr & 0x04;
		if ((v & 0x18) == 0x10 && rbcr > 1000)	/* a big remote write begins */
		{	e_wstart = now();
			etrace("write"); }
		if ((v & 0x18) == 0x08 && rbcr > 1000 && e_in > 0 && e_read == 0)	/* the echo frame read */
		{	e_read = now();
			etrace("read"); }
		cr = (uint8_t)((v & ~0x04) | busy);
		/* ISR's RST: set as the chip stops, cleared by a start (the DP8390's
		   datasheet; an overrun's recovery waits for it) */
		if (v & 0x01)
			isr |= 0x80;
		else if (v & 0x02)
			isr &= (uint8_t)~0x80;
		if ((v & 0x04) && getenv("HATARI_ENEC_TXLOG"))
			fprintf(stderr, "enec: TXP %s: page %02x, %d bytes, cr was %02x\n", busy ? "IGNORED, busy" : "taken",
				tpsr, tbcr, cr);
		if ((v & 0x04) && (v & 0x02) && !busy) {
			int len = tbcr < 60 ? 60 : tbcr;
			sendto(sock, mem + (tpsr << 8), tbcr, 0, (struct sockaddr *)&them, sizeof(them));
			etrace(tbcr > 1000 ? "txp big" : "txp small");
			if (getenv("HATARI_ENEC_DEBUG") && tbcr > 1000 && mem[(tpsr << 8) + 42] == 'E' && e_in > 0) {
				double t = now();
				e_turn += t - e_in;
				e_write += t - e_wstart;
				if (e_read > 0) {
					e_wait += e_read - e_in;
					e_reply += e_wstart - e_read;
				}
				e_in = 0;
				e_read = 0;
				if (++e_n == 32) {
					fprintf(stderr, "enec: echo: turnaround %.2f ms (in to read %.2f, read to reply %.2f), the frame's writing %.2f ms (32 echoes)\n",
						e_turn * 1000 / e_n, e_wait * 1000 / e_n, e_reply * 1000 / e_n, e_write * 1000 / e_n);
					e_n = 0;
					e_turn = e_write = e_wait = e_reply = 0;
				}
			}
			{
				const uint8_t *o = mem + (tpsr << 8);
				if (getenv("HATARI_ENEC_DEBUG") && tbcr > 47 && o[12] == 0x08 && o[13] == 0x00 && o[23] == 17 &&
				    tbcr < 120)
					fprintf(stderr, "enec: %.3f UDP out \"%s\" (page %02x)\n", now(), word8(o + 42), tpsr);
			}
			if (getenv("HATARI_ENEC_DEBUG") && mem[(tpsr << 8) + 12] == 0x08 && mem[(tpsr << 8) + 13] == 0x06)
				fprintf(stderr, "enec: %.3f ARP %s out\n", now(), mem[(tpsr << 8) + 21] == 1 ? "question" : "answer");
			tx_until = now() + (len + 24) * 8 / 10e6;
			tx_abort = 0;
			ncr = 0;
			if (halfsw() && !(config3 & 0x40)) {	/* half duplex: deferral, collisions */
				take();
				tx_until = half_start(now(), len, &tx_abort) + (tx_abort ? 0 : (len + 24) * 8 / 10e6);
			} else if (halfsw() && (config3 & 0x40)) {	/* full duplex: no wait */
				double t = now();
				int i;
				for (i = 0; i < sw_n; i++)
					if (t >= SW(i).start && t < SW(i).end) {
						if (t >= SW(i).start + 64 * 8 / 10e6)
							SW(i).cut = 1;	/* late: the switch's frame lost */
						else
							n_early++;	/* the switch sends it again */
					}
			}
			cr |= 0x04;
			n_tx++;
		}
		return;
	}
	if (page == 0) {
		switch (reg) {
		case 0x01: pstart = v; break;
		case 0x02: pstop = v; break;
		case 0x03: bnry = v; break;
		case 0x04: tpsr = v; break;
		case 0x05: tbcr = (uint16_t)((tbcr & 0xff00) | v); break;
		case 0x06: tbcr = (uint16_t)((tbcr & 0xff) | v << 8); break;
		case 0x07: isr &= (uint8_t)~v; break;
		case 0x08: rsar = (uint16_t)((rsar & 0xff00) | v); break;
		case 0x09: rsar = (uint16_t)((rsar & 0xff) | v << 8); break;
		case 0x0a: rbcr = (uint16_t)((rbcr & 0xff00) | v); break;
		case 0x0b: rbcr = (uint16_t)((rbcr & 0xff) | v << 8); break;
		case 0x0c: rcr = v; break;
		case 0x0d: tcr = v; break;
		case 0x0e: dcr = v; break;
		case 0x0f: imr = v; break;
		}
	} else if (page == 1) {
		if (reg >= 1 && reg <= 6)
			par[reg - 1] = v;
		else if (reg == 7)
			curr = v;
		else if (reg >= 8)
			mar[reg - 8] = v;
	} else if (page == 3) {
		int wen = (cr9346 & 0xc0) == 0xc0;
		if (reg == 1) {
			cr9346 = v & 0xce;
			if ((v & 0xc0) == 0x80)
				ee_pins(v);
			else
				ee_pins(0);	/* CS down */
			if ((v & 0xc0) == 0x40) {	/* auto-load: about 2 ms, then EEM 00 and CR $21 */
				ee_autoload();
				cr9346 = 0;
				cr = 0x21;
			}
		} else if (reg == 4 && wen)
			config1 = (uint8_t)((config1 & 0x7f) | (v & 0x80));	/* IRQEN */
		else if (reg == 5 && wen)
			config2 = (uint8_t)((config2 & 0x1f) | (v & 0xe0));	/* PL1-0, BSELB */
		else if (reg == 6 && wen)
			config3 = (uint8_t)((config3 & ~0x06) | (v & 0x06));	/* SLEEP, PWRDN: FUDUP stays */
	}
}

/* one bus cycle: a read in $FA0000-$FAFFFF reads, in $FB0000-$FBFFFF writes */
/* HATARI_ENEC_TRACE: the echo's events in the emulated machine's time (8 MHz
   cycles as ms): each burst of card accesses (a poll), the echo frame read,
   its reply's write and TXP; a few hundred lines from the echo's start */
static int tr_n = -1;
static void etrace(const char *what)
{
	if (tr_n < 0)
		tr_n = getenv("HATARI_ENEC_TRACE") ? 0 : 100000;
	if (tr_n >= 400 || (e_in == 0 && tr_n == 0 && strcmp(what, "in") != 0))
		return;
	tr_n++;
	fprintf(stderr, "enec: t %.3f %s\n", CyclesGlobalClockCounter / 8000.0, what);
}

/* a test program's tick (test/sttest.c): each read of register $1E is a
   tick's start, timed in the emulated machine's cycles; a read of $1D
   prints the longest gap between two since the last $1D, as a share of
   the ticks' mean (the tick's period, 1.003 ms at 997 Hz). The chip has
   nothing at $1D and $1E (its reset port is $1F) */
static uint8_t tick_probe(int reg)
{
	static Uint64 last, first, gmax;
	static unsigned long n;
	Uint64 t = CyclesGlobalClockCounter;
	if (reg == 0x1e) {
		if (n++ == 0)
			first = t;
		else if (t - last > gmax)
			gmax = t - last;
		last = t;
	} else {
		if (n > 100)
			fprintf(stderr, "enec: the tick's longest gap in the emulated time %.2f ms (%lu ticks)\n",
				(double)gmax * (n - 1) / (double)(last - first) * (1000.0 / 997.4), n);
		n = 0;
		gmax = 0;
	}
	return 0;
}

static uint8_t cycle(uaecptr addr)
{
	if (getenv("HATARI_ENEC_TXLOG")) {
		/* once a second: how often the card was touched, from where, the last register */
		static double next;
		static unsigned long n;
		n++;
		if (now() >= next) {
			fprintf(stderr, "enec: %lu accesses, the last from pc %08x, register %02x\n", n,
				(unsigned)m68k_getpc(), (unsigned)((addr >> 9) & 0x1f));
			n = 0;
			next = now() + 1;
		}
	}
	{
		static Uint64 last;
		if (CyclesGlobalClockCounter - last > 4000) {
			char b[40];
			snprintf(b, sizeof(b), "poll (the last ended %.3f)", last / 8000.0);
			etrace(b);
		}
		last = CyclesGlobalClockCounter;
	}
	uint32_t off = addr & 0x1ffff;
	int reg = (int)(off >> 9) & 0x1f;
	if (off < 0x10000 && (reg == 0x1e || reg == 0x1d))
		return tick_probe(reg);
	if (off < 0x10000)
		return rd(reg);
	wr(reg, (uint8_t)(off >> 1));
	return 0xff;
}

static uae_u32 REGPARAM3 enec_bget(uaecptr addr)
{
	return cycle(addr);
}

static uae_u32 REGPARAM3 enec_wget(uaecptr addr)
{
	uint8_t v = cycle(addr);
	return (uae_u32)v << 8 | v;
}

static uae_u32 REGPARAM3 enec_lget(uaecptr addr)
{
	uae_u32 hi = enec_wget(addr);
	return hi << 16 | enec_wget(addr + 2);
}

static void REGPARAM3 enec_put(uaecptr addr, uae_u32 v)
{
}

static int REGPARAM3 enec_check(uaecptr addr, uae_u32 size)
{
	return 0;
}

static uint8_t dummy[8];
static uae_u8 * REGPARAM3 enec_xlate(uaecptr addr)
{
	return dummy;
}

addrbank enec_bank = {
	enec_lget, enec_wget, enec_bget,
	enec_put, enec_put, enec_put,
	enec_xlate, enec_check, NULL, "enec", "EtherNEC (RTL8019AS)",
	enec_lget, enec_wget, ABFLAG_IO
};

void enec_report(void)
{
	if (sock >= 0)
		fprintf(stderr, "enec: %lu frames sent, %lu taken in, %lu lost to a full ring, %lu while in loopback,"
			" %lu cut by a duplex mismatch, %lu early collisions (CONFIG3 %02x); in half duplex %lu sends"
			" deferred (the longest %.2f ms), %lu collisions, %lu given up\n",
			n_tx, n_rx, n_over, n_loop, n_mismatch, n_early, config3, n_defer, t_defer_max * 1000,
			n_coll, n_abort);
}
