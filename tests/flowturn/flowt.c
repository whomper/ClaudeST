/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * FLOWT.PRG - ui/busy.c's turns with conn_flowing (conn.h), under a
 * multitasking AES beside TICK.PRG (run.py): 4 s as while data flows (10 ms
 * of work, then a turn with conn_flowing set: busy_idle's timer 0), 4 s as
 * while waiting for data (a turn after each look: the 5 ms timer), 4 s
 * of turns with conn_flowing set and no work (what a spin would be, timer 0
 * always) and 4 s asleep (TICK's own rate). It says each phase's turns and its times on
 * the emulator's console (NatFeats); TICK says its count each second.
 */
#include <stdio.h>
#include "tos.h"
#include "gem.h"
#include "busy.h"
#include "conn.h"

long nf_on = 1;		/* a test program: NatFeats always (nf.S's is 0) */

/* conn.c's, which this program doesn't link */
int conn_stop;
int conn_flowing;

static void phase(const char *name, int flowing, int asleep, int work)
{
	char line[96];
	u32 t0 = tos_ms(), t;
	long turns = 0;
	snprintf(line, sizeof(line), "FLOWT %s from %lu\n", name, (unsigned long)t0);
	nf_debug(line);
	while ((t = tos_ms()) - t0 < 4000) {
		if (asleep) {
			evnt_timer_(1000);
			continue;
		}
		if (work)
			while (tos_ms() - t < 10)
				;		/* a record's piece decrypted */
		conn_flowing = flowing;
		busy_idle();
		turns++;
	}
	snprintf(line, sizeof(line), "FLOWT %s to %lu turns %ld\n", name, (unsigned long)t, turns);
	nf_debug(line);
}

int main(void)
{
	appl_init();
	evnt_timer_(3000);		/* TICK.PRG settled */
	busy_bee(1);			/* as an app downloads: keys looked at */
	phase("asleep", 0, 1, 0);
	phase("flowing", 1, 0, 1);
	phase("waiting", 0, 0, 0);
	phase("spin", 1, 0, 0);
	busy_bee(0);
	nf_debug("FLOWT done\n");
	appl_exit();
	return 0;
}
