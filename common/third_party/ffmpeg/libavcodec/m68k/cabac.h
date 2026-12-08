/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright (C) 2026 AERA | Erez Yaary
 *
 * CABAC's get_cabac_inline for the 68020 and better (the CT63's 68060, the
 * V4SA's 68080, a 68040) and the ColdFire (the FireBee: mvz.b): the C's
 * sums (cabac_functions.h) in GCC's inline assembly, low and range kept in
 * registers from the first sum to the last and stored once, each table
 * through a register of its own (the 68060 takes a 32-bit displacement in
 * an index's full form slowly). The same bits and states as the C:
 * common/tests/vdec compares the pictures with the host's, byte for byte.
 *
 * This file is part of FFmpeg as the AERA family builds it
 * (common/third_party/ffmpeg, patches/0002-m68k-get-cabac.patch).
 *
 * FFmpeg is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * FFmpeg is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with FFmpeg; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
 */

#ifndef AVCODEC_M68K_CABAC_H
#define AVCODEC_M68K_CABAC_H

#include "libavcodec/cabac.h"
#include "config.h"

#if HAVE_INLINE_ASM && CABAC_BITS == 16

#ifdef __mcoldfire__
#define M68K_ZB(src, dst) "mvz.b " src ", " dst "\n\t"
#else
#define M68K_ZB(src, dst) "moveq #0, " dst "\n\t" "move.b " src ", " dst "\n\t"
#endif

/* refill2 as cabac_functions.h has it (without HAVE_FAST_CLZ), for the
   rare turn when low's 16 bits below are spent */
static av_noinline av_unused void refill2_m68k(CABACContext *c)
{
    int i;
    unsigned x;
    x = c->low ^ (c->low - 1);
    i = 7 - ff_h264_cabac_tables[H264_NORM_SHIFT_OFFSET + (x >> (CABAC_BITS - 1))];
    x = -CABAC_MASK;
    x += (c->bytestream[0] << 9) + (c->bytestream[1] << 1);
    c->low += x << i;
#if !UNCHECKED_BITSTREAM_READER
    if (c->bytestream < c->bytestream_end)
#endif
        c->bytestream += CABAC_BITS / 8;
}

#define get_cabac_inline get_cabac_inline_m68k
static av_always_inline int get_cabac_inline_m68k(CABACContext *c, uint8_t *const state)
{
    int low = c->low, range = c->range;
    int s, lps, t, m, bit;
    const uint8_t *norm = ff_h264_cabac_tables + H264_NORM_SHIFT_OFFSET;
    const uint8_t *lpst = ff_h264_cabac_tables + H264_LPS_RANGE_OFFSET;
    const uint8_t *mlps = ff_h264_cabac_tables + H264_MLPS_STATE_OFFSET + 128;
    __asm__ (
        /* RangeLPS = lps_range[2 * (range & 0xC0) + s] */
        M68K_ZB("(%[st])", "%[s]")
        "move.l  %[range], %[t]\n\t"
        "andi.l  #0xC0, %[t]\n\t"
        "add.l   %[t], %[t]\n\t"
        "add.l   %[s], %[t]\n\t"
        M68K_ZB("(%[lpst],%[t].l)", "%[lps]")
        /* range -= RangeLPS; m = ((range << 17) - low) >> 31 */
        "sub.l   %[lps], %[range]\n\t"
        "move.l  %[range], %[t]\n\t"
        "swap    %[t]\n\t"
        "clr.w   %[t]\n\t"
        "add.l   %[t], %[t]\n\t"
        "move.l  %[t], %[m]\n\t"
        "sub.l   %[low], %[m]\n\t"
        "add.l   %[m], %[m]\n\t"
        "subx.l  %[m], %[m]\n\t"
        /* low -= (range << 17) & m; range += (RangeLPS - range) & m */
        "and.l   %[m], %[t]\n\t"
        "sub.l   %[t], %[low]\n\t"
        "sub.l   %[range], %[lps]\n\t"
        "and.l   %[m], %[lps]\n\t"
        "add.l   %[lps], %[range]\n\t"
        /* s ^= m; *state = (mlps_state + 128)[s]; bit = s & 1 */
        "eor.l   %[m], %[s]\n\t"
        "move.b  (%[mlps],%[s].l), %[t]\n\t"
        "move.b  %[t], (%[st])\n\t"
        "moveq   #1, %[bit]\n\t"
        "and.l   %[s], %[bit]\n\t"
        /* the norm's shift of range, and of low */
        M68K_ZB("(%[norm],%[range].l)", "%[t]")
        "lsl.l   %[t], %[range]\n\t"
        "lsl.l   %[t], %[low]\n\t"
        : [low] "+d" (low), [range] "+d" (range), [s] "=&d" (s), [lps] "=&d" (lps),
          [t] "=&d" (t), [m] "=&d" (m), [bit] "=&d" (bit), [stv] "+m" (*state)
        : [st] "a" (state), [lpst] "a" (lpst), [mlps] "a" (mlps), [norm] "a" (norm)
        : "cc");
    c->low = low;
    c->range = range;
    if (!(low & CABAC_MASK))
        refill2_m68k(c);
    return bit;
}

#endif /* HAVE_INLINE_ASM && CABAC_BITS == 16 */

#endif /* AVCODEC_M68K_CABAC_H */
