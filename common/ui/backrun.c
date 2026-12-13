/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * backrun.c - the round trip on a single-tasking AES (backrun.h).
 */
#include <string.h>
#include <stdio.h>
#include "gem.h"
#include "tos.h"
#include "backrun.h"

static char back[200];

int back_arg(const char *w)
{
	if (!w || w[0] != '-' || w[1] != '-')
		return 0;
	if (!strncmp(w, "--back=", 7) && w[7] && strlen(w + 7) < sizeof(back))
		strcpy(back, w + 7);
	return 1;
}

const char *back_path(void)
{
	return back;
}

int back_quit(void)
{
	static char tail[16];
	static const char r[] = "--resume";
	/* (MagX: MagiC runs it beside; a multitasking AES's count isn't 1) */
	if (!back[0] || aes_count() != 1 || get_cookie(0x4D616758L))
		return 0;
	/* (TOS's AES runs it once this program has ended) */
	tail[0] = (char)(sizeof(r) - 1);
	memcpy(tail + 1, r, sizeof(r));
	return Fattrib(back, 0, 0) >= 0 && shel_write(1, 1, 0, back, tail) > 0;
}
