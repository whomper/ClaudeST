/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * polydsp.h - a TLS record's Poly1305 on the DSP56001, with dsp/ec.a56's
 * arithmetic modulo a prime (p = 2^130 - 5, six 23-bit digits): the
 * command words for it, and the tag from its answer. The 68030 runs
 * ChaCha20 meanwhile (atari/dsppoly.c); tests/polydsp checks it against
 * chapol.c's own MAC, on ec.a56's C model and on Hatari's DSP core.
 */
#ifndef POLYDSP_H
#define POLYDSP_H

/* how words reach ec.a56: the Falcon's host port, or a model */
typedef struct {
	void (*put)(unsigned long w);
	unsigned long (*get)(void);
	/* n words at once, or 0 for put a word at a time (a block's nine
	   in one call: a call a word cost the 68030 a fifth of the run) */
	void (*putn)(const unsigned long *w, int n);
} POLYDSP_IO;

#define POLYDSP_BLOCK_WORDS 9		/* words sent for each 16 bytes */

/* once after ec.a56 is loaded: N, p, R^2 mod p and the check value */
void polydsp_config(const POLYDSP_IO *io);
/* a record's key: r from the one-time key's first half; h = 0 */
void polydsp_key(const POLYDSP_IO *io, const unsigned char *pkey);
/* 16-byte blocks of data into the MAC, the last one padded with zeros
   (the AEAD's padding: every block has the 2^128 bit) */
void polydsp_blocks(const POLYDSP_IO *io, const unsigned char *d, unsigned long len);
/* the tag: h, sent back fully reduced, plus s (pkey's second half) */
void polydsp_tag(const POLYDSP_IO *io, const unsigned char *pkey, unsigned char *tag);
/* the caller's ping: two command words (MUL of the check value by R^2,
   then OUT of it) and the six digits that come back, check * 2^138 mod
   p. Only ec.a56 configured for p = 2^130 - 5 with our R^2 and check
   value answers them: dspec.c, dsprsa.c or another program's TLS.OVL
   load the DSP too, and its memory outlives a reset */
extern const unsigned long polydsp_ping_cmd[2];
extern const unsigned long polydsp_pong[6];

/* a whole record sealed or opened: ChaCha20 here (BearSSL's
   br_chacha20_ct_run, 64 bytes a call), Poly1305 sent to the DSP 64
   bytes at a time between them, each MUL there running while the 68030
   makes the next block's digits. key, iv, data, len, aad, aad_len and tag as
   br_poly1305_run's; piece() between 2 KB pieces (0: none). 1 when done;
   0 when the DSP stopped answering (polydsp_failed), the data as it was */
int polydsp_record(const POLYDSP_IO *io, const void *key, const void *iv, void *data, unsigned long len,
		   const void *aad, unsigned long aad_len, void *tag, int encrypt, void (*piece)(void));
/* set by io's put or get when the DSP stops answering; they then do
   nothing */
extern int polydsp_failed;

#endif
