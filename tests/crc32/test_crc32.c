/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * test_crc32.c - src/crc32.c against zlib's crc32: the check value, empty
 * input, every byte value, random lengths, and pieces of any size going on
 * from the value before (a file read a piece at a time).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
#include "crc32.h"

static int fails;

static void check(int ok, const char *what)
{
	printf("%s %s\n", ok ? "ok  " : "FAIL", what);
	fails += !ok;
}

int main(void)
{
	static unsigned char buf[200000];
	unsigned long c;
	long i, n, at, bad = 0;
	check(crc32_update(0, "123456789", 9) == 0xCBF43926UL, "the check value of \"123456789\"");
	check(crc32_update(0, "", 0) == 0, "nothing: 0");
	for (i = 0; i < 256; i++)
		buf[i] = (unsigned char)i;
	check(crc32_update(0, buf, 256) == crc32(0, buf, 256), "every byte value, as zlib");
	srand(8122026);
	for (i = 0; i < (long)sizeof(buf); i++)
		buf[i] = (unsigned char)rand();
	for (i = 0; i < 200; i++) {
		n = rand() % (long)sizeof(buf);
		bad += crc32_update(0, buf, n) != crc32(0, buf, (uInt)n);
	}
	check(!bad, "200 random lengths, as zlib");
	for (bad = 0, i = 0; i < 50; i++) {
		c = 0;
		for (at = 0; at < (long)sizeof(buf); at += n) {
			n = 1 + rand() % 40000;
			if (at + n > (long)sizeof(buf))
				n = sizeof(buf) - at;
			c = crc32_update(c, buf + at, n);
		}
		bad += c != crc32(0, buf, sizeof(buf));
	}
	check(!bad, "in pieces of any size, going on from the value before");
	printf(fails ? "%d failed\n" : "all passed\n", fails);
	return fails != 0;
}
