/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/* the AES and VDI calls statbar.c makes, for the host test (test_statbar.c) */
#define BEG_UPDATE 1
#define END_UPDATE 0
#define M_OFF 256
#define M_ON 257
#define WF_FIRSTXYWH 11
#define WF_NEXTXYWH 12

short wind_update(short mode);
short graf_mouse(short num, void *form);
short wind_get(short h, short field, short *a, short *b, short *c, short *d);
void vswr_mode(short h, short mode);
void vsf_interior(short h, short style);
void vsf_perimeter(short h, short on);
void vsf_color(short h, short color);
void vsf_style(short h, short idx);
void vqf_attributes(short h, short *a);
void vr_recfl(short h, const short *pxy);
void vst_effects(short h, short fx);
void vst_color(short h, short color);
typedef struct {
	void *fd_addr;
	short fd_w, fd_h, fd_wdwidth, fd_stand, fd_nplanes, fd_r1, fd_r2, fd_r3;
} MFDB;
void vrt_cpyfm(short h, short mode, const short *pxy, MFDB *src, MFDB *dst, const short *colors);
