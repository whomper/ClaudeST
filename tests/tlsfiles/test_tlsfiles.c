/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * test_tlsfiles.c - the files src/tls.c opens and looks up (the
 * guidelines, 6.5), counted on the build machine:
 *
 *   roots DIR      CACERT.PEM decoded the first time, ROOTS.DAT made; then
 *                  found by its date (ROOTS.DAT read once, CACERT.PEM not
 *                  opened); then by its checksum when the date changed
 *                  (ROOTS.DAT read once, not twice); one look at
 *                  CACERT.PEM with tls_file_info; 32 KB pieces through
 *                  tls_read_at; the anchors the same each way
 *   seed DIR N     a handshake's seed: run N of a session (1: SEED.DAT is
 *                  made; later: read, then written over in place; no looks)
 *   retry DIR      when a ChaCha20-only hello is tried again with every
 *                  cipher: no answer at all, or an alert first, yes; a
 *                  close after the server's certificates (openssl
 *                  s_server, which took ChaCha20), no; and a whole
 *                  handshake's log names the curve and the server's key
 *   ahead DIR [gcm] a download of 400 KB from openssl s_server -WWW, through
 *                  a socket read as STinG's is (non-blocking, a segment at
 *                  most): the same bytes, with the read-ahead of records
 *                  while one is decrypted (TLS_AHEAD); gcm: in AES-128-GCM
 *                  (src/gcmfast.c), the read-ahead at its turns too; and
 *                  tls_waiting (TLS.OVL 1.24): a quarter of the way the
 *                  socket held, what comes from the read-ahead and BearSSL
 *                  alone matches it (0: nothing more; never more than it
 *                  said; never growing), and 0 at the end
 *   dsp DIR        a DSP stand-in that gives a wrong shared secret: the
 *                  server's alert ends the handshake, the DSP is left
 *                  alone for the session (TLS_RETRY_68030, the log's
 *                  line) and the next handshake is the 68030's; the same
 *                  wrong secret not counted as the DSP's changes nothing
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <signal.h>
#include <time.h>
#include "plat.h"
#include "tls.h"
#include "bearssl.h"

static int failed;
static int opens, looks, reads, read_ats, idles;
static int update_readonly;	/* PF_UPDATE opened read-only, as EUpdate's plat did */
static char watch[300];		/* the file counted; others pass */

static void check(int ok, const char *what)
{
	printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
	failed += !ok;
}

static int is_watched(const char *path)
{
	return watch[0] && !strcmp(path, watch);
}

int pf_open(const char *path, int mode)
{
	/* PF_UPDATE write-only, as the apps' plat opens it (TOS mode 1) */
	int fl = mode == PF_READ ? O_RDONLY : mode == PF_WRITE ? O_WRONLY | O_CREAT | O_TRUNC
		: mode == PF_APPEND ? O_WRONLY | O_CREAT | O_APPEND : update_readonly ? O_RDONLY : O_WRONLY;
	if (is_watched(path))
		opens++;
	return open(path, fl, 0644);
}

long pf_read(int h, void *buf, long n)
{
	reads++;
	return read(h, buf, (size_t)n);
}

long pf_write(int h, const void *buf, long n) { return write(h, buf, (size_t)n); }
void pf_close(int h) { close(h); }
long pf_seek(int h, long off) { return lseek(h, off, SEEK_SET); }

long pf_size(const char *path)
{
	struct stat st;
	if (is_watched(path))
		looks++;
	return stat(path, &st) ? -1 : (long)st.st_size;
}

int pf_remove(const char *path) { return unlink(path); }

/* as common's futil.c does it: a look for the size, then the open */
char *pf_load(const char *path, long *len)
{
	long size = pf_size(path), got = 0, r;
	char *buf;
	int h;
	*len = 0;
	if (size < 0 || (h = pf_open(path, PF_READ)) < 0)
		return 0;
	buf = malloc(size + 1);
	while (buf && got < size && (r = pf_read(h, buf + got, size - got)) > 0)
		got += r;
	pf_close(h);
	if (buf)
		buf[got] = 0;
	*len = got;
	return buf;
}

int pf_save(const char *path, const void *data, long len)
{
	int h = pf_open(path, PF_WRITE);
	long w;
	if (h < 0)
		return -1;
	w = pf_write(h, data, len);
	pf_close(h);
	return w == len ? 0 : -1;
}

