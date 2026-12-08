/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * polydsp.c - Poly1305 as dsp/ec.a56's commands (polydsp.h).
 *
 * ec.a56 keeps numbers modulo p in six 23-bit digits (R = 2^138) and its
 * MUL is Montgomery's: MUL(a, b) = a*b/R mod p. With rM = r*R (MUL of r
 * and R^2 mod p, which for this p is 25 * 2^16), MUL(x, rM) is x*r mod p
 * itself, so a block is three commands:
 *   LD 4 (the block), ADD 0 = 0 + 4, MUL 0 = 0 * 3
 * h stays below 2p (ec.a56's own bound), the block below 2^129, and OUT
 * sends h fully reduced at the end.
 *
 * Registers: 0 h, 1 r, 2 R^2, 3 rM, 4 the block, 125 the check value,
 * 126 its product with R^2 (atari/dsppoly.c's ping: ec.a56 still
 * configured so).
 */
#include <string.h>
#include <stdint.h>
#include "polydsp.h"
#include "bearssl_block.h"

#define DMASK 0x7fffffUL
#define CMD(op, d, a, b) (((unsigned long)(op) << 21) | ((unsigned long)(d) << 14) | \
			  ((unsigned long)(a) << 7) | (unsigned long)(b))
#define R_H 0
#define R_R 1
#define R_R2 2
#define R_RM 3
#define R_M 4
#define R_CHECK 125

#define R_PONG 126
const unsigned long polydsp_ping_cmd[2] = { CMD(3, R_PONG, R_CHECK, R_R2), CMD(6, 0, R_PONG, 0) };
/* the check value times 2^138 mod p (python3: x * pow(2, 138, p) % p) */
const unsigned long polydsp_pong[6] = { 0x17168eUL, 0x677885UL, 0x42b9bdUL, 0x47be4cUL, 0x11edc4UL, 0x6d7UL };
/* below p, an arbitrary pattern */
static const unsigned long polydsp_check[6] = { 0x5a1e37UL, 0x2c94b1UL, 0x6e0d58UL, 0x13a7f2UL, 0x48b6c9UL, 0x1234UL };

static const unsigned long p_digits[6] = { 0x7ffffbUL, 0x7fffffUL, 0x7fffffUL, 0x7fffffUL, 0x7fffffUL, 0x7fffUL };

static unsigned long le32(const unsigned char *p)
{
#if defined(__m68k__) && !defined(__mc68000__) && !defined(__mcoldfire__)
	/* a 68020 or better reads a long anywhere: one read, then its bytes
	   turned round */
	unsigned long v = *(const unsigned long *)p;
	__asm__("rol.w #8,%0\n\tswap %0\n\trol.w #8,%0" : "+d"(v));
	return v;
#else
	return (unsigned long)p[0] | ((unsigned long)p[1] << 8) | ((unsigned long)p[2] << 16) |
	       ((unsigned long)p[3] << 24);
#endif
}

/* 16 bytes as six 23-bit digits, hi: 2^128 */
static void digits(const unsigned char *b, unsigned long *d, unsigned long hi)
{
	unsigned long w0 = le32(b), w1 = le32(b + 4), w2 = le32(b + 8), w3 = le32(b + 12);
	d[0] = w0 & DMASK;
	d[1] = ((w0 >> 23) | (w1 << 9)) & DMASK;
	d[2] = ((w1 >> 14) | (w2 << 18)) & DMASK;
	d[3] = (w2 >> 5) & DMASK;
	d[4] = ((w2 >> 28) | (w3 << 4)) & DMASK;
	d[5] = ((w3 >> 19) & 0x1fffUL) | (hi ? 0x2000UL : 0);
}

static void ld(const POLYDSP_IO *io, int reg, const unsigned long *d)
{
	int i;
	io->put(CMD(2, reg, 0, 0));
	for (i = 0; i < 6; i++)
		io->put(d[i]);
}

void polydsp_config(const POLYDSP_IO *io)
{
	static const unsigned long r2[6] = { 1638400UL, 0, 0, 0, 0, 0 };
	int i;
	io->put(CMD(1, 0, 0, 0));
	io->put(6);
	io->put(0x4ccccdUL);		/* -p^-1 mod 2^23 */
	for (i = 0; i < 6; i++)
		io->put(p_digits[i]);
	ld(io, R_R2, r2);
	ld(io, R_CHECK, polydsp_check);
}

