/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * tlscrypto.c - tlscrypto.h: BearSSL's hashes and AES, TLS.OVL's RSA chain
 * (the DSP through tls_rsa_accel, rsa030.c on a 68020 or later, BearSSL's
 * i31 elsewhere) for any exponent, PBKDF2-HMAC-SHA512 in steps and
 * ChaCha20-Poly1305 on its own, random bytes from BearSSL's HMAC-DRBG (each
 * call stirred, or fast: stirred every 16 calls and 4 KB), and SHA-256 in
 * pieces, its state the caller's. In
 * TLS.OVL (tlsovl/head.c's table) and in the build machine's builds.
 */
#include <string.h>
#include <stdint.h>
#include "bearssl.h"
#include "tlscrypto.h"

/* BearSSL's i31 integers (its src/inner.h, which TLS.OVL's build doesn't include) */
void br_i31_decode(uint32_t *x, const void *src, size_t len);
uint32_t br_i31_decode_mod(uint32_t *x, const void *src, size_t len, const uint32_t *m);
void br_i31_encode(void *dst, size_t len, const uint32_t *x);
uint32_t br_i31_ninv31(uint32_t x);
uint32_t br_i31_modpow_opt(uint32_t *x, const unsigned char *e, size_t elen, const uint32_t *m, uint32_t m0i,
			   uint32_t *tmp, size_t twlen);
#include "tls.h"
#ifdef TLS_030
#include "rsa030.h"
#endif
#if defined(TLSOVL_BUILD) && defined(TLS_030) && !defined(__mcoldfire__)
#define HAVE_DSP_MODEXP
#include "dsprsa.h"
int falcon_dsp_trusted(void);		/* ui/dsp.c */
#endif

/* AES-256-IGE in 68030 assembly (atari/ige030.S): TLS.OVL's 68030 and
   68060 builds, and a build that asks for it (TLSC_IGE030: tests/tlscrypto's
   qemu-m68k one); the C below elsewhere */
#if ((defined(TLSOVL_BUILD) && defined(TLS_030)) || defined(TLSC_IGE030)) && !defined(__mcoldfire__) && \
	!defined(TLSC_IGE_C_ONLY)
#define HAVE_IGE030
static void ige_030(const unsigned char key[32], const unsigned char iv[32], unsigned char *data, size_t n,
		    int encrypt);
#endif

#ifndef TLSOVL_BUILD
int tlsc_have(void)
{
	return 1;
}
#endif

void tlsc_sha1(const void *a, size_t alen, const void *b, size_t blen, unsigned char out[20])
{
	br_sha1_context c;
	br_sha1_init(&c);
	br_sha1_update(&c, a, alen);
	if (b)
		br_sha1_update(&c, b, blen);
	br_sha1_out(&c, out);
}

void tlsc_sha256(const void *a, size_t alen, const void *b, size_t blen, const void *c, size_t clen,
		 unsigned char out[32])
{
	br_sha256_context x;
	br_sha256_init(&x);
	br_sha256_update(&x, a, alen);
	if (b)
		br_sha256_update(&x, b, blen);
	if (c)
		br_sha256_update(&x, c, clen);
	br_sha256_out(&x, out);
}

void tlsc_sha512(const void *d, size_t n, unsigned char out[64])
{
	br_sha512_context c;
	br_sha512_init(&c);
	br_sha512_update(&c, d, n);
	br_sha512_out(&c, out);
}

/* ---- AES-256-IGE: BearSSL's aes_big a block at a time (on a 68030,
   ige_030 at the end of this file) ----
   (c_i = E(p_i ^ c_{i-1}) ^ p_{i-1}; c_0 = iv[0..15], p_0 = iv[16..31]) */
static void ige_wipe(void *p, size_t n);

void tlsc_aes_ige(const unsigned char key[32], const unsigned char iv[32], unsigned char *data, size_t n,
		  int encrypt)
{
	union {
		br_aes_big_cbcenc_keys e;
		br_aes_big_cbcdec_keys d;
	} k;
	unsigned char x[16], y[16], t[16], keep[16], zero[16];
	size_t i, j;
#ifdef HAVE_IGE030
	ige_030(key, iv, data, n, encrypt);
	return;
#endif
	memcpy(x, iv, 16);
	memcpy(y, iv + 16, 16);
	if (encrypt)
		br_aes_big_cbcenc_init(&k.e, key, 32);
	else
		br_aes_big_cbcdec_init(&k.d, key, 32);
	for (i = 0; i + 16 <= n; i += 16) {
		unsigned char *b = data + i;
		memcpy(keep, b, 16);
		memset(zero, 0, 16);
		if (encrypt) {
			for (j = 0; j < 16; j++)
				t[j] = b[j] ^ x[j];
			br_aes_big_cbcenc_run(&k.e, zero, t, 16);
			for (j = 0; j < 16; j++)
				b[j] = t[j] ^ y[j];
			memcpy(y, keep, 16);
			memcpy(x, b, 16);
		} else {
			for (j = 0; j < 16; j++)
				t[j] = b[j] ^ y[j];
			br_aes_big_cbcdec_run(&k.d, zero, t, 16);
			for (j = 0; j < 16; j++)
				b[j] = t[j] ^ x[j];
			memcpy(x, keep, 16);
			memcpy(y, b, 16);
		}
	}
	/* the key schedule and the last blocks, plaintext among them, don't stay behind */
	ige_wipe(&k, sizeof k);
	ige_wipe(x, 16);
	ige_wipe(y, 16);
	ige_wipe(t, 16);
	ige_wipe(keep, 16);
}

/* ---- the exponentiation ---- */

static const char *modexp_by = "";

const char *tlsc_modexp_by(void)
{
	return modexp_by;
}

int tlsc_modexp(unsigned char *out, const unsigned char *x, const unsigned char *e, size_t elen,
		const unsigned char *m, size_t mlen)
{
	static uint32_t mm[2 + 4096 / 31], xx[2 + 4096 / 31], tmp[6 * (2 + 4096 / 31)];
	uint32_t m0i;
	if (mlen == 0 || mlen > 512 || !(m[mlen - 1] & 1) || memcmp(x, m, mlen) >= 0)
		return -1;
	memcpy(out, x, mlen);
	if (tls_rsa_accel && tls_rsa_accel(out, mlen, m, mlen, e, elen)) {
		modexp_by = "DSP";
		return 0;
	}
#ifdef HAVE_DSP_MODEXP
	/* a longer exponent (tls_rsa_accel takes 23 bits): rsa.a56's streamed one */
	memcpy(out, x, mlen);
	if (elen > 3 && falcon_dsp_trusted() && dsp_modexp(out, mlen, m, mlen, e, elen)) {
		modexp_by = "DSP";
		return 0;
	}
#endif
#ifdef TLS_030
	memcpy(out, x, mlen);
	if (rsa030_public(out, mlen, m, mlen, e, elen)) {
		modexp_by = "68030";
		return 0;
	}
#endif
	br_i31_decode(mm, m, mlen);
	m0i = br_i31_ninv31(mm[1]);
	memset(xx, 0, sizeof xx);
	xx[0] = mm[0];			/* br_i31_zero: the size word kept */
	if (!br_i31_decode_mod(xx, x, mlen, mm))
		return -1;
	if (!br_i31_modpow_opt(xx, e, elen, mm, m0i, tmp, sizeof tmp / sizeof tmp[0]))
		return -1;
	br_i31_encode(out, mlen, xx);
	modexp_by = "C";
	return 0;
}

/* ---- PBKDF2-HMAC-SHA512 in steps (one output block: dkLen 64) ---- */

typedef struct {
	br_sha512_context in, out;	/* HMAC's two states, the key absorbed */
	unsigned char u[64], t[64];
	unsigned long left;
} PB;

typedef char pb_fits[sizeof(PB) <= sizeof(TLSC_PBKDF2) ? 1 : -1];

static void hmac(const PB *p, const void *d, size_t n, const void *d2, size_t n2, unsigned char mac[64])
{
	br_sha512_context c = p->in;
	unsigned char h[64];
	br_sha512_update(&c, d, n);
	if (d2)
		br_sha512_update(&c, d2, n2);
	br_sha512_out(&c, h);
	c = p->out;
	br_sha512_update(&c, h, 64);
	br_sha512_out(&c, mac);
}

void tlsc_pbkdf2_begin(TLSC_PBKDF2 *j, const void *pass, size_t plen, const void *salt, size_t slen,
		       unsigned long iterations)
{
	PB *p = (PB *)j;
	unsigned char key[128], pad[128];
	static const unsigned char one[4] = { 0, 0, 0, 1 };
	int i;
	memset(key, 0, sizeof key);
	if (plen > 128)
		tlsc_sha512(pass, plen, key);
	else
		memcpy(key, pass, plen);
	for (i = 0; i < 128; i++)
		pad[i] = key[i] ^ 0x36;
	br_sha512_init(&p->in);
	br_sha512_update(&p->in, pad, 128);
	for (i = 0; i < 128; i++)
		pad[i] = key[i] ^ 0x5c;
	br_sha512_init(&p->out);
	br_sha512_update(&p->out, pad, 128);
	hmac(p, salt, slen, one, 4, p->u);	/* U1 = HMAC(P, S || INT(1)) */
	memcpy(p->t, p->u, 64);
	p->left = iterations ? iterations - 1 : 0;
	memset(key, 0, sizeof key);
	memset(pad, 0, sizeof pad);
}

unsigned long tlsc_pbkdf2_step(TLSC_PBKDF2 *j, unsigned long iterations)
{
	PB *p = (PB *)j;
	int i;
	while (iterations-- && p->left) {
		hmac(p, p->u, 64, 0, 0, p->u);
		for (i = 0; i < 64; i++)
			p->t[i] ^= p->u[i];
		p->left--;
	}
	return p->left;
}

void tlsc_pbkdf2_end(TLSC_PBKDF2 *j, unsigned char out[64])
{
	PB *p = (PB *)j;
	memcpy(out, p->t, 64);
	memset(p, 0, sizeof *p);
}

/* ---- ChaCha20-Poly1305 (RFC 8439): BearSSL's ChaCha20 and Poly1305 ---- */

int tlsc_aead(const unsigned char key[32], const unsigned char nonce[12], const void *aad, size_t alen,
	      unsigned char *data, size_t n, unsigned char tag[16], int seal)
{
	unsigned char t[16];
	unsigned diff = 0;
	int i;
	if (seal) {
		br_poly1305_ctmul_run(key, nonce, data, n, aad, alen, tag, br_chacha20_ct_run, 1);
		return 0;
	}
	/* (the tag is over the sealed bytes: worked out as they are opened) */
	br_poly1305_ctmul_run(key, nonce, data, n, aad, alen, t, br_chacha20_ct_run, 0);
	for (i = 0; i < 16; i++)
		diff |= (unsigned)(t[i] ^ tag[i]);
	if (diff) {
		memset(data, 0, n);
		return -1;
	}
	return 0;
}

/* ---- random bytes (TLS.OVL 1.28): BearSSL's HMAC-DRBG over SHA-256 ----
   Seeded once, at the first call, from tls.c's get_seed (timer jitter and
   the seed file, as TLS's own randomness); each call then stirs in fresh
   jitter before it gives anything, so two calls in one tick differ too.
   Both are weak here: a build without tls.c (the build machine's tests of
   this file on its own) links without them, and tlsc_random says -1 there
   unless the test gives its own */
void tls_get_seed(unsigned char out[48]) __attribute__((weak));
void pf_entropy(unsigned char *buf, int n) __attribute__((weak));

static br_hmac_drbg_context drbg;
static int drbg_on;

int tlsc_random(void *out, size_t n)
{
	unsigned char fresh[16];
	if (!drbg_on) {
		unsigned char seed[48];
		if (!tls_get_seed)
			return -1;
		tls_get_seed(seed);
		br_hmac_drbg_init(&drbg, &br_sha256_vtable, seed, sizeof seed);
		memset(seed, 0, sizeof seed);
		drbg_on = 1;
	}
	if (pf_entropy) {
		pf_entropy(fresh, sizeof fresh);
		br_hmac_drbg_update(&drbg, fresh, sizeof fresh);
		memset(fresh, 0, sizeof fresh);
	}
	if (n)
		br_hmac_drbg_generate(&drbg, out, n);
	return 0;
}

#ifdef HAVE_IGE030
/* ---- AES-256-IGE on the 68030: T-tables in assembly (atari/ige030.S) ----
   BearSSL's key schedules (aes_big's), its S-box, and four tables a
   direction made at the first call: encryption's are gcmfast.c's gcm_te
   (tls.c's, the same words made again here if AES-GCM hasn't yet),
   decryption's ige_td (the inverse S-box column times (14, 9, 13, 11),
   rotated, as BearSSL's iSsm0) and ige_is, 4.25 KB more. The results are
   the C's above to the byte (tests/tlscrypto) */
void ige030_enc(const uint32_t *skey, unsigned rounds, unsigned char *pa, unsigned char *pb, unsigned char *data,
		unsigned long nblk);
void ige030_dec(const uint32_t *skey, unsigned rounds, unsigned char *pa, unsigned char *pb, unsigned char *data,
		unsigned long nblk);
extern const unsigned char br_aes_S[];
extern uint32_t gcm_te[4][256];
uint32_t ige_td[4][256];
unsigned char ige_is[256];
static int ige_made;

static unsigned ige_mul(unsigned a, unsigned b)
{
	unsigned r = 0;
	while (b) {
		if (b & 1)
			r ^= a;
		a = ((a << 1) ^ ((a & 0x80) ? 0x1b : 0)) & 0xff;
		b >>= 1;
	}
	return r;
}

static void ige_make(void)
{
	int i;
	for (i = 0; i < 256; i++)
		ige_is[br_aes_S[i]] = (unsigned char)i;
	for (i = 0; i < 256; i++) {
		uint32_t s = br_aes_S[i], s2 = ige_mul(s, 2), d = ige_is[i];
		uint32_t t = (s2 << 24) | (s << 16) | (s << 8) | (s2 ^ s);
		uint32_t u = (ige_mul(d, 14) << 24) | (ige_mul(d, 9) << 16) | (ige_mul(d, 13) << 8) | ige_mul(d, 11);
		gcm_te[0][i] = t;
		gcm_te[1][i] = (t >> 8) | (t << 24);
		gcm_te[2][i] = (t >> 16) | (t << 16);
		gcm_te[3][i] = (t >> 24) | (t << 8);
		ige_td[0][i] = u;
		ige_td[1][i] = (u >> 8) | (u << 24);
		ige_td[2][i] = (u >> 16) | (u << 16);
		ige_td[3][i] = (u >> 24) | (u << 8);
	}
	ige_made = 1;
}

static void ige_030(const unsigned char key[32], const unsigned char iv[32], unsigned char *data, size_t n,
		    int encrypt)
{
	union {
		br_aes_big_cbcenc_keys e;
		br_aes_big_cbcdec_keys d;
	} k;
	uint32_t dk[60];
	unsigned char ch[32];		/* the previous ciphertext, then the previous plaintext */
	unsigned r, u;
	if (!ige_made)
		ige_make();
	memcpy(ch, iv, 32);
	if (encrypt) {
		br_aes_big_cbcenc_init(&k.e, key, 32);
		ige030_enc(k.e.skey, k.e.num_rounds, ch, ch + 16, data, n / 16);
	} else {
		br_aes_big_cbcdec_init(&k.d, key, 32);
		r = k.d.num_rounds;
		for (u = 0; u <= r; u++)	/* the round keys in the order they are used */
			memcpy(dk + 4 * u, k.d.skey + 4 * (r - u), 16);
		ige030_dec(dk, r, ch + 16, ch, data, n / 16);
	}
	ige_wipe(&k, sizeof k);
	ige_wipe(dk, sizeof dk);
	ige_wipe(ch, sizeof ch);	/* the chaining blocks: the last plaintext block is one */
}
#endif

/* a wipe the compiler can't leave out as a store nothing reads */
static void ige_wipe(void *p, size_t n)
{
	volatile unsigned char *v = p;
	while (n--)
		*v++ = 0;
}

/* ---- SHA-256 in pieces (TLS.OVL 1.31): BearSSL's br_sha256 in the ----
   caller's TLSC_SHA256. Its vtable pointer, set by begin, points into
   TLS.OVL, but update and end don't follow it: a state begun before the
   overlay was let go and loaded again goes on as it was */
typedef char sha256_fits[sizeof(br_sha256_context) <= sizeof(TLSC_SHA256) ? 1 : -1];

void tlsc_sha256_begin(TLSC_SHA256 *s)
{
	br_sha256_init((br_sha256_context *)s);
}

void tlsc_sha256_update(TLSC_SHA256 *s, const void *d, size_t n)
{
	br_sha256_update((br_sha256_context *)s, d, n);
}

void tlsc_sha256_end(TLSC_SHA256 *s, unsigned char out[32])
{
	br_sha256_out((const br_sha256_context *)s, out);
	ige_wipe(s, sizeof *s);
}

/* ---- random bytes, fast (TLS.OVL 1.32): tlsc_random's DRBG, stirred ----
   less often. The same instance as tlsc_random (seeded at the first call of
   either); the stir is tlsc_random's (16 bytes of pf_entropy through
   br_hmac_drbg_update), made at a call's start every RF_CALLS calls (the
   first call included) and before any byte past RF_BYTES drawn since the
   last stir, inside a call too: a stir every 16 calls and at least every
   4 KB. Between stirs it is BearSSL's generate alone, which updates the
   DRBG's state after each request as always (backtracking resistance
   kept). tlsc_random's own stirs don't move these counts. RF_CALLS is
   common's, not the caller's: on a Falcon-4:16 (tests/tlsbench) a stir is
   about 22 ms of tlsc_random's 40.5 for 64 bytes; at one in 16 it is
   1.4 ms a call, tlsc_random_fast 19.4 ms, and fewer stirs gain at most
   that 1.4 ms more */
#define RF_CALLS 16
#define RF_BYTES 4096

static unsigned rf_calls;	/* calls left before the next stir: 0 stirs */
static size_t rf_room;		/* bytes left before the next stir */

static void rf_stir(void)
{
	unsigned char fresh[16];
	if (pf_entropy) {
		pf_entropy(fresh, sizeof fresh);
		br_hmac_drbg_update(&drbg, fresh, sizeof fresh);
		memset(fresh, 0, sizeof fresh);
	}
	rf_room = RF_BYTES;
}

int tlsc_random_fast(void *out, size_t n)
{
	unsigned char *p = out;
	if (!drbg_on) {
		unsigned char seed[48];
		if (!tls_get_seed)
			return -1;
		tls_get_seed(seed);
		br_hmac_drbg_init(&drbg, &br_sha256_vtable, seed, sizeof seed);
		memset(seed, 0, sizeof seed);
		drbg_on = 1;
	}
	if (!rf_calls) {
		rf_stir();
		rf_calls = RF_CALLS;
	}
	rf_calls--;
	while (n) {
		size_t k;
		if (!rf_room)
			rf_stir();
		k = n < rf_room ? n : rf_room;
		br_hmac_drbg_generate(&drbg, p, k);
		rf_room -= k;
		p += k;
		n -= k;
	}
	return 0;
}
