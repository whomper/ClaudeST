/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * test_bell.c - ui/bell.c on the build machine. Each kind of machine is
 * set up by its cookies, its sound registers (an array here) and what
 * Locksnd and Dosound answer; the test checks what the bell does, what it
 * leaves alone when someone else holds the sound, and what it puts back.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tos.h"
#include "bell.h"

const signed char bell_snd[64] = { 0, 1, 2, 3 };
const long bell_len = 64;

static unsigned char regs[0x40];
volatile unsigned char *bell_regs = regs;
unsigned long bell_st_top = ~0UL;	/* all of the host's memory "ST RAM" */

static long c_snd, c_mch;
static long lock_answer, dosound_now;
static int locked, unlocks, devconnects, dosounds, core_calls;
static char last[64];
static int fails, checks;

#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
	printf(__VA_ARGS__); printf("\n"); } } while (0)

long get_cookie(long id)
{
	return id == 0x5F534E44L ? c_snd : id == 0x5F4D4348L ? c_mch : 0;
}

long Supexec(void (*f)(void))
{
	f();
	return 0;
}

void nf_debug(const char *s)
{
	snprintf(last, sizeof(last), "%s", s);
	if (*last && last[strlen(last) - 1] == '\n')
		last[strlen(last) - 1] = 0;	/* the line end: checked apart */
}

static char core_buf[64];
void *acc_core(long n, int mode)
{
	(void)n;
	(void)mode;
	core_calls++;
	return core_buf;
}

long acc_free(void *p)
{
	(void)p;
	return 0;
}

long bell_xbios(short fn, short a, short b, long c, long d)
{
	(void)c;
	(void)d;
	switch (fn) {
	case 128:
		if (lock_answer == 1)
			locked = 1;
		return lock_answer;
	case 129:
		locked = 0;
		unlocks++;
		return 0;
	case 139:
		devconnects++;
		regs[0x30] = 0x11;	/* the matrix as Devconnect leaves it */
		regs[0x35] = 0;
		return 0;
	case 28:
		return b == 7 ? 0xC0 | 0x3F : 0;	/* R7: ports out, all off */
	case 32:
		if (a == -1 && b == -1)
			return dosound_now;
		dosounds++;
		return 0;
	}
	(void)a;
	return 0;
}

/* the matrix and prescale as TOS 4.04 leaves them */
static void falcon_tos(void)
{
	regs[0x30] = 0x00;
	regs[0x31] = 0x01;
	regs[0x32] = regs[0x33] = regs[0x34] = regs[0x35] = 0x00;
}

static void machine(long snd, long mch)
{
	memset(regs, 0, sizeof(regs));
	c_snd = snd;
	c_mch = mch;
	lock_answer = 1;
	dosound_now = 0;
	locked = unlocks = devconnects = dosounds = 0;
	bell_init();
}

