/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * qemu_crc32.c - src/crc32.c as the Atari builds it (-m68000, -m68030, the
 * ColdFire's -mcpu=5475) run under qemu-m68k with that CPU, against a CRC
 * worked out a bit at a time here: lengths 0 to 3 at each alignment, random
 * lengths and places, runs past the 68000 loops' passes (65536 bytes, and
 * 65536 four-byte passes) at each alignment, no room for the four-byte
 * tables, a CRC carried on across calls, and zlib's check value. A Linux
 * program with no C library: its own _start, write and exit by trap #0.
 */
#include "crc32.h"

/* crc32.c's malloc, for its tables (no C library here): from a static store, or none when nomem is set */
static unsigned char store[4096];
static long used;
static int nomem;

void *malloc(unsigned long n);
void *malloc(unsigned long n)
{
	void *p;
	if (nomem || used + (long)n > (long)sizeof(store))
		return 0;
	p = store + used;
	used += (long)((n + 3) & ~3UL);
	return p;
}

static long sys3(long nr, long a, long b, long c)
{
	register long d0 __asm__("d0") = nr;
	register long d1 __asm__("d1") = a;
	register long d2 __asm__("d2") = b;
	register long d3 __asm__("d3") = c;
	__asm__ volatile("trap #0" : "+d"(d0) : "d"(d1), "d"(d2), "d"(d3) : "memory");
	return d0;
}

static void say(const char *s)
{
	long n = 0;
	while (s[n])
		n++;
	sys3(4, 1, (long)s, n);
}

/* xorshift: no multiply or divide, so no libgcc routine (the toolchain's is 68020 code) */
static unsigned long seed = 2463534242UL;

static unsigned long rnd(void)
{
	seed ^= seed << 13;
	seed ^= seed >> 17;
	seed ^= seed << 5;
	return seed;
}

static unsigned long slow(unsigned long crc, const unsigned char *p, long n)
{
	unsigned long c = crc ^ 0xFFFFFFFFUL;
	int k;
	while (n-- > 0) {
		c ^= *p++;
		for (k = 0; k < 8; k++)
			c = (c >> 1) ^ (0xEDB88320UL & (0UL - (c & 1)));
	}
	return c ^ 0xFFFFFFFFUL;
}

static unsigned char buf[270000 + 8];

int main(void)
{
	long i, bad = 0;
	for (i = 0; i < (long)sizeof(buf); i++)
		buf[i] = (unsigned char)rnd();
	/* no room for the tables: a byte a pass, the same CRC (and the tables made later, when there is) */
	nomem = 1;
	bad += crc32_update(0, buf + 1, 4097) != slow(0, buf + 1, 4097);
	nomem = 0;
	/* 0 to 3 bytes at each of 4 alignments */
	for (i = 0; i < 16; i++) {
		long off = i & 3, n = i >> 2;
		bad += crc32_update(0, buf + off, n) != slow(0, buf + off, n);
	}
	/* 12 to 20 bytes at each of 4 alignments: about where four bytes a pass begins */
	for (i = 0; i < 36; i++) {
		long off = i & 3, n = 12 + (i >> 2);
		bad += crc32_update(0, buf + off, n) != slow(0, buf + off, n);
	}
	/* random lengths and places */
	for (i = 0; i < 300; i++) {
		long off = (long)(rnd() & 7), n = (long)(rnd() & 4095);
		bad += crc32_update(0, buf + off, n) != slow(0, buf + off, n);
	}
	/* past one pass of the 68000 loop (65536), from an odd address; and past one of the four-byte loop (65536
	   passes, 262144 bytes), from each alignment */
	bad += crc32_update(0, buf + 1, 70000) != slow(0, buf + 1, 70000);
	for (i = 0; i < 4; i++)
		bad += crc32_update(0, buf + i, 262144 + 7) != slow(0, buf + i, 262144 + 7);
	/* carried on: two calls as one */
	bad += crc32_update(crc32_update(0, buf, 777), buf + 777, 1234) != slow(0, buf, 777 + 1234);
	/* zlib's check value */
	bad += crc32_update(0, "123456789", 9) != 0xCBF43926UL;
	say(bad ? "FAIL crc32 differs from the bit-by-bit CRC\n" : "ok   crc32 as worked out a bit at a time\n");
	return bad != 0;
}

void _start(void)
{
	sys3(1, main(), 0, 0);
	for (;;)
		;
}
