/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * sndfb.c - the FireBee's sound (EPLAYFB.PRG): snd.h's calls over the
 * XBIOS's sound calls, which FireTOS gives over the FireBee's AC'97 codec
 * (FBPROBE 2, the tester's FireBee, 13 Nov 2026: Locksnd, Sndstatus,
 * Setmode, Devconnect, Setbuffer and Buffoper answered, and Buffptr moved
 * through the buffer at 49,170, 32,780, 24,585 and 12,292 Hz). No register
 * of the Falcon's sound is there (they read $FF00 and $FFFF), so nothing is
 * read or written but through the calls.
 *
 * A ring of 16-bit stereo frames in ST RAM (Mxalloc mode 0), 12 seconds
 * long (two until 1.61), played looping (Buffoper's repeat), as mxPlay's on the FireBee.
 * The tick has no interrupt here (feedfb.c): GEM's turns run it, and fill
 * the ring's room each time (all but the quarter behind where it plays,
 * snd_room), so that nine seconds pass before a turn held up (a menu held
 * down, the system's file selector) is heard. Where
 * it plays: the tick (in supervisor mode, by Supexec) calls no XBIOS (in
 * 1.31 to 1.34 its Buffptr from Timer A's interrupt rebooted the FireBee
 * at a GEM action, the tester, 13 Nov 2026), so it counts the frames by
 * the 200 Hz clock (_hz_200) at the rate, and the turn before it
 * (snd_poll) asks Buffptr and puts right what that has drifted. Always at 49,170 Hz: play.c
 * resamples a file to it on
 * the CPU. The volume through Soundcmd's attenuation, as the Falcon's.
 * What the Falcon's snd.c measures and sets beyond that (the external
 * clock, the FDI, the matrix, the 8-bit DMA) is answered as absent.
 */
#include <string.h>
#include "tos.h"
#include "snd.h"
#include "xalloc.h"

#ifdef SND_XB_IN
/* (EPLAY.PRG's: this file built again as sndxb.o for a machine with no
   Atari sound of its own but the XBIOS's sound calls, a Milan's GSXB
   (phase 11, step 4); its calls snd_xb_*, snd.c's chosen at its start
   (snd_xb), the variables snd.c's) */
#include "sndxb.h"
#define snd_init snd_xb_init
#define snd_take snd_xb_take
#define snd_give snd_xb_give
#define snd_exit snd_xb_exit
#define snd_term snd_xb_term
#define snd_rate_for snd_xb_rate_for
#define snd_put8_raw snd_xb_put8_raw
#define snd_open snd_xb_open
#define snd_dac_volume snd_xb_dac_volume
#define snd_close snd_xb_close
#define snd_ring_frames snd_xb_ring_frames
#define snd_update snd_xb_update
#define snd_poll snd_xb_poll
#define snd_played snd_xb_played
#define snd_written snd_xb_written
#define snd_room snd_xb_room
#define snd_ptr snd_xb_ptr
#define snd_wrote snd_xb_wrote
#define snd_write snd_xb_write
#define snd_play snd_xb_play
#define snd_playing snd_xb_playing
#define snd_formats snd_xb_formats
#define snd_rate_list snd_xb_rate_list
#define snd_open_raw snd_xb_open_raw
#define snd_raw_ptr snd_xb_raw_ptr
#define snd_pause snd_xb_pause
#define snd_resume snd_xb_resume
#define snd_paused snd_xb_paused
#define snd_quiet snd_xb_quiet
#endif

#define OUT_RATE 49170L
#define PRESCALE 1		/* (Devconnect's: 49,170 Hz at the 25 MHz clock) */
/* (12 s, not 2: GEM's turns fill it, and a menu held down holds them, the
   ring then played round again, its old sound heard from 1.5 s on; 12 s,
   as a file is read ahead, a fault reported 27 Nov 2026. 2.4 MB of ST
   RAM; the volume is the codec's attenuation, so nothing waits on what is
   written ahead but a level past its 22.5 dB) */
#define RING_S 12
#define RING_MAX (49170L * RING_S)