void polydsp_key(const POLYDSP_IO *io, const unsigned char *pkey)
{
	static const unsigned long zero[6];
	unsigned char rb[16];
	unsigned long d[6];
	int i;
	/* r clamped, as RFC 8439's */
	memcpy(rb, pkey, 16);
	for (i = 3; i < 16; i += 4)
		rb[i] &= 15;
	for (i = 4; i < 16; i += 4)
		rb[i] &= 252;
	digits(rb, d, 0);
	ld(io, R_R, d);
	ld(io, R_H, zero);
	io->put(CMD(3, R_RM, R_R, R_R2));
}

void polydsp_blocks(const POLYDSP_IO *io, const unsigned char *d, unsigned long len)
{
	unsigned char tmp[16];
	unsigned long w[POLYDSP_BLOCK_WORDS];
	int i;
	w[0] = CMD(2, R_M, 0, 0);
	w[7] = CMD(4, R_H, R_H, R_M);
	w[8] = CMD(3, R_H, R_H, R_RM);
	while (len > 0) {
		const unsigned char *m = d;
		if (len < 16) {
			memset(tmp, 0, sizeof(tmp));
			memcpy(tmp, d, len);
			m = tmp;
		}
		digits(m, w + 1, 1);
		if (io->putn)
			io->putn(w, POLYDSP_BLOCK_WORDS);
		else
			for (i = 0; i < POLYDSP_BLOCK_WORDS; i++)
				io->put(w[i]);
		if (len < 16)
			break;
		d += 16;
		len -= 16;
	}
}

void polydsp_tag(const POLYDSP_IO *io, const unsigned char *pkey, unsigned char *tag)
{
	unsigned long h[6], c = 0;
	int i, bit;
	io->put(CMD(6, 0, R_H, 0));
	for (i = 0; i < 6; i++)
		h[i] = io->get() & DMASK;
	/* (h + s) mod 2^128, a byte at a time from the digits' bits */
	for (i = 0, bit = 0; i < 16; i++, bit += 8) {
		int k = bit / 23, sh = bit % 23;
		unsigned long b = h[k] >> sh;
		if (sh > 15 && k < 5)
			b |= h[k + 1] << (23 - sh);
		c += (b & 255) + pkey[16 + i];
		tag[i] = (unsigned char)c;
		c >>= 8;
	}
}

/* ---- ChaCha20 on the 68030, the MAC's blocks sent between its blocks ---- */

int polydsp_failed;

static void put32le(unsigned char *p, unsigned long v)
{
	p[0] = (unsigned char)v;
	p[1] = (unsigned char)(v >> 8);
	p[2] = (unsigned char)(v >> 16);
	p[3] = (unsigned char)(v >> 24);
}

/* The data through ChaCha20 (BearSSL's own br_chacha20_ct_run, 64 bytes a
   call) and into the MAC. For an open a piece's ciphertext is sent before
   it is decrypted, for a seal after it is encrypted. The DSP's MUL for a
   block (some 55 us) runs while the 68030 makes the next block's digits,
   so the 68030 seldom waits on the host port. A copy of the rounds with
   the sends among them was tried: GCC's code for it ran 235 cycles a byte
   against BearSSL's 160 on a 68030, the sends aside */
#define PIECE 64
static void run(const POLYDSP_IO *io, const unsigned char *key, const unsigned char *iv, unsigned char *d,
		unsigned long len, int encrypt, void (*piece)(void))
{
	uint32_t cc = 1;
	unsigned long done = 0;
	while (done < len) {
		unsigned long n = len - done < PIECE ? len - done : PIECE;
		if (!encrypt)
			polydsp_blocks(io, d + done, n);
		cc = br_chacha20_ct_run(key, iv, cc, d + done, n);
		if (encrypt)
			polydsp_blocks(io, d + done, n);
		done += n;
		if (piece && !(done & 2047))
			piece();
	}
}

int polydsp_record(const POLYDSP_IO *io, const void *key, const void *iv, void *data, unsigned long len,
		   const void *aad, unsigned long aad_len, void *tag, int encrypt, void (*piece)(void))
{
	unsigned char pkey[32], foot[16];
	memset(pkey, 0, sizeof(pkey));
	br_chacha20_ct_run(key, iv, 0, pkey, sizeof(pkey));
	polydsp_key(io, pkey);
	polydsp_blocks(io, aad, aad_len);
	run(io, key, iv, data, len, encrypt, piece);
	put32le(foot, aad_len);
	put32le(foot + 4, 0);
	put32le(foot + 8, len);
	put32le(foot + 12, 0);
	polydsp_blocks(io, foot, 16);
	polydsp_tag(io, pkey, tag);
	if (polydsp_failed) {
		/* the data back as it came, for the 68030's own run */
		br_chacha20_ct_run(key, iv, 1, data, len);
		return 0;
	}
	return 1;
}
