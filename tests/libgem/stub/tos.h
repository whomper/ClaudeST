/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/* the host test's stand-in for tos.h: what libgem.c calls of it */
#ifndef STUB_TOS_H
#define STUB_TOS_H
unsigned long tos_ms(void);
void nf_debug(const char *s);
long Fopen(const char *path, int mode);
long Fcreate(const char *path, int attr);
long Fseek(long off, short h, short mode);
long Fread(short h, long n, void *b);
long Fwrite(short h, long n, const void *b);
long Fclose(short h);
#endif
