/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * dsppoly.c - a TLS record's ChaCha20-Poly1305 with the MAC on the
 * Falcon's DSP56001 (src/polydsp.c's commands to dsp/ec.a56) while the
 * 68030 runs ChaCha20: tls_chapol_accel, set by ui/dsp.c.
 *
 * On a stock Falcon a 16 KB record took 370 ms on the 68030, half of it
 * Poly1305 (tests/tlsbench). Here each block's MUL runs on the DSP while
 * the next ChaCha20 rounds run on the 68030.
 *
 * The DSP is shared: locked with the XBIOS for a record, and when the
 * lock is refused (another program plays on it), with no DSP, or for a
 * record under DSP_MIN bytes, the 68030 does it all, as before. ec.a56
 * stays loaded between records: a record first reads its check value back
 * (polydsp_ping_cmd), and loads it again (a reset, the bootstrap, the
 * configuration: about 11 ms) only when another job or program had the
 * DSP meanwhile. The first record is checked against RFC 8439's AEAD test
 * vector; if the DSP gets it wrong, it is left alone for the session.
 */
#include <string.h>
#include "tos.h"
#include "plat.h"
#include "../src/polydsp.h"
#include "../src/tls.h"
#include "../dsp/ec_prog.h"
#include "dsppoly.h"

#pragma GCC diagnostic ignored "-Warray-bounds"	/* fixed hardware addresses */

#define HZ200   (*(volatile unsigned long *)0x4baL)
#define HISR    (*(volatile unsigned char *)0xffffa202L)
#define HTX32   (*(volatile unsigned long *)0xffffa204L)	/* 0, then the word's 3 bytes */
#define HTXH    (*(volatile unsigned char *)0xffffa205L)
#define HTXM    (*(volatile unsigned char *)0xffffa206L)
#define HTXL    (*(volatile unsigned char *)0xffffa207L)

#ifndef DSP_MIN
#define DSP_MIN 1024
#endif		/* smaller records: the 68030's (a reload costs ~11 ms) */

long get_cookie(long id);
void conn_log(const char *who, const char *dir, const char *text, long n);

static int loaded;		/* ec.a56 configured for Poly1305 when last let go */
static int checked, trusted;
static int refused;			/* Dsp_Lock refused at refused_at */
static unsigned long refused_at;
#ifndef DSP_REFUSED_MS
#define DSP_REFUSED_MS 1000UL
#endif
unsigned long dsppoly_records, dsppoly_loads;	/* for the log */

int dsppoly_present(void)
{
	return (get_cookie(0x5F534E44L) & 8) != 0;	/* _SND: a DSP56001 */
}

/* ---------------- the host port, in supervisor mode ---------------- */

/* each word waits at most a second: a MUL takes the DSP some 50 us */
static void put(unsigned long w)
{
	if (polydsp_failed)
		return;
	if (!(HISR & 2)) {
		unsigned long t0 = HZ200;
		while (!(HISR & 2))
			if (HZ200 - t0 > 200) {
				polydsp_failed = 1;
				return;
			}
	}
	HTX32 = w;
}

static unsigned long get(void)
{
	unsigned long w;
	if (polydsp_failed)
		return 0;
	if (!(HISR & 1)) {
		unsigned long t0 = HZ200;
		while (!(HISR & 1))
			if (HZ200 - t0 > 200) {
				polydsp_failed = 1;
				return 0;
			}
	}
	w = (unsigned long)HTXH << 16;
	w |= (unsigned long)HTXM << 8;
	w |= HTXL;
	return w;
}

static void putn(const unsigned long *w, int n)
{
	while (n-- > 0) {
		if (polydsp_failed)
			return;
		if (!(HISR & 2)) {
			put(*w++);	/* the DSP busy: put's wait, with its time-out */
			continue;
		}
		HTX32 = *w++;
	}
}

static const POLYDSP_IO io = { put, get, putn };

/* is ec.a56 there, configured as we left it? Its check value read back,
   a few ms at most: another program's code may not answer at all */
static int ping(void)
{
	long n;
	int i;
	for (i = 0; i < 16 && (HISR & 1); i++)	/* whatever was left to read */
		(void)HTXL;
	if (!(HISR & 2))
		return 0;
	HTX32 = polydsp_ping_cmd[0];
	for (n = 0; !(HISR & 2); n++)
		if (n > 20000)
			return 0;
	HTX32 = polydsp_ping_cmd[1];
	for (i = 0; i < 6; i++) {
		unsigned long w;
		for (n = 0; !(HISR & 1); n++)
			if (n > 20000)
				return 0;
		w = (unsigned long)HTXH << 16;
		w |= (unsigned long)HTXM << 8;
		w |= HTXL;
		if (w != polydsp_pong[i])
			return 0;
	}
	return 1;
}

static void pause_ms(unsigned long ms)
{
	unsigned long t0 = pf_ms();
	while (pf_ms() - t0 < ms)
		;
}

/* ---------------- user and supervisor mode ---------------- */

static long run_ssp;			/* Super(0)'s, while a record runs */
static void (*run_turn)(void);

