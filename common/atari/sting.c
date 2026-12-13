/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * sting.c - TCP over the STinG (or STiK) network stack.
 *
 * STinG publishes a "STiK" cookie pointing at its driver list; from that
 * we fetch the TRANSPORT_TCPIP function table (TPL). TPL functions use
 * Pure C cdecl: 16-bit arguments on the stack, result in d0, so every
 * call goes through sting_call() in sting.S.
 *
 * From Claude ST (whomper/ClaudeST); EMail added resolve(), EFTP a close that waits.
 */
#include <string.h>
#include "tos.h"
#include "sting.h"

long sting_call(void *fn, const short *args, long nwords);

typedef struct {
	char magic[10];			/* "STiKmagic" */
	void *get_dftab;
	void *etm_exec;
	void *cfg;
	void *basepage;
} DRV_LIST;

/* TPL: header strings, then function pointers in this order */
enum {
	T_KRMALLOC, T_KRFREE, T_KRGETFREE, T_KRREALLOC, T_GET_ERR_TEXT, T_GETVSTR,
	T_CARRIER_DETECT, T_TCP_OPEN, T_TCP_CLOSE, T_TCP_SEND, T_TCP_WAIT_STATE,
	T_TCP_ACK_WAIT, T_UDP_OPEN, T_UDP_CLOSE, T_UDP_SEND, T_CNKICK,
	T_CNBYTE_COUNT, T_CNGET_CHAR, T_CNGET_NDB, T_CNGET_BLOCK, T_HOUSEKEEP,
	T_RESOLVE, T_SER_DISABLE, T_SER_ENABLE, T_SET_FLAG, T_CLEAR_FLAG, T_CNGETINFO
};

typedef struct {
	const char *module, *author, *version;
	void *fn[48];
} TPL;

#define TESTABLISH 4

static DRV_LIST *drivers;
static TPL *tpl;

static void put_long(short *a, u32 v)
{
	a[0] = (short)(v >> 16);
	a[1] = (short)(v & 0xffff);
}

short sting_init(void)
{
	short a[2];
	if (tpl)
		return 1;
	drivers = (DRV_LIST *)get_cookie(0x5354694bL);	/* 'STiK' */
	if (!drivers || memcmp(drivers->magic, "STiKmagic", 10) != 0)
		return 0;
	put_long(a, (u32)"TRANSPORT_TCPIP");
	tpl = (TPL *)sting_call(drivers->get_dftab, a, 2);
	return tpl != 0;
}

short sting_resolve(const char *name, u32 *ip)
{
	short a[7];
	put_long(a, (u32)name);
	put_long(a + 2, 0);		/* no real name wanted */
	put_long(a + 4, (u32)ip);
	a[6] = 1;			/* one address */
	return (short)sting_call(tpl->fn[T_RESOLVE], a, 7);
}

/* a value from STinG's configuration (DEFAULT.CFG: NAMESERVER and the
   like); NULL when it has none (STinG answers "0" then) */
const char *sting_getvstr(const char *var)
{
	short a[2];
	const char *v;
	put_long(a, (u32)var);
	v = (const char *)sting_call(tpl->fn[T_GETVSTR], a, 2);
	return v == 0 || (v[0] == '0' && v[1] == 0) ? 0 : v;
}

/* a UDP connection to ip:port (a nameserver's 53): its handle, or < 0 */
short sting_udp_open(u32 ip, u16 port)
{
	short a[3];
	put_long(a, ip);
	a[2] = port;
	return (short)sting_call(tpl->fn[T_UDP_OPEN], a, 3);
}

/* one datagram; its answers are read as a TCP connection's are, with
   sting_count and sting_read */
short sting_udp_send(short cn, const char *buf, short len)
{
	short a[4];
	a[0] = cn;
	put_long(a + 1, (u32)buf);
	a[3] = len;
	return (short)sting_call(tpl->fn[T_UDP_SEND], a, 4);
}

