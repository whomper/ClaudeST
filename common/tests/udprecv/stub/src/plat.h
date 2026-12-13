/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/* plat.h for UDPRECV.TTP: what common's atari/net_tos.c takes from an app's platform layer */
#ifndef PLAT_H
#define PLAT_H
void pf_entropy(unsigned char *buf, int n);
char *pf_load(const char *path, long *len);
unsigned long pf_ms(void);
int  net_init(void);
int  net_open(const char *host, unsigned short port, char *err, int errlen);	/* (the TCP case) */
long net_read(int h, void *buf, long max);
void net_close(int h);
extern void (*pf_idle)(void);
#endif
