/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * sting.h - a small STinG TCP client (STinG / STiK transport layer).
 * From Claude ST (whomper/atari_claude), with name resolution added.
 */
#ifndef STING_H
#define STING_H

#define E_NORMAL    0
#define E_OBUFFULL  -1
#define E_NODATA    -2
#define E_EOF       -3
#define E_RRESET    -4
#define E_NOMEM     -6
#define E_REFUSE    -7
#define E_CNTIMEOUT -16

short sting_init(void);			/* 1 if STinG (or GlueSTiK) is loaded */
short sting_resolve(const char *name, u32 *ip);	/* > 0 on success */
const char *sting_getvstr(const char *var);	/* a configuration value, or NULL */
short sting_udp_open(u32 ip, u16 port);	/* handle >= 0 or error */
short sting_udp_send(short cn, const char *buf, short len);
u16 sting_udp_port(short cn);		/* the local port, for the far end to send to */
short sting_udp_recv(short cn, char *buf, short max);	/* one datagram: its length, 0 none */
void sting_udp_close(short cn);
short sting_open(u32 ip, u16 port);	/* handle >= 0 or error; a 4 KB output buffer */
short sting_open_buf(u32 ip, u16 port, short obsize);	/* the output buffer given */
short sting_wait_established(short cn, short seconds);
short sting_send(short cn, const char *buf, short len);
short sting_count(short cn);
short sting_read(short cn, char *buf, short len);
void sting_close(short cn);
void sting_close_wait(short cn, short seconds);
const char *sting_error(short code);

#endif
