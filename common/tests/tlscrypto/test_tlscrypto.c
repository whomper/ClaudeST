/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * test_tlscrypto.c - src/tlscrypto.c's sealing and its key derivation, here
 * and as 68030 code under qemu-m68k (make test): tlsc_aead against RFC
 * 8439's section 2.8.2 (its ciphertext and tag), opened back, and refused
 * with a byte of the data, the tag or the aad changed (the data then zeros);
 * nothing at all sealed; tlsc_pbkdf2 against Python's hashlib (PBKDF2-HMAC-
 * SHA512 of "password" and "salt", 1, 2 and 4096 iterations), in one step
 * and 7 at a time; tlsc_random: two calls differ, 0, 1, 31, 32, 33 and 4096
 * bytes each written whole and not a byte past (a guard after them);
 * tlsc_sha256_begin/update/end: FIPS 180-2's "abc" and the empty message,
 * and 8195 bytes fed in pieces of 1, 63, 64, 65 and 4096 bytes, each the
 * hash tlsc_sha256 gives of them at once, the state wiped at the end;
 * tlsc_random_fast and tlsc_random against a model of the DRBG from the same
 * seed and jitter (the test's tls_get_seed and pf_entropy): the same bytes
 * from both, the stir at the first call, none in the next 15, one at the
 * 17th, one after 4 KB drawn (between calls and inside one), tlsc_random's
 * stirs not counted; 0, 1, 64 and 4096 bytes written whole and not a byte
 * past. The ColdFire's tlsfb.ovl runs the same vectors in tests/coldfire's
 * test_tlsfb.
 * tlsc_aes_ige both ways against Python's (ige_vec.h, mkige.py: 3 keys, 16,
 * 32, 48, 4096 and 65536 bytes) and against BearSSL's aes_big a block at a
 * time (the C path), and back; the qemu-m68k build is tlscrypto.c's 68030
 * one (TLSC_IGE030, atari/ige030.S), and counts the assembly's calls
 * (ld's --wrap) to show it ran.
 */
#include <stdio.h>
#include <string.h>
#include "tlscrypto.h"
#include "bearssl.h"
#include "ige_vec.h"

int (*tls_rsa_accel)(unsigned char *x, size_t xlen, const unsigned char *n, size_t nlen, const unsigned char *e,
		     size_t elen);

static int failed;

/* tlsc_random's seed and jitter, which TLS.OVL takes from tls.c and the
   program: here fixed seed, a counter for the jitter */
void tls_get_seed(unsigned char out[48])
{
	int i;
	for (i = 0; i < 48; i++)
		out[i] = (unsigned char)(i * 7 + 1);
}

static unsigned char jit;	/* pf_entropy's counter */
static unsigned stirs;		/* pf_entropy's calls */

void pf_entropy(unsigned char *buf, int n)
{
	stirs++;
	while (n--)
		*buf++ = jit++;
}

/* tlsc_random_fast's model: the DRBG as tlscrypto.c's from the same seed,
   stirred with the same jitter (its own counter, pf_entropy's bytes), and
   generating in the same pieces: what both functions give must be its */
static br_hmac_drbg_context sh;
static unsigned char sh_jit;
static unsigned sh_calls;
static size_t sh_room;

static void sh_stir(void)
{
	unsigned char f[16];
	int i;
	for (i = 0; i < 16; i++)
		f[i] = sh_jit++;
	br_hmac_drbg_update(&sh, f, sizeof f);
}

/* tlsc_random's stir leaves tlsc_random_fast's counts as they are */
static void sh_random(unsigned char *out, size_t n)
{
	sh_stir();
	if (n)
		br_hmac_drbg_generate(&sh, out, n);
}

static void sh_fast(unsigned char *out, size_t n)
{
	if (!sh_calls) {
		sh_stir();
		sh_room = 4096;
		sh_calls = 16;
	}
	sh_calls--;
	while (n) {
		size_t k;
		if (!sh_room) {
			sh_stir();
			sh_room = 4096;
		}
		k = n < sh_room ? n : sh_room;
		br_hmac_drbg_generate(&sh, out, k);
		sh_room -= k;
		out += k;
		n -= k;
	}
}

static void random_fast_tests(void);

static void ige_tests(void);

static void check(int ok, const char *what)
{
	printf("%s %s\n", ok ? "ok  " : "FAIL", what);
	if (!ok)
		failed++;
}

static void unhex(const char *h, unsigned char *out)
{
	unsigned v;
	while (*h && sscanf(h, "%2x", &v) == 1) {
		*out++ = (unsigned char)v;
		h += 2;
	}
}

static const char PT[] = "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the "
			 "future, sunscreen would be it.";
static const char CT[] = "d31a8d34648e60db7b86afbc53ef7ec2a4aded51296e08fea9e2b5a736ee62d63dbea45e8ca9671282fafb"
			 "69da92728b1a71de0a9e060b2905d6a5b67ecd3b3692ddbd7f2d778b8c9803aee328091b58fab324e4fad6"
			 "75945585808b4831d7bc3ff4def08e4b7a9de576d26586cec64b6116";
static const char TAG[] = "1ae10b594f09e26a7e902ecbd0600691";
static const char *PB[3] = {
	"867f70cf1ade02cff3752599a3a53dc4af34c7a669815ae5d513554e1c8cf252c02d470a285a0501bad999bfe943c08f05"
	"0235d7d68b1da55e63f73b60a57fce",
	"e1d9c16aa681708a45f5c7c4e215ceb66e011a2e9f0040713f18aefdb866d53cf76cab2868a39b9f7840edce4fef5a82be"
	"67335c77a6068e04112754f27ccf4e",
	"d197b1b33db0143e018b12f3d1d1479e6cdebdcc97c5c0f87f6902e072f457b5143f30602641b3d55cd335988cb36b8437"
	"6060ecd532e039b742a239434af2d5"
};

int main(void)
{
	unsigned char key[32], nonce[12], aad[12], buf[sizeof PT], ct[sizeof PT], tag[16], want[16], zero[sizeof PT];
	size_t n = sizeof PT - 1, i;
	static const unsigned long its[3] = { 1, 2, 4096 };
	int k;
	for (i = 0; i < 32; i++)
		key[i] = (unsigned char)(0x80 + i);
	unhex("070000004041424344454647", nonce);
	unhex("50515253c0c1c2c3c4c5c6c7", aad);
	unhex(CT, ct);
	unhex(TAG, want);
	memset(zero, 0, sizeof zero);

	memcpy(buf, PT, n);
	check(tlsc_aead(key, nonce, aad, 12, buf, n, tag, 1) == 0 && memcmp(buf, ct, n) == 0 &&
	      memcmp(tag, want, 16) == 0, "aead: RFC 8439 2.8.2 sealed, its ciphertext and tag");
	check(tlsc_aead(key, nonce, aad, 12, buf, n, tag, 0) == 0 && memcmp(buf, PT, n) == 0,
	      "aead: opened back");
	memcpy(buf, ct, n);
	buf[57] ^= 1;
	check(tlsc_aead(key, nonce, aad, 12, buf, n, want, 0) == -1 && memcmp(buf, zero, n) == 0,
	      "aead: a byte of the data changed: refused, the data zeros");
	memcpy(buf, ct, n);
	want[15] ^= 0x80;
	check(tlsc_aead(key, nonce, aad, 12, buf, n, want, 0) == -1, "aead: the tag changed: refused");
	want[15] ^= 0x80;
	memcpy(buf, ct, n);
	aad[0] ^= 1;
	check(tlsc_aead(key, nonce, aad, 12, buf, n, want, 0) == -1, "aead: the aad changed: refused");
	aad[0] ^= 1;
	check(tlsc_aead(key, nonce, aad, 12, buf, 0, tag, 1) == 0 && tlsc_aead(key, nonce, aad, 12, buf, 0, tag, 0) == 0,
	      "aead: nothing sealed, its tag opened");

	for (k = 0; k < 3; k++) {
		TLSC_PBKDF2 j;
		unsigned char out[64], exp[64];
		char what[80];
		unhex(PB[k], exp);
		tlsc_pbkdf2_begin(&j, "password", 8, "salt", 4, its[k]);
		while (tlsc_pbkdf2_step(&j, 7))
			;
		tlsc_pbkdf2_end(&j, out);
		snprintf(what, sizeof what, "pbkdf2: %lu iterations, 7 a step", its[k]);
		check(memcmp(out, exp, 64) == 0, what);
		tlsc_pbkdf2_begin(&j, "password", 8, "salt", 4, its[k]);
		check(tlsc_pbkdf2_step(&j, its[k]) == 0, "pbkdf2: all in one step");
		tlsc_pbkdf2_end(&j, out);
		check(memcmp(out, exp, 64) == 0, "pbkdf2: the same key");
	}
	random_fast_tests();	/* first: its model follows the DRBG from its seeding */
	{
		static const size_t sizes[] = { 0, 1, 31, 32, 33, 4096 };
		static unsigned char a[4096 + 1], b[4096 + 1];
		unsigned zero;
		size_t i, s;
		check(tlsc_random(a, 32) == 0 && tlsc_random(b, 32) == 0 && memcmp(a, b, 32) != 0,
		      "random: two calls differ");
		for (s = 0; s < sizeof sizes / sizeof sizes[0]; s++) {
			char what[80];
			size_t n = sizes[s];
			memset(a, 0, sizeof a);
			a[n] = 0xa5;
			check(tlsc_random(a, n) == 0 && a[n] == 0xa5, (snprintf(what, sizeof what,
			      "random: %u bytes, the guard after them untouched", (unsigned)n), what));
			/* written whole: the chance of 4 zero bytes in a row at the end is 2^-32 */
			for (zero = 0, i = n >= 4 ? n - 4 : 0; i < n; i++)
				zero += a[i] == 0;
			if (n >= 4)
				check(zero < 4, (snprintf(what, sizeof what, "random: %u bytes, written to the end",
							  (unsigned)n), what));
		}
	}
	{
		static const size_t pieces[] = { 1, 63, 64, 65, 4096 };
		static unsigned char d[8195];
		unsigned char want[32], got[32], exp[32];
		TLSC_SHA256 s;
		size_t i, p, at, wiped;
		char what[80];
		tlsc_sha256_begin(&s);
		tlsc_sha256_update(&s, "a", 1);
		tlsc_sha256_update(&s, "bc", 2);
		tlsc_sha256_end(&s, got);
		unhex("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", exp);
		check(memcmp(got, exp, 32) == 0, "sha256 in pieces: \"abc\" as \"a\" and \"bc\", FIPS 180-2's hash");
		for (wiped = 1, i = 0; i < sizeof s.w / sizeof s.w[0]; i++)
			wiped &= s.w[i] == 0;
		check(wiped, "sha256 in pieces: the state wiped at the end");
		tlsc_sha256_begin(&s);
		tlsc_sha256_end(&s, got);
		unhex("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", exp);
		check(memcmp(got, exp, 32) == 0, "sha256 in pieces: nothing fed, the empty message's hash");
		for (i = 0; i < sizeof d; i++)
			d[i] = (unsigned char)(i * 131 + (i >> 8));
		tlsc_sha256(d, sizeof d, 0, 0, 0, 0, want);
		for (p = 0; p < sizeof pieces / sizeof pieces[0]; p++) {
			tlsc_sha256_begin(&s);
			for (at = 0; at < sizeof d; at += pieces[p])
				tlsc_sha256_update(&s, d + at, sizeof d - at < pieces[p] ? sizeof d - at : pieces[p]);
			tlsc_sha256_end(&s, got);
			snprintf(what, sizeof what, "sha256 in pieces: %u bytes %u at a time, tlsc_sha256's hash",
				 (unsigned)sizeof d, (unsigned)pieces[p]);
			check(memcmp(got, want, 32) == 0, what);
		}
	}
	ige_tests();
	printf(failed ? "tlscrypto: %d failed\n" : "tlscrypto: all passed\n", failed);
	return failed != 0;
}

#ifdef TLSC_IGE030
/* the 68030 build: AES-GCM's tables are tls.c's (gcmfast.c's), here the
   test's; the assembly's calls counted on their way (ld's --wrap) */
#include <stdint.h>
uint32_t gcm_te[4][256];
static unsigned long ige_asm;
void __real_ige030_enc(const uint32_t *, unsigned, unsigned char *, unsigned char *, unsigned char *, unsigned long);
void __real_ige030_dec(const uint32_t *, unsigned, unsigned char *, unsigned char *, unsigned char *, unsigned long);

void __wrap_ige030_enc(const uint32_t *k, unsigned r, unsigned char *pa, unsigned char *pb, unsigned char *d,
		       unsigned long n)
{
	ige_asm++;
	__real_ige030_enc(k, r, pa, pb, d, n);
}

void __wrap_ige030_dec(const uint32_t *k, unsigned r, unsigned char *pa, unsigned char *pb, unsigned char *d,
		       unsigned long n)
{
	ige_asm++;
	__real_ige030_dec(k, r, pa, pb, d, n);
}
#endif

/* as mkige.py's fill(): x = x * 69069 + seed, its top byte */
static void fill(unsigned char *p, size_t n, unsigned seed)
{
	unsigned long x = seed;
	while (n--) {
		x = (x * 69069 + seed) & 0xffffffffUL;
		*p++ = (unsigned char)(x >> 24);
	}
}

static void tohex(const unsigned char *p, size_t n, char *out)
{
	while (n--) {
		sprintf(out, "%02x", *p++);
		out += 2;
	}
	*out = 0;
}

/* the C path as it was: BearSSL's aes_big through CBC with a zero iv, a
   block at a time */
static void ref_ige(const unsigned char key[32], const unsigned char iv[32], unsigned char *data, size_t n, int enc)
{
	br_aes_big_cbcenc_keys e;
	br_aes_big_cbcdec_keys d;
	unsigned char x[16], y[16], t[16], keep[16], zero[16];
	size_t i, j;
	memcpy(x, iv, 16);
	memcpy(y, iv + 16, 16);
	br_aes_big_cbcenc_init(&e, key, 32);
	br_aes_big_cbcdec_init(&d, key, 32);
	for (i = 0; i + 16 <= n; i += 16) {
		unsigned char *b = data + i;
		memcpy(keep, b, 16);
		memset(zero, 0, 16);
		for (j = 0; j < 16; j++)
			t[j] = b[j] ^ (enc ? x[j] : y[j]);
		if (enc)
			br_aes_big_cbcenc_run(&e, zero, t, 16);
		else
			br_aes_big_cbcdec_run(&d, zero, t, 16);
		for (j = 0; j < 16; j++)
			b[j] = t[j] ^ (enc ? y[j] : x[j]);
		memcpy(enc ? y : x, keep, 16);
		memcpy(enc ? x : y, b, 16);
	}
}

static void ige_tests(void)
{
	static unsigned char pt[65536 + 1], a[65536 + 1], b[65536 + 1];
	unsigned char key[32], iv[32], iv0[32], h[32];
	char hex[65], what[96];
	size_t v, calls = 0;
	for (v = 0; v < sizeof ige_vec / sizeof ige_vec[0]; v++) {
		size_t n = ige_vec[v].n, m = n < 32 ? n : 32;
		int enc;
		fill(key, 32, ige_vec[v].seed + 100);
		fill(iv, 32, ige_vec[v].seed + 200);
		memcpy(iv0, iv, 32);
		fill(pt, n, ige_vec[v].seed);
		for (enc = 1; enc >= 0; enc--) {
			memcpy(a, pt, n);
			a[n] = 0xa5;
			tlsc_aes_ige(key, iv, a, n, enc);
			calls++;
			tlsc_sha256(a, n, 0, 0, 0, 0, h);
			tohex(h, 32, hex);
			snprintf(what, sizeof what, "ige: key %u, %lu bytes %s, Python's", ige_vec[v].seed,
				 (unsigned long)n, enc ? "encrypted" : "decrypted");
			check(strcmp(hex, enc ? ige_vec[v].enc : ige_vec[v].dec) == 0 && a[n] == 0xa5 &&
			      memcmp(iv, iv0, 32) == 0, what);
			tohex(a, m, hex);
			check(strcmp(hex, enc ? ige_vec[v].enc32 : ige_vec[v].dec32) == 0, "ige: its first bytes too");
			memcpy(b, pt, n);
			ref_ige(key, iv, b, n, enc);
			snprintf(what, sizeof what, "ige: key %u, %lu bytes %s, the C path's", ige_vec[v].seed,
				 (unsigned long)n, enc ? "encrypted" : "decrypted");
			check(memcmp(a, b, n) == 0, what);
			tlsc_aes_ige(key, iv, a, n, !enc);
			calls++;
			check(memcmp(a, pt, n) == 0, "ige: and back");
		}
	}
	memcpy(a, pt, 48);
	tlsc_aes_ige(key, iv, a, 0, 1);
	calls++;
	check(memcmp(a, pt, 48) == 0, "ige: nothing at all: nothing changed");
	memcpy(a, pt, 48);
	memcpy(b, pt, 48);
	tlsc_aes_ige(key, iv, a, 40, 1);
	calls++;
	ref_ige(key, iv, b, 40, 1);
	check(memcmp(a, b, 48) == 0 && memcmp(a + 32, pt + 32, 16) == 0, "ige: 40 bytes: 2 blocks, the rest as it was");
#ifdef TLSC_IGE030
	snprintf(what, sizeof what, "ige: the 68030 assembly did each of the %lu calls (%lu)", (unsigned long)calls,
		 ige_asm);
	check(ige_asm == calls, what);
#else
	printf("     ige: the C path (%lu calls)\n", (unsigned long)calls);
#endif
}

/* tlsc_random_fast (TLS.OVL 1.32): before any tlsc_random call, so the model
   is seeded as the DRBG is, by the first call of either */
static void random_fast_tests(void)
{
	static const size_t sizes[] = { 0, 1, 64, 4096 };
	static unsigned char a[8192 + 1], b[8192 + 1];
	unsigned s0;
	size_t i, s;
	int k, same;
	char what[100];
	{
		unsigned char seed[48];
		tls_get_seed(seed);
		br_hmac_drbg_init(&sh, &br_sha256_vtable, seed, sizeof seed);
	}
	s0 = stirs;
	sh_random(b, 64);
	check(tlsc_random(a, 64) == 0 && stirs == s0 + 1 && memcmp(a, b, 64) == 0,
	      "random: the model's bytes from the same seed and jitter");
	s0 = stirs;
	sh_fast(b, 64);
	check(tlsc_random_fast(a, 64) == 0 && stirs == s0 + 1 && memcmp(a, b, 64) == 0,
	      "random_fast: its first call stirs, then the model's bytes (the same DRBG as tlsc_random)");
	for (same = 1, k = 2; k <= 16; k++) {
		sh_fast(b, 64);
		same &= tlsc_random_fast(a, 64) == 0 && memcmp(a, b, 64) == 0;
	}
	check(same && stirs == s0 + 1, "random_fast: calls 2 to 16 of 64 bytes: no stir, the model's bytes");
	sh_fast(b, 64);
	check(tlsc_random_fast(a, 64) == 0 && stirs == s0 + 2 && memcmp(a, b, 64) == 0,
	      "random_fast: the 17th call stirs (every 16th)");
	/* tlsc_random between: its stir, the fast count where it was */
	sh_random(b, 32);
	check(tlsc_random(a, 32) == 0 && stirs == s0 + 3 && memcmp(a, b, 32) == 0,
	      "random: still a stir every call, between fast ones, the model's bytes");
	/* 4 KB: 64 drawn since the 17th call's stir; 4032 more, then a byte */
	s0 = stirs;
	sh_fast(b, 4032);
	check(tlsc_random_fast(a, 4032) == 0 && stirs == s0 && memcmp(a, b, 4032) == 0,
	      "random_fast: 4096 bytes since the stir: none yet");
	sh_fast(b, 1);
	check(tlsc_random_fast(a, 1) == 0 && stirs == s0 + 1 && a[0] == b[0],
	      "random_fast: a byte past 4 KB: a stir first (call 3 of 16)");
	/* inside a call: 4095 left, 8192 asked: a stir after 4095, then 4097 */
	s0 = stirs;
	sh_fast(b, 8192);
	check(tlsc_random_fast(a, 8192) == 0 && stirs == s0 + 2 && memcmp(a, b, 8192) == 0,
	      "random_fast: 8192 bytes in one call: stirred at each 4 KB inside it, the model's bytes");
	/* sizes, the guard after them; n = 0 counts as a call */
	for (s = 0; s < sizeof sizes / sizeof sizes[0]; s++) {
		size_t n = sizes[s];
		unsigned zero;
		memset(a, 0, sizeof a);
		a[n] = 0xa5;
		sh_fast(b, n);
		check(tlsc_random_fast(a, n) == 0 && a[n] == 0xa5 && memcmp(a, b, n) == 0,
		      (snprintf(what, sizeof what, "random_fast: %u bytes, the model's, the guard after them untouched",
				(unsigned)n), what));
		for (zero = 0, i = n >= 4 ? n - 4 : 0; i < n; i++)
			zero += a[i] == 0;
		if (n >= 4)
			check(zero < 4, (snprintf(what, sizeof what, "random_fast: %u bytes, written to the end",
						  (unsigned)n), what));
	}
	check(tlsc_random_fast(a, 32) == 0 && tlsc_random_fast(b, 32) == 0 && memcmp(a, b, 32) != 0,
	      "random_fast: two calls differ");
}