/* in user mode, on this stack: as dspec.c's turn() */
static void piece(void)
{
	if (!run_turn)
		return;
	__asm__ volatile(
		"move.l %1,%%a3\n\t"
		"move.l %%sp,%%a4\n\t"
		"move.l %%a4,%%usp\n\t"
		"move.l %0,-(%%sp)\n\t"
		"move.w #0x20,-(%%sp)\n\t"
		"trap #1\n\t"			/* Super(run_ssp): user mode */
		"move.l %%a4,%%sp\n\t"
		"jsr (%%a3)\n\t"			/* the turn */
		"clr.l -(%%sp)\n\t"
		"move.w #0x20,-(%%sp)\n\t"
		"trap #1\n\t"			/* Super(0): supervisor on this stack */
		"move.l %%a4,%%sp\n\t"
		"move.l %%d0,%0"
		: "+m"(run_ssp)
		: "m"(run_turn)
		: "d0", "d1", "d2", "a0", "a1", "a2", "a3", "a4", "memory", "cc");
}

static void sup_enter(void)
{
	run_ssp = trap1_wl(0x20, 0L);
}

static void sup_leave(void)
{
	__asm__ volatile(
		"move.l %%sp,%%a4\n\t"
		"move.l %%a4,%%usp\n\t"
		"move.l %0,-(%%sp)\n\t"
		"move.w #0x20,-(%%sp)\n\t"
		"trap #1\n\t"
		"move.l %%a4,%%sp"
		:
		: "m"(run_ssp)
		: "d0", "d1", "d2", "a0", "a1", "a2", "a4", "memory", "cc");
}

/* ec.a56 through the bootstrap, then configured (supervisor mode) */
static void load(void)
{
	int i;
	for (i = 0; i < 512; i++)
		put(dsp_ec_prog[i]);
	polydsp_config(&io);
	dsppoly_loads++;
}

/* RFC 8439 2.8.2 */
static int self_test(void)
{
	static const char pt[] = "Ladies and Gentlemen of the class of '99: If I could offer you only one "
				 "tip for the future, sunscreen would be it.";
	static const unsigned char aad[12] = { 0x50, 0x51, 0x52, 0x53, 0xc0, 0xc1, 0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7 };
	static const unsigned char iv[12] = { 7, 0, 0, 0, 0x40, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47 };
	static const unsigned char want[16] = { 0x1a, 0xe1, 0x0b, 0x59, 0x4f, 0x09, 0xe2, 0x6a,
						0x7e, 0x90, 0x2e, 0xcb, 0xd0, 0x60, 0x06, 0x91 };
	unsigned char key[32], buf[sizeof(pt) - 1], tag[16];
	int i;
	for (i = 0; i < 32; i++)
		key[i] = (unsigned char)(0x80 + i);
	memcpy(buf, pt, sizeof(buf));
	return polydsp_record(&io, key, iv, buf, sizeof(buf), aad, sizeof(aad), tag, 1, 0) &&
	       !memcmp(tag, want, 16);
}

int dsppoly_accel(const void *key, const void *iv, void *data, unsigned long len, const void *aad,
		  unsigned long aad_len, void *tag, int encrypt, void (*turn)(void))
{
	int lock, ok, reloaded = 0;
	if ((checked && !trusted) || len < DSP_MIN)
		return 0;
	/* refused a moment ago: the 68030 does the records meanwhile, with no
	   Dsp_Lock each (EPlay holding the DSP for its MP3: TLS.OVL 1.19 asked
	   for every record) */
	if (refused && pf_ms() - refused_at < DSP_REFUSED_MS)
		return 0;
	lock = (short)trap14_w(104);		/* Dsp_Lock: its word, -1 refused */
	if (lock == -1) {
		refused = 1;
		refused_at = pf_ms();
		return 0;			/* another program has it */
	}
	refused = 0;
	polydsp_failed = 0;
	run_turn = 0;
	sup_enter();
	if (!loaded || !ping()) {
		sup_leave();
		/* reset: bit 4 of the sound chip's port A, through the XBIOS
		   (dsprsa.c's way) */
		trap14_ww(30, 0x10);		/* Ongibit: hold the DSP in reset */
		pause_ms(5);
		trap14_ww(29, ~0x10);		/* Offgibit: it starts its bootstrap */
		pause_ms(5);
		sup_enter();
		load();
		reloaded = 1;
	}
	if (!checked && !polydsp_failed) {
		checked = 1;
		trusted = self_test();
	}
	if (trusted && !polydsp_failed) {
		run_turn = turn;
		ok = polydsp_record(&io, key, iv, data, len, aad, aad_len, tag, encrypt, piece);
	} else
		ok = 0;
	loaded = !polydsp_failed;
	sup_leave();
	if (lock == 0)
		trap14_w(105);			/* Dsp_Unlock */
	if (reloaded && dsppoly_loads == 1)
		conn_log("TLS", " -- ", trusted ? "ChaCha20-Poly1305 with the MAC on the DSP" :
			 "the DSP failed its Poly1305 test: the 68030 does it", trusted ? 41 : 51);
	if (ok) {
		dsppoly_records++;
		tls_dsp_jobs++;
	}
	return ok;
}
