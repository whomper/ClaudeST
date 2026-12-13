/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * busy.c - the busy bee, and the keys while it shows (see busy.h).
 */
#include "gem.h"
#include "conn.h"
#include "busy.h"
#include "av.h"

void (*busy_message)(const short *msg);

#define KEPT 16

static short on, kept, kstate[KEPT], kreturn[KEPT];

void busy_bee(int b)
{
	on = (short)(b != 0);
	graf_mouse(b ? BUSYBEE : ARROW, 0);
}

void busy_idle(void)
{
	short msg[8], which, i;
	AEVENT ev;
	short flags = (short)((on ? MU_KEYBD : 0) | MU_TIMER | (busy_message ? MU_MESAG : 0));
	/* data coming (conn_flowing): a turn without the timer's wait, which
	   costs TOS 4.04's AES 15-18 ms (EMail's 100 headers through a Direct
	   connection on Falcon-4:16: 4.50 s, 3.45 s without it); waiting for
	   data, 5 ms, so nothing spins */
	short ms = (short)(conn_flowing ? 0 : 5);
	conn_flowing = 0;
	if (!on && !busy_message) {
		evnt_timer_(ms);
		return;
	}
	which = evnt_multi_(flags, 0, 0, 0, ms, msg, &ev);
	if ((which & MU_MESAG) && !av_modal_message(msg))
		busy_message(msg);	/* the app's: redraws, a refused menu, ... */
	if (!(which & MU_KEYBD))
		return;
	i = (short)((ev.kreturn >> 8) & 0xff);
	if (i == 0x01 || i == 0x61) {		/* Esc, Undo */
		conn_stop = 1;
	} else if (kept < KEPT) {
		kstate[kept] = ev.kstate;
		kreturn[kept] = ev.kreturn;
		kept++;
	}
}

int busy_key(AEVENT *ev)
{
	short i;
	if (!kept)
		return 0;
	ev->kstate = kstate[0];
	ev->kreturn = kreturn[0];
	for (i = 1; i < kept; i++) {
		kstate[i - 1] = kstate[i];
		kreturn[i - 1] = kreturn[i];
	}
	kept--;
	return 1;
}
