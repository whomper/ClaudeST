/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * sndxb.h - snd.h's calls over the XBIOS's sound calls alone, in the Atari
 * program (sndfb.c built again as sndxb.o, with SND_XB_IN), for a machine with
 * no Atari sound hardware but those calls (a Milan's GSXB): snd.c gives
 * each call to these when snd_xb is set, at its start.
 */
#ifndef SNDXB_H
#define SNDXB_H

int snd_xb_init(const char **why);
int snd_xb_take(void);
void snd_xb_give(void);
void snd_xb_exit(void);
void snd_xb_term(void);
long snd_xb_rate_for(long rate, int *ext);
long snd_xb_put8_raw(const unsigned char *src, long nin, int bpf, int ol, int orr, unsigned char x);
int snd_xb_open(long rate, int ext);
void snd_xb_dac_volume(int att, int mute);
void snd_xb_close(void);
long snd_xb_ring_frames(void);
void snd_xb_update(void);
void snd_xb_poll(void);
long snd_xb_played(void);
long snd_xb_written(void);
long snd_xb_room(void);
short *snd_xb_ptr(long *n);
void snd_xb_wrote(long n);
void snd_xb_write(const short *frames, long n);
void snd_xb_play(void);
int snd_xb_playing(void);
int snd_xb_formats(void);
int snd_xb_rate_list(const long **rates);
int snd_xb_open_raw(long rate, int form, long frames);
void *snd_xb_raw_ptr(long *n);
void snd_xb_pause(void);
int snd_xb_resume(void);
int snd_xb_paused(void);
void snd_xb_quiet(long lead);

#endif
