/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * tls_ovl.c - the program's side of TLS.OVL (src/tlsovl.h): tls.h's
 * functions, each handed on to the overlay, which is loaded the first
 * time a Direct connection needs it (tls_start, tls_load_anchors) or
 * when the program asks (tls_ovl_load). It takes the place of tls.c and
 * the DSP's files in a program: one program for every Atari, the ST
 * keeping the 140 KB for its data.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tos.h"
#include "plat.h"
#include "util.h"
#include "conn.h"
#include "tls.h"
#include "tlsovl.h"
#include "tlscrypto.h"
#include "ovl.h"

/* the program can make a Direct connection: with TLS.OVL next to it */
const int tls_available = 1;
int tls_tz_minutes;
char tls_seed_path[200];
char tls_sigs_path[200];
char tls_roots_cache[200];
unsigned long (*tls_file_stamp)(const char *path);
long (*tls_read_at)(const char *path, long off, void *buf, long n);
unsigned long (*tls_file_info)(const char *path, long *size);
void (*tls_note)(const char *msg);
void (*tls_log)(const char *msg);
/* TLS.OVL's own: it sets it from its DSP code */
int (*tls_rsa_accel)(unsigned char *x, size_t xlen, const unsigned char *n, size_t nlen,
		     const unsigned char *e, size_t elen);

char tls_ovl_path[200] = "tls.ovl";

static const TLS_OVL *ov;
static void *image;
static int loading;			/* pf_idle runs during the load: not twice */
static int want[2];			/* the DSP: RSA, the curves */

static void now(void *t) { pf_now((PFTIME *)t); }

static const TLS_HOST host = {
	sizeof(TLS_HOST),
	malloc, calloc, realloc, free,
	net_read, net_write,
	pf_open, pf_read, pf_write, pf_seek, pf_close, pf_size, pf_load, pf_save, pf_remove,
	pf_entropy, pf_ms, now,
	conn_log,
	tos_supexec, get_cookie,
	&conn_flowing
};

static long cpu;

int tls_ovl_loaded(void)
{
	return ov != 0;
}

const char *tls_ovl_version(void)
{
	return ov ? ov->version : "";
}

/* the overlay's file: tls_ovl_path. A FireBee build (__mcoldfire__) takes it as it is: its package's tls.ovl
   is TLS.OVL's ColdFire build. A 68000 program on a ColdFire (the _CF_ cookie: a release made before the two
   packages) takes tlsfb.ovl in its folder, TLS.OVL's ColdFire build. The
   programs are 68000 code that FireTOS runs; TLS.OVL's 68030 code can't
   run there (a tester ran EMail with EWeb's TLSFB.OVL renamed, and it
   worked; TLSFB.OVL decided 15 Nov 2026) */
static void ovl_path(char *path, int n)
{
	char *s;
	str_copy(path, tls_ovl_path, n);
#ifdef __mcoldfire__
	/* a FireBee build (its own package, decided 22 Nov 2026: every FireBee
	   file under its standard name): the package's tls.ovl is the ColdFire one, under its standard name */
	return;
#endif
	for (s = path + strlen(path); s > path && s[-1] != '\\' && s[-1] != '/'; s--)
		;
	if ((long)(s - path) + 11 >= n)
		return;
	if (get_cookie(0x5F43465FL)) {		/* '_CF_' */
		strcpy(s, "tlsfb.ovl");
		return;
	}
	/* a 68060 (CT60, CT63): tls060.ovl where it is beside the program, the
	   68030 build's 64-bit mulu.l left out (each a trap into the 060's
	   support package, an exception where there is none: EVideo's 68060
	   stand-in, 8 Dec 2026); else tls.ovl as before. Not on a 68080 (a
	   Vampire), which _CPU may call 60 or 80: it does the 64-bit mulu.l in
	   hardware, so tls.ovl's 68030 code is the faster there (decided 15 Dec
	   2026) */
	if (get_cookie(0x5F435055L) >= 60 && !cpu_is_080()) {	/* '_CPU' */
		char keep[16];
		str_copy(keep, s, sizeof(keep));
		strcpy(s, "tls060.ovl");
		if (pf_size(path) < 0)
			strcpy(s, keep);
	}
}