static int real_now;		/* retry: the build machine's clock, for openssl's certificates */

void pf_now(PFTIME *t)
{
	t->year = 2026, t->mon = 10, t->day = 18, t->hour = 12, t->min = t->sec = 0;
	if (real_now) {
		time_t now = time(0);
		struct tm *g = gmtime(&now);
		t->year = g->tm_year + 1900, t->mon = g->tm_mon + 1, t->day = g->tm_mday;
		t->hour = g->tm_hour, t->min = g->tm_min, t->sec = g->tm_sec;
	}
}

/* a clock that moves 10 ms a look: tls.c's turns come by the time */
static int sting_clock;		/* ahead: the build machine's clock, as STinG's waits are real */
unsigned long pf_ms(void)
{
	static unsigned long t;
	if (sting_clock) {
		struct timespec ts;
		clock_gettime(CLOCK_MONOTONIC, &ts);
		return (unsigned long)ts.tv_sec * 1000UL + (unsigned long)ts.tv_nsec / 1000000UL;
	}
	return t += 10;
}

void pf_entropy(unsigned char *buf, int n)
{
	int i;
	for (i = 0; i < n; i++)
		buf[i] = (unsigned char)(i * 7 + 1);
}

/* the network: refused (the roots and seed runs); in retry, the hello
   goes out and then nothing comes, or an alert, or (h >= 0) a real
   server until our second flight, after its certificates */
enum { NET_REFUSE, NET_QUIET, NET_ALERT, NET_SOCKET, NET_STING };
static long sting_calls, sting_empty;	/* ahead: STinG's reads, and those that found nothing */
/* ahead, from the environment (none in make test): STING_US a call's cost,
   STING_PACE the link's bytes a second, to see the read-ahead's looks */
static long sting_cost_us, sting_pace, sting_had;
static unsigned long sting_t0;
static long app_us;
static int net_mode, net_writes, net_drop = 2;	/* hung up at that write */
static int net_hold;		/* ahead: the socket gives nothing (tls_waiting's checks) */
static long net_at;

long net_write(int h, const void *buf, long n)
{
	if (net_mode == NET_REFUSE)
		return -1;
	net_writes++;
	if (net_mode == NET_SOCKET || net_mode == NET_STING)
		return (long)write(h, buf, (size_t)n);
	return n;
}

long net_read(int h, void *buf, long max)
{
	static const unsigned char alert[] = { 21, 3, 3, 0, 2, 2, 40 };	/* fatal handshake_failure */
	long r;
	if (net_mode == NET_ALERT && net_at < (long)sizeof(alert)) {
		r = (long)sizeof(alert) - net_at < max ? (long)sizeof(alert) - net_at : max;
		memcpy(buf, alert + net_at, (size_t)r);
		net_at += r;
		return r;
	}
	if (net_mode == NET_STING) {	/* STinG's: what has come, a segment at most */
		long seg = max > 1460 ? 1460 : max;
		sting_calls++;
		if (net_hold)		/* (held: what came stays in the kernel) */
			return sting_empty++, 0;
		if (sting_cost_us)	/* FAKESTNG's call over the serial line */
			usleep((useconds_t)sting_cost_us);
		if (sting_pace) {	/* a link of sting_pace bytes a second */
			long come = (long)((pf_ms() - sting_t0) * sting_pace / 1000) + 2920 - sting_had;
			if (come <= 0)
				return sting_empty++, 0;
			if (seg > come)
				seg = come;
		}
		r = (long)recv(h, buf, (size_t)seg, MSG_DONTWAIT);
		if (r > 0)
			sting_had += r;
		if (r < 0)
			return sting_empty++, 0;
		return r > 0 ? r : -1;
	}
	if (net_mode != NET_SOCKET || (net_drop && net_writes >= net_drop))
		return -1;		/* hung up */
	r = (long)read(h, buf, (size_t)max);
	return r > 0 ? r : -1;
}

static void idle(void) { idles++; }
void (*pf_idle)(void) = idle;

/* ---- the hooks an app sets ---- */
static unsigned long the_stamp;

static unsigned long stamp_of(const char *path)
{
	if (is_watched(path))
		looks++;
	return the_stamp;
}

