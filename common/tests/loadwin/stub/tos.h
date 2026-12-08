/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/* the host test's stand-in for tos.h: what loadwin.c calls of it */
#ifndef STUB_TOS_H
#define STUB_TOS_H
unsigned long tos_hz200(void);
void nf_debug(const char *s);
extern long nf_on;
#endif