int tls_ovl_load(char *err, int errlen)
{
	const TLS_OVL *o;
	char path[200];
	const char *name;
	long taken;
	unsigned long t0;
	char msg[80];
	if (ov)
		return 1;
	if (loading) {
		str_copy(err, "TLS.OVL is being loaded", errlen);
		return 0;
	}
	cpu = get_cookie(0x5F435055L);		/* _CPU: 0, 10, 20, 30, 40, 60 */
	if (cpu < 20) {
		str_copy(err, "a Direct connection needs a 68020 or better (a TT, a Falcon): "
			 "use the Gateway", errlen);
		return 0;
	}
	t0 = pf_ms();
	loading = 1;
	ovl_path(path, sizeof(path));
	image = ovl_load_aligned(path, &taken, err, errlen);
	loading = 0;
	if (!image) {
		if (pf_size(path) < 0)
			str_copy(err, path[0] && (strstr(path, "tlsfb") || strstr(path, "TLSFB")) ?
				 "TLSFB.OVL is missing: copy it from the program's release, beside CACERT.PEM" :
				 "TLS.OVL is missing: copy it from the program's release, "
				 "beside CACERT.PEM", errlen);
		return 0;
	}
	ovl_flush();		/* its code was written as data */
	o = image;
	if (o->magic != TLSOVL_MAGIC || o->size < TLSOVL_SIZE_1) {	/* (an older one: its own entries) */
		ovl_free(image);
		image = 0;
		str_copy(err, "TLS.OVL is damaged: copy it again from the release", errlen);
		return 0;
	}
	if (o->major != TLSOVL_MAJOR || !o->init(&host)) {
		snprintf(err, errlen, "TLS.OVL %.7s doesn't suit this program: take the one from its release",
			 o->version);
		ovl_free(image);
		image = 0;
		return 0;
	}
	ov = o;
	/* the file's name in the log (tls060.ovl on a CT63, tlsfb.ovl on a FireBee): a tester's log
	   says which build ran (8 Dec 2026) */
	for (name = path + strlen(path); name > path && name[-1] != '\\' && name[-1] != '/'; name--)
		;
	snprintf(msg, sizeof(msg), "TLS.OVL %.7s loaded from %.12s, %ld KB, %lu ms", ov->version, name,
		 (taken + 1023) / 1024, pf_ms() - t0);
	conn_log("TLS", " -- ", msg, strlen(msg));
	ov->dsp_rsa(want[0]);
	ov->dsp_ec(want[1]);
	return 1;
}

void tls_ovl_unload(void)
{
	if (!ov)
		return;
	ov->free_anchors();
	ov->forget_sessions();
	ov = 0;
	ovl_free(image);
	image = 0;
}

void tls_ovl_dsp(int ec, int use)
{
	want[ec != 0] = use;
	if (ov)
		(ec ? ov->dsp_ec : ov->dsp_rsa)(use);
}

const char *tls_ovl_dsp_state(int ec)
{
	if (!ov)
		return "68030";		/* the DSP is tried when TLS.OVL is loaded */
	return ec ? ov->dsp_ec_state() : ov->dsp_rsa_state();
}

/* the program's settings into the overlay's copies: the hooks every time,
   the paths when they matter (a handshake, the root certificates) */
static void sync(int paths)
{
	const TLS_VARS *v = ov->vars;
	*v->tz_minutes = tls_tz_minutes;
	*v->file_stamp = tls_file_stamp;
	*v->read_at = tls_read_at;
	*v->file_info = tls_file_info;
	*v->note = tls_note;
	*v->log = tls_log;
	*v->idle = pf_idle;
	if (paths) {
		str_copy(v->seed_path, tls_seed_path, sizeof(tls_seed_path));
		str_copy(v->sigs_path, tls_sigs_path, sizeof(tls_sigs_path));
		str_copy(v->roots_cache, tls_roots_cache, sizeof(tls_roots_cache));
	}
}

int tls_load_anchors(const char *path, char *err, int errlen)
{
	if (!tls_ovl_load(err, errlen))
		return 0;
	sync(1);
	return ov->load_anchors(path, err, errlen);
}

int tls_anchor_count(void)
{
	return ov ? ov->anchor_count() : 0;
}

void tls_free_anchors(void)
{
	if (ov) {
		sync(1);
		ov->free_anchors();
	}
}

void tls_forget_sessions(void)
{
	if (ov) {
		sync(1);
		ov->forget_sessions();
	}
}

int tls_ec_fast(void)
{
	return ov && ov->ec_fast();
}

TLS *tls_start(int sock, const char *host_name, int flags, int *retry, char *err, int errlen)
{
	if (retry)
		*retry = 0;
	if (!tls_ovl_load(err, errlen))
		return 0;
	sync(1);
	return ov->start(sock, host_name, flags, retry, err, errlen);
}

long tls_read(TLS *t, void *buf, long max)
{
	if (!ov)
		return -1;
	sync(0);
	return ov->read(t, buf, max);
}

long tls_write(TLS *t, const void *buf, long n)
{
	if (!ov)
		return -1;
	sync(0);
	return ov->write(t, buf, n);
}

void tls_close(TLS *t)
{
	if (ov && t) {
		sync(0);
		ov->close(t);
	}
}

const char *tls_describe(TLS *t)
{
	return ov && t ? ov->describe(t) : "";
}