static unsigned long info_of(const char *path, long *size)
{
	struct stat st;
	if (is_watched(path))
		looks++;
	*size = stat(path, &st) ? -1 : (long)st.st_size;
	return *size < 0 ? 0 : the_stamp;
}

static long read_at(const char *path, long off, void *buf, long n)
{
	int h = pf_open(path, PF_READ);
	long r;
	read_ats++;
	if (h < 0)
		return -1;
	lseek(h, off, SEEK_SET);
	r = pf_read(h, buf, n);
	pf_close(h);
	return r;
}

static int load(const char *pem, const char *what_file, char *err)
{
	strcpy(watch, what_file);
	opens = looks = reads = read_ats = idles = 0;
	tls_free_anchors();
	return tls_load_anchors(pem, err, 200);
}

static int roots(const char *dir)
{
	char pem[300], src[300], err[200];
	int n0, n;
	long pemsize;
	FILE *in, *out;
	int c;
	snprintf(src, sizeof(src), "%s/../../certs/CACERT.PEM", ".");
	snprintf(pem, sizeof(pem), "%s/CACERT.PEM", dir);
	snprintf(tls_roots_cache, sizeof(tls_roots_cache), "%s/ROOTS.DAT", dir);
	unlink(tls_roots_cache);
	in = fopen(src, "rb");
	out = fopen(pem, "wb");
	if (!in || !out) {
		printf("FAIL no %s\n", src);
		return 1;
	}
	while ((c = getc(in)) != EOF)
		putc(c, out);
	fclose(in);
	fclose(out);
	pemsize = pf_size(pem);

	printf("== the first time: CACERT.PEM decoded, ROOTS.DAT made\n");
	tls_file_stamp = stamp_of;
	the_stamp = 1000;
	n0 = load(pem, pem, err);
	check(n0 > 100, "the anchors decoded");
	check(opens == 2, "CACERT.PEM opened twice (its checksum, then the decoding)");
	check(reads <= 2 * ((pemsize + 32767) / 32768) + 2, "and read in 32 KB pieces");
	printf("  (%d idles, %ld bytes)\n", idles, pemsize);
	check(idles >= pemsize / 4096 - 1, "a turn at least every 4 KB decoded");
	check(pf_size(tls_roots_cache) > 0, "ROOTS.DAT made");

	printf("== the next session: found by CACERT.PEM's date\n");
	n = load(pem, pem, err);
	check(n == n0, "the same anchors");
	check(opens == 0, "CACERT.PEM not opened");
	check(looks == 2, "two looks at CACERT.PEM (tls_file_stamp, pf_size)");
	n = load(pem, tls_roots_cache, err);
	check(opens == 1, "ROOTS.DAT opened once");

	printf("== one look with tls_file_info\n");
	tls_file_info = info_of;
	n = load(pem, pem, err);
	check(n == n0 && opens == 0 && looks == 1, "one look at CACERT.PEM, not opened");

	printf("== CACERT.PEM's date changed, not its bytes: found by its checksum\n");
	the_stamp = 2000;
	n = load(pem, tls_roots_cache, err);
	check(n == n0, "the same anchors");
	check(opens == 2, "ROOTS.DAT opened twice: read once, then its date written in place");
	n = load(pem, pem, err);
	check(n == n0 && opens == 0, "and then found by the new date");

	printf("== CACERT.PEM's date changed, and PF_UPDATE can't write (EUpdate's plat)\n");
	update_readonly = 1;
	the_stamp = 3000;
	n = load(pem, tls_roots_cache, err);
	check(n == n0, "the same anchors, by the checksum");
	n = load(pem, pem, err);
	check(n == n0 && opens == 0, "the next session found by the new date: the cache written whole");
	update_readonly = 0;

	printf("== an accessory: CACERT.PEM through tls_read_at\n");
	unlink(tls_roots_cache);
	tls_read_at = read_at;
	n = load(pem, pem, err);
	check(n == n0, "the same anchors");
	check(read_ats == 2 * ((pemsize + 32767) / 32768 + 1),
	      "a read_at per 32 KB (and the end), for the checksum and for the certificates");
	check(opens == read_ats, "CACERT.PEM opened only by read_at: none kept across a turn");
	tls_read_at = 0;
	tls_file_info = 0;
	tls_file_stamp = 0;
	tls_free_anchors();
	return 0;
}

