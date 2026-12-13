/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * qr.h - QR codes for a short text, such as EChat's QR sign-in token
 * ("tg://login?token=..."): byte mode, error correction level M, versions
 * 1 to 10 (21 x 21 to 57 x 57 modules, up to 213 bytes). Ported from
 * Project Nayuki's QR Code generator library (MIT licence; the notice is at
 * the top of qr.c and in third_party/qrcodegen/LICENSE.txt). ui/qrdraw.h
 * draws the result.
 */
#ifndef AERA_QR_H
#define AERA_QR_H

#define QR_MAX_LEN	213	/* the most bytes a code takes (version 10, level M) */
#define QR_MAX_SIZE	57	/* the most modules a side (version 10) */
#define QR_ROW		8	/* bytes a row of modules takes in the buffer */
/* the caller's buffer for qr_encode: the modules, a row of QR_ROW bytes
   each, the first module of a row in the top bit of its first byte; the
   rest is qr_encode's own work space */
#define QR_BUF		(2 * QR_MAX_SIZE * QR_ROW + 346)

/* data[0 .. len) into the smallest code that holds it: modules (QR_BUF
   bytes) and *size (21 to 57). 0, or -1 when len is below 0 or above
   QR_MAX_LEN (nothing written) */
int qr_encode(const unsigned char *data, int len, unsigned char *modules, int *size);

/* 1 for a dark module at (x, y), 0 for a light one or one outside the code */
int qr_module(const unsigned char *modules, int size, int x, int y);

#endif
