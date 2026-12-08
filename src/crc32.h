/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * crc32.h - CRC-32 (IEEE 802.3, zlib's and ZIP's: reflected, 0xEDB88320,
 * started and ended inverted), for the family: EBackup's check of each file
 * the Gateway keeps (decided 8 Dec 2026); EUpdate's unzip and EPDF's zip
 * move onto it at their own releases.
 */
#ifndef AERA_CRC32_H
#define AERA_CRC32_H

/* crc32_update(0, p, n) is zlib's crc32(0, p, n); go on over the next piece
   with the value it gave, as zlib's */
unsigned long crc32_update(unsigned long crc, const void *p, long n);

#endif