#ifndef SND_XB_IN
int snd_adder_adc;
long snd_ext_rate;
int snd_dma8, snd_dma8_interp;
long snd_in_rate, snd_dma8_max;
int snd_ext_use;
int snd_ta_busy, snd_ta_stuck;
long snd_ext_raw, snd_ext_clock;
int snd_gpio_dir = -1, snd_gpio_data = -1;
char snd_ext_note[96];
int snd_fw = 2;
long snd_underruns, snd_first_under = -1, snd_least_lead = -1;
int snd_xb_want;
int snd_fail;
int snd_raw;
long snd_silent;
#endif

static short *ring, *ring_own;	/* (the one that plays: ring_own, or the program's, snd_open_raw) */
static volatile long ring_n, wpos, written, played;
static long pos0;
static int raw;			/* the ring the program's own (snd_open_raw) */		/* played when the DMA last started at the ring's start (snd_resume) */
static int was_reset;		/* (Sndstatus's reset done, at the first open) */
static volatile int playing;
static int locked;
/* (the tick's count: the 200 Hz clock when it last ran, its remainder;
   where Buffptr said it plays, a frame of the ring, -1 for no word) */
static volatile unsigned long hz_last;
static volatile long hz_acc, hw_p = -1;
#define HZ200 (*(volatile unsigned long *)0x4baL)

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Warray-bounds"	/* (a system variable's fixed address) */
static long hz_read(void)
{
	return (long)HZ200;	/* (supervisor mode: Supexec) */
}
#pragma GCC diagnostic pop

/* XBIOS: Setbuffer (131) a word and two longs; Soundcmd (130) three words;
   the arguments in registers (one addressed by %sp would move as they are
   pushed) */
static long xb_wwll(short fn, short a, long b, long c)
{
	register long r __asm__("d0");
	__asm__ volatile("move.l %4,-(%%sp)\n\tmove.l %3,-(%%sp)\n\tmove.w %2,-(%%sp)\n\tmove.w %1,-(%%sp)\n\t"
			 "trap #14\n\tlea 12(%%sp),%%sp"
			 : "=r"(r) : "r"(fn), "r"(a), "r"(b), "r"(c) : TRAP_CLOBBER);
	return r;
}

static long xb_www(short fn, short a, short b)
{
	register long r __asm__("d0");
	__asm__ volatile("move.w %3,-(%%sp)\n\tmove.w %2,-(%%sp)\n\tmove.w %1,-(%%sp)\n\ttrap #14\n\taddq.l #6,%%sp"
			 : "=r"(r) : "r"(fn), "r"(a), "r"(b) : TRAP_CLOBBER);
	return r;
}

#define x_locksnd()		trap14_w(128)
#define x_unlocksnd()		trap14_w(129)
#define x_soundcmd(m, d)	xb_www(130, (m), (d))
#define x_setbuffer(r, b, e)	xb_wwll(131, (r), (long)(b), (long)(e))
#define x_setmode(m)		trap14_ww(132, (m))
#define x_buffoper(m)		trap14_ww(136, (m))
#define x_sndstatus(m)		trap14_ww(140, (m))
#define x_buffptr(p)		trap14_wl(141, (long)(p))
#define x_devconnect(s, d, c, p, h) trap14_w6(139, (s), (d), (c), (p), (h), 0)

int snd_init(const char **why)
{
	/* the XBIOS's sound there and free: Locksnd answers 1 */
	if (x_locksnd() != 1) {
		*why = "The sound is in use by another program.";
		snd_fail = SND_FAIL_BUSY;
		return 0;
	}
	x_unlocksnd();
	return 1;
}

int snd_take(void)
{
	if (locked)
		return 1;
	if (x_locksnd() != 1)
		return 0;
	locked = 1;
	return 1;
}

void snd_give(void)
{
	if (!locked)
		return;
	x_unlocksnd();
	locked = 0;
}

void snd_exit(void)
{
	snd_close();
	snd_give();
}

