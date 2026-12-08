/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * LWTEST.PRG: ui/loadwin.c, the Performance window, on its own with
 * EPlay's rows and the figures run.py's references were shot with (EPlay's
 * own loadwin.c, those figures fixed: 46 % and 72 % "MP3 decoding", 2.4 s
 * of the music ready on a scale of 5 s): a Falcon's three rows, an
 * STE's two (no DSP). The small view where C:\SMALL is. Common's stand-in
 * for an app's drawing (../langs/stub/draw.c, EPlay's). On the console
 * (NatFeats) "LWTEST window x y w h full|line" as it opens and "LWTEST
 * ready" once its first look is drawn; it ends at a key.
 */
#include <stdio.h>
#include <string.h>
#include "tos.h"
#include "gem.h"
#include "ui.h"
#include "text.h"
#include "loadwin.h"

long nf_on = 1;		/* a test program: NatFeats always */

short vdi_h, cw, ch, scr_w, scr_h, desk_x, desk_y, desk_w, desk_h, planes, gl_wchar, gl_hchar, ap_id;

static int small_on;
static long cap = -1, seen;
static int has_dsp;

static int place(short *x, short *y)
{
	*x = small_on ? 16 : 120;
	*y = small_on ? 300 : 230;
	return 1;
}
static void set_place(short x, short y, int open) { (void)x, (void)y, (void)open; }
static int small_view(void) { return small_on; }
static void set_small(int on) { small_on = on; }

/* EPlay's look, its figures fixed */
static void look(void)
{
	char fig[16], sfig[16], end[12];
	long ms = 2400, lead = 2400, most;
	lw_meter(0, 46, 0, 0);
	if (has_dsp) {
		lw_sub(1, "MP3 decoding");
		lw_meter(1, 72, 0, 0);
	}
	if (cap != 600000) {
		cap = 600000;
		seen = 0;
	}
	if (lead > seen)
		seen = lead;
	most = lw_scale_ms(seen, cap);
	snprintf(fig, sizeof(fig), "%2ld.%ld s", ms / 1000, ms % 1000 / 100);
	snprintf(sfig, sizeof(sfig), "%ld.%lds", ms / 1000, ms % 1000 / 100);
	if (most >= 60000 && !(most % 60000))
		snprintf(end, sizeof(end), "%ld min", most / 60000);
	else
		snprintf(end, sizeof(end), "%ld s", (most + 500) / 1000);
	lw_bar(has_dsp ? 2 : 1, ms, most, fig, sfig, end);
	lw_foot("Click for one line.");
}

int main(void)
{
	static LW_ROW rows[3];
	static LW_DEF d;
	short wo[57], dd, m[8];
	AEVENT e;
	int n = 0, said = 0;
	long cpu;
	ap_id = appl_init();
	vdi_h = graf_handle(&gl_wchar, &gl_hchar, &dd, &dd);
	cw = gl_wchar;
	ch = gl_hchar;
	vdi_h = v_opnvwk_(vdi_h, wo);
	scr_w = wo[0] + 1;
	scr_h = wo[1] + 1;
	vq_extnd(vdi_h, 1, wo);
	planes = wo[4];
	vst_alignment(vdi_h, 0, 5);
	text_font(vdi_h, 1, cw, ch);
	wind_get(0, WF_WORKXYWH, &desk_x, &desk_y, &desk_w, &desk_h);
	graf_mouse(ARROW, 0);
	small_on = Fsfirst("C:\\SMALL", 0) == 0;
	has_dsp = (get_cookie(0x5F4D4348L) >> 16) == 3;	/* '_MCH': a Falcon */
	cpu = get_cookie(0x5F435055L);
	rows[n].kind = LW_METER, rows[n].label = cpu >= 30 ? "68030" : "68000", n++;
	if (has_dsp)
		rows[n].kind = LW_METER, rows[n].label = "DSP", rows[n].sub = 1, n++;
	rows[n].kind = LW_BAR, rows[n].label = "Music ready", rows[n].small = "Ready", n++;
	d.rows = rows, d.nrows = n, d.lab_cols = (short)(has_dsp ? 23 : 13), d.nf = "LWTEST";
	d.look = look, d.forget = draw_forget;
	d.place = place, d.set_place = set_place, d.small_view = small_view, d.set_small_view = set_small;
	lw_open(&d);
	for (;;) {
		evnt_multi_(MU_KEYBD | MU_MESAG | MU_TIMER, 1, 1, 1, 100, m, &e);
		if (e.which & MU_MESAG)
			lw_message(m);
		if (e.which & MU_KEYBD)
			break;
		lw_step();
		if (!said++)
			nf_debug("LWTEST ready\n");
	}
	lw_close();
	v_clsvwk(vdi_h);
	appl_exit();
	return 0;
}
