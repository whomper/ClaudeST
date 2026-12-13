/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * CRCA.PRG and CRCB.PRG: src/crc32.c's crc32_update timed for bench.py,
 * built from this tree's crc32.c (after) and another's (before: make
 * BEFORE=...). 256 KB, as 8 runs over a 32 KB buffer from an even address
 * and 8 from an odd one, each 3 times, on the 200 Hz clock, and the CRC
 * after. Lines go to the emulator's console as "CRB ...", the last
 * "CRB done".
 */
#include <stdio.h>
#include "tos.h"
#include "crc32.h"

long nf_on = 1;		/* a test program: NatFeats always (nf.S's is 0) */

static unsigned char buf[32768 + 2];
static char line[120];

static void say(const char *s)
{
	nf_debug(s);
	nf_debug("\n");
}

static unsigned long run(int odd, unsigned long *crc)
{
	unsigned long t0 = tos_ms();
	int k;
	unsigned long c = 0;
	for (k = 0; k < 8; k++)
		c = crc32_update(c, buf + odd, 32768);
	*crc = c;
	return tos_ms() - t0;
}

int main(void)
{
	long i;
	unsigned long s = 2463534242UL;
	for (i = 0; i < (long)sizeof(buf); i++) {
		s ^= s << 13;
		s ^= s >> 17;
		s ^= s << 5;
		buf[i] = (unsigned char)s;
	}
	snprintf(line, sizeof(line), "CRB %s", CRB_NAME);
	say(line);
	for (i = 0; i < 2; i++) {
		unsigned long t[3], c = 0;
		int k;
		for (k = 0; k < 3; k++)
			t[k] = run((int)i, &c);
		snprintf(line, sizeof(line), "CRB %s 262144 bytes: %lu %lu %lu ms, crc %08lx", i ? "odd" : "even", t[0],
			 t[1], t[2], c);
		say(line);
	}
	say("CRB done");
	return 0;
}
