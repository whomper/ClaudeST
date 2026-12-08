/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * gem_emu.c - one click, one step on EmuTOS's and TOS's own AES (guidelines 5.1).
 *
 * EmuTOS 1.4's AES sends WM_ARROWED again at once while the button is held
 * on a window's arrow or slider track, every 10 to 15 ms with no delay, and
 * once more as it is let go: a click of 20 ms gave four, of 120 ms ten
 * (Hatari, Falcon:16 and ST:mono; common/tests/arrowed). Every app moved two
 * or more steps a click (EPDF's scroll bar, 4 Dec 2026; EHypView's gui-test).
 *
 * gem.h gives the apps' evnt_multi_ the symbol evnt_multi_emu, so each call
 * comes here first; gem.c's evnt_multi_ is the same code as before (639e6b6 put
 * this rule inside it and moved gem.o's functions off their places: EWeb's
 * pairs, reverted in 03da703). Link this file after the program's others.
 *
 * TOS's own AES (version under 4.00: TOS 1.04 to 4.04) repeats the same way
 * while the button is held: every 20 ms from the first message, with no
 * delay (Hatari, Falcon-4:16, TOS 4.04: a 250 ms hold gave two, the second
 * 20 ms after the first with the button still down, which gem.c's echo rule
 * keeps; on a 50 MHz Falcon with NVDI EPDF's scroll ends before the finger
 * lifts and a click moved two screens, 4 Dec 2026). So the rule below is
 * for both, gem.c's own left as it is.
 *
 * On EmuTOS and TOS's own AES (not under MagiC or MiNT) a press is given its first message,
 * then nothing for EMU_DELAY ms, then at most one each EMU_EVERY ms while it
 * is held, as TOS's own repeat. A message for the same window and part within
 * EMU_GAP ms of the last one seen belongs to the same press; one waiting when
 * the call came, for the last window and part, with the button up, is a press
 * the program was too busy to see end, and goes too. Other AESes (MagiC,
 * XaAES, N.AES, MyAES): evnt_multi_ as it is.
 */
#define GEM_NO_EMU	/* (gem.h: evnt_multi_ is gem.c's here) */
#include "tos.h"
#include "gem.h"

#define EMU_DELAY 250
#define EMU_EVERY 60
#define EMU_GAP 100

/* all zero at the start (no .data: the program's data stays where it was):
   emu_on 0 not looked at, 1 off, 2 on; window 0, the desktop, sends no
   WM_ARROWED */
static short emu_on, emu_win, emu_what, emu_calls;	/* emu_calls: calls since an arrow was handed back, to 2 */
static u32 emu_first, emu_passed, emu_seen;
static unsigned long emu_magic;

static void emu_sup_magic(void)
{
	const unsigned char *os;
	__asm__ volatile("move.l 0x4f2.w,%0" : "=a"(os));	/* _sysbase */
	emu_magic = *(const unsigned long *)(os + 0x2c);
}

/* EmuTOS's own AES (the OS header's 'ETOS') or TOS's (an AES under 4.00),
   and no MagiC or MiNT */
static int emu_arrows(void)
{
	if (!emu_on) {
		Supexec(emu_sup_magic);
		emu_on = (emu_magic == 0x45544F53L || aes_version() < 0x0400) && !get_cookie(0x4D616758L) &&
			 !get_cookie(0x4D694E54L) ? 2 : 1;
	}
	return emu_on == 2;
}

/* 1 when this WM_ARROWED is one of the AES's early or fast repeats, to be dropped */
static int emu_repeat(const short *msg, u32 called)
{
	u32 now = tos_ms();
	int target = msg[3] == emu_win && msg[4] == emu_what;
	int same = target && now - emu_seen < EMU_GAP;

	emu_seen = now;
	if (target && emu_calls == 1 && now - called < 40) {
		/* waiting already at the first call after the last one handed back, the button up: a press
		   over (the program was busy with it). Only the first call: a timer's calls in between mean
		   the program was idle, and a message then is a new click (ClaudeST on TOS 1.04 lost 2 of
		   12 single clicks to this rule without it, 5 Dec 2026). The button as it is now,
		   graf_mkstate's: TOS's AES gives mbutton 0 with a message event, so a program waiting for
		   the release (EPlay) lost a held arrow's every repeat (5 Dec 2026) */
		short mx, my, mb, ks;
		graf_mkstate(&mx, &my, &mb, &ks);
		if (!(mb & 1)) {
			emu_calls = 0;	/* (a further leftover is the first again) */
			return 1;
		}
	}
	if (same && (now - emu_first < EMU_DELAY || now - emu_passed < EMU_EVERY))
		return 1;
	if (!same) {
		emu_win = msg[3];
		emu_what = msg[4];
		emu_first = now;
	}
	emu_passed = now;
	emu_calls = 0;
	return 0;
}

short evnt_multi_emu(short flags, short clicks, short mask, short state,
		     unsigned long timer, short *msg, AEVENT *ev)
{
	if (!emu_arrows())
		return evnt_multi_(flags, clicks, mask, state, timer, msg, ev);
	for (;;) {
		/* the clock only where emu_repeat can use it: the first call after
		   an arrow was handed back (a Supexec a call cost an 8 MHz ST some
		   0.13 ms each turn, ECal's pairs, 5 Dec 2026) */
		u32 called = emu_calls == 0 ? tos_ms() : 0;
		short which;

		if (emu_calls < 2)
			emu_calls++;
		which = evnt_multi_(flags, clicks, mask, state, timer, msg, ev);

		if (!(which & MU_MESAG) || msg[0] != WM_ARROWED || !emu_repeat(msg, called))
			return which;
		if (which & ~MU_MESAG)
			return ev->which = (short)(which & ~MU_MESAG);
	}
}
