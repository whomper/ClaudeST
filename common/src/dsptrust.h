/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * dsptrust.h - when the DSP56001's results stop being trusted for the
 * session (src/tls.c's tls_dsp_distrust, ui/dsp_ec.c): the decisions on
 * their own, so tests/dsptrust can try them on the build machine.
 */
#ifndef DSPTRUST_H
#define DSPTRUST_H

/* the server ended a connection with this alert (bad_record_mac 20,
   illegal_parameter 47: a wrong shared secret, public key or MAC); 1 when
   part of the connection's work was the DSP's and it is still trusted */
static inline int dsp_alert_suspect(int alert, int dsp_used, int distrusted)
{
	return !distrusted && dsp_used && (alert == 20 || alert == 47);
}

/* a job on the DSP took `turns` (one every 40 ms); *usual is the fewest
   seen for its kind (0: none yet). 1 when it took over three times as
   many (counted from at least 1, so a job of one turn or none is slow
   at 4): then its self-test is run again. A slow one doesn't change
   *usual */
static inline int dsp_slow(unsigned turns, unsigned *usual)
{
	unsigned base;
	if (!*usual) {
		*usual = turns ? turns : 1;
		return 0;
	}
	base = *usual;
	if (turns > 3 * base)
		return 1;
	if (turns && turns < base)
		*usual = turns;
	return 0;
}

#endif
