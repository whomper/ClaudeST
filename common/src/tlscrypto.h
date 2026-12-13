/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * tlscrypto.h - the cryptography under TLS, offered on its own (TLS.OVL 1.26):
 * hashes, AES-256-IGE, a modular exponentiation (the DSP's where it is free
 * and trusted, else the 68030's), and PBKDF2-HMAC-SHA512 in steps. EChat's
 * Direct connection (MTProto 2.0) is the first user.
 *
 * In a program these go through TLS.OVL (atari/tls_ovl.c: tlsc_* answer -1
 * or do nothing with an older TLS.OVL, tlsc_have() says which); on the
 * build machine src/tlscrypto.c is linked as it is, as src/tls.c is.
 */
#ifndef TLSCRYPTO_H
#define TLSCRYPTO_H
#include <stddef.h>

/* 1 when these calls are there (a TLS.OVL of 1.26 or later loaded) */
int tlsc_have(void);

void tlsc_sha1(const void *a, size_t alen, const void *b, size_t blen, unsigned char out[20]);
/* up to three pieces in a row; b and c may be NULL */
void tlsc_sha256(const void *a, size_t alen, const void *b, size_t blen, const void *c, size_t clen,
		 unsigned char out[32]);
void tlsc_sha512(const void *d, size_t n, unsigned char out[64]);
/* AES-256 in IGE mode over n bytes (a multiple of 16), in place */
void tlsc_aes_ige(const unsigned char key[32], const unsigned char iv[32], unsigned char *data, size_t n,
		  int encrypt);
/* out = x^e mod m (big-endian; out and x mlen bytes, x < m, m odd, mlen <= 512);
   0 on success. The DSP where it is free and trusted, else the 68030.
   Not constant-time: e may be secret (a DH exponent), and its timing could
   be seen only by a program on the same Atari */
int tlsc_modexp(unsigned char *out, const unsigned char *x, const unsigned char *e, size_t elen,
		const unsigned char *m, size_t mlen);
/* what did the last tlsc_modexp: "DSP", "68030", "C" */
const char *tlsc_modexp_by(void);

/* PBKDF2-HMAC-SHA512 as a job (Telegram's 2FA: 100,000 iterations, minutes
   on a 68030): begin, then step until it answers 0, a GEM turn between
   steps; then the 64-byte key. The state is the caller's memory. */
typedef struct {
	unsigned long w[200];		/* opaque: tlscrypto.c's, checked by size there */
} TLSC_PBKDF2;
void tlsc_pbkdf2_begin(TLSC_PBKDF2 *j, const void *pass, size_t plen, const void *salt, size_t slen,
		       unsigned long iterations);
/* up to `iterations` more; answers how many are left */
unsigned long tlsc_pbkdf2_step(TLSC_PBKDF2 *j, unsigned long iterations);
void tlsc_pbkdf2_end(TLSC_PBKDF2 *j, unsigned char out[64]);

/* ChaCha20-Poly1305 (RFC 8439) over n bytes in place, aad authenticated
   but not encrypted (TLS.OVL 1.27; EWeb's saved passwords first). Sealing
   writes the 16-byte tag; opening checks it: 0, or -1 when it isn't the
   data's (the data then all zeros) and where TLS.OVL is older than 1.27 */
int tlsc_aead(const unsigned char key[32], const unsigned char nonce[12], const void *aad, size_t alen,
	      unsigned char *data, size_t n, unsigned char tag[16], int seal);

/* n cryptographic random bytes into out (TLS.OVL 1.28; EChat's MTProto
   first): BearSSL's HMAC-DRBG over SHA-256, seeded once as TLS's own
   randomness is (timer jitter and the seed file) and stirred with fresh
   jitter at every call. 0, or -1 where TLS.OVL is older than 1.28 (nothing
   written) */
int tlsc_random(void *out, size_t n);

/* SHA-256 in pieces (TLS.OVL 1.31; EChat's MTProto first, a received
   packet's plaintext hashed a slice a GEM turn): begin, update with as many
   pieces as come, then end for the 32 bytes; the same hash as tlsc_sha256 of
   them all at once. The state is the caller's memory, as TLSC_PBKDF2's, and
   end wipes it. Where TLS.OVL is older than 1.31 these do nothing but give
   zeros, as the other hashes do with one older than 1.26 */
typedef struct {
	unsigned long w[32];		/* opaque: tlscrypto.c's, checked by size there */
} TLSC_SHA256;
void tlsc_sha256_begin(TLSC_SHA256 *s);
void tlsc_sha256_update(TLSC_SHA256 *s, const void *d, size_t n);
void tlsc_sha256_end(TLSC_SHA256 *s, unsigned char out[32]);

/* n cryptographic random bytes into out, faster for many small requests
   (TLS.OVL 1.32; EChat's MTProto first): tlsc_random's DRBG, the same
   instance, without the fresh jitter at every call. It is stirred in as
   tlsc_random stirs every 16th call (the first included) and at least every
   4 KB drawn, inside a call too; tlscrypto.c decides when, not the caller.
   Where a call must have fresh jitter, call tlsc_random. 0, or -1 where
   TLS.OVL is older than 1.32 (nothing written) */
int tlsc_random_fast(void *out, size_t n);

#endif
