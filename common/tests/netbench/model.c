/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * model.c - a DP8390 as the cartridge port shows an RTL8019AS in 8-bit
 * mode, for nettest.c on this machine (make host): page 0 and 1
 * registers, remote DMA (the PROM's doubled address at 0-31), transmit,
 * and the receive ring with its 4-byte headers and overrun. The wire is a
 * UDP socket: each datagram one Ethernet frame, to and from fakewire.py
 * (NETWIRE=ours,theirs, ports on 127.0.0.1).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <unistd.h>
#include "model.h"

static uint8_t mem[0x10000];
static uint8_t cr = 0x21, isr, pstart, pstop, bnry, tpsr, rcr, tcr, dcr, imr, curr, par[6], mar[8];
static uint16_t tbcr, rsar, rbcr;
static int sock = -1;
static struct sockaddr_in them;
static const uint8_t mac[6] = { 0x00, 0x00, 0xe8, 0x12, 0x34, 0x56 };

static void wire(void)
{
	if (sock >= 0)
		return;
	const char *w = getenv("NETWIRE");
	int a = 47001, b = 47002;
	struct sockaddr_in me;
	if (w)
		sscanf(w, "%d,%d", &a, &b);
	sock = socket(AF_INET, SOCK_DGRAM, 0);
	memset(&me, 0, sizeof(me));
	me.sin_family = AF_INET;
	me.sin_port = htons((uint16_t)a);
	me.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	if (bind(sock, (struct sockaddr *)&me, sizeof(me)) < 0) {
		perror("model: bind");
		exit(2);
	}
	fcntl(sock, F_SETFL, O_NONBLOCK);
	them = me;
	them.sin_port = htons((uint16_t)b);
	for (int i = 0; i < 6; i++) {
		mem[i * 2] = mac[i];
		mem[i * 2 + 1] = mac[i];
	}
	mem[28] = mem[29] = mem[30] = mem[31] = 0x57;
}

static int pages_free(void)
{
	int n = pstop - pstart, used = curr - bnry - 1;
	if (used < 0)
		used += n;
	return n - used - 1;
}

/* frames waiting on the wire into the ring */
static void take(void)
{
	uint8_t f[2000];
	ssize_t n;
	wire();
	if (cr & 1)
		return;
	while ((n = recv(sock, f, sizeof(f), 0)) > 0) {
		int len = (int)n, need, p, i;
		uint16_t a;
		if (len < 60)
			len = 60;
		if (memcmp(f, par, 6) && !(f[0] == 0xff && (rcr & 4)))
			continue;
		need = (len + 4 + 255) / 256;
		if (need > pages_free()) {
			isr |= 0x10;		/* overrun: dropped */
			continue;
		}
		p = curr;
		int next = p + need;
		if (next >= pstop)
			next -= pstop - pstart;
		a = (uint16_t)(p << 8);
		uint8_t hdr[4] = { 0x01, (uint8_t)next, (uint8_t)((len + 4) & 0xff), (uint8_t)((len + 4) >> 8) };
		for (i = 0; i < len + 4; i++) {
			mem[a] = i < 4 ? hdr[i] : (i - 4 < n ? f[i - 4] : 0);
			a++;
			if (a >= (pstop << 8))
				a = (uint16_t)(pstart << 8);
		}
		curr = (uint8_t)next;
		isr |= 0x01;
	}
}

uint8_t model_rd(int reg)
{
	int page = cr >> 6;
	wire();
	if (reg == 0x10) {
		uint8_t v;
		model_in(&v, 1);
		return v;
	}
	if (reg == 0x1f) {
		isr |= 0x80;
		return 0;
	}
	if (reg == 0)
		return cr;
	if (page == 0) {
		switch (reg) {
		case 0x03: return bnry;
		case 0x07: take(); return isr;
		case 0x0a: return 0x50;
		case 0x0b: return 0x70;
		case 0x0c: return 0;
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

void model_wr(int reg, uint8_t v)
{
	int page = cr >> 6;
	wire();
	if (reg == 0x10) {
		model_out(&v, 1);
		return;
	}
	if (reg == 0x1f)
		return;
	if (reg == 0) {
		cr = (uint8_t)(v & ~0x04);
		if ((v & 0x04) && (v & 0x02)) {		/* transmit */
			sendto(sock, mem + (tpsr << 8), tbcr, 0, (struct sockaddr *)&them, sizeof(them));
			isr |= 0x02;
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
	}
}

void model_in(uint8_t *d, long n)
{
	while (n-- > 0) {
		*d++ = mem[rsar++];
		if (rbcr && !--rbcr)
			isr |= 0x40;
	}
}

void model_out(const uint8_t *s, long n)
{
	while (n-- > 0) {
		if (rsar >= 32)
			mem[rsar] = *s;
		s++;
		rsar++;
		if (rbcr && !--rbcr)
			isr |= 0x40;
	}
}

uint32_t model_hz(void)
{
	static struct timeval t0;
	struct timeval t;
	if (!t0.tv_sec)
		gettimeofday(&t0, 0);
	gettimeofday(&t, 0);
	return (uint32_t)((t.tv_sec - t0.tv_sec) * 200 + (t.tv_usec - t0.tv_usec) / 5000);
}