static int seed(const char *dir, int run)
{
	char pem[300], err[200], before[32], after[32];
	int r = 0, i, at_load;
	FILE *f;
	snprintf(pem, sizeof(pem), "../../certs/CACERT.PEM");
	snprintf(tls_seed_path, sizeof(tls_seed_path), "%s/SEED.DAT", dir);
	if (run == 1)
		unlink(tls_seed_path);
	memset(before, 0, sizeof(before));
	if ((f = fopen(tls_seed_path, "rb")) != 0) {
		r = (int)fread(before, 1, sizeof(before), f);
		fclose(f);
	}
	/* the seed read and written with the root certificates, before
	   any connection (conn.c), none of it in the handshakes */
	strcpy(watch, tls_seed_path);
	opens = looks = 0;
	tls_load_anchors(pem, err, sizeof(err));
	at_load = opens;
	for (i = 0; i < 2; i++)
		tls_start(-1, "example.org", 0, 0, err, sizeof(err));
	printf("== seed, run %d\n", run);
	f = fopen(tls_seed_path, "rb");
	check(f && fread(after, 1, sizeof(after), f) == sizeof(after), "SEED.DAT holds 32 bytes");
	if (f)
		fclose(f);
	check(memcmp(before, after, sizeof(after)) != 0, "a new seed written");
	if (run == 1)
		check(r == 0 && looks == 0 && opens == at_load,
		      "there was none before; made with the roots, with no look at the directory");
	else
		check(at_load == 2 && opens == 2 && looks == 0,
		      "two opens (read, then written over) with the roots, none in two handshakes, no look");
	return 0;
}

static char logged[2000];

static void log_line(const char *msg)
{
	if (strlen(logged) + strlen(msg) + 2 < sizeof(logged))
		strcat(strcat(logged, msg), "\n");
}

static int connect_to(const char *port)
{
	struct sockaddr_in a;
	int s, i;
	memset(&a, 0, sizeof(a));
	a.sin_family = AF_INET;
	a.sin_port = htons((unsigned short)atoi(port));
	a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	for (i = 0; i < 100; i++) {
		s = socket(AF_INET, SOCK_STREAM, 0);
		if (connect(s, (struct sockaddr *)&a, sizeof(a)) == 0)
			return s;
		close(s);
		usleep(50000);
	}
	return -1;
}

static int retry_of(int mode, int sock, char *err, int errlen)
{
	int retry = -1;
	net_mode = mode, net_writes = 0, net_at = 0;
	tls_start(sock, "localhost", TLS_CHACHA_ONLY, &retry, err, errlen);
	net_mode = NET_REFUSE;
	return retry;
}