int main(void)
{
	/* an ST with TOS 1.04: no cookies at all; the YM */
	machine(0, 0);
	bell_ring(1);
	CHECK(!strcmp(last, "BELL ym") && dosounds == 1, "TOS 1.04 ST: %s, %d", last, dosounds);
	dosound_now = 0x1234;
	bell_ring(1);
	CHECK(!strcmp(last, "BELL silent: busy") && dosounds == 1, "YM still playing: %s", last);

	/* an ST with TOS 1.06+ (_MCH 0, _SND 1) */
	machine(1, 1);
	bell_ring(1);
	CHECK(!strcmp(last, "BELL ym"), "ST: %s", last);

	/* off */
	bell_ring(0);
	CHECK(!strcmp(last, "BELL silent: off"), "off: %s", last);

	/* an STE: DMA, the mode put back once it has played */
	machine(3, 0x10000);
	regs[0x21] = 0x03;		/* someone's stereo 50 kHz */
	bell_ring(1);
	CHECK(!strcmp(last, "BELL dma") && regs[0x01] == 1 && regs[0x21] == 0x81, "STE: %s %x %x", last,
	      regs[0x01], regs[0x21]);
	bell_poll();
	CHECK(regs[0x21] == 0x81, "STE: the mode kept while it plays");
	bell_ring(1);
	CHECK(!strcmp(last, "BELL silent: busy"), "STE: its own still ringing: %s", last);
	regs[0x01] = 0;			/* the hardware: played */
	bell_poll();
	CHECK(regs[0x21] == 0x03, "STE: the mode put back: %x", regs[0x21]);

	/* an STE while someone else plays: silent, nothing touched */
	machine(3, 0x10000);
	regs[0x01] = 3;
	regs[0x21] = 0x02;
	regs[0x03] = 0x12;
	bell_ring(1);
	CHECK(!strcmp(last, "BELL silent: busy") && regs[0x21] == 0x02 && regs[0x03] == 0x12 && regs[0x01] == 3,
	      "STE busy: %s, left alone", last);

	/* a Falcon (_SND 0x3F), its matrix as TOS left it or set up by an
	   audio interface's driver: the chime, the DMA never started, nothing
	   of its sound registers written, the lock let go at once */
	machine(0x3F, 0x30000);
	falcon_tos();
	regs[0x21] = 0x42;
	bell_ring(1);
	CHECK(!strcmp(last, "BELL ym") && dosounds == 1 && regs[0x01] == 0 && regs[0x21] == 0x42 &&
	      regs[0x31] == 0x01 && !locked && unlocks == 1 && devconnects == 0,
	      "Falcon as TOS left it: %s, dosound %d, dma %x, unlocks %d", last, dosounds, regs[0x01], unlocks);
	bell_poll();
	bell_free();
	CHECK(regs[0x01] == 0 && regs[0x21] == 0x42 && unlocks == 1, "Falcon: nothing to put back: %x %d",
	      regs[0x21], unlocks);

	machine(0x3F, 0x30000);
	regs[0x30] = 0x90;
	regs[0x33] = 0x02;
	bell_ring(1);
	CHECK(!strcmp(last, "BELL ym") && dosounds == 1 && regs[0x01] == 0 && regs[0x30] == 0x90 &&
	      regs[0x33] == 0x02 && devconnects == 0, "Falcon set up: %s, dma %x", last, regs[0x01]);

	/* a Falcon whose DSP port takes the ADC, which can carry the chip: silent */
	machine(0x3F, 0x30000);
	falcon_tos();
	regs[0x32] = 0x06;
	bell_ring(1);
	CHECK(!strcmp(last, "BELL silent: busy") && dosounds == 0 && unlocks == 1 && regs[0x32] == 0x06,
	      "Falcon port from the ADC: %s, dosound %d, unlocks %d", last, dosounds, unlocks);

	/* the port from the DSP: the chime */
	machine(0x3F, 0x30000);
	falcon_tos();
	regs[0x32] = 0x02;
	bell_ring(1);
	CHECK(!strcmp(last, "BELL ym") && dosounds == 1, "Falcon port from the DSP: %s", last);

	/* a Falcon whose sound another program holds (EPlay): silent */
	machine(0x3F, 0x30000);
	lock_answer = -128;		/* ESNDLOCKED */
	bell_ring(1);
	CHECK(!strcmp(last, "BELL silent: busy") && dosounds == 0 && !unlocks, "Falcon locked by another: %s", last);

	/* a Falcon with a Dosound table still playing: silent */
	machine(0x3F, 0x30000);
	dosound_now = 0x1234;
	bell_ring(1);
	CHECK(!strcmp(last, "BELL silent: busy") && dosounds == 0 && !locked, "Falcon YM busy: %s", last);

	/* a machine with neither (a FireBee: its _SND says) */
	machine(0x20, 0x50000);
	bell_ring(1);
	CHECK(!strcmp(last, "BELL silent: none"), "none: %s", last);

	/* the image in TT RAM: a copy in ST RAM through acc_core */
	bell_st_top = (unsigned long)bell_snd;	/* the image just above */
	core_calls = 0;
	machine(3, 0x20000);
	CHECK(core_calls == 1, "TT RAM image: acc_core asked once: %d", core_calls);
	bell_free();
	core_calls = 0;
	machine(0x3F, 0x30000);		/* a Falcon with TT RAM: no copy, the chime */
	bell_ring(1);
	CHECK(core_calls == 0 && !strcmp(last, "BELL ym"), "Falcon TT RAM: %d, %s", core_calls, last);
	bell_free();
	bell_st_top = ~0UL;

	printf("bell: %d checks, %d failed\n", checks, fails);
	return fails != 0;
}
