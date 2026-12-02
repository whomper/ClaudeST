/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * test_ftp.c - src/ftp.c, the family's FTP client (EFTP's, moved here for
 * EPDF's Library), on the build machine: the listings of the servers out
 * there (Unix, DOS, MLSD), the passive replies, and the list's own blocks.
 * EFTP's tests/unit.c cases, word for word; the transfers themselves are
 * EFTP's itest, byte for byte. Then ftp_reply_next on stubs.c's scripted
 * server: the Library's 1yz progress replies before the final one, and
 * ftp_quote_secret's password kept out of both logs. make test
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "ftp.h"
#include "script.h"
#include "conn.h"
#include "util.h"

static int fails, checks;

#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
#define CHECKS(a, b) do { checks++; if (strcmp((a), (b))) { fails++; printf("FAIL %s:%d: \"%s\" != \"%s\"\n", __FILE__, __LINE__, (a), (b)); } } while (0)

static void when(CTIME t, int *y, int *mo, int *d, int *h, int *mi)
{
	DT dt;
	ct_split(t, &dt);
	*y = dt.year;
	*mo = dt.mon;
	*d = dt.day;
	*h = dt.hour;
	*mi = dt.min;
}

static void test_unix(void)
{
	FLIST l;
	CTIME now = ct_make(2026, 10, 13, 20, 0);
	int y, mo, d, h, mi;
	flist_init(&l);
	CHECK(!ftp_parse_list(&l, "total 24", now, 1));
	CHECK(ftp_parse_list(&l, "drwxr-xr-x    2 ftp      ftp          4096 Oct 13 18:56 games", now, 1));
	CHECK(ftp_parse_list(&l, "-rw-r--r--    1 ftp      ftp       1234567 Jan  1  2025 Demo Disk 1.st", now, 1));
	CHECK(ftp_parse_list(&l, "lrwxrwxrwx 1 0 0 7 Oct 1 10:00 latest -> v1.2", now, 1));
	CHECK(ftp_parse_list(&l, "-rw-r--r-- 1 owner 52 Dec 24 09:15 nogroup.txt", now, 1));
	CHECK(ftp_parse_list(&l, "-rw-r--r-- 1 user group 99 2026-10-12 08:30 iso.txt", now, 1));
	CHECK(!ftp_parse_list(&l, "drwxr-xr-x 2 u g 4096 Oct 13 18:56 .", now, 1));
	CHECK(l.n == 5);
	CHECKS(l.e[0].name, "games");
	CHECK(l.e[0].type == FE_DIR);
	CHECKS(l.e[0].perm, "rwxr-xr-x");
	when(l.e[0].mtime, &y, &mo, &d, &h, &mi);
	CHECK(y == 2026 && mo == 10 && d == 13 && h == 18 && mi == 56);
	CHECKS(l.e[1].name, "Demo Disk 1.st");
	CHECK(l.e[1].size == 1234567);
	when(l.e[1].mtime, &y, &mo, &d, &h, &mi);
	CHECK(y == 2025 && mo == 1 && d == 1);
	CHECKS(l.e[2].name, "latest");
	CHECK(l.e[2].type == FE_LINK);
	CHECKS(l.e[3].name, "nogroup.txt");
	CHECK(l.e[3].size == 52);
	/* "Dec 24" without a year, seen in October: last December */
	when(l.e[3].mtime, &y, &mo, &d, &h, &mi);
	CHECK(y == 2025 && mo == 12);
	CHECKS(l.e[4].name, "iso.txt");
	when(l.e[4].mtime, &y, &mo, &d, &h, &mi);
	CHECK(y == 2026 && mo == 10 && d == 12 && h == 8 && mi == 30);
	flist_free(&l);
}

static void test_dos(void)
{
	FLIST l;
	int y, mo, d, h, mi;
	flist_init(&l);
	CHECK(ftp_parse_list(&l, "10-13-26  06:56PM       <DIR>          Atari Files", 0, 0));
	CHECK(ftp_parse_list(&l, "01-02-2025  09:05AM             31337 readme.txt", 0, 0));
	CHECK(l.n == 2);
	CHECKS(l.e[0].name, "Atari Files");
	CHECK(l.e[0].type == FE_DIR);
	when(l.e[0].mtime, &y, &mo, &d, &h, &mi);
	CHECK(y == 2026 && mo == 10 && d == 13 && h == 18 && mi == 56);
	CHECK(l.e[1].size == 31337);
	when(l.e[1].mtime, &y, &mo, &d, &h, &mi);
	CHECK(y == 2025 && h == 9);
	flist_free(&l);
}