static int retry_test(const char *dir)
{
	char key[300], crt[300], ca[300], cmd[1200], port[16], err[200];
	TLS *t;
	pid_t srv;
	int s = -1, r, i;
	snprintf(tls_seed_path, sizeof(tls_seed_path), "%s/SEED.DAT", dir);
	tls_load_anchors("../../certs/CACERT.PEM", err, sizeof(err));
	printf("== retry\n");
	r = retry_of(NET_QUIET, -1, err, sizeof(err));
	check(r == TLS_RETRY_ANY_CIPHER, "no answer to the hello: again with every cipher");
	r = retry_of(NET_ALERT, -1, err, sizeof(err));
	check(r == TLS_RETRY_ANY_CIPHER, "a handshake_failure alert first: again with every cipher");

	/* a test authority (RSA 3072) and the server's certificate it signed */
	snprintf(key, sizeof(key), "%s/key.pem", dir);
	snprintf(crt, sizeof(crt), "%s/crt.pem", dir);
	snprintf(ca, sizeof(ca), "%s/ca.pem", dir);
	snprintf(cmd, sizeof(cmd),
		 "cd %s && openssl req -x509 -newkey rsa:3072 -nodes -keyout cakey.pem -out ca.pem -days 2 "
		 "-subj /CN=Test-CA >/dev/null 2>&1 && openssl req -newkey rsa:2048 -nodes -keyout key.pem "
		 "-out req.pem -subj /CN=localhost >/dev/null 2>&1 && printf 'subjectAltName=DNS:localhost\\n' "
		 "> ext.cnf && openssl x509 -req -in req.pem -CA ca.pem -CAkey cakey.pem -CAcreateserial "
		 "-days 2 -sha256 -extfile ext.cnf -out crt.pem >/dev/null 2>&1", dir);
	if (system(cmd) != 0)
		return check(0, "openssl makes a certificate"), 0;
	snprintf(port, sizeof(port), "%d", 20000 + (int)(getpid() % 20000));
	fflush(stdout);
	srv = fork();
	if (srv == 0) {
		char acc[40];
		snprintf(acc, sizeof(acc), "127.0.0.1:%s", port);
		if (!freopen("/dev/null", "w", stdout) || !freopen("/dev/null", "w", stderr))
			_exit(127);
		execlp("openssl", "openssl", "s_server", "-accept", acc, "-cert", crt, "-key", key, "-tls1_2",
		       "-cipher", "ECDHE-RSA-CHACHA20-POLY1305", "-groups", "X25519", "-naccept", "3", "-quiet", (char *)0);
		_exit(127);
	}
	s = connect_to(port);
	check(s >= 0, "openssl s_server answers");
	if (s >= 0) {
		r = retry_of(NET_SOCKET, s, err, sizeof(err));
		check(net_writes >= 2, "the server took ChaCha20 and sent its certificates");
		check(r == 0, "closed after the certificates: no new try");
		close(s);
	}
	/* whole handshakes, the test authority a root: the log names the
	   curve and the server's key; the authority's signature on the
	   server's certificate is checked once, then known (SIGS.DAT) */
	tls_free_anchors();
	tls_load_anchors(ca, err, sizeof(err));
	snprintf(tls_sigs_path, sizeof(tls_sigs_path), "%s/SIGS.DAT", dir);
	unlink(tls_sigs_path);
	real_now = 1;
	for (i = 0; i < 2; i++) {
		s = connect_to(port);
		if (s < 0)
			break;
		logged[0] = 0;
		tls_forget_sessions();	/* a whole handshake each time */
		tls_log = log_line;
		net_mode = NET_SOCKET, net_writes = 0, net_drop = 0;
		t = tls_start(s, "localhost", 0, 0, err, sizeof(err));
		net_drop = 2;
		tls_log = 0;
		if (t)
			tls_close(t);
		net_mode = NET_REFUSE;
		close(s);
		if (i == 0) {
			check(t != 0, "a whole handshake, the chain up to the test authority");
			check(strstr(logged, "the key exchange: x25519, ") &&
			      strstr(logged, "; the server's key: RSA 2048 bits, its signature "),
			      "the log: the key exchange's curve, the server's key and their times");
			check(strstr(logged, "; 0 of 1 RSA signatures checked before") != 0,
			      "the authority's RSA signature checked");
		} else {
			check(t != 0 && strstr(logged, "; 1 of 1 RSA signatures checked before") != 0,
			      "the next time: known, not checked again");
		}
		if (!t || !strstr(logged, "RSA signatures checked before"))
			printf("%s(%s)\n", logged, err);
	}
	real_now = 0;
	{
		struct stat st;
		check(stat(tls_sigs_path, &st) == 0 && st.st_size == 8 + 64 * 32, "SIGS.DAT as long as before");
	}
	kill(srv, SIGTERM);
	waitpid(srv, 0, 0);
	return 0;
}

/* tls_waiting at the read-ahead's edge: the server's bytes left to come
   into the kernel, the read-ahead filled, then the socket held: the app's
   reads take only what tls_waiting counted. Gives the bytes read */
static long held_reads(TLS *t, char *to)
{
	long w, w0, r, got = 0, most = 0;
	int k, empty = 0, bad_zero = 0, bad_more = 0, grew = 0;
	usleep(300000);
	for (k = 0; k < 64 && (w = tls_waiting(t)) <= 0; k++) {
		r = tls_read(t, to + got, 1000);	/* (until the read-ahead holds some) */
		if (r < 0)
			break;
		got += r;
	}
	net_hold = 1;
	w0 = w = tls_waiting(t);
	for (k = 0; k < 4096 && empty < 2; k++) {
		long before = w;
		r = tls_read(t, to + got, 1000);
		w = tls_waiting(t);
		if (r < 0)
			break;
		if (before == 0 && r > 0)
			bad_zero++;	/* (bytes it didn't count) */
		if (r > before)
			bad_more++;
		if (w > before)
			grew++;
		if (before > most)
			most = before;
		empty = r ? 0 : empty + 1;
		got += r;
	}
	net_hold = 0;
	printf("  held: %ld bytes waiting, %ld read from them, %ld still counted\n", w0, got, w);
	check(w0 > 0, "tls_waiting: the read-ahead's bytes counted");
	check(!bad_zero, "tls_waiting: 0, and nothing more to read without the socket");
	check(!bad_more && !grew, "tls_waiting: never less than a read gives, never growing");
	check(most <= 16384 + 16384 + 1024, "tls_waiting: no more than the read-ahead and a record");
	return got;
}

