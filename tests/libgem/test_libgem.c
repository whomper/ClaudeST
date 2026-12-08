/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * test_libgem.c - ui/libgem.c on the build machine: a stand-in AES and VDI
 * that record what it asks, a scripted network under common's http.c (one
 * canned answer a connection), and a stand-in window logic (ML_WINOPS)
 * that asks the host as libwin.c does. The request to the server (its
 * key to the server's host only, a POST's body, the status, the
 * User-Agent, the app's sound fed while it waits and pf_idle given back),
 * a document fetched in pieces and stopped by its reader or at its most;
 * the window at its saved place or the desk's right, its rigs' line, the
 * redraws asked in one turn drawn once, the place kept at a close and as
 * the app quits, keys only when on top; a row's picture fetched, unpacked
 * and dithered to the pens as they are, blitted, and made again after the
 * pens changed (192 on held by a picture: not used). make test
 */
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include "plat.h"
#include "gemui.h"
#include "click.h"
#include "busy.h"
#include "pic.h"
#include "picpens.h"
#include "http.h"
#include "libgem.h"

static int fails, checks;

static void check(int ok, const char *what)
{
	checks++;
	if (!ok) {
		fails++;
		printf("FAIL %s\n", what);
	}
}

/* ---- the app's globals and drawing ---- */

short vdi_h = 1, cw = 8, ch = 16, scr_w = 640, scr_h = 480, desk_x = 0, desk_y = 19, desk_w = 640, desk_h = 461,
      planes = 4;
short gl_wchar = 8, gl_hchar = 16, ap_id = 5;
static int n_fill, n_text, n_clip;
void fill(GRECT *r, short color) { (void)r, (void)color; n_fill++; }
void frame(GRECT *r, short color) { (void)r, (void)color; }
void hline(short x1, short x2, short y) { (void)x1, (void)x2, (void)y; }
void line_col(short x1, short y1, short x2, short y2, short color) { (void)x1, (void)y1, (void)x2, (void)y2, (void)color; }
void text_at(short x, short y, const char *s, long n, short cols, short flags) { (void)x, (void)y, (void)s, (void)n, (void)cols, (void)flags; n_text++; }
void clip_on(GRECT *r) { (void)r; n_clip++; }
void clip_off(void) {}
void font_sys_push(void) {}
void font_sys_pop(void) {}
void *st_ram(long n) { (void)n; return 0; }

/* ---- the VDI ---- */
static short pens[256][3];
static int n_vq, n_blit, n_trans;
void vq_color(short h, short i, short *rgb) { (void)h; memcpy(rgb, pens[i], sizeof(pens[i])); n_vq++; }
void vs_color(short h, short i, const short *rgb) { (void)h; memcpy(pens[i], rgb, sizeof(pens[i])); }
short vq_scrninfo(short h, short *w) { (void)h, (void)w; return 0; }
void vro_cpyfm(short h, short mode, const short *pxy, MFDB *s, MFDB *d) { (void)h, (void)mode, (void)pxy, (void)s, (void)d; n_blit++; }
void vrt_cpyfm(short h, short mode, const short *pxy, MFDB *s, MFDB *d, const short *c) { (void)h, (void)mode, (void)pxy, (void)s, (void)d, (void)c; n_trans++; }

/* ---- the AES ---- */
static GRECT win;
static int opened, top_is = 3;
static short sent_msg[8];
static int n_sent;
short wind_create(short kind, short x, short y, short w, short h) { (void)kind, (void)x, (void)y, (void)w, (void)h; return 3; }
short wind_open(short wh, short x, short y, short w, short h) { (void)wh; win.x = x, win.y = y, win.w = w, win.h = h; opened = 1; return 1; }
short wind_close(short wh) { (void)wh; opened = 0; return 1; }
short wind_delete(short wh) { (void)wh; return 1; }
short wind_calc(short type, short kind, short x, short y, short w, short h, short *ox, short *oy, short *ow, short *oh)
{
	(void)type, (void)kind;
	*ox = x, *oy = y, *ow = w, *oh = h;
	return 1;
}
short wind_x8(short kind, short x, short y, short w, short h) { (void)kind, (void)y, (void)w, (void)h; return x; }
short wind_set(short wh, short what, short a, short b, short c, short d)
{
	(void)wh;
	if (what == WF_CURRXYWH)
		win.x = a, win.y = b, win.w = c, win.h = d;
	return 1;
}
short wind_set_str(short wh, short what, const char *s) { (void)wh, (void)what, (void)s; return 1; }
static int rect_done;
short wind_get(short wh, short what, short *a, short *b, short *c, short *d)
{
	if (wh == 0 && what == WF_TOP) {
		*a = (short)top_is;
		return 1;
	}
	if (what == WF_NEXTXYWH && rect_done) {
		*a = *b = *c = *d = 0;
		return 1;
	}
	rect_done = what == WF_FIRSTXYWH;
	*a = win.x, *b = win.y, *c = win.w, *d = win.h;
	return 1;
}
short wind_update(short m) { (void)m; return 1; }
short wind_find(short x, short y) { (void)x, (void)y; return 3; }
short graf_mouse(short m, void *f) { (void)m, (void)f; return 1; }
short appl_write(short id, short len, const void *buf) { (void)id, (void)len; memcpy(sent_msg, buf, 16); n_sent++; return 1; }
short alert(short def, const char *fmt, ...) { (void)def, (void)fmt; return 1; }
int press_double(short id, short x, short y) { (void)id, (void)x, (void)y; return 0; }
int press_track(const GRECT *r, short x, short y, void (*idle)(void), void (*msg)(short *m), short *dx, short *dy)
{
	(void)r, (void)x, (void)y, (void)idle, (void)msg;
	*dx = *dy = 0;
	return PRESS_IN;
}
static int bee;
void busy_bee(int on) { bee += on ? 1 : -1; }
void busy_idle(void) {}
static int held;
int picpens_held(void) { return held; }

/* ---- TOS ---- */
static char nf_last[96];
unsigned long tos_ms(void) { return 1234; }
void nf_debug(const char *s) { snprintf(nf_last, sizeof(nf_last), "%s", s); }
long Fopen(const char *p, int m) { (void)p, (void)m; return -33; }
long Fcreate(const char *p, int a) { (void)p, (void)a; return -36; }
long Fseek(long o, short h, short m) { (void)h, (void)m; return o; }
long Fread(short h, long n, void *b) { (void)h, (void)b; return n; }
long Fwrite(short h, long n, const void *b) { (void)h, (void)b; return n; }
long Fclose(short h) { (void)h; return 0; }

/* ---- the pictures: a stand-in decoder and dither ---- */
int (*pic_poll)(void);
int pic_scale_poll_rows;
const PIC_DSP *pic_dsp;
static int n_decoded, pal_n, n_dither;
PIC *pic_decode(const unsigned char *d, long n, int w, int h, long max_px, int *why)
{
	PIC *p = calloc(1, sizeof(PIC));
	(void)d, (void)n, (void)max_px, (void)why;
	p->w = w, p->h = h;
	p->px = calloc((size_t)w * h, 2);
	n_decoded++;
	return p;
}
void pic_free(PIC *p) { free(p->px); free(p); }
void pic_pal_init(PIC_PAL *pal, int n, const unsigned char rgb[][3]) { pal->n = n; pal_n = n; memcpy(pal->rgb, rgb, (size_t)n * 3); }
void pic_pal_free(PIC_PAL *pal) { pal->n = 0; }
void pic_pal_soft(PIC_PAL *pal, int s) { pal->soft = (unsigned char)s; }
int pic_dither(const PIC *p, PIC_PAL *pal, unsigned char *out)
{
	long i;
	for (i = 0; i < (long)p->w * p->h; i++)
		out[i] = (unsigned char)(i % pal->n);	/* (every pen of the palette used) */
	n_dither++;
	return 1;
}

/* ---- the stand-in network (connslice's plat.h) ---- */
static unsigned long now;
static char sent[8][4000];
static long sentlen[8];
static const char *answers[8];
static long fed[8];
static int nconn;
long pf_read(int h, void *buf, long n) { (void)h, (void)buf, (void)n; return -1; }
int pf_open(const char *path, int mode) { (void)path, (void)mode; return -1; }
long pf_write(int h, const void *buf, long n) { (void)h, (void)buf; return n; }
void pf_close(int h) { (void)h; }
long pf_size(const char *path) { (void)path; return -1; }
int pf_remove(const char *path) { (void)path; return 0; }
int pf_rename(const char *from, const char *to) { (void)from, (void)to; return 0; }
long pf_seek(int h, long off) { (void)h; return off; }
void pf_now(PFTIME *t) { memset(t, 0, sizeof(*t)); }
unsigned long pf_ms(void) { return now; }
static int app_idles;
static void app_idle(void) { app_idles++; }
void (*pf_idle)(void) = app_idle;
int net_open(const char *host, unsigned short port, char *err, int errlen)
{
	(void)host, (void)port, (void)err, (void)errlen;
	if (nconn >= 8)
		return -1;
	sentlen[nconn] = 0;
	sent[nconn][0] = 0;
	fed[nconn] = 0;
	return 100 + nconn++;
}
long net_write(int h, const void *buf, long n)
{
	int i = h - 100;
	if (sentlen[i] + n < (long)sizeof(sent[i])) {
		memcpy(sent[i] + sentlen[i], buf, (size_t)n);
		sentlen[i] += n;
		sent[i][sentlen[i]] = 0;
	}
	return n;
}
long net_read(int h, void *buf, long max)
{
	int i = h - 100;
	long n = answers[i] ? (long)strlen(answers[i]) - fed[i] : 0;
	now += 40;
	if (n <= 0)
		return -1;
	if (n > 50)
		n = 50;
	if (n > max)
		n = max;
	memcpy(buf, answers[i] + fed[i], (size_t)n);
	fed[i] += n;
	return n;
}
void net_close(int h) { (void)h; }
void net_close_wait(int h, int seconds) { (void)h, (void)seconds; }

static void reset_net(void)
{
	http_close_all();
	nconn = 0;
	memset(answers, 0, sizeof(answers));
}

/* ---- the app ---- */
static ML_ACCOUNT acct;
static int n_feed, n_saved, placed, place_open = -1, n_forget, n_back;
static short px_, py_, pw_, ph_;
static int a_adapter(void) { return 1; }
static ML_ACCOUNT *a_account(void) { return &acct; }
static void a_saved(void) { n_saved++; }
static int a_place(short *x, short *y, short *w, short *h)
{
	if (!placed)
		return 0;
	*x = 100, *y = 40, *w = 300, *h = 200;
	return 1;
}
static void a_set_place(short x, short y, short w, short h, int open) { px_ = x, py_ = y, pw_ = w, ph_ = h, place_open = open; }
static int a_play(const char *const *l, const ML_ITEM *const *it, int n, int how) { (void)l, (void)it, (void)how; return n; }
static int a_net(char *why, int wn) { (void)why, (void)wn; return 1; }
static void a_feed(void) { n_feed++; }
static const char *a_dir(void) { return "C:\\APP\\"; }
static void a_log(const char *s) { (void)s; }
static void a_forget(void) { n_forget++; }
static void a_back(void) { n_back++; }

/* ---- the stand-in window logic: what libwin.c asks of the host ---- */
static const ML_HOST *H;
static int n_draw, n_closed, n_keys, n_clicks, pic_shown;
static GRECT drawn;
static int o_init(const ML_HOST *h) { H = h; return h->major == ML_WIN_MAJOR && h->size == (short)sizeof(ML_HOST) && h->list == 1; }
static void o_open(short *w, short *h) { *w = 240, *h = 160; }
static void o_close(void) { n_closed++; }
static void o_sized(short w, short h) { (void)w, (void)h; }
static void o_draw(short x, short y, short w, short h)
{
	drawn.x = x, drawn.y = y, drawn.w = w, drawn.h = h;
	n_draw++;
	pic_shown = H->picture("http://192.168.1.x:8096/Items/a1/Images/Primary?maxWidth=32", 4, 4, 32);
	H->text(40, 4, "A row", 0, LT_BOLD);
}
static void o_click(short x, short y, short c, short k) { (void)x, (void)y, (void)c, (void)k; n_clicks++; }
static int o_key(short a, short s, short k) { (void)a, (void)s, (void)k; n_keys++; return 1; }
static void o_scroll(int how, long to) { (void)how, (void)to; }
static int o_step(void) { return 0; }
static int o_stream(const char *l, long at, char *u, int n) { (void)l, (void)at, (void)u, (void)n; return -1; }
static int o_signin(int n, ML_ACCOUNT *a, const char *pw, char *why, int wn) { (void)n, (void)a, (void)pw, (void)why, (void)wn; return 1; }
static void o_heard(const char *l, long ms, long r) { (void)l, (void)ms, (void)r; }
static long o_heard_at(const char *l, long *r) { (void)l; *r = 0; return 0; }
static int o_picture(const char *l, int px, char *u, int n) { (void)l, (void)px, (void)u, (void)n; return -1; }
static int o_report(const char *l, long at, int e, char *why, int wn) { (void)l, (void)at, (void)e, (void)why, (void)wn; return 0; }
static const ML_WINOPS ops = { o_init, o_open, o_close, o_sized, o_draw, o_click, o_key, o_scroll, o_step,
			       o_stream, o_signin, o_heard, o_heard_at, o_picture, o_report };
static const ML_WINOPS *a_ops(char *why, int wn) { (void)why, (void)wn; return &ops; }

static const ML_TAB tabs[] = { { "Music", 0, 0, 0 } };
static const ML_GEMDEF def = { "EPlay", "1.72", tabs, 1, " Library ", "EPLAY library window", 0, a_ops,
			       a_adapter, a_account, a_saved, a_place, a_set_place, a_play, a_net, a_feed, a_dir,
			       a_log, a_forget, 0, a_back, 0, 0, 1, 0, 1 };

/* ---- the cases ---- */

static void t_http(void)
{
	ML_REQ r;
	char *data, why[120];
	long len;
	int status, ok;
	reset_net();
	answers[0] = "HTTP/1.1 200 OK\r\nContent-Length: 11\r\n\r\n{\"Items\":1}";
	memset(&r, 0, sizeof(r));
	strcpy(r.path, "/Users/u1/Items?ParentId=p1");
	strcpy(r.auth, "MediaBrowser Client=\"EPlay\", Token=\"f00d\"");
	n_feed = app_idles = 0;
	now = 1000;
	ok = mlg_http("http://192.168.1.x:8096", &r, 100000, &data, &len, &status, why, sizeof(why));
	check(ok && status == 200 && len == 11 && !strcmp(data, "{\"Items\":1}"), "a request read whole");
	check(strstr(sent[0], "GET /Users/u1/Items?ParentId=p1 HTTP/1.1\r\nHost: 192.168.1.x:8096\r\n") != 0,
	      "its path and host");
	check(strstr(sent[0], "Authorization: MediaBrowser Client=\"EPlay\", Token=\"f00d\"\r\n") != 0,
	      "the key to the account's server");
	check(strstr(sent[0], "User-Agent: EPlay/1.72 (Atari)\r\n") != 0, "the app's User-Agent");
	check(n_feed > 0 && app_idles == 0 && pf_idle == app_idle && bee == 0,
	      "the sound fed while it waits; pf_idle and the bee given back");
	free(data);

	answers[1] = "HTTP/1.1 401 Unauthorized\r\nContent-Length: 0\r\n\r\n";
	r.post = 1;
	strcpy(r.path, "/Sessions/Playing/Stopped");
	strcpy(r.body, "{\"ItemId\":\"i1\",\"PositionTicks\":120000000}");
	http_close_all();
	ok = mlg_http("http://192.168.1.x:8096", &r, 100000, &data, &len, &status, why, sizeof(why));
	check(ok && status == 401 && len == 0 && data && !data[0], "a status other than 200 handed on, the body empty");
	check(strstr(sent[1], "POST /Sessions/Playing/Stopped HTTP/1.1") &&
	      strstr(sent[1], "Content-Length: 41\r\n\r\n{\"ItemId\"") != 0, "a POST's body");
	free(data);
}

typedef struct {
	char got[200];
	long n;
	int stop_at;
} RD;
static int rd_piece(void *u, const char *p, long n)
{
	RD *r = u;
	if (r->n + n < (long)sizeof(r->got))
		memcpy(r->got + r->n, p, (size_t)n);
	r->n += n;
	r->got[r->n < (long)sizeof(r->got) ? r->n : 0] = 0;
	return !r->stop_at || r->n < r->stop_at;
}

static void t_fetch(void)
{
	RD r;
	char why[120];
	reset_net();
	answers[0] = "HTTP/1.1 200 OK\r\nContent-Length: 26\r\n\r\nabcdefghijklmnopqrstuvwxyz";
	memset(&r, 0, sizeof(r));
	check(mlg_fetch("http://feed.test/rss", 1000, rd_piece, &r, why, sizeof(why)) && r.n == 26 &&
	      !strcmp(r.got, "abcdefghijklmnopqrstuvwxyz") && strstr(sent[0], "Accept: */*"), "a document to its reader");
	reset_net();
	answers[0] = "HTTP/1.1 200 OK\r\nContent-Length: 26\r\n\r\nabcdefghijklmnopqrstuvwxyz";
	memset(&r, 0, sizeof(r));
	check(mlg_fetch("http://feed.test/rss", 10, rd_piece, &r, why, sizeof(why)) && r.n == 10 &&
	      !strcmp(r.got, "abcdefghij"), "no more than its most, and that is no error");
	reset_net();
	answers[0] = "HTTP/1.1 302 Found\r\nLocation: http://cdn.test/rss\r\nContent-Length: 0\r\n\r\n";
	answers[1] = "HTTP/1.1 404 Not Found\r\nContent-Length: 3\r\n\r\nno!";
	memset(&r, 0, sizeof(r));
	check(!mlg_fetch("http://feed.test/rss", 1000, rd_piece, &r, why, sizeof(why)) && !strcmp(why, "answered 404") &&
	      r.n == 0, "a redirect followed, a 404 said, nothing to the reader");
}

static void wm(short m0, short a, short b, short c, short d)
{
	short m[8] = { m0, ap_id, 0, 3, a, b, c, d };
	mlg_message(m);
}

static void t_window(void)
{
	AEVENT ev;
	placed = 0;
	check(mlg_open() && opened && win.x == 640 - 240 && win.y == 19 && win.w == 240,
	      "opened at the desk's right, the size its logic asks");
	check(!strcmp(nf_last, "EPLAY library window 400 19 240 160\n"), "the rigs' line");
	/* two asks in one turn: one message, one redraw of both */
	n_sent = n_draw = 0;
	H->redraw(0, 0, 10, 10);
	H->redraw(100, 50, 20, 20);
	check(n_sent == 1 && sent_msg[0] == WM_REDRAW && sent_msg[3] == 3, "two asks, one WM_REDRAW to itself");
	wm(WM_REDRAW, sent_msg[4], sent_msg[5], sent_msg[6], sent_msg[7]);
	check(n_draw == 1 && drawn.x == 0 && drawn.y == 0 && drawn.w == 120 && drawn.h == 70, "drawn once, both areas");
	check(n_forget == 2 && n_back == 1, "the app's attributes forgotten around it, the system font after");
	/* keys only on top */
	memset(&ev, 0, sizeof(ev));
	n_keys = 0;
	top_is = 9;
	mlg_key(&ev);
	top_is = 3;
	mlg_key(&ev);
	ev.kstate = 4;
	mlg_key(&ev);
	check(n_keys == 1, "a key only on top, Control's the app's");
	ev.kstate = 0;
	ev.mx = (short)(win.x + 5), ev.my = (short)(win.y + 5), ev.mbutton = 1;
	n_clicks = 0;
	check(mlg_button(&ev, 0, 0) && n_clicks == 1, "a press in it");
	mlg_quitting();
	check(place_open == 1 && px_ == 400 && pw_ == 240, "its place kept, open, as the app quits");
	wm(WM_CLOSED, 0, 0, 0, 0);
	check(!opened && place_open == 0 && n_closed == 1 && !mlg_is_open(), "closed: its place kept, closed");
	placed = 1;
	mlg_open();
	check(win.x == 100 && win.y == 40 && win.w == 300 && win.h == 200, "opened again where it was");
	mlg_close();
}

static void t_pictures(void)
{
	int i;
	reset_net();
	for (i = 0; i < 8; i++)
		answers[i] = "HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\nJPEG";
	planes = 4;
	for (i = 0; i < 16; i++)
		pens[i][0] = (short)(i * 60);
	mlg_open();
	n_draw = n_blit = n_decoded = n_vq = n_sent = 0;
	wm(WM_REDRAW, win.x, win.y, win.w, win.h);
	check(n_draw == 1 && !pic_shown && n_decoded == 0, "a row's picture: not there yet");
	mlg_step();
	check(n_decoded == 1 && pal_n == 16 && n_vq == 16 && n_trans == 16 && n_sent == 1,
	      "fetched, unpacked, dithered to the 16 pens as they are, its place drawn again");
	wm(WM_REDRAW, sent_msg[4], sent_msg[5], sent_msg[6], sent_msg[7]);
	check(pic_shown && n_blit == 1, "then blitted");
	mlg_step();
	check(n_decoded == 1, "made once");
	/* the pens changed: made again from the pens as they are then */
	pens[3][1] = 999;
	n_vq = 0;
	mlg_palette_changed();
	wm(WM_REDRAW, win.x, win.y, win.w, win.h);
	check(!pic_shown, "the pens changed: the picture not drawn in the old ones");
	mlg_step();
	check(n_decoded == 2 && n_vq == 16, "made again, to the pens as they are now");
	/* 256 colours, a picture's pens held from 192: not dithered to */
	planes = 8;
	held = 64;
	mlg_palette_changed();
	wm(WM_REDRAW, win.x, win.y, win.w, win.h);
	mlg_step();
	check(pal_n == PICPENS_FIRST, "256 colours with 192 on held: the first 192 pens");
	held = 0;
	planes = 4;
	mlg_close();
}

static void t_signin(void)
{
	char why[100];
	memset(&acct, 0, sizeof(acct));
	check(mlg_signin(1, &acct, "pw", why, sizeof(why)) && !strncmp(acct.device, "atari-", 6) &&
	      strlen(acct.device) == 14, "a device named at the first sign-in");
}

int main(void)
{
	mlg_init(&def);
	t_http();
	t_fetch();
	t_window();
	t_pictures();
	t_signin();
	http_close_all();
	printf("%d checks, %d failed\n", checks, fails);
	return fails != 0;
}
