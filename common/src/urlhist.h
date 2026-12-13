/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * urlhist.h - the last addresses opened (EPlay's last stations, EVideo's
 * last videos): a list of n entries of size bytes each, in the program's
 * own memory, the newest first. An address opened again moves to the
 * front, once; the oldest falls off the end. No INF here: each program
 * reads its entries into it (uh_set) and writes them (uh_get) under its
 * own keys.
 *
 *     static char mine[10][256];
 *     static URLHIST h;
 *     uh_init(&h, &mine[0][0], 10, 256);
 *     uh_set(&h, i, value_read);           (each key read, in order)
 *     if (uh_used(&h, url)) dirty = 1;     (an address opened)
 */
#ifndef URLHIST_H
#define URLHIST_H

typedef struct {
	char *buf;		/* n entries of size bytes, "" where empty */
	int n, size;
} URLHIST;

void uh_init(URLHIST *h, char *buf, int n, int size);
/* entry i as read from the program's INF ("" or too long: empty); the
   gaps closed afterwards by uh_used or uh_count's order */
void uh_set(URLHIST *h, int i, const char *url);
/* entry i, "" past the last */
const char *uh_get(const URLHIST *h, int i);
/* the entries that hold an address (they come first) */
int uh_count(const URLHIST *h);
/* url to the front (moved up if it was there): 1 when the list changed,
   0 when it was first already, too long or empty */
int uh_used(URLHIST *h, const char *url);
/* entry i taken out, the rest moved up: 1 when there was one */
int uh_forget(URLHIST *h, int i);

#endif