/* a file of 400 KB over TLS, read as an app reads it */
static int ahead_test(const char *dir, const char *cipher)
{
	char key[300], crt[300], ca[300], cmd[1200], port[16], err[200], *got;
	static unsigned char want[400 * 1024];
	long want_n = getenv("AHEAD_KB") ? atol(getenv("AHEAD_KB")) * 1024 : (long)sizeof(want);
	TLS *t;
	pid_t srv;
	long n = 0, r, body = -1, i;
	int s, tries, held = 0;
	FILE *f;
	printf("== ahead (%s)\n", cipher);
	check(tls_waiting(0) == -1, "tls_waiting: -1 without a connection");
	snprintf(tls_seed_path, sizeof(tls_seed_path), "%s/SEED.DAT", dir);
	snprintf(key, sizeof(key), "%s/key.pem", dir);
	snprintf(crt, sizeof(crt), "%s/crt.pem", dir);
	snprintf(ca, sizeof(ca), "%s/ca.pem", dir);
	snprintf(cmd, sizeof(cmd),
		 "cd %s && openssl req -x509 -newkey rsa:2048 -nodes -keyout cakey.pem -out ca.pem -days 2 "
		 "-subj /CN=Test-CA >/dev/null 2>&1 && openssl req -newkey rsa:2048 -nodes -keyout key.pem "
		 "-out req.pem -subj /CN=localhost >/dev/null 2>&1 && printf 'subjectAltName=DNS:localhost\\n' "
		 "> ext.cnf && openssl x509 -req -in req.pem -CA ca.pem -CAkey cakey.pem -CAcreateserial "
		 "-days 2 -sha256 -extfile ext.cnf -out crt.pem >/dev/null 2>&1", dir);
	if (system(cmd) != 0)
		return check(0, "openssl makes a certificate"), 0;
	for (i = 0; i < want_n; i++)
		want[i] = (unsigned char)(i * 7 + (i >> 9));
	snprintf(cmd, sizeof(cmd), "%s/big.bin", dir);
	f = fopen(cmd, "wb");
	if (!f || fwrite(want, 1, (size_t)want_n, f) != (size_t)want_n)
		return check(0, "the file to serve"), 0;
	fclose(f);
	snprintf(port, sizeof(port), "%d", 20000 + (int)((getpid() + 7919) % 20000));
	fflush(stdout);
	srv = fork();
	if (srv == 0) {
		char acc[40];
		snprintf(acc, sizeof(acc), "127.0.0.1:%s", port);
		if (chdir(dir) || !freopen("/dev/null", "w", stdout) || !freopen("/dev/null", "w", stderr))
			_exit(127);
		execlp("openssl", "openssl", "s_server", "-accept", acc, "-cert", "crt.pem", "-key", "key.pem",
		       "-tls1_2", "-cipher", cipher, "-groups", "X25519", "-WWW",
		       "-naccept", "1", "-quiet", (char *)0);
		_exit(127);
	}
	s = connect_to(port);
	check(s >= 0, "openssl s_server -WWW answers");
	if (s < 0)
		return 0;
	tls_free_anchors();
	tls_load_anchors(ca, err, sizeof(err));
	real_now = 1;
	tls_forget_sessions();
	net_mode = NET_STING, net_writes = 0, net_drop = 0;
	sting_calls = sting_empty = 0;
	sting_clock = 1;
	sting_cost_us = getenv("STING_US") ? atol(getenv("STING_US")) : 0;
	sting_pace = getenv("STING_PACE") ? atol(getenv("STING_PACE")) : 0;
	app_us = getenv("APP_US") ? atol(getenv("APP_US")) : 0;
	logged[0] = 0;
	tls_log = log_line;
	t = tls_start(s, "localhost", 0, 0, err, sizeof(err));
	tls_log = 0;
	check(t != 0, "the handshake");
	if (!t)
		printf("%s  (%s)\n", logged, err);
	got = malloc(sizeof(want) + 4096);
	if (t && got) {
		static const char req[] = "GET /big.bin HTTP/1.0\r\n\r\n";
		unsigned long t1;
		check(tls_write(t, req, (long)strlen(req)) == (long)strlen(req), "the request sent");
		sting_t0 = t1 = pf_ms(), sting_had = 0, sting_calls = sting_empty = 0;
		for (tries = 0; tries < 2000000 && n < want_n + 4096; tries++) {
			if (!held && n >= want_n / 4) {
				n += held_reads(t, got + n);
				held = 1;
				continue;
			}
			r = tls_read(t, got + n, 1000);	/* an app's small reads */
			if (r < 0)
				break;
			if (!r && app_us)	/* the app's turn of the event loop */
				usleep((useconds_t)app_us);
			n += r;
		}
		for (i = 0; i + 3 < n; i++)
			if (!memcmp(got + i, "\r\n\r\n", 4)) {
				body = i + 4;
				break;
			}
		check(body > 0 && n - body == want_n, "the whole file came");
		check(body > 0 && n - body == want_n && !memcmp(got + body, want, (size_t)want_n),
		      "byte for byte");
		if (body < 0 || n - body != want_n)
			printf("  (%ld bytes, the body at %ld: %s)\n", n, body, err);
		printf("  STinG's reads for %ld KB: %ld, %ld of them empty, in %lu ms\n", n >> 10, sting_calls,
		       sting_empty, pf_ms() - t1);
		check(strstr(tls_describe(t), strstr(cipher, "GCM") ? "AES-128-GCM" : "ChaCha20") != 0,
		      "the cipher asked for");
		check(r < 0 && tls_waiting(t) == 0, "tls_waiting: 0 once all is read and the server closed");
	}
	free(got);
	if (t)
		tls_close(t);
	real_now = 0;
	sting_clock = 0;
	net_mode = NET_REFUSE;
	close(s);
	kill(srv, SIGTERM);
	waitpid(srv, 0, 0);
	return 0;
}

