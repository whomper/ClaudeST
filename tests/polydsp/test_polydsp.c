/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * src/polydsp.c's Poly1305 on dsp/ec.a56 against chapol.c's own MAC: the
 * same tags for records of 0 to 17 KB, AADs of 0 to 40 bytes, keys at
 * random. On ec.a56's C model (tests/ec/model.c), and with -s on
 * ec.a56 itself in Hatari's DSP core (tests/ec/sim.c), which also counts
 * the DSP's cycles a block:
 *   make test; make sim (tests/ec's fetch-hatari.sh first)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../src/chapol.c"
#include "../../src/polydsp.h"
#include "../ec/model.h"
#include "ecdsp.h"

int ecdsp_failed;
#ifdef WITH_SIM
const ECDSP_PORT *sim_port(void);
extern unsigned long long sim_total;
#endif

static POLYDSP_IO io;
static unsigned long seed = 4242;
static unsigned rnd(void)
{
	seed = seed * 1103515245UL + 12345;
	return (unsigned)(seed >> 16) & 0x7fff;
}

static void ref_tag(const unsigned char *pkey, const unsigned char *aad, size_t al,
		    const unsigned char *d, size_t len, unsigned char *tag)
{
	uint32_t r[5], h[5];
	unsigned char foot[16];
	cp_r(pkey, r);
	memset(h, 0, sizeof(h));
	cp_put32(foot, (uint32_t)al);
	cp_put32(foot + 4, 0);
	cp_put32(foot + 8, (uint32_t)len);
	cp_put32(foot + 12, 0);
	cp_mac(h, r, aad, al);
	cp_mac(h, r, d, len);
	cp_blocks(h, r, foot, sizeof(foot));
	cp_finish(h, pkey, tag);
}

static void dsp_tag(const unsigned char *pkey, const unsigned char *aad, size_t al,
		    const unsigned char *d, size_t len, unsigned char *tag)
{
	unsigned char foot[16];
	cp_put32(foot, (uint32_t)al);
	cp_put32(foot + 4, 0);
	cp_put32(foot + 8, (uint32_t)len);
	cp_put32(foot + 12, 0);
	polydsp_key(&io, pkey);
	polydsp_blocks(&io, aad, al);
	polydsp_blocks(&io, d, len);
	polydsp_blocks(&io, foot, 16);
	polydsp_tag(&io, pkey, tag);
}

static int count = 300, fails, checks, pieces;
static void piece(void) { pieces++; }
static void tests(void *ctx)
{
	static unsigned char d[17500], aad[40], pkey[32], a[16], b[16];
	int t, i;
	(void)ctx;
	polydsp_config(&io);
	/* the ping's answer */
	io.put(polydsp_ping_cmd[0]);
	io.put(polydsp_ping_cmd[1]);
	for (i = 0; i < 6; i++)
		if ((io.get() & 0x7fffff) != polydsp_pong[i])
			fails++;
	checks++;
	{	/* RFC 8439 2.8.2's AEAD */
		static const char pt[] = "Ladies and Gentlemen of the class of '99: If I could offer you only one "
					 "tip for the future, sunscreen would be it.";
		static const unsigned char aa[12] = { 0x50, 0x51, 0x52, 0x53, 0xc0, 0xc1, 0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7 };
		static const unsigned char nv[12] = { 7, 0, 0, 0, 0x40, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47 };
		static const unsigned char want[16] = { 0x1a, 0xe1, 0x0b, 0x59, 0x4f, 0x09, 0xe2, 0x6a,
							0x7e, 0x90, 0x2e, 0xcb, 0xd0, 0x60, 0x06, 0x91 };
		unsigned char k[32], bb[sizeof(pt) - 1];
		for (i = 0; i < 32; i++)
			k[i] = (unsigned char)(0x80 + i);
		memcpy(bb, pt, sizeof(bb));
		checks++;
		if (!polydsp_record(&io, k, nv, bb, sizeof(bb), aa, sizeof(aa), b, 1, 0) || memcmp(b, want, 16)) {
			fails++;
			printf("FAIL RFC 8439 2.8.2\n");
		}
	}
	for (t = 0; t < count; t++) {
		size_t len = t < 40 ? (size_t)t : (size_t)(rnd() % 17500), al = rnd() % 41;
		for (i = 0; i < 32; i++)
			pkey[i] = t == 1 ? 0xff : (unsigned char)rnd();
		for (i = 0; i < (int)len; i++)
			d[i] = t == 2 ? 0xff : (unsigned char)rnd();
		for (i = 0; i < (int)al; i++)
			aad[i] = (unsigned char)rnd();
		ref_tag(pkey, aad, al, d, len, a);
		dsp_tag(pkey, aad, al, d, len, b);
		checks++;
		if (memcmp(a, b, 16) && fails++ < 10)
			printf("FAIL tag, record %d: %zu bytes, AAD %zu\n", t, len, al);
		/* a whole record, sealed and opened, against chapol_run */
		if (t % 3 == 0) {
			static unsigned char e1[17500], e2[17500];
			unsigned char key[32], iv[12];
			int enc = t % 2;
			for (i = 0; i < 32; i++)
				key[i] = (unsigned char)rnd();
			for (i = 0; i < 12; i++)
				iv[i] = (unsigned char)rnd();
			memcpy(e1, d, len);
			memcpy(e2, d, len);
			chapol_run(key, iv, e1, len, aad, al, a, br_chacha20_ct_run, enc);
			checks++;
			if ((!polydsp_record(&io, key, iv, e2, len, aad, al, b, enc, piece) ||
			     memcmp(e1, e2, len) || memcmp(a, b, 16)) && fails++ < 10)
				printf("FAIL record %d (%s): %zu bytes, AAD %zu\n", t, enc ? "seal" : "open", len, al);
		}
	}
}

#ifdef WITH_SIM
static void sim_put(unsigned long w) { sim_port()->put(w); }
static unsigned long sim_get(void) { return sim_port()->get(); }
#endif

int main(int argc, char **argv)
{
	int sim = argc > 1 && !strcmp(argv[1], "-s");
	if (argc > 1 + sim)
		count = atoi(argv[1 + sim]);
	io.put = model_put;
	io.get = model_get;
	if (!sim) {
		model_reset();
		tests(0);
	}
#ifdef WITH_SIM
	else {
		unsigned long long t0;
		static unsigned char blk[16 * 64];
		io.put = sim_put;
		io.get = sim_get;
		sim_port()->run(tests, 0);
		/* the DSP's cycles for 64 blocks (1 KB), after the key */
		polydsp_key(&io, blk);
		t0 = sim_total;
		polydsp_blocks(&io, blk, sizeof(blk));
		polydsp_tag(&io, blk, blk);
		printf("DSP: %llu cycles for 1 KB, %.1f a byte, %.2f us a byte at 32 MHz\n",
		       sim_total - t0, (sim_total - t0) / 1024.0, (sim_total - t0) / 1024.0 / 32.0);
	}
#endif
	printf("%s: %d of %d checks%s\n", fails ? "FAIL" : "ok", checks - fails, checks, sim ? " (ec.a56 on Hatari's DSP core)" : " (the model)");
	return fails != 0;
}
