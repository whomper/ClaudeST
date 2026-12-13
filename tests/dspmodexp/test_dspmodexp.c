/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * test_dspmodexp.c - dsp/rsa.a56's streamed exponents (src/dspmodexp.c) on
 * Hatari's DSP56001 core, and today's one-word exponents unchanged:
 *   A. the words: for short exponents dspmodexp.c sends exactly the words
 *      dsp_rsa_public makes (atari/dsprsa.c itself, compiled here with
 *      Dsp_Lock refusing, so it stops with its words made);
 *   B. short exponents (3 to 23 bits) on the program before this change and
 *      after it: the same answers, bit for bit, and BearSSL's;
 *   C. long exponents (24 to 2048 bits, every chunk boundary, Telegram's DH
 *      prime and random moduli of 512 to 4094 bits) against BearSSL;
 *   D. the DSP's time (Hatari's cycle count at 32 MHz) for a DH.
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "dsp_core.h"
#include "dsp_cpu.h"
#include "inner.h"
#include "dspmodexp.h"
#include "rsa_prog_old.h"

/* ---- atari/dsprsa.c itself, for the words dsp_rsa_public makes ---- */
void (*pf_idle)(void);
unsigned long tls_turn_ms;
static unsigned long fake_ms;
unsigned long pf_ms(void)
{
	return fake_ms++;
}
long get_cookie(long id)
{
	(void)id;
	return 8;
}
void conn_log(const char *who, const char *dir, const char *text, long n)
{
	(void)who;
	(void)dir;
	(void)text;
	(void)n;
}
#include "dsprsa.c"

static int fails, checks;
static void check(int ok, const char *what, int i)
{
	checks++;
	if (!ok) {
		if (fails < 30)
			printf("FAIL %s (%d)\n", what, i);
		fails++;
	}
}

static uint32_t rs = 2463534242U;
static unsigned rnd(void)
{
	rs ^= rs << 13;
	rs ^= rs >> 17;
	rs ^= rs << 5;
	return rs;
}
static void fill(unsigned char *b, size_t n)
{
	while (n--)
		*b++ = (unsigned char)rnd();
}

/* ---- BearSSL's x^e mod n ---- */
static void bear_pow(unsigned char *out, const unsigned char *x, const unsigned char *e, size_t elen,
		     const unsigned char *n, size_t nlen)
{
	static uint32_t mm[2 + 4096 / 31], xx[2 + 4096 / 31], tmp[8 * (2 + 4096 / 31)];
	uint32_t m0i;
	br_i31_decode(mm, n, nlen);
	m0i = br_i31_ninv31(mm[1]);
	br_i31_zero(xx, mm[0]);
	br_i31_decode_mod(xx, x, nlen, mm);
	br_i31_modpow_opt(xx, e, elen, mm, m0i, tmp, sizeof tmp / sizeof tmp[0]);
	br_i31_encode(out, nlen, xx);
}

/* ---- Hatari's DSP core behind the host port ---- */
void DSP_SsiTransmit_SC1(uint32_t v) { (void)v; }
void DSP_SsiTransmit_SC2(uint32_t v) { (void)v; }
void dsp56k_disasm_init(void) {}
uint16_t dsp56k_disasm(int mode, FILE *f) { (void)mode; (void)f; return 0; }
const char *dsp56k_getInstructionText(void) { return ""; }
static void hint(int s) { (void)s; }

