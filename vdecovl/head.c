/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/* head.c - VDEC.OVL's VDEC_OVL, first in its text (tlsovl/ovl.ld keeps
   the .tlsovl section there) */
#include "vdecovl.h"

#ifndef VDECOVL_VERSION
#define VDECOVL_VERSION "0.0"
#endif

__attribute__((section(".tlsovl"), used)) const VDEC_OVL vdecovl = {
	VDEC_OVL_MAGIC, VDEC_OVL_ABI, VDECOVL_VERSION " (FFmpeg 7.1)",
	vdec_open, vdec_next, vdec_seek, vdec_close
};
