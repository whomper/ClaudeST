/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * TICK.PRG - another program beside FLOWT.PRG: a 20 ms timer, its turns
 * counted, the count and the time said each second (NatFeats), so run.py
 * sees whether it kept its turns in each of FLOWT's phases.
 */
#include <stdio.h>
#include "tos.h"
#include "gem.h"

long nf_on = 1;		/* a test program: NatFeats always (nf.S's is 0) */

int main(void)
{
	char line[64];
	long n = 0;
	u32 last;
	appl_init();
	last = tos_ms();
	for (;;) {
		u32 t;
		evnt_timer_(20);
		n++;
		if ((t = tos_ms()) - last >= 1000) {
			snprintf(line, sizeof(line), "TICK %lu %ld\n", (unsigned long)t, n);
			nf_debug(line);
			last = t;
		}
	}
}