/* (supervisor mode, EPlay ending however it ends: term.c) the play off */
void snd_term(void)
{
	if (playing)
		x_buffoper(0);
	playing = 0;
	if (locked) {
		x_unlocksnd();	/* (a crash too: the sound not left locked) */
		locked = 0;
	}
}

#ifdef SND_XB_IN
/* (EPLAY.PRG's, the XBIOS's sound alone: a rate of the Falcon's own, as a
   VGM's chips are made at, played at it, Devconnect's prescale; any other
   at 49,170 Hz, resampled by play.c. The FireBee's edition keeps 49,170
   alone, what its tester's FireTOS was heard at) */
static const long xb_rates[8] = { 49170, 32780, 24585, 19668, 16390, 12292, 9834, 8195 };
static const short xb_pre[8] = { 1, 2, 3, 4, 5, 7, 9, 11 };
static long out_rate = OUT_RATE;
static short out_pre = PRESCALE;
#undef OUT_RATE
#define OUT_RATE out_rate
#undef PRESCALE
#define PRESCALE out_pre
#endif

long snd_rate_for(long rate, int *ext)
{
	*ext = 0;
#ifdef SND_XB_IN
	{
		int i;
		for (i = 0; i < 8; i++)
			if (rate == xb_rates[i])
				return rate;
	}
#endif
	(void)rate;
	return 49170L;
}

long snd_put8_raw(const unsigned char *src, long nin, int bpf, int ol, int orr, unsigned char x)
{
	(void)src; (void)bpf; (void)ol; (void)orr; (void)x;
	return nin;
}

int snd_open(long rate, int ext)
{
	(void)ext;
#ifdef SND_XB_IN
	{
		int i;
		out_rate = 49170L;
		out_pre = 1;
		for (i = 0; i < 8; i++)
			if (rate == xb_rates[i]) {
				out_rate = rate;
				out_pre = xb_pre[i];
			}
	}
#endif
	if (!ring_own) {
		short *p = x_alloc(RING_MAX * 4, 0);	/* (ST RAM: where the sound's DMA reads) */
		if ((long)p <= 0)
			return 0;
		ring_own = p;
	}
	ring = ring_own;
	raw = snd_raw = 0;
	pos0 = 0;
	ring_n = rate * RING_S;
	if (ring_n > RING_MAX)
		ring_n = RING_MAX;
	memset(ring, 0, (size_t)ring_n * 4);
	x_buffoper(0);
	/* (reset: as FBPROBE 2 began each; the first open's alone: a FireBee
	   tester heard "a little unnecessary beep at automatic transition"
	   from one file to the next, 17 Nov 2026, and an AC'97 codec's reset
	   is heard) */
	if (!was_reset) {
		x_sndstatus(1);
		was_reset = 1;
	}
	x_setmode(1);			/* 16-bit stereo */
	x_devconnect(0, 8, 0, PRESCALE, 1);	/* DMA play to the DAC, 25 MHz clock, no handshake */
	x_setbuffer(0, ring, ring + 2 * ring_n);
	snd_fw = 2;			/* (EPLAY.PRG's variable too: 16-bit stereo, no tracks) */
	wpos = written = played = 0;
	playing = 0;
	hw_p = -1;
	snd_underruns = 0;
	snd_first_under = snd_least_lead = -1;
	return 1;
}

void snd_dac_volume(int att, int mute)
{
	if (!locked)
		return;
	if (att > 15)
		att = 15;	/* (the codec's most, 22.5 dB: play.c puts the rest on the samples) */
	x_soundcmd(0, (short)(((mute ? 15 : att) & 15) << 4));	/* LTATTEN */
	x_soundcmd(1, (short)(((mute ? 15 : att) & 15) << 4));	/* RTATTEN */
}

void snd_close(void)
{
	if (ring && playing)
		x_buffoper(0);
	playing = 0;
}

long snd_ring_frames(void)
{
	return ring_n;
}

/* where it plays now, from Buffptr: -1 if it says nothing to trust */
static long hw_pos(void)
{
	long p[4] = { 0, 0, 0, 0 }, a;
	if (x_buffptr(p))
		return -1;
	a = p[0];
	if (a < (long)ring || a > (long)(ring + 2 * ring_n))
		return -1;
	a = (a - (long)ring) >> 2;
	return a >= ring_n ? a - ring_n : a;
}

