/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/* tests/appdoc: a program's per-document variables in two objects, and its own */
#define APPDOC __attribute__((section(".bss.appdoc")))
int a_doc[5] APPDOC;			/* (20 bytes) */
static short a_doc2 APPDOC;
int a_app[3];				/* (the program's: outside the block) */
int a_init = 7;
short *a_doc2_at(void) { return &a_doc2; }
extern int *b_doc_at(void);
void _start(void)
{
	a_doc[0] = a_app[0] + a_init + *b_doc_at() + *a_doc2_at();
	for (;;)
		;
}
