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

long nf_on = 1;
unsigned long pf_ms(void) { return tos_ms(); }
void conn_log(const char *who, const char *dir, const char *text, long n) { (void)who; (void)dir; (void)n; nf_debug(text); nf_debug("\n"); }

#define REC 16384
#define REPS 8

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

	say("TLB done");
	return 0;
}