/* the frames played: the tick's (supervisor mode, by Supexec: no XBIOS),
   from where Buffptr said the sound plays (snd_poll, just before, in the
   same GEM turn), the 200 Hz clock counting the rings it went round in a
   turn held up past a ring; with no word from Buffptr, the clock alone */
void snd_update(void)
{
	unsigned long h;
	long d, est;
	if (!playing)
		return;
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Warray-bounds"	/* (a system variable's fixed address) */
	h = HZ200;
#pragma GCC diagnostic pop
	hz_acc += (long)(h - hz_last) * OUT_RATE;
	hz_last = h;
	est = hz_acc / 200;
	hz_acc -= est * 200;
	if (hw_p >= 0) {
		d = hw_p - (played - pos0) % ring_n;
		if (d < 0)
			d += ring_n;
		if (d > ring_n - 512 && est < ring_n / 2)
			d = 0;		/* (a little behind: still the same place) */
		while (est - d > ring_n / 2)
			d += ring_n;	/* (a whole ring went by meanwhile) */
		hw_p = -1;
	} else
		d = est;
	if (d <= 0)
		return;
	if (played + d > written) {
		if (!snd_underruns++)
			snd_first_under = played;
		if (raw)
			snd_silent += played + d - written;	/* (old sound, not the program's:
								   counted as silence, as snd.c) */
		written = played + d;
		wpos = (played + d - pos0) % ring_n;	/* (where the DMA is now) */
	}
	played += d;
	if (played > ring_n / 4) {
		long lead = written - played;
		if (snd_least_lead < 0 || lead < snd_least_lead)
			snd_least_lead = lead;
	}
}

/* (GEM's turn, before the tick: feed_poll) where the DMA is, from Buffptr */
void snd_poll(void)
{
	hw_p = playing ? hw_pos() : -1;
}

long snd_played(void)
{
	return played;
}

long snd_written(void)
{
	return written;
}

long snd_room(void)
{
	/* (a quarter of the ring kept behind where Buffptr says it plays: how
	   far ahead of that a FireBee's or a Milan's driver has already read
	   isn't known, and mxPlay keeps a whole second; the ring still holds
	   a second and a half ahead) */
	long r = ring_n - (written - played) - ring_n / 4;
	return r > 0 ? r : 0;
}

short *snd_ptr(long *n)
{
	*n = ring_n - wpos;
	return ring + 2 * wpos;
}

void snd_wrote(long n)
{
	wpos += n;
	if (wpos >= ring_n)
		wpos -= ring_n;
	written += n;
}

void snd_write(const short *frames, long n)
{
	while (n > 0) {
		long k, i;
		short *p = snd_ptr(&k);
		if (k > n)
			k = n;
		for (i = 0; i < k; i++, p += 2, frames += 2) {
			p[0] = frames[0];
			p[1] = frames[1];
		}
		snd_wrote(k);
		n -= k;
	}
}

void snd_play(void)
{
	if (!playing) {
		hz_last = (unsigned long)Supexec(hz_read);
		hz_acc = 0;
		hw_p = -1;
		x_buffoper(3);		/* play, looping */
		playing = 1;
	}
}

int snd_playing(void)
{
	return playing;
}

/* ---- the program's own ring (5 Dec 2026, for EVideo; snd.h): 16-bit
   stereo, the form the XBIOS's sound alone is sure of, at its rates */

#ifdef SND_XB_IN
#define N_RATES 8
#define RATES xb_rates
#else
static const long one_rate[1] = { 49170 };
#define N_RATES 1
#define RATES one_rate
#endif

int snd_formats(void)
{
	return SND_S16_STEREO;
}

int snd_rate_list(const long **rates)
{
	*rates = RATES;
	return N_RATES;
}

static long raw_bytes;
static short *raw_buf;
static int raw_paused, raw_was_playing;
static long quiet_w;		/* written when snd_quiet last put silence in */
static char raw_quiet;