static unsigned long long cycles;
static int steps(long n)
{
	while (n-- > 0) {
		if (!dsp_core.running)
			return 0;
		dsp56k_execute_instruction();
		cycles += dsp_core.instr_cycle;
	}
	return 1;
}
static int sim_send(const unsigned long *w, int n)
{
	int i;
	for (i = 0; i < n; i++) {
		long k = 0;
		while (!(dsp_core_read_host(CPU_HOST_ISR) & 2))
			if ((dsp_core.running && !steps(1)) || ++k > 50000000L)
				return 0;
		dsp_core_write_host(CPU_HOST_TRXH, (w[i] >> 16) & 255);
		dsp_core_write_host(CPU_HOST_TRXM, (w[i] >> 8) & 255);
		dsp_core_write_host(CPU_HOST_TRXL, w[i] & 255);
	}
	return 1;
}
static int sim_take(unsigned long *w, int n)
{
	int i;
	for (i = 0; i < n; i++) {
		long k = 0;
		while (!(dsp_core_read_host(CPU_HOST_ISR) & 1))
			if (!steps(1) || ++k > 50000000L)
				return 0;
		w[i] = (unsigned long)dsp_core_read_host(CPU_HOST_RXH) << 16;
		w[i] |= (unsigned long)dsp_core_read_host(CPU_HOST_RXM) << 8;
		w[i] |= dsp_core_read_host(CPU_HOST_RXL);
	}
	return 1;
}
static int sim_can_send(void)
{
	steps(64);
	return (dsp_core_read_host(CPU_HOST_ISR) & 2) != 0;
}
static int sim_ready(void)
{
	steps(64);
	return (dsp_core_read_host(CPU_HOST_ISR) & 1) != 0;
}
static unsigned long sim_ms(void)
{
	return (unsigned long)(cycles / 32000);		/* the Falcon's DSP clock, 32 MHz */
}
static const DSPMX_PORT sim = { sim_send, sim_take, sim_can_send, sim_ready, 0, sim_ms };

static void boot(void)
{
	static int inited;
	if (!inited) {
		dsp_core_init(hint);
		dsp56k_init_cpu();
		inited = 1;
	}
	dsp_core_reset();
}

/* ---- a port that only records the words (part A) ---- */
static unsigned long rec[1024];
static int nrec;
static int rec_send(const unsigned long *w, int n)
{
	int i;
	for (i = 0; i < n && nrec < 1024; i++)
		rec[nrec++] = w[i];
	return 1;
}
static int rec_take(unsigned long *w, int n)
{
	(void)w;
	(void)n;
	return 0;
}
static int yes(void)
{
	return 1;
}
static unsigned long zero_ms(void)
{
	return 0;
}
static const DSPMX_PORT recorder = { rec_send, rec_take, yes, yes, 0, zero_ms };

