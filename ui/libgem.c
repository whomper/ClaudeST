/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * libgem.c - the media library's window on GEM (libgem.h): EPlay's
 * libhost.c, its GEM side call for call (the window, the redraws gathered
 * into one, a press and its double click timed as click.c does, the
 * pictures made once into the screen's own form and blitted a pen at a
 * time), its network through common's http.c in place of EPlay's own
 * (stream.c's parsers): the key sent only to the account's server, kept
 * connections, the app's sound fed while a request waits (pf_idle, as
 * conn.c calls it in its waits).
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdarg.h>
#include "tos.h"
#include "plat.h"
#include "gemui.h"
#include "click.h"
#include "alert.h"
#include "busy.h"
#include "util.h"
#include "http.h"
#include "pic.h"
#include "scrfmt.h"
#include "picpens.h"
#include "libgem.h"

#define LKIND (NAME | CLOSER | MOVER | SIZER | UPARROW | DNARROW | VSLIDE)

static const ML_GEMDEF *D;
static const ML_WINOPS *L;		/* the window's logic, once there */
static short lw = -1;
static GRECT lg_work;
static ML_HOST host;

extern short ap_id;		/* (the app's: its messages to itself) */

static void logf_(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void logf_(const char *fmt, ...)
{
	char b[200];
	va_list ap;
	if (!D || !D->log)
		return;
	va_start(ap, fmt);
	vsnprintf(b, sizeof(b), fmt, ap);
	va_end(ap);
	D->log(b);
}

static int cut(const GRECT *a, GRECT *b)	/* b to its part in a: 0 none */
{
	short x2 = (short)(a->x + a->w < b->x + b->w ? a->x + a->w : b->x + b->w);
	short y2 = (short)(a->y + a->h < b->y + b->h ? a->y + a->h : b->y + b->h);
	if (a->x > b->x)
		b->x = a->x;
	if (a->y > b->y)
		b->y = a->y;
	b->w = (short)(x2 - b->x);
	b->h = (short)(y2 - b->y);
	return b->w > 0 && b->h > 0;
}

/* ---- the app's sound fed while the network or a picture waits ---- */

static unsigned long fed_at;
static int feeding;

static void feed(void)
{
	if (!D->feed || feeding || pf_ms() - fed_at < 30)
		return;
	feeding = 1;
	D->feed();
	feeding = 0;
	fed_at = pf_ms();
}

static void wait_idle(void)
{
	feed();
	busy_idle();
}

/* pf_idle the feed's while a request is out (conn.c calls it in its
   waits), and back after */
static void (*was_idle)(void);
static int out_n;

static void out_begin(void)
{
	if (!out_n++) {
		was_idle = pf_idle;
		pf_idle = wait_idle;
		fed_at = pf_ms();
		busy_bee(1);
	}
}

static void out_end(void)
{
	if (out_n && !--out_n) {
		busy_bee(0);
		pf_idle = was_idle;
	}
}

/* ---- the network ---- */

static void agent(void)
{
	snprintf(http_user_agent, sizeof(http_user_agent), "%s/%s (Atari)", D->app, D->version);
}

/* the host of an address (http://192.168.1.x:8096: 192.168.1.x) */
static void host_of(const char *url, char *h, int n)
{
	const char *p = strstr(url, "://"), *e;
	p = p ? p + 3 : url;
	for (e = p; *e && *e != ':' && *e != '/' && *e != '?'; e++)
		;
	if (e - p >= n)
		e = p + n - 1;
	memcpy(h, p, (size_t)(e - p));
	h[e - p] = 0;
}

int mlg_http(const char *server, const ML_REQ *r, long max, char **data, long *len, int *status, char *why, int wn)
{
	char *url, h[128];
	size_t n = strlen(server) + strlen(r->path) + 1;
	HTTPREQ q;
	HTTPRESP rs;
	SBUF b;
	int ok;
	*data = 0;
	*len = 0;
	*status = 0;
	if (D->net && !D->net(why, wn))
		return 0;
	if (!(url = malloc(n))) {
		str_copy(why, "there isn't the memory for it", wn);
		return 0;
	}
	snprintf(url, n, "%s%s", server, r->path);
	host_of(server, h, (int)sizeof(h));
	memset(&q, 0, sizeof(q));
	q.url = url;
	q.auth = r->auth[0] ? r->auth : 0;
	q.auth_host = h;
	q.post = r->post ? r->body : 0;
	q.timeout_ms = 15000;
	sb_init(&b);
	agent();
	out_begin();
	ok = http_request(&q, &b, max, &rs, why, wn);
	out_end();
	free(url);
	if (!ok) {
		sb_free(&b);
		return 0;
	}
	*status = rs.status;
	*len = b.len;
	*data = sb_steal(&b);
	if (!*data) {
		str_copy(why, "there isn't the memory for it", wn);
		return 0;
	}
	return 1;
}

typedef struct {
	int (*piece)(void *ud, const char *p, long n);
	void *ud;
	long left;
} FETCH;

static int fetch_piece(void *u, const char *p, long n)
{
	FETCH *f = u;
	if (n > f->left)
		n = f->left;
	f->left -= n;
	if (n > 0 && !f->piece(f->ud, p, n))
		return HTTP_SINK_ENOUGH;	/* (the reader has what it wants) */
	return f->left > 0 ? 0 : HTTP_SINK_ENOUGH;
}

int mlg_fetch(const char *url, long max, int (*piece)(void *ud, const char *p, long n), void *ud, char *why, int wn)
{
	FETCH f;
	HTTPRESP rs;
	SBUF b;
	int ok;
	if (D->net && !D->net(why, wn))
		return 0;
	f.piece = piece;
	f.ud = ud;
	f.left = max;
	sb_init(&b);
	agent();
	out_begin();
	http_sink(fetch_piece, &f);
	ok = http_get(url, HTTP_ANY, 0, 0, &b, 2 * HTTP_SINK_PIECE, &rs, why, wn);
	http_sink(0, 0);
	out_end();
	sb_free(&b);
	if (ok && rs.status / 100 != 2) {
		snprintf(why, (size_t)wn, "answered %d", rs.status);
		ok = 0;
	}
	return ok;
}

/* ---- the host's calls ---- */

static void *h_alloc(long n)
{
	return n > 0 ? malloc((size_t)n) : 0;
}

static void h_release(void *p)
{
	free(p);
}

static int h_adapter(void)
{
	return D->adapter();
}

static ML_ACCOUNT *h_account(void)
{
	return D->account();
}

static void h_saved(void)
{
	D->account_saved();
}

static void h_title(const char *s)
{
	if (lw > 0)
		wind_set_str(lw, WF_NAME, s);
}

static void h_slider(long top, long shown, long total)
{
	short size = total > shown ? (short)(shown * 1000 / total) : 1000;
	short pos = total > shown ? (short)(top * 1000 / (total - shown)) : 0;
	if (lw <= 0)
		return;
	wind_set(lw, WF_VSLSIZE, size, 0, 0, 0);
	wind_set(lw, WF_VSLIDE, pos, 0, 0, 0);
}

/* the parts asked to be drawn again since the last WM_REDRAW to itself,
   as one area: several asks in one turn draw once (each had drawn the
   window: it flickered, 29 Nov 2026) */
static GRECT pend;
static int pending;

static void join(GRECT *a, const GRECT *b)
{
	short x2 = (short)(a->x + a->w), y2 = (short)(a->y + a->h);
	if (b->x + b->w > x2)
		x2 = (short)(b->x + b->w);
	if (b->y + b->h > y2)
		y2 = (short)(b->y + b->h);
	if (b->x < a->x)
		a->x = b->x;
	if (b->y < a->y)
		a->y = b->y;
	a->w = (short)(x2 - a->x);
	a->h = (short)(y2 - a->y);
}

static void h_redraw(short x, short y, short w, short h)
{
	short m[8];
	GRECT a;
	if (lw <= 0 || w <= 0 || h <= 0)
		return;
	a.x = (short)(lg_work.x + x);
	a.y = (short)(lg_work.y + y);
	a.w = w;
	a.h = h;
	if (pending) {
		join(&pend, &a);
		return;
	}
	pend = a;
	pending = 1;
	m[0] = WM_REDRAW;
	m[1] = ap_id;
	m[2] = 0;
	m[3] = lw;
	m[4] = a.x;
	m[5] = a.y;
	m[6] = w;
	m[7] = h;
	appl_write(ap_id, 16, m);
}

static void rect(GRECT *r, short x, short y, short w, short h)
{
	r->x = (short)(lg_work.x + x);
	r->y = (short)(lg_work.y + y);
	r->w = w;
	r->h = h;
}

static void h_fill(short x, short y, short w, short h, int black)
{
	GRECT r;
	rect(&r, x, y, w, h);
	if (w > 0 && h > 0)
		fill(&r, black ? 1 : 0);
}

static void h_frame(short x, short y, short w, short h)
{
	GRECT r;
	rect(&r, x, y, w, h);
	if (w > 1 && h > 1)
		frame(&r, 1);
}

static void h_line(short x1, short y1, short x2, short y2)
{
	line_col((short)(lg_work.x + x1), (short)(lg_work.y + y1), (short)(lg_work.x + x2), (short)(lg_work.y + y2), 1);
}

static void h_text(short x, short y, const char *s, short most, int style)
{
	long n = (long)strlen(s);
	short cols = most > 0 ? most : (short)n;
	if (D->text) {
		D->text((short)(lg_work.x + x), (short)(lg_work.y + y), s, n, cols, style);
		return;
	}
	text_at((short)(lg_work.x + x), (short)(lg_work.y + y), s, n, cols,
		(short)(((style & LT_BOLD) ? TX_BOLD : 0) | ((style & LT_INVERSE) ? TX_INVERSE : 0) |
			((style & LT_GREY) ? TX_DIM : 0)));
}

/* ---- the rows' pictures: fetched one a turn (mlg_step), made once into
   the screen's own form (true colour: each pixel in its format, scrfmt.h;
   else dithered to the pens as the VDI has them now and blitted a pen at
   a time), kept while the window is open and the pens stay; asked for
   again as rows are drawn ---- */

#define LP_N 64			/* pictures kept (the oldest drawn goes) */
#define LP_MAX (64L * 1024)	/* a picture's file, at most */

enum { LP_FREE, LP_WANT, LP_READY, LP_FAILED };
typedef struct {
	unsigned long key, used;	/* its address's hash; the turn it was last drawn */
	short st, side, wpl;
	short x, y;			/* where it was last asked for (drawn again there when it comes) */
	void *form;
	char url[400];
} LPIC;
static LPIC *lp;
static unsigned long lp_turn;
static GRECT lp_clip;			/* the rectangle being drawn (redraw's) */

/* the pens' colours as the pictures were dithered to them: made at the
   first picture after an open or mlg_palette_changed */
static PIC_PAL pal;
static int pal_made;
static SCRFMT sf;
static int sf_made, sf_ok;

static const SCRFMT *scr_fmt(void)
{
	if (!sf_made) {
		static short info[272];
		int has = planes > 8 && vq_scrninfo(vdi_h, info);
		sf_made = 1;
		sf_ok = scrfmt_set(&sf, planes, has ? info : 0);
	}
	return sf_ok ? &sf : 0;
}

static int form_bits(void)
{
	const SCRFMT *f;
	if (planes <= 8)
		return planes;
	f = scr_fmt();
	return f ? f->bytes * 8 : 16;
}

/* the pens as they are: all of them, but those an app's picture holds now
   on 256 colours (picpens.h: 192 on, while its window is on top) */
static void pal_make(void)
{
	static unsigned char c3[256][3];
	short i, n = planes >= 8 ? 256 : (short)(1 << planes), c[3];
	if (planes >= 8 && picpens_held())
		n = PICPENS_FIRST;
	for (i = 0; i < n; i++) {
		vq_color(vdi_h, i, c);
		c3[i][0] = (unsigned char)(c[0] * 255L / 1000);
		c3[i][1] = (unsigned char)(c[1] * 255L / 1000);
		c3[i][2] = (unsigned char)(c[2] * 255L / 1000);
	}
	pic_pal_init(&pal, n, (const unsigned char (*)[3])c3);
	if (D->soft)
		pic_pal_soft(&pal, D->soft);
	pal_made = 1;
}

static void pal_forget(void)
{
	if (pal_made)
		pic_pal_free(&pal);
	pal_made = 0;
}

static unsigned long lp_key(const char *s)
{
	unsigned long h = 2166136261UL;
	for (; *s; s++)
		h = (h ^ (unsigned char)*s) * 16777619UL;
	return h;
}

static void lp_drop(LPIC *e)
{
	free(e->form);
	memset(e, 0, sizeof(*e));
}

static void lp_free_all(void)
{
	int i;
	if (lp) {
		for (i = 0; i < LP_N; i++)
			lp_drop(&lp[i]);
		free(lp);
		lp = 0;
	}
	pal_forget();
}

static LPIC *lp_find(const char *url, int make)
{
	unsigned long k = lp_key(url);
	int i, old = 0;
	if (!lp && (!make || !(lp = calloc(LP_N, sizeof(LPIC)))))
		return 0;
	for (i = 0; i < LP_N; i++)
		if (lp[i].st != LP_FREE && lp[i].key == k && !strcmp(lp[i].url, url))
			return &lp[i];
	if (!make)
		return 0;
	for (i = 0; i < LP_N; i++) {
		if (lp[i].st == LP_FREE) {
			old = i;
			break;
		}
		if (lp[i].used < lp[old].used)
			old = i;
	}
	lp_drop(&lp[old]);
	lp[old].key = k;
	str_copy(lp[old].url, url, sizeof(lp[old].url));
	return &lp[old];
}

typedef struct {
	unsigned char *b;
	long n;
} LPREAD;

static int lp_piece(void *ud, const char *p, long n)
{
	LPREAD *r = ud;
	if (r->n + n > LP_MAX)
		return 0;
	memcpy(r->b + r->n, p, (size_t)n);
	r->n += n;
	return 1;
}

static int lp_poll(void)
{
	feed();
	return 1;
}

/* the picture's pixels into its form, the screen's own: in true colour
   each pixel in its format; else dithered to the pens and blitted a pen
   at a time, each pen's mask made from its own pixels alone */
static int lp_make(LPIC *e, const PIC *p)
{
	short side = e->side, wpl = e->wpl;
	long n = (long)wpl * 2 * side * form_bits(), i;
	if (planes > 8 && !scr_fmt())
		return 0;
	if (!(e->form = calloc(1, (size_t)n)))
		return 0;
	if (planes > 8) {
		const SCRFMT *f = scr_fmt();
		short y;
		for (y = 0; y < side; y++)
			scrfmt_row(f, p->px + (long)y * side, side,
				   (unsigned char *)e->form + (long)y * wpl * 16 * f->bytes);
		return 1;
	}
	if (!pal_made)
		pal_make();
	{
		long total = (long)side * side;
		unsigned char *pens = malloc((size_t)total);
		unsigned short *m = calloc(1, (size_t)wpl * 2 * side), *at = malloc((size_t)total * 2);
		long start[257];
		int pen, ok = pens && m && at && pic_dither(p, &pal, pens);
		if (ok) {
			/* (the pixels sorted by pen once: a pen's mask from its own,
			   not a pass over the whole picture for each of up to 256) */
			memset(start, 0, sizeof(start));
			for (i = 0; i < total; i++)
				start[pens[i] + 1]++;
			for (pen = 0; pen < 256; pen++)
				start[pen + 1] += start[pen];
			{
				long fl[256];
				memcpy(fl, start, sizeof(fl));
				for (i = 0; i < total; i++)
					at[fl[pens[i]]++] = (unsigned short)i;
			}
		}
		for (pen = 0; ok && pen < 256; pen++) {
			MFDB src, dst;
			short pxy[8], colors[2];
			long k;
			if (start[pen] == start[pen + 1])
				continue;
			memset(m, 0, (size_t)wpl * 2 * side);
			for (k = start[pen]; k < start[pen + 1]; k++) {
				short y = (short)(at[k] / side), x = (short)(at[k] % side);
				m[y * wpl + (x >> 4)] |= (unsigned short)(0x8000 >> (x & 15));
			}
			memset(&src, 0, sizeof(src));
			memset(&dst, 0, sizeof(dst));
			src.fd_addr = m;
			src.fd_w = dst.fd_w = (short)(wpl * 16);
			src.fd_h = dst.fd_h = side;
			src.fd_wdwidth = dst.fd_wdwidth = wpl;
			src.fd_nplanes = 1;
			dst.fd_addr = e->form;
			dst.fd_nplanes = planes;
			pxy[0] = pxy[1] = pxy[4] = pxy[5] = 0;
			pxy[2] = pxy[3] = pxy[6] = pxy[7] = (short)(side - 1);
			colors[0] = (short)pen;
			colors[1] = 0;
			vrt_cpyfm(vdi_h, 2, pxy, &src, &dst, colors);	/* (transparent: that pen's pixels) */
			feed();
		}
		free(pens);
		free(m);
		free(at);
		return ok;
	}
}

/* the next picture wanted: fetched, unpacked to its size and made; its
   place in the window drawn again. 1 when one was done */
static int lp_step(void)
{
	LPIC *e = 0;
	LPREAD r;
	PIC *p;
	char why[96];
	int i, w;
	if (!lp || lw <= 0)
		return 0;
	for (i = 0; i < LP_N; i++)
		if (lp[i].st == LP_WANT && (!e || lp[i].used > e->used))
			e = &lp[i];	/* (the one drawn last: what is shown now) */
	if (!e)
		return 0;
	e->st = LP_FAILED;		/* (whatever comes: not asked again) */
	if (!(r.b = malloc((size_t)LP_MAX)))
		return 1;
	r.n = 0;
	why[0] = 0;
	{
		/* (the sound fed through the fetch's waits and the unpacking;
		   the CPU unpacks it, the DSP left to the app) */
		int (*was_poll)(void) = pic_poll, was_rows = pic_scale_poll_rows;
		const PIC_DSP *was_dsp = pic_dsp;
		mlg_fetch(e->url, LP_MAX, lp_piece, &r, why, (int)sizeof(why));
		out_begin();
		pic_poll = lp_poll;
		pic_scale_poll_rows = 1;
		pic_dsp = 0;
		p = r.n > 0 ? pic_decode(r.b, r.n, e->side, e->side, 4000000L, &w) : 0;
		free(r.b);
		if (p) {
			if (lp_make(e, p))
				e->st = LP_READY;
			pic_free(p);
		}
		pic_poll = was_poll;
		pic_scale_poll_rows = was_rows;
		pic_dsp = was_dsp;
		out_end();
	}
	if (e->st == LP_READY)
		h_redraw(e->x, e->y, e->side, e->side);
	else
		logf_("the library's picture %.60s...: %s", e->url, r.n > 0 ? "not one that can be shown" : why);
	return 1;
}

static int h_picture(const char *url, short x, short y, short px)
{
	LPIC *e = lp_find(url, 1);
	GRECT a;
	MFDB src, dst;
	short pxy[8];
	if (!e)
		return 0;
	e->used = ++lp_turn;
	e->x = x;
	e->y = y;
	if (e->st == LP_FREE || e->side != px) {
		if (e->st == LP_READY) {
			free(e->form);
			e->form = 0;
		}
		e->st = LP_WANT;
		e->side = px;
		e->wpl = (short)((px + 15) / 16);
		return 0;
	}
	if (e->st != LP_READY)
		return 0;
	rect(&a, x, y, px, px);
	if (!cut(&lp_clip, &a))
		return 1;
	memset(&src, 0, sizeof(src));
	memset(&dst, 0, sizeof(dst));
	src.fd_addr = e->form;
	src.fd_w = (short)(e->wpl * 16);
	src.fd_h = px;
	src.fd_wdwidth = e->wpl;
	src.fd_nplanes = planes;
	pxy[0] = (short)(a.x - lg_work.x - x);
	pxy[1] = (short)(a.y - lg_work.y - y);
	pxy[2] = (short)(pxy[0] + a.w - 1);
	pxy[3] = (short)(pxy[1] + a.h - 1);
	pxy[4] = a.x;
	pxy[5] = a.y;
	pxy[6] = (short)(a.x + a.w - 1);
	pxy[7] = (short)(a.y + a.h - 1);
	vro_cpyfm(vdi_h, 3, pxy, &src, &dst);	/* S_ONLY */
	return 1;
}

void mlg_palette_changed(void)
{
	int i;
	pal_forget();
	if (!lp)
		return;
	for (i = 0; i < LP_N; i++)
		if (lp[i].st == LP_READY || lp[i].st == LP_FAILED) {
			free(lp[i].form);
			lp[i].form = 0;
			lp[i].st = LP_WANT;	/* (made again when it is drawn: what shows first) */
		}
	if (lw > 0)
		h_redraw(0, 0, lg_work.w, lg_work.h);
}

static int h_play(const char *const *lines, const ML_ITEM *const *items, int n, int how)
{
	return D->play(lines, items, n, how);
}

static void h_shut(void)
{
	mlg_close();
}

static long h_load(const char *name, char **data)
{
	char path[200];
	long h, n;
	char *b;
	*data = 0;
	snprintf(path, sizeof(path), "%s%s", D->dir(), name);
	if ((h = Fopen(path, 0)) < 0)
		return -1;
	n = Fseek(0, (short)h, 2);
	Fseek(0, (short)h, 0);
	if (n < 0 || n > 512L * 1024 || !(b = malloc((size_t)n + 1))) {
		Fclose((short)h);
		return -1;
	}
	if (Fread((short)h, n, b) != n) {
		free(b);
		Fclose((short)h);
		return -1;
	}
	Fclose((short)h);
	b[n] = 0;
	*data = b;
	return n;
}

static int h_save(const char *name, const char *data, long n)
{
	char path[200];
	long h;
	int ok;
	snprintf(path, sizeof(path), "%s%s", D->dir(), name);
	if ((h = Fcreate(path, 0)) < 0) {
		logf_("%s not written (%ld)", name, h);
		return 0;
	}
	ok = Fwrite((short)h, n, data) == n;
	Fclose((short)h);
	if (!ok)
		logf_("%s not written whole", name);
	return ok;
}

static void h_alert(const char *t)
{
	alert(1, "[1][%s][ OK ]", t);
}

static void h_busy(int on)
{
	busy_bee(on);
}

void mlg_init(const ML_GEMDEF *d)
{
	D = d;
	memset(&host, 0, sizeof(host));
	host.major = ML_WIN_MAJOR;
	host.size = (short)sizeof(ML_HOST);
	host.app = d->app;
	host.version = d->version;
	host.tabs = d->tabs;
	host.ntabs = d->ntabs;
	host.alloc = h_alloc;
	host.release = h_release;
	host.adapter = h_adapter;
	host.account = h_account;
	host.account_saved = h_saved;
	host.http = mlg_http;
	host.title = h_title;
	host.slider = h_slider;
	host.redraw = h_redraw;
	host.fill = h_fill;
	host.frame = h_frame;
	host.line = h_line;
	host.text = h_text;
	host.picture = h_picture;
	host.play = h_play;
	host.shut = h_shut;
	host.load = h_load;
	host.save = h_save;
	host.fetch = mlg_fetch;
	host.alert = h_alert;
	host.busy = h_busy;
	host.fcw = d->fcw;
	host.fch = d->fch;
	host.fsys = d->fsys;
	host.list = d->list;
	ml_app(d->app, d->version);
}

/* the window's logic, there and started once */
static int load(char *why, int wn)
{
	const ML_WINOPS *o;
	if (L)
		return 1;
	if (!(o = D->ops(why, wn)))
		return 0;
	host.cw = cw;
	host.ch = ch;
	if (!o->init(&host)) {
		str_copy(why, "The library's code isn't this program's: copy it from its release.", wn);
		return 0;
	}
	L = o;
	return 1;
}

int mlg_stream(const char *line, long at_ms, char *url, int n, char *why, int wn)
{
	if (!load(why, wn))
		return -1;
	return L->stream(line, at_ms, url, n);
}

int mlg_signin(int adapter, ML_ACCOUNT *a, const char *password, char *why, int wn)
{
	int ok;
	if (!a->device[0]) {
		/* this Atari's name to the server, made once: the server lists
		   its devices by it */
		snprintf(a->device, sizeof(a->device), "atari-%08lx",
			 ((unsigned long)tos_ms() * 2654435761UL ^ (unsigned long)a ^ (unsigned long)desk_w << 20) &
				 0xffffffffUL);
	}
	if (!load(why, wn))
		return 0;
	ok = L->signin(adapter, a, password, why, wn);
	return ok;
}

void mlg_heard(const char *line, long ms, long rate)
{
	if (L)
		L->heard(line, ms, rate);
}

long mlg_heard_at(const char *line, long *rate)
{
	char why[100];
	*rate = 0;
	if (!load(why, (int)sizeof(why)))
		return 0;
	return L->heard_at(line, rate);
}

int mlg_picture(const char *line, int px, char *url, int n)
{
	char why[100];
	if (!load(why, (int)sizeof(why)))
		return -1;
	return L->picture(line, px, url, n);
}

int mlg_report(const char *line, long at_ms, int ended, char *why, int wn)
{
	if (!load(why, wn))
		return 0;
	return L->report(line, at_ms, ended, why, wn);
}

int mlg_is_open(void)
{
	return lw > 0;
}

int mlg_open(void)
{
	char why[120];
	short w, h, x, y, bw, bh;
	if (!load(why, sizeof(why))) {
		alert(1, "[3][%s][ OK ]", why);
		return 0;
	}
	if (lw > 0) {
		wind_set(lw, WF_TOP, 0, 0, 0, 0);
		return 1;
	}
	L->open(&w, &h);
	wind_calc(0, LKIND, 0, 0, w, h, &x, &y, &bw, &bh);
	if (bw > desk_w)
		bw = desk_w;
	if (bh > desk_h)
		bh = desk_h;
	x = (short)(desk_x + desk_w - bw);	/* (beside the app: the desk's right) */
	y = desk_y;
	{
		/* (where it was last, its size too, if that is still on the
		   desk: 30 Nov 2026) */
		short sx, sy, sw, sh;
		if (D->place && D->place(&sx, &sy, &sw, &sh) && sw <= desk_w && sh <= desk_h && sx >= desk_x &&
		    sy >= desk_y && sx + sw <= desk_x + desk_w && sy + sh <= desk_y + desk_h) {
			x = sx;
			y = sy;
			bw = sw;
			bh = sh;
		}
	}
	pending = 0;
	lw = wind_create(LKIND, desk_x, desk_y, desk_w, desk_h);
	if (lw <= 0) {
		lw = -1;
		alert(1, "[3][%s][ OK ]", D->no_window ? D->no_window :
		      "No window is left for the library:|close one, then try again.");
		return 0;
	}
	wind_set_str(lw, WF_NAME, D->title ? D->title : " Library ");
	x = wind_x8(LKIND, x, y, bw, bh);
	wind_open(lw, x, y, bw, bh);
	wind_get(lw, WF_WORKXYWH, &lg_work.x, &lg_work.y, &lg_work.w, &lg_work.h);
	if (D->nf) {
		char l[80];
		snprintf(l, sizeof(l), "%s %d %d %d %d\n", D->nf, x, y, bw, bh);
		nf_debug(l);		/* (the rigs') */
	}
	L->sized(lg_work.w, lg_work.h);
	return 1;
}

/* the window's place kept for the INF, and whether it is open: at a
   close (closed) and as the app quits (open still) */
static void keep_place(int open)
{
	short x, y, w, h;
	if (lw <= 0 || !D->set_place)
		return;
	wind_get(lw, WF_CURRXYWH, &x, &y, &w, &h);
	D->set_place(x, y, w, h, open);
}

void mlg_quitting(void)
{
	keep_place(1);
	http_close_all();
}

void mlg_close(void)
{
	keep_place(0);
	if (lw > 0) {
		wind_close(lw);
		wind_delete(lw);
	}
	lw = -1;
	lp_free_all();			/* (the rows' pictures: asked again at the next open) */
	http_close_all();		/* (the server's kept line let go) */
	if (L)
		L->close();
}

static void redraw(const GRECT *area)
{
	GRECT r;
	wind_update(BEG_UPDATE);
	graf_mouse(M_OFF, 0);
	if (D->forget)
		D->forget();
	wind_get(lw, WF_FIRSTXYWH, &r.x, &r.y, &r.w, &r.h);
	while (r.w && r.h) {
		GRECT c = r;
		if (cut(area, &c) && cut(&lg_work, &c)) {
			clip_on(&c);
			lp_clip = c;
			L->draw((short)(c.x - lg_work.x), (short)(c.y - lg_work.y), c.w, c.h);
			if (D->font_back)
				D->font_back();	/* (the system font again: the AES's and the app's other text) */
		}
		wind_get(lw, WF_NEXTXYWH, &r.x, &r.y, &r.w, &r.h);
	}
	clip_off();
	if (D->forget)
		D->forget();
	graf_mouse(M_ON, 0);
	wind_update(END_UPDATE);
}

int mlg_message(short *msg)
{
	if (lw <= 0 || msg[3] != lw)
		return 0;
	switch (msg[0]) {
	case WM_REDRAW: {
		GRECT a;
		a.x = msg[4];
		a.y = msg[5];
		a.w = msg[6];
		a.h = msg[7];
		if (pending) {		/* (the area gathered since its own was sent: one redraw of both) */
			pending = 0;
			join(&a, &pend);
		}
		redraw(&a);
		break;
	}
	case WM_TOPPED:
		wind_set(lw, WF_TOP, 0, 0, 0, 0);
		break;
	case WM_BOTTOMED:
		wind_set(lw, WF_BOTTOM, 0, 0, 0, 0);
		break;
	case WM_CLOSED:
		mlg_close();
		break;
	case WM_MOVED:
		msg[4] = wind_x8(LKIND, msg[4], msg[5], msg[6], msg[7]);
		wind_set(lw, WF_CURRXYWH, msg[4], msg[5], msg[6], msg[7]);
		wind_get(lw, WF_WORKXYWH, &lg_work.x, &lg_work.y, &lg_work.w, &lg_work.h);
		break;
	case WM_SIZED:
		wind_set(lw, WF_CURRXYWH, msg[4], msg[5], msg[6], msg[7]);
		wind_get(lw, WF_WORKXYWH, &lg_work.x, &lg_work.y, &lg_work.w, &lg_work.h);
		L->sized(lg_work.w, lg_work.h);
		break;
	case WM_ARROWED:
		L->scroll(msg[4] == WA_UPPAGE ? LS_PAGEUP : msg[4] == WA_DNPAGE ? LS_PAGEDOWN :
			  msg[4] == WA_UPLINE ? LS_UP : LS_DOWN, 0);
		break;
	case WM_VSLID:
		L->scroll(LS_TO, msg[4]);
		break;
	default:
		return 0;
	}
	return 1;
}

static int on_top(void)
{
	short t, d;
	wind_get(0, WF_TOP, &t, &d, &d, &d);
	return lw > 0 && t == lw;
}

int mlg_key(const AEVENT *ev)
{
	/* (no window: no AES call, the app's keys as they were; Control:
	   the app's own shortcuts) */
	if (lw <= 0 || (ev->kstate & 4) || !on_top())
		return 0;
	return L->key((short)(ev->kreturn & 0xff), (short)((ev->kreturn >> 8) & 0xff), ev->kstate);
}

/* a press in the window: done on the press (a row picked, a button, a
   tab); then its release waited for, and a second press timed as click.c
   does for the app's list (30 Nov 2026: an app that asks the AES for one
   click has, under TOS, a double click as two presses of one each): the
   row's own action */
#define LW_PRESS 0x4c57			/* (click.c's id for the window's presses) */

int mlg_button(const AEVENT *ev, void (*idle)(void), void (*msg)(short *m))
{
	short x, y, dx, dy;
	int dbl;
	GRECT r;
	if (lw <= 0 || wind_find(ev->mx, ev->my) != lw)
		return 0;
	if (!on_top()) {
		wind_set(lw, WF_TOP, 0, 0, 0, 0);
		return 1;
	}
	if (ev->mx < lg_work.x || ev->my < lg_work.y || ev->mx >= lg_work.x + lg_work.w || ev->my >= lg_work.y + lg_work.h)
		return 1;
	x = (short)(ev->mx - lg_work.x);
	y = (short)(ev->my - lg_work.y);
	dbl = (ev->mbutton & 1) && press_double(LW_PRESS, ev->mx, ev->my);
	L->click(x, y, 1, ev->kstate);
	if (!(ev->mbutton & 1) || lw <= 0)
		return 1;
	r = lg_work;
	if (press_track(&r, ev->mx, ev->my, idle, msg, &dx, &dy) == PRESS_IN && dbl && lw > 0)
		L->click(x, y, 2, ev->kstate);	/* (only a row takes a second press) */
	return 1;
}

void mlg_step(void)
{
	if (lw > 0 && L && !L->step())
		lp_step();		/* (the rows first, then their pictures) */
}

/* Options > Font...: the rows' new cell, the window laid out and drawn
   again (its rows' height changes) */
void mlg_font_changed(short fcw, short fch, short fsys)
{
	host.fcw = fcw;
	host.fch = fch;
	host.fsys = fsys;
	if (L && lw > 0) {
		wind_get(lw, WF_WORKXYWH, &lg_work.x, &lg_work.y, &lg_work.w, &lg_work.h);
		L->sized(lg_work.w, lg_work.h);
	}
}
