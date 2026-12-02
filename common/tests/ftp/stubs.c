/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/* stubs.c - the platform for test_ftp.c: nothing here reaches a file (the
   parsers and lists don't), so each such call says it failed. The network
   is a scripted server on a clock of its own (script_set): each line comes
   when the clock reaches its time, and each read that finds nothing moves
   the clock on a second, so a minute's wait takes no time */
#include <stdlib.h>
#include <string.h>
#include "plat.h"
#include "script.h"

static const char *const *sc_line;
static const unsigned long *sc_at;
static int sc_n, sc_i;
static unsigned long clock_ms;
/* what went to the server since script_set */
char sent_net[4096];
static long sent_net_n;

void script_set(const char *const *line, const unsigned long *at, int n)
{
	sc_line = line;
	sc_at = at;
	sc_n = n;
	sc_i = 0;
	clock_ms = 0;
	sent_net_n = 0;
	sent_net[0] = 0;
}

/* the connection log: a file named "cap.log" is caught in sent_log */
char sent_log[4096];
static long sent_log_n;

void (*pf_idle)(void);
int  pf_open(const char *path, int mode)
{
	if (strcmp(path, "cap.log"))
		return -1;
	if (mode == PF_WRITE)
		sent_log_n = 0;
	return 7;
}
long pf_write(int h, const void *buf, long n)
{
	if (h != 7)
		return -1;
	if (n > (long)sizeof(sent_log) - 1 - sent_log_n)
		n = (long)sizeof(sent_log) - 1 - sent_log_n;
	memcpy(sent_log + sent_log_n, buf, n);
	sent_log_n += n;
	sent_log[sent_log_n] = 0;
	return n;
}
long pf_read(int h, void *buf, long n) { return -1; }
void pf_close(int h) { }
long pf_size(const char *path) { return -1; }
int  pf_remove(const char *path) { return -1; }
int  pf_rename(const char *from, const char *to) { return -1; }
long pf_seek(int h, long off) { return -1; }
void pf_now(PFTIME *t) { t->year = 2026; t->mon = 12; t->day = 1; t->hour = t->min = t->sec = 0; }
unsigned long pf_ms(void) { return clock_ms; }
int  net_open(const char *host, unsigned short port, char *err, int errlen) { return 3; }
long net_write(int h, const void *buf, long n)
{
	long k = n;
	if (k > (long)sizeof(sent_net) - 1 - sent_net_n)
		k = (long)sizeof(sent_net) - 1 - sent_net_n;
	memcpy(sent_net + sent_net_n, buf, k);
	sent_net_n += k;
	sent_net[sent_net_n] = 0;
	return n;
}
long net_read(int h, void *buf, long max)
{
	long n;
	if (sc_i >= sc_n || clock_ms < sc_at[sc_i]) {
		clock_ms += 1000;
		return 0;
	}
	n = (long)strlen(sc_line[sc_i]);
	if (n + 2 > max)
		n = max - 2;
	memcpy(buf, sc_line[sc_i], n);
	memcpy((char *)buf + n, "\r\n", 2);
	sc_i++;
	return n + 2;
}
void net_close(int h) { }
void net_close_wait(int h, int seconds) { }
void *pf_bigbuf(long want, long *got, int *tt) { return 0; }
void pf_bigfree(void *p) { }
int  pf_settime_h(int h, const PFTIME *t) { return -1; }
