/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * backrun.h - the round trip on a single-tasking AES (guidelines 4.6):
 * a program started by another with --back=PATH on its command line (or
 * in a VA_START) starts PATH again with --resume when it quits, where the
 * AES runs one program at a time (TOS's; MagiC and MiNT run both side by
 * side, so nothing is started there). EPlay's main.c (7 Dec 2026), for
 * every program another hands things to: EPlay and EVideo from EWeb.
 *
 *     while ((s = av_arg(s, a, sizeof(a))) != 0)
 *         if (!back_arg(a))      (an option taken or passed over: 1)
 *             open_one(a);
 *     ...
 *     back_quit();               (after av_exit, before appl_exit)
 */
#ifndef BACKRUN_H
#define BACKRUN_H

/* a command-line or VA_START word: 1 when it is an option ("--back=PATH"
   kept, any other "--..." passed over), 0 for a file or an address */
int back_arg(const char *word);
/* the program that gave --back=, "" when none */
const char *back_path(void);
/* at quit: PATH started again with --resume where the AES is
   single-tasking and the file is there; 1 when it was asked */
int back_quit(void);

#endif
