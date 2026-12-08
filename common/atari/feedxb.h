/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * feedxb.h - feed.h's calls with no interrupt, in EPLAY.PRG (feedfb.c
 * built again as feedxb.o): where the sound is the XBIOS's alone (snd_xb:
 * a FireBee's, a Milan's), feed.c gives each call to these, and the tick
 * runs from GEM's turns (feed_xb_poll), so that nothing touches the MFP.
 */
#ifndef FEEDXB_H
#define FEEDXB_H

void feed_xb_t0(void);
long feed_xb_us(void);
void feed_xb_term(void);
void feed_xb_on(void (*tick)(void), int hz);
void feed_xb_off(void);
void feed_xb_poll(void);

#endif
