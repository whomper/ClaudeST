/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * WINBOX.PRG - another program's window for an app's overlap_test.py: a
 * window of one solid colour (pen 3) that lies over the app's under a
 * multitasking AES, as a desktop's folder window over a list (EUpdate's
 * and EMail's rigs, 13 Dec 2026).
 * C:\WINBOX.TXT: "SECS X Y W H DX N S [TOP]": it opens SECS seconds after
 * it starts at X Y, W x H, then moves DX pixels left N times, S seconds
 * apart. TOP 1: S seconds after it opened, it tops itself again, once
 * (over another program's window that has been topped meanwhile and is
 * being pressed in). Every
 * drawing is its own work area through its rectangle list, so anything
 * else seen inside it was drawn by another program.
 */
#include "tos.h"
#include "gem.h"

long nf_on = 1;		/* a test program: NatFeats always (nf.S's is 0) */

static short vh, win = -1;

static void redraw(short x, short y, short w, short h)
{
	short wx, wy, ww, wh, r[4], clip[4], p[4];
	wind_get(win, WF_WORKXYWH, &wx, &wy, &ww, &wh);
	wind_update(BEG_UPDATE);
	v_hide_c(vh);
	wind_get(win, WF_FIRSTXYWH, &r[0], &r[1], &r[2], &r[3]);
	while (r[2] > 0 && r[3] > 0) {
		short x1 = r[0] > x ? r[0] : x, y1 = r[1] > y ? r[1] : y;
		short x2 = r[0] + r[2] < x + w ? r[0] + r[2] : x + w;
		short y2 = r[1] + r[3] < y + h ? r[1] + r[3] : y + h;
		if (x2 > x1 && y2 > y1) {
			clip[0] = x1;
			clip[1] = y1;
			clip[2] = x2 - 1;
			clip[3] = y2 - 1;
			vs_clip(vh, 1, clip);
			vswr_mode(vh, 1);
			vsf_interior(vh, FIS_SOLID);
			vsf_color(vh, 3);
			p[0] = wx;
			p[1] = wy;
			p[2] = wx + ww - 1;
			p[3] = wy + wh - 1;
			vr_recfl(vh, p);
			vs_clip(vh, 0, clip);
		}
		wind_get(win, WF_NEXTXYWH, &r[0], &r[1], &r[2], &r[3]);
	}
	v_show_c(vh, 1);
	wind_update(END_UPDATE);
}

int main(void)
{
	static char t[100];
	short work_out[57], msg[8], d, v[9] = { 10, 300, 150, 300, 250, 0, 0, 3, 0 }, k = 0;
	long h, n, i;
	char *p;
	AEVENT ev;
	appl_init();
	h = Fopen("C:\\WINBOX.TXT", 0);
	n = h >= 0 ? Fread((short)h, sizeof(t) - 1, t) : 0;
	if (h >= 0)
		Fclose((short)h);
	t[n > 0 ? n : 0] = 0;
	for (p = t; *p && k < 9;) {
		while (*p == ' ')
			p++;
		if (*p < '0' || *p > '9')
			break;
		v[k] = 0;
		while (*p >= '0' && *p <= '9')
			v[k] = v[k] * 10 + *p++ - '0';
		k++;
	}
	for (i = 0; i < v[0] * 2; i++)
		evnt_multi_(MU_TIMER, 0, 0, 0, 500, msg, &ev);
	vh = graf_handle(&d, &d, &d, &d);
	vh = v_opnvwk_(vh, work_out);
	win = wind_create(NAME | MOVER | CLOSER, 0, 0, 2000, 2000);
	wind_set_str(win, WF_NAME, " Box ");
	wind_open(win, v[1], v[2], v[3], v[4]);
	nf_debug("WINBOX opened\n");
	for (;;) {
		evnt_multi_(MU_MESAG | MU_TIMER, 0, 0, 0, (long)v[7] * 1000, msg, &ev);
		if (!(ev.which & MU_MESAG) && v[8] == 1) {
			wind_set(win, WF_TOP, 0, 0, 0, 0);
			nf_debug("WINBOX topped\n");
			v[8] = 2;
			continue;
		}
		if (!(ev.which & MU_MESAG)) {
			short x, y, w, wh;
			if (v[6] <= 0)
				continue;
			v[6]--;
			wind_get(win, WF_CURRXYWH, &x, &y, &w, &wh);
			wind_set(win, WF_CURRXYWH, x - v[5], y, w, wh);
			nf_debug(v[6] ? "WINBOX moved\n" : "WINBOX moved, the last\n");
			continue;
		}
		if (msg[0] == AP_TERM)
			break;
		if (msg[3] != win)
			continue;
		if (msg[0] == WM_REDRAW)
			redraw(msg[4], msg[5], msg[6], msg[7]);
		else if (msg[0] == WM_TOPPED)
			wind_set(win, WF_TOP, 0, 0, 0, 0);
		else if (msg[0] == WM_MOVED)
			wind_set(win, WF_CURRXYWH, msg[4], msg[5], msg[6], msg[7]);
		else if (msg[0] == WM_CLOSED)
			break;
	}
	wind_close(win);
	wind_delete(win);
	v_clsvwk(vh);
	appl_exit();
	return 0;
}
