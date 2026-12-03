/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/* posix.c - plat.h on the build machine for tests/repo: files through
   POSIX, the network through sockets, so repotest talks to a real server
   (stand-in.py here, eftpgate's --library in EPDF's tests) */
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "plat.h"

static void idle(void)
{
	struct timespec ts = { 0, 1000000 };
	nanosleep(&ts, NULL);
}
void (*pf_idle)(void) = idle;

int pf_open(const char *path, int mode)
{
	int fl = mode == PF_READ ? O_RDONLY : mode == PF_WRITE ? O_WRONLY | O_CREAT | O_TRUNC : O_WRONLY | O_CREAT | O_APPEND;
	int h = open(path, fl, 0644);
	return h < 0 ? -1 : h;
}
long pf_write(int h, const void *buf, long n) { return (long)write(h, buf, (size_t)n); }
long pf_read(int h, void *buf, long n) { return (long)read(h, buf, (size_t)n); }
void pf_close(int h) { close(h); }
long pf_size(const char *path)
{
	struct stat st;
	return stat(path, &st) ? -1 : (long)st.st_size;
}
int pf_remove(const char *path) { return unlink(path); }
int pf_rename(const char *from, const char *to) { return rename(from, to); }
long pf_seek(int h, long off) { return (long)lseek(h, off, SEEK_SET); }
void pf_now(PFTIME *t)
{
	time_t now = time(0);
	struct tm *g = gmtime(&now);
	t->year = (short)(g->tm_year + 1900);
	t->mon = (short)(g->tm_mon + 1);
	t->day = (short)g->tm_mday;
	t->hour = (short)g->tm_hour;
	t->min = (short)g->tm_min;
	t->sec = (short)g->tm_sec;
}
unsigned long pf_ms(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (unsigned long)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}
int net_open(const char *host, unsigned short port, char *err, int errlen)
{
	struct addrinfo hints, *ai;
	char ps[8];
	int s;
	memset(&hints, 0, sizeof hints);
	hints.ai_socktype = SOCK_STREAM;
	snprintf(ps, sizeof ps, "%u", port);
	if (getaddrinfo(host, ps, &hints, &ai)) {
		snprintf(err, errlen, "can't find %s", host);
		return -1;
	}
	s = socket(ai->ai_family, SOCK_STREAM, 0);
	if (s < 0 || connect(s, ai->ai_addr, ai->ai_addrlen)) {
		snprintf(err, errlen, "can't reach %s port %u", host, port);
		freeaddrinfo(ai);
		if (s >= 0)
			close(s);
		return -1;
	}
	freeaddrinfo(ai);
	fcntl(s, F_SETFL, fcntl(s, F_GETFL) | O_NONBLOCK);
	return s;
}
long net_write(int h, const void *buf, long n)
{
	long done = 0;
	while (done < n) {
		long k = send(h, (const char *)buf + done, (size_t)(n - done), MSG_NOSIGNAL);
		if (k < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
			idle();
			continue;
		}
		if (k <= 0)
			return done ? done : -1;
		done += k;
	}
	return done;
}
long net_read(int h, void *buf, long max)
{
	long k = recv(h, buf, (size_t)max, 0);
	if (k < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
		return 0;
	return k > 0 ? k : -1;
}
void net_close(int h) { close(h); }
void net_close_wait(int h, int seconds) { (void)seconds; shutdown(h, SHUT_WR); close(h); }
void *pf_bigbuf(long want, long *got, int *tt) { (void)want; (void)got; (void)tt; return 0; }
void pf_bigfree(void *p) { (void)p; }
int pf_settime_h(int h, const PFTIME *t) { (void)h; (void)t; return -1; }
