/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * gcmfast.c - AES-GCM's two parts for a TLS record, fast on a 68030 and
 * a piece at a time (included by tls.c; tests/gcm tests it on its own).
 *
 * BearSSL's record layer (ssl_rec_gcm.c) runs a record's GHASH and its
 * AES-CTR in one call each over up to 16 KB. Its fastest portable parts
 * on a 16 MHz 68030 were br_aes_big_ctr at 293 cycles a byte and
 * br_ghash_ctmul at 640 (TLSBENCH, Falcon-4: 17 KB/s for a record), and
 * neither gave a turn: the network waited while a record was decrypted
 * (no read-ahead) and so did GEM. Here:
 *   - gcm_ctr_vtable, a br_block_ctr_class: AES with four T-tables (4 KB,
 *     made from BearSSL's S-box at the first key), its rounds in 68030
 *     assembly where TLS_030 says so (atari/gcm030.S), C elsewhere;
 *   - gcm_ghash, a br_ghash: Shoup's 8-bit tables, the key's 256
 *     multiples (4 KB, made again when the key changes) and the 256
 *     reductions, a byte at a time, in 68030 assembly too;
 * both over GCM_PIECE bytes at a time with gcm_turn between pieces (the
 * read-ahead's look at the socket and GEM's turn, as chapol.c's). On
 * Falcon-4 (TLSBENCH, 16 KB records, cycles a byte): AES-CTR 213 (C 254,
 * br_aes_big_ctr 293-354), GHASH 112 (br_ghash_ctmul 640), a whole
 * record opened 323 against 933: 48 KB/s against 17. The
 * results are BearSSL's to the byte (tests/gcm). Table lookups depend on
 * the data and the key: a timing channel in principle, and the client's
 * choice here as for br_aes_big (nobody times an Atari's memory).
 */
#include <stdint.h>
#include <string.h>
#include "bearssl.h"

#define GCM_PIECE 2048			/* a multiple of the block, 16 */

static void (*gcm_turn)(void);		/* between pieces; 0: none */

/* ---------------- AES ---------------- */

extern const unsigned char br_aes_S[];
uint32_t gcm_te[4][256];		/* T0..T3: S-box column times (2, 1, 1, 3), rotated */
static int gcm_te_made;

static uint32_t gcm_be32(const unsigned char *p)
{
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

static void gcm_te_make(void)
{
	int i;
	for (i = 0; i < 256; i++) {
		uint32_t s = br_aes_S[i], s2 = ((s << 1) ^ ((s & 0x80) ? 0x1b : 0)) & 0xff, s3 = s2 ^ s;
		uint32_t t = (s2 << 24) | (s << 16) | (s << 8) | s3;
		gcm_te[0][i] = t;
		gcm_te[1][i] = (t >> 8) | (t << 24);
		gcm_te[2][i] = (t >> 16) | (t << 16);
		gcm_te[3][i] = (t >> 24) | (t << 8);
	}
	gcm_te_made = 1;
}

#if defined(TLS_030) && !defined(__mcoldfire__) && !defined(GCM_C_ONLY)
/* atari/gcm030.S: nblk whole blocks of counter mode over data, the
   counter block iv3[0..2] || cc; answers the next counter */
uint32_t gcm030_ctr(const uint32_t *skey, unsigned rounds, const uint32_t *iv3, uint32_t cc,
		    unsigned char *data, unsigned long nblk);
#define gcm_ctr_blocks gcm030_ctr
#else
static uint32_t gcm_ctr_blocks(const uint32_t *skey, unsigned rounds, const uint32_t *iv3, uint32_t cc,
			       unsigned char *data, unsigned long nblk)
{
	const uint32_t *T0 = gcm_te[0], *T1 = gcm_te[1], *T2 = gcm_te[2], *T3 = gcm_te[3];
	const unsigned char *S = br_aes_S;
	while (nblk--) {
		uint32_t s0 = iv3[0] ^ skey[0], s1 = iv3[1] ^ skey[1], s2 = iv3[2] ^ skey[2], s3 = cc ^ skey[3];
		uint32_t t0, t1, t2, t3;
		const uint32_t *k = skey + 4;
		unsigned u;
		unsigned char out[16];
		for (u = 1; u < rounds; u++, k += 4) {
			t0 = T0[s0 >> 24] ^ T1[(s1 >> 16) & 0xff] ^ T2[(s2 >> 8) & 0xff] ^ T3[s3 & 0xff] ^ k[0];
			t1 = T0[s1 >> 24] ^ T1[(s2 >> 16) & 0xff] ^ T2[(s3 >> 8) & 0xff] ^ T3[s0 & 0xff] ^ k[1];
			t2 = T0[s2 >> 24] ^ T1[(s3 >> 16) & 0xff] ^ T2[(s0 >> 8) & 0xff] ^ T3[s1 & 0xff] ^ k[2];
			t3 = T0[s3 >> 24] ^ T1[(s0 >> 16) & 0xff] ^ T2[(s1 >> 8) & 0xff] ^ T3[s2 & 0xff] ^ k[3];
			s0 = t0;
			s1 = t1;
			s2 = t2;
			s3 = t3;
		}
		out[0] = S[s0 >> 24] ^ (k[0] >> 24);
		out[1] = S[(s1 >> 16) & 0xff] ^ (k[0] >> 16);
		out[2] = S[(s2 >> 8) & 0xff] ^ (k[0] >> 8);
		out[3] = S[s3 & 0xff] ^ k[0];
		out[4] = S[s1 >> 24] ^ (k[1] >> 24);
		out[5] = S[(s2 >> 16) & 0xff] ^ (k[1] >> 16);
		out[6] = S[(s3 >> 8) & 0xff] ^ (k[1] >> 8);
		out[7] = S[s0 & 0xff] ^ k[1];
		out[8] = S[s2 >> 24] ^ (k[2] >> 24);
		out[9] = S[(s3 >> 16) & 0xff] ^ (k[2] >> 16);
		out[10] = S[(s0 >> 8) & 0xff] ^ (k[2] >> 8);
		out[11] = S[s1 & 0xff] ^ k[2];
		out[12] = S[s3 >> 24] ^ (k[3] >> 24);
		out[13] = S[(s0 >> 16) & 0xff] ^ (k[3] >> 16);
		out[14] = S[(s1 >> 8) & 0xff] ^ (k[3] >> 8);
		out[15] = S[s2 & 0xff] ^ k[3];
		for (u = 0; u < 16; u++)
			data[u] ^= out[u];
		data += 16;
		cc++;
	}
	return cc;
}
#endif

/* the key: BearSSL's schedule, in br_aes_big_ctr_keys (its layout) */
static const br_block_ctr_class gcm_ctr_vtable;

static void gcm_ctr_init(const br_block_ctr_class **ctx, const void *key, size_t len)
{
	br_aes_big_ctr_keys *k = (br_aes_big_ctr_keys *)ctx;
	if (!gcm_te_made)
		gcm_te_make();
	br_aes_big_ctr_init(k, key, len);
	k->vtable = &gcm_ctr_vtable;
}

static uint32_t gcm_ctr_run(const br_block_ctr_class *const *ctx, const void *iv, uint32_t cc, void *data, size_t len)
{
	const br_aes_big_ctr_keys *k = (const br_aes_big_ctr_keys *)ctx;
	uint32_t iv3[3];
	unsigned char *d = data;
	iv3[0] = gcm_be32(iv);
	iv3[1] = gcm_be32((const unsigned char *)iv + 4);
	iv3[2] = gcm_be32((const unsigned char *)iv + 8);
	while (len >= 16) {
		size_t n = len > GCM_PIECE ? GCM_PIECE : (len & ~(size_t)15);
		cc = gcm_ctr_blocks(k->skey, k->num_rounds, iv3, cc, d, n >> 4);
		d += n;
		len -= n;
		if (len >= 16 && gcm_turn)
			gcm_turn();
	}
	if (len) {			/* a last short block: its key stream made whole */
		unsigned char last[16];
		size_t u;
		memset(last, 0, sizeof(last));
		cc = gcm_ctr_blocks(k->skey, k->num_rounds, iv3, cc, last, 1);
		for (u = 0; u < len; u++)
			d[u] ^= last[u];
	}
	return cc;
}

static const br_block_ctr_class gcm_ctr_vtable = {
	sizeof(br_aes_big_ctr_keys), 16, 4,
	(void (*)(const br_block_ctr_class **, const void *, size_t))&gcm_ctr_init,
	(uint32_t (*)(const br_block_ctr_class *const *, const void *, uint32_t, void *, size_t))&gcm_ctr_run
};

/* ---------------- GHASH ---------------- */

/* GCM's bit order: byte 0's top bit is x^0. As four big-endian words,
   multiplying by x^8 is a shift right by 8 of the 128 bits, the byte that
   falls out (r) reduced into the top 16 bits as gcm_r8[r]. gcm_m[b] is
   the byte b (as a value's first byte) times the key H. */
uint32_t gcm_m[256][4];
uint16_t gcm_r8[256];
static unsigned char gcm_h[16];
static int gcm_m_made, gcm_r8_made;

static void gcm_r8_make(void)
{
	int r, i;
	for (r = 0; r < 256; r++) {
		uint32_t z0 = 0, z3 = (uint32_t)r;
		for (i = 0; i < 8; i++) {
			int out = z3 & 1;
			z3 >>= 1;	/* z1..z2 are 0, so only z0 gets the reduction */
			z0 >>= 1;
			if (out)
				z0 ^= 0xe1000000;
		}
		gcm_r8[r] = (uint16_t)(z0 >> 16);
	}
	gcm_r8_made = 1;
}

static void gcm_m_make(const unsigned char *h)
{
	uint32_t v[4];
	int b, i;
	v[0] = gcm_be32(h);
	v[1] = gcm_be32(h + 4);
	v[2] = gcm_be32(h + 8);
	v[3] = gcm_be32(h + 12);
	memset(gcm_m[0], 0, 16);
	/* 0x80 is x^0: H; each next bit down is H times x once more */
	for (b = 0x80; b; b >>= 1) {
		memcpy(gcm_m[b], v, 16);
		i = v[3] & 1;
		v[3] = (v[3] >> 1) | (v[2] << 31);
		v[2] = (v[2] >> 1) | (v[1] << 31);
		v[1] = (v[1] >> 1) | (v[0] << 31);
		v[0] = (v[0] >> 1) ^ (i ? 0xe1000000 : 0);
	}
	for (b = 2; b < 256; b <<= 1)
		for (i = 1; i < b; i++) {
			gcm_m[b + i][0] = gcm_m[b][0] ^ gcm_m[i][0];
			gcm_m[b + i][1] = gcm_m[b][1] ^ gcm_m[i][1];
			gcm_m[b + i][2] = gcm_m[b][2] ^ gcm_m[i][2];
			gcm_m[b + i][3] = gcm_m[b][3] ^ gcm_m[i][3];
		}
	memcpy(gcm_h, h, 16);
	gcm_m_made = 1;
}

static void gcm_ghash_blocks(unsigned char *y, const unsigned char *d, unsigned long nblk)
{
	uint32_t z0, z1, z2, z3;
	unsigned char x[16];
	int i;
	while (nblk--) {
		for (i = 0; i < 16; i++)
			x[i] = y[i] ^ d[i];
		z0 = gcm_m[x[15]][0];
		z1 = gcm_m[x[15]][1];
		z2 = gcm_m[x[15]][2];
		z3 = gcm_m[x[15]][3];
		for (i = 14; i >= 0; i--) {
			uint32_t r = z3 & 0xff;
			const uint32_t *m = gcm_m[x[i]];
			z3 = ((z3 >> 8) | (z2 << 24)) ^ m[3];
			z2 = ((z2 >> 8) | (z1 << 24)) ^ m[2];
			z1 = ((z1 >> 8) | (z0 << 24)) ^ m[1];
			z0 = ((z0 >> 8) ^ ((uint32_t)gcm_r8[r] << 16)) ^ m[0];
		}
		y[0] = z0 >> 24; y[1] = z0 >> 16; y[2] = z0 >> 8; y[3] = z0;
		y[4] = z1 >> 24; y[5] = z1 >> 16; y[6] = z1 >> 8; y[7] = z1;
		y[8] = z2 >> 24; y[9] = z2 >> 16; y[10] = z2 >> 8; y[11] = z2;
		y[12] = z3 >> 24; y[13] = z3 >> 16; y[14] = z3 >> 8; y[15] = z3;
		d += 16;
	}
}

static void gcm_ghash(void *y, const void *h, const void *data, size_t len)
{
	const unsigned char *d = data;
	if (!gcm_r8_made)
		gcm_r8_make();
	while (len >= 16) {
		size_t n;
		/* again each piece: a turn may have run another connection's */
		if (!gcm_m_made || memcmp(gcm_h, h, 16))
			gcm_m_make(h);
		n = len > GCM_PIECE ? GCM_PIECE : (len & ~(size_t)15);
		gcm_ghash_blocks(y, d, n >> 4);
		d += n;
		len -= n;
		if (len >= 16 && gcm_turn)
			gcm_turn();
	}
	if (len) {
		unsigned char last[16];
		if (!gcm_m_made || memcmp(gcm_h, h, 16))
			gcm_m_make(h);
		memset(last, 0, sizeof(last));
		memcpy(last, d, len);
		gcm_ghash_blocks(y, last, 1);
	}
}