static const unsigned char dh_prime[256] = {
	0xc7, 0x1c, 0xae, 0xb9, 0xc6, 0xb1, 0xc9, 0x04, 0x8e, 0x6c, 0x52, 0x2f, 0x70, 0xf1, 0x3f, 0x73,
	0x98, 0x0d, 0x40, 0x23, 0x8e, 0x3e, 0x21, 0xc1, 0x49, 0x34, 0xd0, 0x37, 0x56, 0x3d, 0x93, 0x0f,
	0x48, 0x19, 0x8a, 0x0a, 0xa7, 0xc1, 0x40, 0x58, 0x22, 0x94, 0x93, 0xd2, 0x25, 0x30, 0xf4, 0xdb,
	0xfa, 0x33, 0x6f, 0x6e, 0x0a, 0xc9, 0x25, 0x13, 0x95, 0x43, 0xae, 0xd4, 0x4c, 0xce, 0x7c, 0x37,
	0x20, 0xfd, 0x51, 0xf6, 0x94, 0x58, 0x70, 0x5a, 0xc6, 0x8c, 0xd4, 0xfe, 0x6b, 0x6b, 0x13, 0xab,
	0xdc, 0x97, 0x46, 0x51, 0x29, 0x69, 0x32, 0x84, 0x54, 0xf1, 0x8f, 0xaf, 0x8c, 0x59, 0x5f, 0x64,
	0x24, 0x77, 0xfe, 0x96, 0xbb, 0x2a, 0x94, 0x1d, 0x5b, 0xcd, 0x1d, 0x4a, 0xc8, 0xcc, 0x49, 0x88,
	0x07, 0x08, 0xfa, 0x9b, 0x37, 0x8e, 0x3c, 0x4f, 0x3a, 0x90, 0x60, 0xbe, 0xe6, 0x7c, 0xf9, 0xa4,
	0xa4, 0xa6, 0x95, 0x81, 0x10, 0x51, 0x90, 0x7e, 0x16, 0x27, 0x53, 0xb5, 0x6b, 0x0f, 0x6b, 0x41,
	0x0d, 0xba, 0x74, 0xd8, 0xa8, 0x4b, 0x2a, 0x14, 0xb3, 0x14, 0x4e, 0x0e, 0xf1, 0x28, 0x47, 0x54,
	0xfd, 0x17, 0xed, 0x95, 0x0d, 0x59, 0x65, 0xb4, 0xb9, 0xdd, 0x46, 0x58, 0x2d, 0xb1, 0x17, 0x8d,
	0x16, 0x9c, 0x6b, 0xc4, 0x65, 0xb0, 0xd6, 0xff, 0x9c, 0xa3, 0x92, 0x8f, 0xef, 0x5b, 0x9a, 0xe4,
	0xe4, 0x18, 0xfc, 0x15, 0xe8, 0x3e, 0xbe, 0xa0, 0xf8, 0x7f, 0xa9, 0xff, 0x5e, 0xed, 0x70, 0x05,
	0x0d, 0xed, 0x28, 0x49, 0xf4, 0x7b, 0xf9, 0x59, 0xd9, 0x56, 0x85, 0x0c, 0xe9, 0x29, 0x85, 0x1f,
	0x0d, 0x81, 0x15, 0xf6, 0x35, 0xb1, 0x05, 0xee, 0x2e, 0x4e, 0x15, 0xd0, 0x4b, 0x24, 0x54, 0xbf,
	0x6f, 0x4f, 0xad, 0xf0, 0x34, 0xb1, 0x04, 0x03, 0x11, 0x9c, 0xd8, 0xe3, 0xb9, 0x2f, 0xcc, 0x5b
};

/* a random odd modulus of `bits` bits, and x below it */
static size_t make_mod(unsigned char *n, unsigned char *x, int bits)
{
	size_t len = (size_t)(bits + 7) / 8;
	fill(n, len);
	n[0] &= (unsigned char)(0xff >> ((8 - bits % 8) % 8));
	n[0] |= (unsigned char)(0x80 >> ((8 - bits % 8) % 8));
	n[len - 1] |= 1;
	fill(x, len);
	x[0] = 0;
	return len;
}

/* an exponent of exactly `bits` bits */
static size_t make_exp(unsigned char *e, int bits)
{
	size_t len = (size_t)(bits + 7) / 8;
	fill(e, len);
	e[0] &= (unsigned char)(0xff >> ((8 - bits % 8) % 8));
	e[0] |= (unsigned char)(0x80 >> ((8 - bits % 8) % 8));
	return len;
}

static int dsp_pow(const unsigned long *prog, unsigned char *out, const unsigned char *x, size_t xlen,
		   const unsigned char *n, size_t nlen, const unsigned char *e, size_t elen)
{
	memcpy(out, x, xlen);
	dspmx_prog = prog;
	boot();
	return dspmx_run(&sim, out, xlen, n, nlen, e, elen);
}

