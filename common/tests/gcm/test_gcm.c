/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * src/gcmfast.c against BearSSL's br_aes_big_ctr and br_ghash_ctmul:
 * random keys (AES-128 and -256), counters, lengths and pieces; the
 * same bytes, the same GHASH, the same next counter; and the turns
 * between pieces come, the key's tables made again when a turn ran
 * another key's GHASH.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bearssl.h"
#include "../../src/gcmfast.c"

static unsigned long seed = 12345;
static unsigned rnd(void)
{
	seed = seed * 1103515245UL + 12345UL;
	return (unsigned)(seed >> 16) & 0xffff;
}
static void fill(unsigned char *p, size_t n)
{
	while (n--)
		*p++ = (unsigned char)rnd();
}

static int turns, other;
static unsigned char other_h[16];
static void turn(void)
{
	turns++;
	if (other) {	/* another connection's GHASH in the turn */
		unsigned char y[16] = {0}, d[32];
		memset(d, 0x5a, sizeof(d));
		gcm_ghash(y, other_h, d, sizeof(d));
	}
}

#define MAX 17000
static unsigned char a[MAX], b[MAX];

int main(void)
{
	int it, bad = 0;
	for (it = 0; it < 3000; it++) {
		unsigned char key[32], iv[12], h[16], ya[16], yb[16];
		size_t klen = (it & 1) ? 32 : 16, len;
		uint32_t cc, ra, rb;
		br_aes_big_ctr_keys ka;
		const br_block_ctr_class *kb[1 + sizeof(br_aes_big_ctr_keys) / sizeof(void *)];
		fill(key, sizeof(key));
		fill(iv, sizeof(iv));
		fill(h, sizeof(h));
		fill(other_h, sizeof(other_h));
		len = it < 100 ? (size_t)it : (it % 7 == 0 ? 16384 + (rnd() % 17) : rnd() % 5000);
		cc = (it % 11 == 0) ? 0xfffffff0u + (rnd() & 15) : rnd();
		other = it & 2;
		fill(a, len);
		memcpy(b, a, len);
		br_aes_big_ctr_init(&ka, key, klen);
		ra = br_aes_big_ctr_run(&ka, iv, cc, a, len);
		gcm_turn = turn;
		gcm_ctr_vtable.init((const br_block_ctr_class **)kb, key, klen);
		rb = ((const br_block_ctr_class *)kb[0])->run((const br_block_ctr_class *const *)kb, iv, cc, b, len);
		if (ra != rb || memcmp(a, b, len)) {
			printf("ctr differs: case %d, key %d, len %lu\n", it, (int)klen, (unsigned long)len);
			bad++;
		}
		fill(ya, 16);
		memcpy(yb, ya, 16);
		br_ghash_ctmul(ya, h, a, len);
		gcm_ghash(yb, h, a, len);
		if (memcmp(ya, yb, 16)) {
			printf("ghash differs: case %d, len %lu\n", it, (unsigned long)len);
			bad++;
		}
		if (bad > 10)
			break;
	}
	printf("gcm: %s (%d turns)\n", bad ? "FAILED" : "the same as BearSSL's", turns);
	return bad != 0 || turns == 0;
}
