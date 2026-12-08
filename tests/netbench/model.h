/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/* model.h - a DP8390 (an RTL8019AS in 8-bit mode) for nettest.c's host
 * build: its registers, remote DMA, transmit and receive ring, the wire a
 * UDP socket on this machine (fakewire.py the other end) */
#ifndef MODEL_H
#define MODEL_H
#include <stdint.h>
uint8_t model_rd(int reg);
void model_wr(int reg, uint8_t v);
void model_in(uint8_t *dst, long n);
void model_out(const uint8_t *src, long n);
uint32_t model_hz(void);
#endif
