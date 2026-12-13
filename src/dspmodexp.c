/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * dspmodexp.c - dspmodexp.h: the words rsa.a56 takes, as atari/dsprsa.c's
 * dsp_rsa_public makes them (the same formulas: N, -n^-1, the doublings and
 * squarings to R^2), with the exponent in chunks of 23 bits: the first in the
 * header, ecnt's bit 23 saying more follow, the rest sent as the DSP asks.
 */
#include <string.h>
#include "dspmodexp.h"
#include "../dsp/rsa_prog.h"

#define MAXN 180		/* 23-bit digits: up to 4096-bit numbers */
#define DMASK 0x7fffffUL
#define CHUNK 23
#define WAIT_MS 10000		/* a chunk or the answer: 23 bits take ~0.1 s, the setup ~0.3 s */

const unsigned long *dspmx_prog = dsp_rsa_prog;

/* big-endian bytes -> n little-endian 23-bit digits */
static void to_digits(unsigned long *d, int n, const unsigned char *b, size_t len)
{
	unsigned long acc = 0;
	int have = 0, k = 0;
	memset(d, 0, n * sizeof(*d));
	while (len-- && k < n) {
		acc |= (unsigned long)b[len] << have;
		have += 8;
		if (have >= 23) {
			d[k++] = acc & DMASK;
			acc >>= 23;
			have -= 23;
		}
	}
	if (k < n)
		d[k] = acc & DMASK;
}

static void from_digits(unsigned char *b, size_t len, const unsigned long *d, int n)
{
	unsigned long acc = 0;
	int have = 0, k = 0;
	while (len--) {
		if (have < 8 && k < n) {
			acc |= d[k++] << have;
			have += 23;
		}
		b[len] = (unsigned char)acc;
		acc >>= 8;
		have -= 8;
	}
}

static int bitlen(const unsigned char *b, size_t len)
{
	size_t i;
	for (i = 0; i < len; i++)
		if (b[i]) {
			int k = 7;
			while (!(b[i] & (1 << k)))
				k--;
			return (int)((len - i - 1) * 8 + k + 1);
		}
	return 0;
}

/* exponent bit i, counting from the top bit (0) */
static int ebit(const unsigned char *e, size_t elen, int ebits, int i)
{
	int k = ebits - 1 - i;		/* from the bottom */
	return (e[elen - 1 - k / 8] >> (k % 8)) & 1;
}

/* the chunk starting at exponent bit `from` (after the top bit), `cnt` bits,
   the first at bit 23 */
static unsigned long chunk(const unsigned char *e, size_t elen, int ebits, int from, int cnt)
{
	unsigned long w = 0;
	int i;
	for (i = 0; i < cnt; i++)
		if (ebit(e, elen, ebits, from + i))
			w |= 1UL << (23 - i);
	return w;
}

static int wait_for(const DSPMX_PORT *p, int (*cond)(void))
{
	unsigned long t0 = p->ms();
	while (!cond()) {
		if (p->ms() - t0 > WAIT_MS)
			return 0;
		if (p->idle)
			p->idle();
	}
	return 1;
}

int dspmx_run(const DSPMX_PORT *p, unsigned char *x, size_t xlen, const unsigned char *n, size_t nlen,
	      const unsigned char *e, size_t elen)
{
	static unsigned long io[16 + 2 * MAXN], res[MAXN];
	unsigned long inv, n0;
	int bits, N, D, s, best_s = 0, ebits, i, rest, at, cnt;
	long best = 0x7fffffffL, d0 = 0, r = 0;

	while (nlen && !*n) {
		n++;
		nlen--;
	}
	while (elen && !*e) {
		e++;
		elen--;
	}
	bits = bitlen(n, nlen);
	if (bits < 64 || !(n[nlen - 1] & 1) || !elen)
		return 0;
	N = (bits + 2 + 22) / 23;
	if (N > MAXN)
		return 0;
	ebits = bitlen(e, elen);
	if (ebits < 2)
		return 0;		/* e = 1: x itself, not worth the DSP */

	/* -n^-1 mod 2^23, and R^2 mod n's doublings and squarings: dsp_rsa_public's */
	io[0] = 0;
	to_digits(io + 9, N, n, nlen);
	n0 = io[9];
	inv = n0;
	for (i = 0; i < 4; i++)
		inv = inv * (2 - n0 * inv);
	D = 23 * N;
	for (s = 1; s <= 12; s++) {
		long dd = D >> s, rr = D - (dd << s), cost;
		if (dd <= rr)
			break;
		cost = 14L * (dd + rr) + 12L * N * s;
		if (cost < best) {
			best = cost;
			best_s = s;
			d0 = dd;
			r = rr;
		}
	}
	if (!best_s)
		return 0;

	/* the exponent after its top bit: ebits - 1 bits, in chunks of 23 */
	rest = ebits - 1;
	cnt = rest < CHUNK ? rest : CHUNK;
	at = cnt;

	io[0] = (unsigned long)N;
	io[1] = (0UL - inv) & DMASK;
	io[2] = (unsigned long)(D + r - (bits - 1));
	io[3] = (unsigned long)(d0 - r);
	io[4] = (unsigned long)best_s;
	io[5] = chunk(e, elen, ebits, 1, cnt) & 0xffffffUL;
	io[6] = (unsigned long)cnt | (at < rest ? 0x800000UL : 0);
	io[7] = (unsigned long)((bits - 1) / 23);
	io[8] = 1UL << ((bits - 1) % 23);
	/* io[9 .. 9+N): n's digits, made above */
	to_digits(io + 9 + N, N, x, xlen);

	if (!p->send(dspmx_prog, 512) || !p->send(io, 9 + 2 * N))
		return 0;
	while (at < rest) {
		unsigned long w[2];
		cnt = rest - at < CHUNK ? rest - at : CHUNK;
		w[0] = chunk(e, elen, ebits, 1 + at, cnt) & 0xffffffUL;
		w[1] = (unsigned long)cnt | (at + cnt < rest ? 0x800000UL : 0);
		at += cnt;
		/* a word at a time, each when the DSP has taken the last: it asks
		   for a chunk only when the one before is done (~0.1 s), and we
		   wait out here, with turns, not in the port */
		if (!wait_for(p, p->can_send) || !p->send(w, 1) || !wait_for(p, p->can_send) || !p->send(w + 1, 1))
			return 0;
	}
	if (!wait_for(p, p->ready) || !p->take(res, N))
		return 0;
	from_digits(x, xlen, res, N);
	return 1;
}