int main(void)
{
	static unsigned char n[512], x[512], e[512], want[512], got[512], got_old[512];
	int i;

	/* A: the words, short exponents */
	for (i = 0; i < 300; i++) {
		int bits = 64 + (int)(rnd() % (4094 - 64)), eb = 2 + (int)(rnd() % 22);
		size_t len = make_mod(n, x, bits), el = make_exp(e, eb);
		unsigned long ev = 0;
		size_t k;
		for (k = 0; k < el; k++)
			ev = ev << 8 | e[k];
		if (ev < 3)
			continue;
		io_n = 0;
		dsp_rsa_public(x, len, n, len, e, el);	/* Dsp_Lock -1: stops with io_words made */
		nrec = 0;
		dspmx_prog = dsp_rsa_prog;
		memcpy(got, x, len);
		dspmx_run(&recorder, got, len, n, len, e, el);
		check(io_n > 0 && nrec == 512 + io_n, "the same number of words as dsp_rsa_public", i);
		for (k = 0; k < (size_t)io_n && 512 + k < (size_t)nrec; k++)
			if (rec[512 + k] != (io_words[k] & 0xffffffUL)) {
				check(0, "the same words as dsp_rsa_public", i);
				break;
			}
		checks++;
	}
	printf("A. the words: %d checks so far, %d failures\n", checks, fails);

	/* B: short exponents, the program before and after */
	for (i = 0; i < 40; i++) {
		static const unsigned long fixed[] = { 3, 17, 65537, 0x7fffff };
		int bits = i < 20 ? 2048 : 512 + (int)(rnd() % 3500);
		size_t len = make_mod(n, x, bits), el;
		unsigned long ev = i < 4 ? fixed[i] : 3 + rnd() % 0x7ffffd;
		el = 3;
		e[0] = (unsigned char)(ev >> 16);
		e[1] = (unsigned char)(ev >> 8);
		e[2] = (unsigned char)ev;
		bear_pow(want, x, e, el, n, len);
		check(dsp_pow(dsp_rsa_prog, got, x, len, n, len, e, el) == 1 && !memcmp(got, want, len),
		      "short exponent, the new program, as BearSSL", i);
		check(dsp_pow(dsp_rsa_prog_old, got_old, x, len, n, len, e, el) == 1 && !memcmp(got_old, got, len),
		      "short exponent, the old program, bit for bit", i);
	}
	printf("B. short exponents, old and new program: %d checks so far, %d failures\n", checks, fails);

	/* C: long exponents, every chunk boundary, against BearSSL */
	{
		static const int lens[] = { 24, 25, 46, 47, 48, 69, 70, 71, 320, 1024, 2047, 2048 };
		for (i = 0; i < (int)(sizeof lens / sizeof lens[0]); i++) {
			int k;
			for (k = 0; k < 3; k++) {
				size_t len, el = make_exp(e, lens[i]);
				if (k == 0) {
					len = 256;
					memcpy(n, dh_prime, 256);
					fill(x, 256);
					x[0] = 0;
				} else
					len = make_mod(n, x, k == 1 ? 2048 : 512 + (int)(rnd() % 3500));
				bear_pow(want, x, e, el, n, len);
				check(dsp_pow(dsp_rsa_prog, got, x, len, n, len, e, el) == 1 && !memcmp(got, want, len),
				      "long exponent, as BearSSL", lens[i] * 10 + k);
			}
		}
	}
	printf("C. long exponents: %d checks so far, %d failures\n", checks, fails);

	/* D: a DH on the DSP: Telegram's prime, a 320-bit and a 2048-bit exponent */
	{
		static const int lens[] = { 320, 2048 };
		for (i = 0; i < 2; i++) {
			unsigned long long c0;
			size_t el = make_exp(e, lens[i]);
			memcpy(n, dh_prime, 256);
			fill(x, 256);
			x[0] = 0;
			c0 = cycles;
			dsp_pow(dsp_rsa_prog, got, x, 256, n, 256, e, el);
			printf("D. one exponentiation, %4d-bit exponent, 2048-bit modulus: %.2f s of the DSP at 32 MHz "
			       "(Hatari's cycles); a DH's two: %.2f s\n",
			       lens[i], (double)(cycles - c0) / 32e6, 2 * (double)(cycles - c0) / 32e6);
		}
	}
	printf("test_dspmodexp: %d checks, %d failures\n", checks, fails);
	return fails != 0;
}
