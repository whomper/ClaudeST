/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * dsppoly.h - ChaCha20-Poly1305 records with the MAC on the Falcon's DSP
 * (dsppoly.c): tls_chapol_accel's.
 */
#ifndef DSPPOLY_H
#define DSPPOLY_H

int dsppoly_present(void);		/* this machine has a DSP56001 */
/* a record as chapol.c's chapol_run (encrypt: seal), turn() between its
   2 KB pieces; 1 if done, 0 if the 68030 is to do it (no DSP to be had,
   a short record, or the DSP stopped answering: the data as it came) */
int dsppoly_accel(const void *key, const void *iv, void *data, unsigned long len, const void *aad,
		  unsigned long aad_len, void *tag, int encrypt, void (*turn)(void));
extern unsigned long dsppoly_records, dsppoly_loads;

#endif