static void test_mlsd(void)
{
	FLIST l;
	int y, mo, d, h, mi;
	flist_init(&l);
	CHECK(!ftp_parse_mlsd(&l, "type=cdir;modify=20261013185600;perm=flcdmpe; .", 1));
	CHECK(ftp_parse_mlsd(&l, "type=dir;modify=20261013185600;perm=flcdmpe;UNIX.mode=0755; demos", 1));
	CHECK(ftp_parse_mlsd(&l, "type=file;size=2048;modify=20250101120000;perm=adfrw; with space.txt", 1));
	CHECK(ftp_parse_mlsd(&l, "Type=file;Size=5;Modify=20250101120000; \xd7\xa9\xd7\x9c\xd7\x95\xd7\x9d.txt", 1));
	CHECK(l.n == 3);
	CHECK(l.e[0].type == FE_DIR);
	CHECKS(l.e[0].perm, "rwxr-xr-x");
	CHECKS(l.e[1].name, "with space.txt");
	CHECK(l.e[1].size == 2048);
	when(l.e[1].mtime, &y, &mo, &d, &h, &mi);
	CHECK(y == 2025 && h == 12);
	/* Hebrew in UTF-8 on the server, the Atari's letters on screen */
	CHECKS(l.e[2].disp, "\xd6\xcd\xc7\xda.txt");
	flist_free(&l);
}

static void test_pasv(void)
{
	unsigned char ip[4];
	unsigned short port;
	CHECK(ftp_parse_pasv("Entering Passive Mode (192,168,1,20,195,149).", ip, &port));
	CHECK(ip[0] == 192 && ip[3] == 20 && port == 195 * 256 + 149);
	CHECK(ftp_parse_pasv("227 =10,0,0,1,4,1", ip, &port));
	CHECK(ip[0] == 10 && port == 1025);
	CHECK(!ftp_parse_pasv("Entering Passive Mode (1,2,3)", ip, &port));
	CHECK(ftp_parse_epsv("Entering Extended Passive Mode (|||6446|)", &port) && port == 6446);
	CHECK(!ftp_parse_epsv("Entering Extended Passive Mode", &port));
}

/* many entries: the list's blocks grow, every name kept where it was put */
static void test_blocks(void)
{
	FLIST l;
	char name[32];
	long i, bad = 0;

	flist_init(&l);
	for (i = 0; i < 5000; i++) {
		snprintf(name, sizeof name, "file %05ld.pdf", i);
		if (!flist_add(&l, name, name))
			bad++;
	}
	CHECK(!bad && l.n == 5000);
	for (i = 0, bad = 0; i < l.n; i++) {
		snprintf(name, sizeof name, "file %05ld.pdf", i);
		bad += strcmp(l.e[i].name, name) != 0;
	}
	CHECK(!bad);
	flist_free(&l);
	CHECK(l.n == 0);
}

/* the login ftp_open goes through, every line at once: 220, USER, PASS,
   FEAT (none), SYST, TYPE I, PWD */
#define LOGIN "220 eftpgate", "331 the password", "230 the Library: 3 documents", "502 no FEAT", \
	"215 UNIX Type: L8", "200 TYPE I", "257 \"/\" is the current folder"
#define LOGIN_AT 0, 0, 0, 0, 0, 0, 0

/* a command whose reply may come as 1yz lines first: the final code, the
   1yz lines seen in *n, the final text in f->reply */
static int run(const char *const *line, const unsigned long *at, int count, int *n, FTP **out)
{
	char err[100];
	FTP *f;
	int code;
	script_set(line, at, count);
	f = ftp_open("PI_IP", 2121, "library", "", FTP_PLAIN, err, sizeof(err));
	*out = f;
	*n = 0;
	if (!f) {
		printf("login: %s\n", err);
		return -1;
	}
	code = ftp_quote(f, "SITE PREPARE /Manuals/a.pdf");
	while (code / 100 == 1) {
		++*n;
		code = ftp_reply_next(f);
	}
	return code;
}