/* the DSP stand-in: BearSSL's curves, the shared secret wrong in one byte,
   each job counted as the DSP's (dsp_ec.c's tls_dsp_jobs) or not */
void tls_set_ec(const br_ec_impl *impl, br_ecdsa_vrfy vrfy);
static int bad_muls, bad_on_dsp, rechecks;
static uint32_t bad_mul(unsigned char *G, size_t Glen, const unsigned char *x, size_t xlen, int curve)
{
	uint32_t r = br_ec_all_m31.mul(G, Glen, x, xlen, curve);
	G[Glen / 2] ^= 0x10;
	bad_muls++;
	if (bad_on_dsp)
		tls_dsp_jobs++;
	return r;
}
static br_ec_impl bad_ec;
static int recheck_fails(void)
{
	rechecks++;
	return 0;
}

static int dsp_test(const char *dir)
{
	char key[300], crt[300], ca[300], cmd[1200], port[16], err[200];
	TLS *t;
	pid_t srv;
	int s, r, round;
	printf("== dsp\n");
	snprintf(tls_seed_path, sizeof(tls_seed_path), "%s/SEED.DAT", dir);
	snprintf(key, sizeof(key), "%s/key.pem", dir);
	snprintf(crt, sizeof(crt), "%s/crt.pem", dir);
	snprintf(ca, sizeof(ca), "%s/ca.pem", dir);
	snprintf(cmd, sizeof(cmd),
		 "cd %s && openssl req -x509 -newkey rsa:2048 -nodes -keyout cakey.pem -out ca.pem -days 2 "
		 "-subj /CN=Test-CA >/dev/null 2>&1 && openssl req -newkey rsa:2048 -nodes -keyout key.pem "
		 "-out req.pem -subj /CN=localhost >/dev/null 2>&1 && printf 'subjectAltName=DNS:localhost\\n' "
		 "> ext.cnf && openssl x509 -req -in req.pem -CA ca.pem -CAkey cakey.pem -CAcreateserial "
		 "-days 2 -sha256 -extfile ext.cnf -out crt.pem >/dev/null 2>&1", dir);
	if (system(cmd) != 0)
		return check(0, "openssl makes a certificate"), 0;
	snprintf(port, sizeof(port), "%d", 20000 + (int)((getpid() + 3571) % 20000));
	fflush(stdout);
	srv = fork();
	if (srv == 0) {
		char acc[40];
		snprintf(acc, sizeof(acc), "127.0.0.1:%s", port);
		if (!freopen("/dev/null", "w", stdout) || !freopen("/dev/null", "w", stderr))
			_exit(127);
		execlp("openssl", "openssl", "s_server", "-accept", acc, "-cert", crt, "-key", key, "-tls1_2",
		       "-cipher", "ECDHE-RSA-AES128-GCM-SHA256", "-groups", "X25519", "-naccept", "3", "-quiet",
		       (char *)0);
		_exit(127);
	}
	tls_free_anchors();
	tls_load_anchors(ca, err, sizeof(err));
	real_now = 1;
	bad_ec = br_ec_all_m31;
	bad_ec.mul = bad_mul;
	tls_dsp_recheck = recheck_fails;
	for (round = 0; round < 3; round++) {
		s = connect_to(port);
		check(s >= 0, "openssl s_server answers");
		if (s < 0)
			break;
		if (round < 2)
			tls_set_ec(&bad_ec, 0);	/* as dsp_ec.c sets the DSP's */
		bad_on_dsp = round == 1;
		bad_muls = 0;
		r = -1;
		logged[0] = 0;
		tls_log = log_line;
		tls_forget_sessions();
		net_mode = NET_SOCKET, net_writes = 0, net_drop = 0;
		t = tls_start(s, "localhost", 0, &r, err, sizeof(err));
		net_drop = 2;
		tls_log = 0;
		net_mode = NET_REFUSE;
		if (round == 0) {
			check(!t && bad_muls > 0 && strstr(err, "TLS alert"), "a wrong shared secret: the server's alert");
			check(r != TLS_RETRY_68030 && !tls_dsp_bad && !rechecks,
			      "not the DSP's work: the DSP still trusted");
		} else if (round == 1) {
			check(!t && bad_muls > 0, "the DSP's wrong shared secret: the handshake fails");
			check(r == TLS_RETRY_68030, "tried again: TLS_RETRY_68030");
			check(tls_dsp_bad && rechecks == 1, "the self-test run again, the DSP left alone");
			check(strstr(logged, "the DSP gave a wrong result: using the 68030 (TLS alert ") != 0,
			      "the log says so");
		} else {
			check(t != 0 && bad_muls == 0, "the next handshake: the 68030's curves, and it works");
			check(tls_dsp_recheck == recheck_fails && rechecks == 1, "no self-test again");
		}
		if (round < 2 && t)
			printf("  (round %d connected: %s)\n", round, tls_describe(t));
		if (round == 1 || (round == 0 && !strstr(err, "TLS alert")))
			printf("  (%s)\n", err);
		if (t)
			tls_close(t);
		close(s);
	}
	real_now = 0;
	kill(srv, SIGTERM);
	waitpid(srv, 0, 0);
	return 0;
}

int main(int argc, char **argv)
{
	if (argc >= 3 && !strcmp(argv[1], "roots"))
		roots(argv[2]);
	else if (argc >= 4 && !strcmp(argv[1], "seed"))
		seed(argv[2], atoi(argv[3]));
	else if (argc >= 3 && !strcmp(argv[1], "retry"))
		retry_test(argv[2]);
	else if (argc >= 3 && !strcmp(argv[1], "ahead"))
		ahead_test(argv[2], argc >= 4 && !strcmp(argv[3], "gcm") ? "ECDHE-RSA-AES128-GCM-SHA256" :
			   "ECDHE-RSA-CHACHA20-POLY1305");
	else if (argc >= 3 && !strcmp(argv[1], "dsp"))
		dsp_test(argv[2]);
	else
		return printf("usage: test_tlsfiles roots DIR | seed DIR N | retry DIR | ahead DIR [gcm] | dsp DIR\n"), 2;
	return failed != 0;
}
