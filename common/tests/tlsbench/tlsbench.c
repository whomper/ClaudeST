/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * TLSBENCH.PRG: a TLS record's work on the CPU, as TLS.OVL does it on a
 * 68030 (BearSSL built as TLS.OVL builds it), timed for run.py. A record
 * of 16 KB, each step 8 times on the 200 Hz clock:
 *   chacha  ChaCha20 over the record (the build's br_chacha20_run)
 *   poly    Poly1305 over it (chapol.c's MAC, src/chapol.c)
 *   chapol  a whole record opened: ChaCha20-Poly1305, as tls.c does
 *   dsp     the same with the MAC on the DSP (atari/dsppoly.c), where
 *           there is one: its sum must be chapol's
 *   locked  the same with the DSP held by another program: the 68030's
 *           own run, chapol's sum again
 *   lock1k  the same in records of 1 KB, 16 times as many
 *   cpu1k   those records with no DSP asked for: what lock1k's asking costs
 *   ctr     AES-128 in counter mode (br_aes_big_ctr, tls.c's)
 *   ghash   GHASH over the record (br_ghash_ctmul, TLS.OVL 1.21's)
 *   gctr    AES-128 in counter mode as TLS.OVL 1.22 does it (src/gcmfast.c:
 *           T-tables, atari/gcm030.S): ctr's sum
 *   gghash  GHASH as 1.22 does it (gcmfast.c's 8-bit tables): ghash's sum
 *   gcm     a whole AES-128-GCM record opened as 1.22 does it (BearSSL's
 *           ssl_rec_gcm.c's steps with gcmfast.c's parts)
 *   igec    AES-256-IGE encryption as TLS.OVL 1.28 did it (src/tlscrypto.c's
 *           C: BearSSL's aes_big a block at a time), EChat's MTProto
 *   igedc   its decryption, the record back as fill() made it
 *   ige     IGE encryption with tlscrypto.c's T-tables in 68030 assembly
 *           (atari/ige030.S): igec's sum
 *   iged    its decryption: igedc's sum
 *   rand64  tlsc_random (TLS.OVL 1.28) for 64 bytes, RCALLS calls: a stir
 *           of fresh jitter at every call (pf_entropy here a program's:
 *           the clock, XBIOS Random(), a count, through SHA-256)
 *   rfast64 tlsc_random_fast (1.32) for 64 bytes, RCALLS calls: the same
 *           DRBG stirred every 16 calls; their lines "TLB call ...", the
 *           time a call
 * and a sum of the bytes and the tag, which must not change with the
 * code. Lines go to the emulator's console as "TLB ...", the last
 * "TLB done".
 */
#include <stdio.h>
#include <string.h>
#include "tos.h"
#include "plat.h"
#include "bearssl.h"
#include "../../src/chapol.c"
#include "dsppoly.h"
#include "../../src/gcmfast.c"
#include "tlscrypto.h"

int (*tls_rsa_accel)(unsigned char *x, size_t xlen, const unsigned char *n, size_t nlen, const unsigned char *e,
		     size_t elen);
static void ige_c(const unsigned char key[32], const unsigned char iv[32], unsigned char *data, size_t n,
		  int encrypt);

long nf_on = 1;
unsigned long pf_ms(void) { return tos_ms(); }
void conn_log(const char *who, const char *dir, const char *text, long n) { (void)who; (void)dir; (void)n; nf_debug(text); nf_debug("\n"); }

#define REC 16384
#define REPS 8
#define RCALLS 256

/* tlsc_random's seed and jitter, which TLS.OVL takes from tls.c and the
   program: a fixed seed (taken once, before the timing), and the jitter as
   a program gives it (EPDF's pftime_tos.c's way) */
void tls_get_seed(unsigned char out[48])
{
	int i;
	for (i = 0; i < 48; i++)
		out[i] = (unsigned char)(i * 7 + 1);
}

void pf_entropy(unsigned char *buf, int n)
{
	static unsigned long count, pool[8];
	br_sha256_context hc;
	unsigned char o[32];
	unsigned long mix[4];
	while (n > 0) {
		mix[0] = tos_ms();
		mix[1] = (unsigned long)trap14_w(17);	/* Random() */
		mix[2] = ++count;
		mix[3] = (unsigned long)&mix;
		br_sha256_init(&hc);
		br_sha256_update(&hc, pool, sizeof(pool));
		br_sha256_update(&hc, mix, sizeof(mix));
		br_sha256_out(&hc, o);
		memcpy(pool, o, sizeof(pool));
		memcpy(buf, o, n < 16 ? (size_t)n : 16);
		buf += 16;
		n -= 16;
	}
}

static unsigned char buf[REC], key[32], iv[12], aad[13], tag[16], h[16], y[16];
static char line[160];

static void say(const char *s)
{
	nf_debug(s);
	nf_debug("\n");
}

static unsigned long sum(const unsigned char *p, long n)
{
	unsigned long s = 0;
	while (n--)
		s = s * 31 + *p++;
	return s;
}

static void fill(void)
{
	long i;
	for (i = 0; i < REC; i++)
		buf[i] = (unsigned char)(i * 7 + (i >> 8));
}

/* ms for calls: run.py gives the time and cycles a call */
static void report_calls(const char *what, unsigned long calls, unsigned long ms, unsigned long s)
{
	snprintf(line, sizeof(line), "TLB call %s %lu calls %lu ms sum %08lx", what, calls, ms, s);
	say(line);
}

static void report(const char *what, unsigned long ms, unsigned long s)
{
	/* ms for REPS records of 16 KB: KB/s = REPS * 16 * 1000 / ms */
	snprintf(line, sizeof(line), "TLB %s %lu ms %lu KB/s sum %08lx", what, ms,
		 ms ? (unsigned long)REPS * 16000UL / ms : 0, s);
	say(line);
}

int main(void)
{
	unsigned long t;
	int i;
	br_chacha20_run cc = br_chacha20_ct_run;
	br_aes_big_ctr_keys ak;
	uint32_t r[5], hh[5];
	for (i = 0; i < 32; i++)
		key[i] = (unsigned char)(i * 13 + 1);
	for (i = 0; i < 12; i++)
		iv[i] = (unsigned char)(i * 5 + 3);
	for (i = 0; i < 13; i++)
		aad[i] = (unsigned char)i;
	say("TLB start");

	fill();
	t = pf_ms();
	for (i = 0; i < REPS; i++)
		cc(key, iv, 1, buf, REC);
	report("chacha", pf_ms() - t, sum(buf, REC));

	fill();
	cp_r(key, r);
	memset(hh, 0, sizeof(hh));
	t = pf_ms();
	for (i = 0; i < REPS; i++)
		cp_blocks(hh, r, buf, REC);
	report("poly", pf_ms() - t, hh[0] ^ hh[1] ^ hh[2] ^ hh[3] ^ hh[4]);

	fill();
	t = pf_ms();
	for (i = 0; i < REPS; i++)
		chapol_run(key, iv, buf, REC, aad, sizeof(aad), tag, cc, 0);
	report("chapol", pf_ms() - t, sum(buf, REC) ^ sum(tag, 16));

	if (dsppoly_present()) {
		fill();
		tls_chapol_accel = dsppoly_accel;
		t = pf_ms();
		for (i = 0; i < REPS; i++)
			chapol_run(key, iv, buf, REC, aad, sizeof(aad), tag, cc, 0);
		report("dsp", pf_ms() - t, sum(buf, REC) ^ sum(tag, 16));
		snprintf(line, sizeof(line), "TLB note %lu of %d records on the DSP, %lu loads", dsppoly_records, REPS,
			 dsppoly_loads);
		say(line);
		/* another program holding the DSP: the 68030's run, the same sums */
		fill();
		(void)trap14_w(104);		/* Dsp_Lock: TOS answers 0, then a word of -1 */
		t = pf_ms();
		for (i = 0; i < REPS; i++)
			chapol_run(key, iv, buf, REC, aad, sizeof(aad), tag, cc, 0);
		report("locked", pf_ms() - t, sum(buf, REC) ^ sum(tag, 16));
		/* records of 1 KB, 16 times as many: what each one costs beside
		   its bytes (TLS.OVL 1.19 asked for the DSP at every record) */
		fill();
		t = pf_ms();
		for (i = 0; i < REPS * 16; i++)
			chapol_run(key, iv, buf + (i & 15) * 1024, 1024, aad, sizeof(aad), tag, cc, 0);
		report("lock1k", pf_ms() - t, sum(buf, REC) ^ sum(tag, 16));
		/* and with no DSP asked for at all (TLS.OVL 1.18's way when held) */
		tls_chapol_accel = 0;
		fill();
		t = pf_ms();
		for (i = 0; i < REPS * 16; i++)
			chapol_run(key, iv, buf + (i & 15) * 1024, 1024, aad, sizeof(aad), tag, cc, 0);
		report("cpu1k", pf_ms() - t, sum(buf, REC) ^ sum(tag, 16));
		(void)trap14_w(105);		/* Dsp_Unlock */
		snprintf(line, sizeof(line), "TLB note locked: %lu of %d records on the DSP", dsppoly_records - REPS,
			 REPS);
		say(line);
		tls_chapol_accel = 0;
	}

	fill();
	br_aes_big_ctr_init(&ak, key, 16);
	t = pf_ms();
	for (i = 0; i < REPS; i++)
		br_aes_big_ctr_run(&ak, iv, 1, buf, REC);
	report("ctr", pf_ms() - t, sum(buf, REC));

	fill();
	memcpy(h, key, 16);
	memset(y, 0, 16);
	t = pf_ms();
	for (i = 0; i < REPS; i++)
		br_ghash_ctmul(y, h, buf, REC);
	report("ghash", pf_ms() - t, sum(y, 16));

	fill();
	{
		const br_block_ctr_class *gk[1 + sizeof(br_aes_big_ctr_keys) / sizeof(void *)];
		unsigned char hd[13], ft[16], tg[16];
		gcm_ctr_vtable.init((const br_block_ctr_class **)gk, key, 16);
		t = pf_ms();
		for (i = 0; i < REPS; i++)
			gk[0]->run((const br_block_ctr_class *const *)gk, iv, 1, buf, REC);
		report("gctr", pf_ms() - t, sum(buf, REC));

		fill();
		memset(y, 0, 16);
		t = pf_ms();
		for (i = 0; i < REPS; i++)
			gcm_ghash(y, h, buf, REC);
		report("gghash", pf_ms() - t, sum(y, 16));

		fill();
		memset(hd, 1, sizeof(hd));
		memset(ft, 2, sizeof(ft));
		t = pf_ms();
		for (i = 0; i < REPS; i++) {
			memset(tg, 0, 16);
			gcm_ghash(tg, h, hd, sizeof(hd));
			gcm_ghash(tg, h, buf, REC);
			gcm_ghash(tg, h, ft, sizeof(ft));
			gk[0]->run((const br_block_ctr_class *const *)gk, iv, 2, buf, REC);
			gk[0]->run((const br_block_ctr_class *const *)gk, iv, 1, tg, 16);
		}
		report("gcm", pf_ms() - t, sum(buf, REC) ^ sum(tg, 16));
	}

	{
		unsigned char ivg[32];
		for (i = 0; i < 32; i++)
			ivg[i] = (unsigned char)(i * 11 + 7);
		fill();
		t = pf_ms();
		for (i = 0; i < REPS; i++)
			ige_c(key, ivg, buf, REC, 1);
		report("igec", pf_ms() - t, sum(buf, REC));
		t = pf_ms();
		for (i = 0; i < REPS; i++)
			ige_c(key, ivg, buf, REC, 0);
		report("igedc", pf_ms() - t, sum(buf, REC));
		fill();
		t = pf_ms();
		for (i = 0; i < REPS; i++)
			tlsc_aes_ige(key, ivg, buf, REC, 1);
		report("ige", pf_ms() - t, sum(buf, REC));
		t = pf_ms();
		for (i = 0; i < REPS; i++)
			tlsc_aes_ige(key, ivg, buf, REC, 0);
		report("iged", pf_ms() - t, sum(buf, REC));
	}

	{
		/* scratch (not committed): TLS.OVL 1.31's SHA-256 in pieces */
		TLSC_SHA256 st;
		unsigned char hsh[32];
		long k;
		fill();
		t = pf_ms();
		tlsc_sha256_begin(&st);
		for (i = 0; i < REPS; i++)
			tlsc_sha256_update(&st, buf, REC);
		tlsc_sha256_end(&st, hsh);
		report("sha16k", pf_ms() - t, sum(hsh, 32));
		t = pf_ms();
		tlsc_sha256_begin(&st);
		for (i = 0; i < REPS; i++)
			for (k = 0; k < REC; k += 1024)
				tlsc_sha256_update(&st, buf + k, 1024);
		tlsc_sha256_end(&st, hsh);
		report("sha1k", pf_ms() - t, sum(hsh, 32));
		t = pf_ms();
		tlsc_sha256_begin(&st);
		for (i = 0; i < REPS; i++)
			for (k = 0; k < REC; k += 64)
				tlsc_sha256_update(&st, buf + k, 64);
		tlsc_sha256_end(&st, hsh);
		report("sha64", pf_ms() - t, sum(hsh, 32));
		t = pf_ms();
		tlsc_sha256(buf, REC, buf, REC, buf, REC, hsh);
		tlsc_sha256(buf, REC, buf, REC, buf, REC, hsh);
		tlsc_sha256(buf, REC, buf, REC, 0, 0, hsh);
		report("sha1sh", pf_ms() - t, sum(hsh, 32));
	}
	{
		/* TLS.OVL 1.32: tlsc_random against tlsc_random_fast, 64 bytes a
		   call (the DRBG seeded by a first call, not timed) */
		unsigned char r64[64];
		unsigned long rs = 0;
		(void)tlsc_random(r64, 64);
		t = pf_ms();
		for (i = 0; i < RCALLS; i++) {
			tlsc_random(r64, 64);
			rs += r64[0];
		}
		report_calls("rand64", RCALLS, pf_ms() - t, rs);
		rs = 0;
		t = pf_ms();
		for (i = 0; i < RCALLS; i++) {
			tlsc_random_fast(r64, 64);
			rs += r64[0];
		}
		report_calls("rfast64", RCALLS, pf_ms() - t, rs);
	}
	say("TLB done");
	return 0;
}

/* tlscrypto.c's C path as TLS.OVL 1.28 had it */
static void ige_c(const unsigned char key[32], const unsigned char iv[32], unsigned char *data, size_t n,
		  int encrypt)
{
	union {
		br_aes_big_cbcenc_keys e;
		br_aes_big_cbcdec_keys d;
	} k;
	unsigned char x[16], y[16], t[16], keep[16], zero[16];
	size_t i, j;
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
}