/* TLS.OVL 1.24's (tls.h); -1 from an older one, which hasn't it: the
   program then has the stack's count alone (conn_waiting) */
long tls_waiting(TLS *t)
{
	if (!ov || !t || !TLSOVL_HAS(ov, waiting))
		return -1;
	return ov->waiting(t);
}

/* ---- TLS.OVL 1.26's cryptography on its own (tlscrypto.h) ----
   An older TLS.OVL hasn't them: tlsc_have() is 0, the hashes give zeros and
   tlsc_modexp -1, and the program says what is missing (EChat: "TLS.OVL 1.26
   or later is needed"). */

int tlsc_have(void)
{
	char err[80];
	if (!ov && !tls_ovl_load(err, sizeof err))
		return 0;
	return TLSOVL_HAS(ov, pbkdf2_end);
}

void tlsc_sha1(const void *a, size_t alen, const void *b, size_t blen, unsigned char out[20])
{
	if (tlsc_have())
		ov->sha1(a, alen, b, blen, out);
	else
		memset(out, 0, 20);
}

void tlsc_sha256(const void *a, size_t alen, const void *b, size_t blen, const void *c, size_t clen,
		 unsigned char out[32])
{
	if (tlsc_have())
		ov->sha256(a, alen, b, blen, c, clen, out);
	else
		memset(out, 0, 32);
}

void tlsc_sha512(const void *d, size_t n, unsigned char out[64])
{
	if (tlsc_have())
		ov->sha512(d, n, out);
	else
		memset(out, 0, 64);
}

void tlsc_aes_ige(const unsigned char key[32], const unsigned char iv[32], unsigned char *data, size_t n,
		  int encrypt)
{
	if (tlsc_have())
		ov->aes_ige(key, iv, data, n, encrypt);
}

int tlsc_modexp(unsigned char *out, const unsigned char *x, const unsigned char *e, size_t elen,
		const unsigned char *m, size_t mlen)
{
	if (!tlsc_have())
		return -1;
	sync(0);
	return ov->modexp(out, x, e, elen, m, mlen);
}

const char *tlsc_modexp_by(void)
{
	return tlsc_have() ? ov->modexp_by() : "";
}

void tlsc_pbkdf2_begin(TLSC_PBKDF2 *j, const void *pass, size_t plen, const void *salt, size_t slen,
		       unsigned long iterations)
{
	if (tlsc_have())
		ov->pbkdf2_begin(j, pass, plen, salt, slen, iterations);
	else
		memset(j, 0, sizeof *j);
}

unsigned long tlsc_pbkdf2_step(TLSC_PBKDF2 *j, unsigned long iterations)
{
	return tlsc_have() ? ov->pbkdf2_step(j, iterations) : 0;
}

void tlsc_pbkdf2_end(TLSC_PBKDF2 *j, unsigned char out[64])
{
	if (tlsc_have())
		ov->pbkdf2_end(j, out);
	else
		memset(out, 0, 64);
}

/* TLS.OVL 1.27's: -1 from an older one (nothing sealed or opened) */
int tlsc_aead(const unsigned char key[32], const unsigned char nonce[12], const void *aad, size_t alen,
	      unsigned char *data, size_t n, unsigned char tag[16], int seal)
{
	if (!tlsc_have() || !TLSOVL_HAS(ov, aead))
		return -1;
	return ov->aead(key, nonce, aad, alen, data, n, tag, seal);
}

/* TLS.OVL 1.28's: -1 from an older one (nothing written) */
int tlsc_random(void *out, size_t n)
{
	if (!tlsc_have() || !TLSOVL_HAS(ov, random_bytes))
		return -1;
	return ov->random_bytes(out, n);
}

/* TLS.OVL 1.31's: nothing from an older one but zeros (the state, the
   hash), as the hashes give with one older than 1.26 */
void tlsc_sha256_begin(TLSC_SHA256 *s)
{
	if (tlsc_have() && TLSOVL_HAS(ov, sha256_end))
		ov->sha256_begin(s);
	else
		memset(s, 0, sizeof *s);
}

void tlsc_sha256_update(TLSC_SHA256 *s, const void *d, size_t n)
{
	if (tlsc_have() && TLSOVL_HAS(ov, sha256_end))
		ov->sha256_update(s, d, n);
}

void tlsc_sha256_end(TLSC_SHA256 *s, unsigned char out[32])
{
	if (tlsc_have() && TLSOVL_HAS(ov, sha256_end))
		ov->sha256_end(s, out);
	else
		memset(out, 0, 32);
}

/* TLS.OVL 1.32's: -1 from an older one (nothing written), as tlsc_random */
int tlsc_random_fast(void *out, size_t n)
{
	if (!tlsc_have() || !TLSOVL_HAS(ov, random_fast))
		return -1;
	return ov->random_fast(out, n);
}