/* the local port STinG gave a UDP connection (CNgetinfo's CIB: protocol,
   then the CAB's lport first), for the far end to send to; 0 if unknown */
u16 sting_udp_port(short cn)
{
	short a[1];
	const u16 *cib;
	a[0] = cn;
	cib = (const u16 *)sting_call(tpl->fn[T_CNGETINFO], a, 1);
	return cib ? cib[1] : 0;
}

/* one datagram of a UDP connection (CNget_NDB: STinG keeps each whole),
   at most max bytes of it copied to buf: its length, 0 if none came */
typedef struct ndb {
	char *ptr, *ndata;
	u16 len;
	struct ndb *next;
} NDB;

static void kr_free(void *p)
{
	short a[2];
	put_long(a, (u32)p);
	sting_call(tpl->fn[T_KRFREE], a, 2);
}

short sting_udp_recv(short cn, char *buf, short max)
{
	short a[1], n;
	NDB *d;
	a[0] = cn;
	d = (NDB *)sting_call(tpl->fn[T_CNGET_NDB], a, 1);
	if (!d)
		return 0;
	n = (short)(d->len < (u16)max ? d->len : (u16)max);
	memcpy(buf, d->ndata, (size_t)n);
	kr_free(d->ptr);
	kr_free(d);
	return n;
}

void sting_udp_close(short cn)
{
	short a[1];
	a[0] = cn;
	sting_call(tpl->fn[T_UDP_CLOSE], a, 1);
}

short sting_open(u32 ip, u16 port)
{
	return sting_open_buf(ip, port, 4096);
}

short sting_open_buf(u32 ip, u16 port, short obsize)
{
	short a[5];
	put_long(a, ip);
	a[2] = port;
	a[3] = 0;		/* type of service */
	a[4] = obsize;		/* output buffer, from STinG's pool */
	return (short)sting_call(tpl->fn[T_TCP_OPEN], a, 5);
}

short sting_wait_established(short cn, short seconds)
{
	short a[3];
	a[0] = cn;
	a[1] = TESTABLISH;
	a[2] = seconds;
	return (short)sting_call(tpl->fn[T_TCP_WAIT_STATE], a, 3);
}

short sting_send(short cn, const char *buf, short len)
{
	short a[4];
	a[0] = cn;
	put_long(a + 1, (u32)buf);
	a[3] = len;
	return (short)sting_call(tpl->fn[T_TCP_SEND], a, 4);
}

short sting_count(short cn)
{
	short a[1];
	a[0] = cn;
	return (short)sting_call(tpl->fn[T_CNBYTE_COUNT], a, 1);
}

short sting_read(short cn, char *buf, short len)
{
	short a[4];
	a[0] = cn;
	put_long(a + 1, (u32)buf);
	a[3] = len;
	return (short)sting_call(tpl->fn[T_CNGET_BLOCK], a, 4);
}

void sting_close(short cn)
{
	short a[4];
	a[0] = cn;
	a[1] = 0;		/* don't wait */
	put_long(a + 2, 0);
	sting_call(tpl->fn[T_TCP_CLOSE], a, 4);
}

void sting_close_wait(short cn, short seconds)
{
	short a[4];
	a[0] = cn;
	a[1] = seconds;		/* wait up to this long for the close */
	put_long(a + 2, 0);
	sting_call(tpl->fn[T_TCP_CLOSE], a, 4);
}

const char *sting_error(short code)
{
	short a[1];
	switch (code) {
	case E_REFUSE: return "connection refused - is the server (or gateway) running?";
	case E_CNTIMEOUT: case -15: return "timed out - check the IP address";
	case E_EOF: return "the gateway closed the connection";
	case E_RRESET: return "connection reset";
	case -24: return "gateway unreachable";
	}
	if (tpl) {
		a[0] = code;
		return (const char *)sting_call(tpl->fn[T_GET_ERR_TEXT], a, 1);
	}
	return "STinG is not loaded";
}
