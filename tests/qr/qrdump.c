/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * qrdump.c - src/qr.c's codes written out for test_qr.py to check: every
 * length from 0 to QR_MAX_LEN of pseudo-random bytes, sign-in tokens as
 * EChat would show them, and the lengths refused. The same program here
 * and as 68000 code under qemu-m68k (-DQEMU: no C library, its own _start,
 * write and exit by trap #0); the two outputs must be the same, byte for
 * byte. Each code: "code LEN SIZE", its bytes in hex, then a line of 0 and
 * 1 a row.
 */
#include "qr.h"

#ifdef QEMU
static long sys3(long nr, long a, long b, long c)
{
	register long d0 __asm__("d0") = nr;
	register long d1 __asm__("d1") = a;
	register long d2 __asm__("d2") = b;
	register long d3 __asm__("d3") = c;
	__asm__ volatile("trap #0" : "+d"(d0) : "d"(d1), "d"(d2), "d"(d3) : "memory");
	return d0;
}
#define WRITE(p, n) sys3(4, 1, (long)(p), (long)(n))
#else
#include <unistd.h>
#define WRITE(p, n) (void)!write(1, p, (size_t)(n))
#endif

static char ob[4096];
static int on;

static void flush(void)
{
	if (on)
		WRITE(ob, on);
	on = 0;
}

static void putc_(char c)
{
	if (on == (int)sizeof(ob))
		flush();
	ob[on++] = c;
}

static void puts_(const char *s)
{
	while (*s)
		putc_(*s++);
}

/* a number of up to 3 digits, without dividing (no libgcc on the 68000 side) */
static void putn(int n)
{
	int h = 0, t = 0;
	if (n < 0) {
		putc_('-');
		n = -n;
	}
	while (n >= 100) {
		n -= 100;
		h++;
	}
	while (n >= 10) {
		n -= 10;
		t++;
	}
	if (h)
		putc_((char)('0' + h));
	if (h || t)
		putc_((char)('0' + t));
	putc_((char)('0' + n));
}

/* xorshift32, the same here and on the 68000 (a long is 64 bits here) */
static unsigned long seed = 2463534242UL;

static unsigned long rnd(void)
{
	seed ^= (seed << 13) & 0xFFFFFFFFUL;
	seed ^= seed >> 17;
	seed ^= (seed << 5) & 0xFFFFFFFFUL;
	return seed;
}

static unsigned char buf[QR_BUF + 16];
static unsigned char data[QR_MAX_LEN + 64];

static void dump(int len)
{
	static const char hex[] = "0123456789abcdef";
	int size = 0, x, y, i;
	for (i = 0; i < (int)sizeof(buf); i++)
		buf[i] = 0xA5;
	if (qr_encode(data, len, buf, &size)) {
		puts_("FAIL refused ");
		putn(len);
		putc_('\n');
		return;
	}
	for (i = QR_BUF; i < (int)sizeof(buf); i++)
		if (buf[i] != 0xA5) {
			puts_("FAIL wrote past QR_BUF\n");
			break;
		}
	puts_("code ");
	putn(len);
	putc_(' ');
	putn(size);
	putc_('\n');
	for (i = 0; i < len; i++) {
		putc_(hex[data[i] >> 4]);
		putc_(hex[data[i] & 15]);
	}
	putc_('\n');
	for (y = 0; y < size; y++) {
		for (x = 0; x < size; x++)
			putc_((char)('0' + qr_module(buf, size, x, y)));
		putc_('\n');
	}
	/* outside the code: light */
	if (qr_module(buf, size, -1, 0) || qr_module(buf, size, size, 0) || qr_module(buf, size, 0, size))
		puts_("FAIL a module outside the code\n");
}

static int refused(int len)
{
	int size = 77, i, bad;
	for (i = 0; i < QR_BUF; i++)
		buf[i] = 0xA5;
	bad = qr_encode(data, len, buf, &size) != -1 || size != 77;
	for (i = 0; i < QR_BUF; i++)
		bad |= buf[i] != 0xA5;
	puts_(bad ? "FAIL not refused " : "refused ");
	putn(len);
	putc_('\n');
	return bad;
}

/* a sign-in token as Telegram's: tg://login?token= and base64url */
static int token(int n)
{
	static const char b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
	static const char head[] = "tg://login?token=";
	int i = 0, j;
	for (j = 0; head[j]; j++)
		data[i++] = (unsigned char)head[j];
	for (j = 0; j < n; j++)
		data[i++] = (unsigned char)b64[rnd() & 63];
	return i;
}

static int run(void)
{
	int len, i;
	for (len = 0; len <= QR_MAX_LEN; len++) {
		for (i = 0; i < len; i++)
			data[i] = (unsigned char)rnd();
		dump(len);
	}
	/* all zero and all 0xFF at the largest */
	for (i = 0; i < QR_MAX_LEN; i++)
		data[i] = 0;
	dump(QR_MAX_LEN);
	for (i = 0; i < QR_MAX_LEN; i++)
		data[i] = 0xFF;
	dump(QR_MAX_LEN);
	/* tokens of 43 to 160 characters of base64url (60 to 177 bytes in all) */
	for (i = 43; i <= 160; i += 13)
		dump(token(i));
	refused(QR_MAX_LEN + 1);
	refused(QR_MAX_LEN + 64);
	refused(-1);
	flush();
	return 0;
}

#ifdef QEMU
void _start(void);
void _start(void)
{
	sys3(1, run(), 0, 0);
	for (;;)
		;
}
#else
int main(void)
{
	return run();
}
#endif
