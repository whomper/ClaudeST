/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * dspmodexp.h - x^e mod n on the Falcon's DSP (dsp/rsa.a56) for an exponent
 * of any length: a DH's 320 or 2048 bits. rsa.a56 takes the exponent 23 bits
 * at a time, the next chunk asked of the host as it goes (its streamed mode);
 * dsp_rsa_public (atari/dsprsa.c) keeps its one-word exponents as before.
 *
 * Portable: the DSP is reached through a DSPMX_PORT, the Falcon's host port
 * in atari/dsprsa.c's dsp_modexp, Hatari's DSP core in tests/dspmodexp.
 */
#ifndef DSPMODEXP_H
#define DSPMODEXP_H
#include <stddef.h>

typedef struct {
	/* send n words / take n words; 1 when done, 0 when the DSP didn't answer */
	int (*send)(const unsigned long *w, int n);
	int (*take)(unsigned long *w, int n);
	/* 1 when the DSP can take a word now / has a word for us */
	int (*can_send)(void);
	int (*ready)(void);
	/* a turn for GEM while waiting (may be NULL), and the clock (ms) */
	void (*idle)(void);
	unsigned long (*ms)(void);
} DSPMX_PORT;

/* the program the DSP's bootstrap loads (dsp/rsa_prog.h's, 512 words) */
extern const unsigned long *dspmx_prog;

/* x = x^e mod n (big-endian bytes; x xlen bytes, x < n, n odd, 64 to 4094
   bits). The program loaded and started through the port. 1 when done, 0
   when the numbers can't be (n even or too big, e 0) or the DSP didn't
   answer in time */
int dspmx_run(const DSPMX_PORT *p, unsigned char *x, size_t xlen, const unsigned char *n, size_t nlen,
	      const unsigned char *e, size_t elen);

#endif
