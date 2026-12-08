/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * snd.h - the Falcon's sound: a ring in ST RAM that the sound DMA plays
 * round and round, four 16-bit stereo tracks (the music in the first, the
 * others silent), and the program writing ahead of it;
 * the matrix (the DMA to the DAC and the DSP port), the clock (the
 * Falcon's own, or an external one on the DSP port), and both put back as
 * they were found when the program quits. The TT's and the STE's 8-bit DMA
 * behind the same calls, and the XBIOS's sound calls alone (sndfb.c) where
 * there is no Atari sound hardware. From EPlay; the README says how a
 * program uses it.
 *
 * Built three ways: SND_XB_ONLY (sndfb.c as the whole of it: the FireBee),
 * SND_68000 (snd.c with no XBIOS-only path and the 68000's 8-bit way), or
 * neither (snd.c, and sndfb.c built again as sndxb.o with SND_XB_IN).
 */
#ifndef SND_H
#define SND_H

/* the sound: 0 when the machine has no DMA sound, or (the XBIOS's alone)
   another program holds the sound system (Locksnd), with why in why and
   snd_fail; 1 otherwise, nothing held */
int snd_init(const char **why);
extern int snd_fail;
#define SND_FAIL_NODMA	1	/* no Falcon, TT or STE sound */
#define SND_FAIL_BUSY	2	/* the sound in use by another program */
/* the sound through the XBIOS's calls alone, as the FireBee's edition
   plays it (sndfb.c; with neither switch, sndxb.o as well): a machine
   with no Atari sound hardware of its own (_MCH past the Falcon's) but
   the calls (_SND bit 5), a Milan's GSXB; or snd_xb_want (the rigs'
   SNDXBIOS=1). Its files at 49,170 Hz, resampled on the CPU */
#if defined(SND_XB_ONLY)
#define SND_XB 1
#elif defined(SND_68000)
#define SND_XB 0
#else
#define SND_XB_ON 1
extern int snd_xb;
#define SND_XB snd_xb
#endif
extern int snd_xb_want;
void snd_exit(void);
/* the sound system (Locksnd) while the program plays: 1, or 0 when
   another program has it (the "busy" answer); snd_give puts the matrix
   back and lets it go. Take it only while playing */
int snd_take(void);
extern int snd_adder_adc;	/* the ADC (the PSG) added to the Falcon's output: a VGM plays (ym.c) */
void snd_term(void);	/* (supervisor mode: term.c) */
void snd_give(void);

/* the external clock on the DSP port as the DMA measures it: 0 if none
   (the FDI's 44100 or 48000 Hz) */
extern long snd_ext_rate;
extern int snd_dma8;		/* the TT's or STE's 8-bit DMA sound, not the Falcon's */
extern int snd_dma8_interp;	/* it interpolates and dithers (a 68030), else the nearest sample */
extern long snd_in_rate;	/* the file's rate, for the 8-bit DMA's resampling (before snd_open) */
extern long snd_dma8_max;	/* the 8-bit DMA's highest rate for this track (0: its own; snd_rate_for) */
/* the STE's way: a file's frames (bpf bytes; the left's and right's top bytes at ol, orr;
   x 0x80 for unsigned 8-bit) into the ring at the DMA's rate, the nearest; the frames taken */
long snd_put8_raw(const unsigned char *src, long nin, int bpf, int ol, int orr, unsigned char x);
/* 0: the external clock not used (the Falcon's own alone), and not measured: set before snd_init */
extern int snd_ext_use;
extern int snd_ta_stuck;	/* (with snd_ta_busy) Timer A read stopped but didn't count: the 200 Hz clock's */
extern int snd_ta_busy;	/* the last measure timed by the 200 Hz clock (Timer A in use), not Timer A */
extern long snd_ext_raw;	/* the DMA's rate on it at prescale 1, as measured (0: no clock) */
extern long snd_ext_clock;	/* the clock's frequency from that, Hz */
extern int snd_gpio_dir, snd_gpio_data;	/* the DSP port's GPIO at the start */
extern char snd_ext_note[];	/* what the measure tried, for the log */
void snd_dac_volume(int att, int mute);	/* the Falcon's own output: att * 1.5 dB down; mute: silent */

/* ---- the family's volume (sndvol.c; EPlay's, decided 17 Nov 2026): 0
   silent to SND_VOL_MAX full (0 dB), logarithmic; the hardware takes its
   share, the rest is a gain the program puts on its samples ---- */
#define SND_VOL_MAX 24
int snd_vol_att(int v);		/* v's attenuation in 1.5 dB steps (0 to 40) */
long snd_gain_of(int att);	/* att 1.5 dB steps down as a Q15 gain (32768: as it is; 0 from 60) */
/* an attenuation set where the hardware takes it: att 1.5 dB steps down
   (0 up, any size: a program's own cut added, EPlay's ReplayGain on the
   STE's LMC), mute silent. The hardware's share (the STE's LMC1992, all
   of it; the codec to 22.5 dB on the XBIOS's sound alone; nothing on a
   Falcon's matrix or a TT, the codec at 0 dB) set, the sound taken; the
   gain left for the samples returned, Q15: 32768 as they are, 0 silent
   (a program's boost goes on it). Again at each change and after each
   snd_take or snd_resume. A program with a Falcon's codec at the volume
   while no file is open (EPlay's) does that itself */
long snd_set_att(int att, int mute);
long snd_set_volume(int v);	/* snd_set_att(snd_vol_att(v), v <= 0) */
/* a raw ring's bytes (snd_raw_ptr's, in form) times gain (Q15; over 32768
   clipped): signed 8-bit through a table, 16-bit by a multiply. Nothing at
   32768. The 8-bit table is made again at each new gain (15 ms on an 8 MHz
   68000): no caller sets a new gain each block while a volume glides */
void snd_scale(void *p, long bytes, int form, long gain);

/* for a program's own work at the matrix beyond this (EPlay's FDI and its
   DSP's routing: sndcall.h has the XBIOS's calls) */
extern int snd_port_digital;	/* 1: something digital on the DSP port (an FDI): the codec
				   kept silent while the external clock plays (sndroute.h) */
long snd_ext_measure(void);	/* the external clock as the DMA plays at it now, Hz (0: none) */
extern int snd_ext_by200;	/* that measure timed by the 200 Hz clock all the same */
extern short snd_ext_pre;	/* the external clock's prescale (snd_open) */
#define SND_RATES	8
extern const long snd_rates[SND_RATES];	/* the Falcon's own: 49170, 32780 ... 8195 Hz */
extern const short snd_prescales[SND_RATES];	/* Devconnect's prescale for each */
void snd_connect(int src, int ext, int pre);	/* src (sndcall.h's DSPXMIT) to the output as the DMA's
						   plays go: the codec silent on an FDI's clock */
long snd_put_regs(void);	/* (supervisor: Supexec) the matrix's registers as they were found */
/* the ring ready at rate, the DMA to the DAC (feed 0), or to the DSP's
   receive: one track (1, 2 words a frame) or two (3, 4 words, a whole
   number of 128-frame blocks); 0 if no ST RAM or (feed) the 8-bit DMA */
int snd_open_to(long rate, int ext, int feed);
/* weak hooks, empty unless the program has its own (gem.c's way with
   evnt_multi_emu) */
void snd_exit_hook(void);	/* the program's own at the DSP port put back, in snd_exit */
int snd_is_080(void);		/* a Vampire's 68080: its sound through the XBIOS's calls */

/* the rate to play a file of rate Hz at: exactly, through the external
   clock or the Falcon's own (49170, 32780, 24585... Hz), else the
   nearest of them; *ext 1 for the external clock */
long snd_rate_for(long rate, int *ext);

/* the ring ready at that rate, silent, the DMA stopped: 0 if no ST RAM */
int snd_open(long rate, int ext);
void snd_close(void);		/* stopped, the ring given back */

long snd_room(void);		/* frames that can be written now */
void snd_write(const short *frames, long n);	/* n stereo frames, at most snd_room() */
short *snd_ptr(long *n);	/* where the next frames go: n frames there before the ring's end */
extern int snd_fw;		/* the ring's words a frame: 8 (four tracks to the DAC, the music in
				   the first two), or 2 (the DSP's receive, or the XBIOS's alone) */
#define SND_STEP snd_fw
void snd_wrote(long n);		/* n frames put at snd_ptr() */
void snd_play(void);		/* the DMA started (after the first frames) */
long snd_played(void);		/* frames played since snd_open */
void snd_update(void);		/* snd_played brought up to date: from the tick only */
#if defined(SND_XB_ONLY) || defined(SND_XB_ON)
void snd_poll(void);		/* (the XBIOS's sound alone: GEM's turn) the tick's count put right from Buffptr */
#endif
extern long snd_underruns;	/* times the DMA came past what was written */
extern long snd_first_under;	/* frames played at the first (-1: none) */
extern long snd_least_lead;	/* the fewest frames written ahead after the first second (-1: none yet) */
long snd_written(void);
long snd_ring_frames(void);
int snd_playing(void);

/* ---- a program's own ring (EVideo's), in the DMA's own form, of the
   size it chooses: snd_open_raw in place of snd_open, snd_raw_ptr in place
   of snd_ptr; snd_room, snd_wrote, snd_play, snd_played, snd_close as
   with snd_open's. snd_played counts the DMA's frames since the open,
   silence and all: the clock */
#define SND_S8_MONO	1	/* signed 8-bit, a byte a frame */
#define SND_S8_STEREO	2	/* signed 8-bit, left then right */
#define SND_S16_STEREO	4	/* 16-bit big-endian, left then right */
int snd_formats(void);		/* the forms this machine's DMA plays (after snd_init) */
int snd_rate_list(const long **rates);	/* its own rates, highest first: how many */
/* the ring, frames long (256 at least), silent, stopped: 0 for a rate not
   in the list (nor the external clock's, snd_ext_rate), a form not in
   snd_formats, or no ST RAM. Taken again only when a larger one is asked */
int snd_open_raw(long rate, int form, long frames);
extern int snd_raw;		/* 1: the ring is snd_open_raw's */
void *snd_raw_ptr(long *n);	/* where the next frames go: n before the ring's end */
/* the DMA stopped where it is and the sound given back (snd_give), the
   ring turned so that what was written and not yet played plays first;
   snd_resume takes the sound again (0: another program has it, still
   paused), sets it up again (the codec's volume as it was) and plays on.
   snd_played kept */
void snd_pause(void);
int snd_resume(void);
int snd_paused(void);
/* (from the tick) fewer than lead frames written ahead: silence put in up
   to lead. A stretch of it counts once in snd_underruns; its frames in
   snd_silent, so the program's own place is snd_played() - snd_silent.
   Frames the DMA played past what was written (a tick too late: the
   XBIOS's, from GEM's turns) count in snd_silent too, the ring's old sound
   not the program's */
void snd_quiet(long lead);
extern long snd_silent;

void snd_dac_back(void);	/* the codec no longer away from the sound (ym.c: the YM2149 through it) */

#endif