static void test_reply_next(void)
{
	FTP *f;
	int n, code;
	{	/* a 112 run, then 200 */
		static const char *const l[] = { LOGIN, "112 work 12 of 126", "112 work 40 of 126",
						  "112 work 126 of 126", "200 ready 318 4 2381337" };
		static const unsigned long a[] = { LOGIN_AT, 0, 500, 1000, 1500 };
		code = run(l, a, 11, &n, &f);
		CHECK(code == 200);
		CHECK(n == 3);
		CHECKS(f ? f->reply : "", "ready 318 4 2381337");
		CHECK(ftp_alive(f));
		ftp_close(f);
	}
	{	/* a 112 run, then a 4xx in aerapdf's words */
		static const char *const l[] = { LOGIN, "112 work 3 of 9", "451 aerapdf: the file is damaged" };
		static const unsigned long a[] = { LOGIN_AT, 0, 500 };
		code = run(l, a, 9, &n, &f);
		CHECK(code == 451);
		CHECK(n == 1);
		CHECKS(f ? f->reply : "", "aerapdf: the file is damaged");
		CHECK(ftp_alive(f));
		ftp_close(f);
	}
	{	/* a 1yz line after 59 s keeps the wait alive: 118 s in all */
		static const char *const l[] = { LOGIN, "112 work 1 of 2", "112 work 2 of 2", "200 ready 7 1 1000" };
		static const unsigned long a[] = { LOGIN_AT, 0, 59000, 118000 };
		code = run(l, a, 10, &n, &f);
		CHECK(code == 200);
		CHECK(n == 2);
		ftp_close(f);
	}
	{	/* 61 s with no line is the timeout (ftp_timeout, 60 s) */
		static const char *const l[] = { LOGIN, "112 work 1 of 2", "200 ready 7 1 1000" };
		static const unsigned long a[] = { LOGIN_AT, 0, 61000 };
		code = run(l, a, 9, &n, &f);
		CHECK(code == 0);
		CHECK(n == 1);
		CHECK(!ftp_alive(f));
		ftp_close(f);
	}
	{	/* a reply with no 1yz line: read once, ftp_reply_next never called */
		static const char *const l[] = { LOGIN, "200 ready 318 4 2381337" };
		static const unsigned long a[] = { LOGIN_AT, 0 };
		code = run(l, a, 8, &n, &f);
		CHECK(code == 200);
		CHECK(n == 0);
		ftp_close(f);
	}
}

/* the log pane's lines (ftp_watch), one after another */
static char watched[4096];
static void watch_all(const char *dir, const char *line)
{
	size_t n = strlen(watched);
	snprintf(watched + n, sizeof(watched) - n, "%s %s\n", dir, line);
}

/* ftp_quote_secret: the password reaches the server, never the log pane
   or the connection log */
static void test_quote_secret(void)
{
	static const char *const l[] = { LOGIN, "200 variant set", "200 variant set" };
	static const unsigned long a[] = { LOGIN_AT, 0, 0 };
	char err[100];
	FTP *f;
	script_set(l, a, 9);
	str_copy(conn_logfile, "cap.log", sizeof(conn_logfile));
	watched[0] = 0;
	ftp_watch = watch_all;
	f = ftp_open("PI_IP", 2121, "library", "", FTP_PLAIN, err, sizeof(err));
	CHECK(f != 0);
	if (!f)
		return;
	CHECK(ftp_quote_secret(f, "SITE VARIANT password=c2VjcmV0IHdvcmQ=", 2) == 200);
	CHECKS(f->reply, "variant set");
	CHECK(strstr(sent_net, "SITE VARIANT password=c2VjcmV0IHdvcmQ=\r\n") != 0);
	CHECK(strstr(watched, "> SITE VARIANT ********\n") != 0);
	CHECK(ftp_quote_secret(f, "PASS c2VjcmV0", 1) == 200);
	CHECK(strstr(watched, "> PASS ********\n") != 0);
	conn_log_flush();
	CHECK(strstr(sent_log, "SITE VARIANT ********") != 0);
	CHECK(strstr(sent_log, "PASS ********") != 0);
	CHECK(!strstr(watched, "c2VjcmV0"));
	CHECK(!strstr(sent_log, "c2VjcmV0"));
	ftp_close(f);
	ftp_watch = 0;
	conn_logfile[0] = 0;
	conn_log_flush();
}

int main(void)
{
	test_unix();
	test_dos();
	test_mlsd();
	test_pasv();
	test_blocks();
	test_reply_next();
	test_quote_secret();
	printf("%d checks, %d failed\n", checks, fails);
	return fails != 0;
}