/* (at the open, and at snd_resume) the XBIOS's sound set to play the ring */
static void raw_hw(void)
{
	x_buffoper(0);
	x_setmode(1);			/* 16-bit stereo */
	x_devconnect(0, 8, 0, PRESCALE, 1);
	x_setbuffer(0, ring, ring + 2 * ring_n);
}

int snd_open_raw(long rate, int form, long frames)
{
	int j, ok = 0;
	for (j = 0; j < N_RATES; j++)
		if (RATES[j] == rate)
			ok = 1;
	if (!ok || form != SND_S16_STEREO || frames < 256)
		return 0;
	if (raw_bytes < frames * 4) {
		short *p;
		if (raw_buf)
			Mfree(raw_buf);
		raw_buf = 0;
		raw_bytes = 0;
		p = x_alloc(frames * 4, 0);	/* (ST RAM) */
		if ((long)p <= 0)
			return 0;
		raw_buf = p;
		raw_bytes = frames * 4;
	}
	snd_close();
#ifdef SND_XB_IN
	out_rate = rate;
	out_pre = 1;
	for (j = 0; j < N_RATES; j++)
		if (xb_rates[j] == rate)
			out_pre = xb_pre[j];
#endif
	if (!was_reset) {
		x_sndstatus(1);
		was_reset = 1;
	}
	ring = raw_buf;
	ring_n = frames;
	memset(ring, 0, (size_t)frames * 4);
	raw_hw();
	raw = snd_raw = 1;
	snd_fw = 2;
	wpos = written = played = pos0 = 0;
	playing = 0;
	hw_p = -1;
	raw_paused = 0;
	raw_quiet = 0;
	snd_silent = 0;
	snd_underruns = 0;
	snd_first_under = snd_least_lead = -1;
	return 1;
}

void *snd_raw_ptr(long *n)
{
	*n = ring_n - wpos;
	return ring + 2 * wpos;
}

static void ring_rev(unsigned char *a, unsigned char *b)
{
	while (a < --b) {
		unsigned char t = *a;
		*a++ = *b;
		*b = t;
	}
}

void snd_pause(void)
{
	long k;
	if (!raw || raw_paused)
		return;
	raw_was_playing = playing;
	if (playing) {
		snd_poll();		/* (Buffptr's word, then the count up to it) */
		Supexec((long (*)(void))snd_update);
		x_buffoper(0);
		playing = 0;
		/* (what it plays next first in the ring: the DMA starts there) */
		k = (played - pos0) % ring_n;
		if (k > 0) {
			unsigned char *p = (unsigned char *)ring;
			ring_rev(p, p + 4 * k);
			ring_rev(p + 4 * k, p + 4 * ring_n);
			ring_rev(p, p + 4 * ring_n);
		}
		wpos -= k;
		if (wpos < 0)
			wpos += ring_n;
		pos0 = played;
	}
	raw_paused = 1;
	snd_give();
}

int snd_resume(void)
{
	if (!raw || !raw_paused)
		return 1;
	if (!snd_take())
		return 0;
	raw_hw();
	raw_paused = 0;
	if (raw_was_playing)
		snd_play();
	return 1;
}

int snd_paused(void)
{
	return raw_paused;
}

void snd_quiet(long lead)
{
	long k, room;
	if (!raw)
		return;
	if (raw_quiet && written != quiet_w)
		raw_quiet = 0;		/* (the program wrote since: that stretch over) */
	room = lead - (written - played);
	if (room <= 0)
		return;
	if (!raw_quiet) {
		raw_quiet = 1;
		if (!snd_underruns++)
			snd_first_under = played;
	}
	if (room > snd_room())
		room = snd_room();
	while (room > 0) {
		k = ring_n - wpos;
		if (k > room)
			k = room;
		memset(ring + 2 * wpos, 0, (size_t)k * 4);
		wpos += k;
		if (wpos >= ring_n)
			wpos -= ring_n;
		written += k;
		snd_silent += k;
		room -= k;
	}
	quiet_w = written;
}
