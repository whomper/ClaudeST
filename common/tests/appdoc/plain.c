/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/* a program that marks nothing: linked byte for byte as before the block */
int p_bss[4];
static short p_s;
int p_init = 9;
short *p_at(void) { return &p_s; }
void _start(void)
{
	p_bss[1] = p_init + *p_at();
	for (;;)
		;
}
