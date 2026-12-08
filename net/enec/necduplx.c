/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * necduplx.c - NECDUPLX.TTP: the duplex of an EtherNEC's or NetUSBee's
 * RTL8019AS, which lives in its 93C46 EEPROM.
 *
 * The RTL8019AS's datasheet (Realtek LS003.8; 5.1.2.2, CONFIG3, "Type=R
 * except Bit[2:1]=R/W"; 6.1, the initial values: CONFIG3's FUDUP from the
 * 9346 in every mode, jumper mode too; 6.3, the 9346's contents: byte 02H
 * CONFIG3, 03H CONFIG4, 04H-09H the Ethernet address) leaves software no
 * way to change FUDUP but the EEPROM. This program reads the whole EEPROM
 * through 9346CR at EEM 10 ("9346 programming": bits 3-0 the EECS, EESK,
 * EEDI and EEDO pins), keeps a copy in NECEEPRM.BAK beside it, and with
 * HALF or FULL changes FUDUP (bit 6) in the CONFIG3 byte alone: EWEN, WRITE
 * of the word that holds it (the CAT93C46 clears a word itself before
 * writing it), EWDS. Then it reads the EEPROM back, has the chip load it
 * again (EEM 01, auto-load, about 2 ms) and shows CONFIG3 before and after.
 * RESTORE writes NECEEPRM.BAK back the same way.
 *
 * Which half of word 1 is byte 02H is found from the card: the chip loads
 * its PROM's Ethernet address from bytes 04H-09H, so the EEPROM's words 2-4
 * match that address in one byte order only. Nothing is written when they
 * match neither (or both), when the chip doesn't say 'P' 'p' at page 0's
 * $0A-$0B, when page 3 doesn't answer as the datasheet says, when the
 * EEPROM reads all $FF or all $00, or when the copy of it on the disk
 * doesn't read back the same.
 *
 * NECEEPRM.BAK: the 64 words, each high byte first, as they were the first
 * time NECDUPLX ran (it is never written over; a later run's copy goes to
 * NECEEPRM.PRE). Run without STinG: STinG's driver uses the card.
 *
 * The rigs: NECDUPLX.INF beside it with NATFEATS=1, DO=SHOW|HALF|FULL|
 * RESTORE and YES=1 runs without the keyboard.
 */
#include <string.h>
#include <stdio.h>
#include "tos.h"

#pragma GCC diagnostic ignored "-Warray-bounds"	/* the card's and the clock's fixed addresses */

long nf_on = 0;

#define RD(r)		(*(volatile u8 *)(0xFA0000L + ((long)(r) << 9)))
#define WR(r, v)	((void)*(volatile u8 *)(0xFB0000L + ((long)(r) << 9) + ((long)(u8)(v) << 1)))
#define HZ200		(*(volatile u32 *)0x4baL)
#define Super(s)	trap1_wl(0x20, (long)(s))

#define VERSION "3"
static const char bak_name[] = "NECEEPRM.BAK";
static const char pre_name[] = "NECEEPRM.PRE";

static char line[200];
static int rig, yes;

static void say(const char *s)
{
	Cconws(s);
	if (nf_on)
		nf_debug(s);
}

static int key_yes(const char *q)
{
	long k;
	say(q);
	if (rig) {
		say(yes ? "Y (NECDUPLX.INF)\r\n" : "N (NECDUPLX.INF)\r\n");
		return yes;
	}
	for (;;) {
		k = Bconin(2) & 0xff;
		if (k == 'y' || k == 'Y') {
			say("Y\r\n");
			return 1;
		}
		if (k == 'n' || k == 'N' || k == 27) {
			say("N\r\n");
			return 0;
		}
	}
}

static void wait_ticks(u32 n)
{
	u32 t = HZ200;
	while (HZ200 - t < n)
		;
}

/* ---- a 68030's data cache off while the card is touched */
static long cacr_was = -1;

static void cache_off(void)
{
	if (get_cookie(0x5F435055L) / 10 == 3) {	/* '_CPU' 30 */
		long c;
		__asm__ volatile(".long 0x4e7a0002\n\tmove.l %%d0,%0" : "=d"(c) : : "d0");	/* movec cacr,d0 */
		cacr_was = c;
		c = (c & ~0x100L) | 0x800L;
		__asm__ volatile("move.l %0,%%d0\n\t.long 0x4e7b0002" : : "d"(c) : "d0");	/* movec d0,cacr */
	}
}

static void cache_back(void)
{
	if (cacr_was >= 0) {
		long c = cacr_was | 0x800L;
		__asm__ volatile("move.l %0,%%d0\n\t.long 0x4e7b0002" : : "d"(c) : "d0");
	}
}

/* ---- the chip */
static u8 mac[6], id0, id1;

/* reset, stopped, page 0; 0 when nothing answers */
static int chip_reset(void)
{
	u8 v = RD(0x1f);
	u32 t = HZ200;
	WR(0x1f, v);
	while (!(RD(0x07) & 0x80))
		if (HZ200 - t > 40)
			return 0;
	WR(0x07, 0xff);
	WR(0x00, 0x21);
	return RD(0x00) == 0x21;
}

/* the PROM's Ethernet address (loaded from the EEPROM's bytes 04H-09H) */
static void chip_mac(void)
{
	int i;
	WR(0x0e, 0x48);		/* DCR: bytes */
	WR(0x0a, 0);
	WR(0x0b, 0);
	WR(0x0f, 0);
	WR(0x07, 0xff);
	WR(0x0c, 0x20);		/* monitor */
	WR(0x0d, 0x02);		/* loopback */
	WR(0x0a, 12);
	WR(0x0b, 0);
	WR(0x08, 0);
	WR(0x09, 0);
	WR(0x00, 0x0a);		/* remote read, start */
	for (i = 0; i < 6; i++) {
		mac[i] = RD(0x10);
		(void)RD(0x10);	/* each byte twice */
	}
	WR(0x00, 0x22);
	WR(0x07, 0x40);
	WR(0x00, 0x21);
}

/* ---- the 93C46, through 9346CR (page 3, offset 1) at EEM 10 */
#define EE(v)	WR(0x01, 0x80 | (v))
#define CS	0x08
#define SK	0x04
#define DI	0x02

static int ee_do(void)
{
	(void)RD(0x01);		/* DO valid 1 us after SK's rise at most */
	return RD(0x01) & 1;
}

/* CS up and the instruction's n bits, MSB first, clocked in on SK's rise */
static void ee_bits(u32 v, int n)
{
	while (n--) {
		u8 d = (v >> n) & 1 ? DI : 0;
		EE(CS | d);
		EE(CS | SK | d);
		EE(CS | d);
	}
}

static int ee_dummy;	/* a READ's dummy 0 read as 1: no EEPROM answered */

static u16 ee_read(int a)
{
	u16 w = 0;
	int i;
	EE(CS);
	ee_bits(0x180 | a, 9);		/* 1 10 aaaaaa */
	if (ee_do())
		ee_dummy = 1;
	for (i = 0; i < 16; i++) {
		EE(CS | SK);
		w = (u16)(w << 1 | ee_do());
		EE(CS);
	}
	EE(0);
	return w;
}

static void ee_cmd(u32 v, int n)
{
	EE(CS);
	ee_bits(v, n);
	EE(0);
}

/* 0 when the EEPROM said ready within 50 ms (its write takes 10 at most) */
static int ee_write(int a, u16 w)
{
	u32 t;
	EE(CS);
	ee_bits(((u32)(0x140 | a) << 16) | w, 25);	/* 1 01 aaaaaa, 16 bits */
	EE(0);			/* CS down starts the write */
	EE(CS);
	t = HZ200;
	while (!ee_do())
		if (HZ200 - t > 10) {
			EE(0);
			return -1;
		}
	EE(0);
	return 0;
}

static u16 rom[64];

static void ee_read_all(void)
{
	int i;
	ee_dummy = 0;
	WR(0x01, 0x80);
	for (i = 0; i < 64; i++)
		rom[i] = ee_read(i);
	WR(0x01, 0x00);
}

/* ---- page 3 */
static void page3(void)
{
	WR(0x00, 0xe1);
}

static void page0(void)
{
	WR(0x00, 0x21);
}

static u8 config3(void)
{
	u8 v;
	page3();
	v = RD(0x06);
	page0();
	return v;
}

/* the page select over the cartridge port: CR reads back with page 3 (its
   other bits as the chip has them: a NetUSBee's reads STA too, $e3), CONFIG0's
   bits 1-0 are 0, 9346CR takes EEM 11 and 00 back (its unused bits 5-4 may
   read 1: $f0 and $30) */
static int page3_ok(void)
{
	int ok;
	u8 cr, c0, e1, e2;
	page3();
	cr = RD(0x00);
	c0 = RD(0x03);
	WR(0x01, 0xc0);
	e1 = RD(0x01);
	WR(0x01, 0x00);
	e2 = RD(0x01);
	page0();
	ok = (cr & 0xc0) == 0xc0 && !(c0 & 3) && (e1 & 0xc0) == 0xc0 && !(e2 & 0xc0);
	snprintf(line, sizeof(line), "Page 3: CR $%02x, CONFIG0 $%02x, 9346CR $%02x at EEM 11, $%02x at 00: %s\r\n",
		 cr, c0, e1, e2, ok ? "reached" : "NOT as the datasheet says");
	say(line);
	return ok;
}

/* EEM 01: the chip loads the EEPROM again (about 2 ms); CR is $21 after */
static void autoload(void)
{
	page3();
	WR(0x01, 0x40);
	wait_ticks(3);
	page0();
}

/* ---- the EEPROM's contents */
static int order;	/* 2: a word's even byte in its low half; 1: in its high half */

static u8 byte_at(const u16 *r, int b)
{
	u16 w = r[b >> 1];
	int low = (b & 1) == 0 ? order == 2 : order == 1;
	return (u8)(low ? w : w >> 8);
}

static int find_order(const u16 *r)
{
	int i, lo = 1, hi = 1;
	for (i = 0; i < 3; i++) {
		if (r[2 + i] != (u16)(mac[2 * i] | mac[2 * i + 1] << 8))
			lo = 0;
		if (r[2 + i] != (u16)(mac[2 * i] << 8 | mac[2 * i + 1]))
			hi = 0;
	}
	return lo && !hi ? 2 : hi && !lo ? 1 : 0;
}

static int all_same(const u16 *r, u16 v)
{
	int i;
	for (i = 0; i < 64; i++)
		if (r[i] != v)
			return 0;
	return 1;
}

static void show(const u16 *r)
{
	int i, j, k;
	for (i = 0; i < 64; i += 8) {
		k = snprintf(line, sizeof(line), "  %02x:", i);
		for (j = 0; j < 8; j++)
			k += snprintf(line + k, sizeof(line) - k, " %04x", r[i + j]);
		snprintf(line + k, sizeof(line) - k, "\r\n");
		say(line);
	}
}

/* ---- files: 64 words, high byte first */
static int file_read(const char *name, u16 *r)
{
	u8 b[128];
	long h = Fopen(name, 0), n;
	int i;
	if (h < 0)
		return -1;
	n = Fread((short)h, 128, b);
	Fclose((short)h);
	if (n != 128)
		return -2;
	for (i = 0; i < 64; i++)
		r[i] = (u16)(b[2 * i] << 8 | b[2 * i + 1]);
	return 0;
}

static int file_write(const char *name, const u16 *r)
{
	u8 b[128];
	long h, n;
	int i;
	for (i = 0; i < 64; i++) {
		b[2 * i] = (u8)(r[i] >> 8);
		b[2 * i + 1] = (u8)r[i];
	}
	h = Fcreate(name, 0);
	if (h < 0)
		return -1;
	n = Fwrite((short)h, 128, b);
	Fclose((short)h);
	return n == 128 ? 0 : -1;
}

/* the EEPROM's copy on the disk, read back: 0 when there is one that
   matches what the EEPROM holds now */
static int backup(void)
{
	u16 f[64];
	int r = file_read(bak_name, f);
	if (r == 0 && !memcmp(f, rom, sizeof(rom))) {
		say("NECEEPRM.BAK is there and holds what the EEPROM holds.\r\n");
		return 0;
	}
	if (r == 0) {	/* the first run's copy, kept: this one goes beside it */
		say("NECEEPRM.BAK is there and holds an earlier EEPROM (kept as it is).\r\n");
		if (file_write(pre_name, rom) || file_read(pre_name, f) || memcmp(f, rom, sizeof(rom))) {
			say("NECEEPRM.PRE couldn't be written and read back the same: nothing changed.\r\n");
			return -1;
		}
		say("This EEPROM's copy: NECEEPRM.PRE, read back the same.\r\n");
		return 0;
	}
	if (file_write(bak_name, rom) || file_read(bak_name, f) || memcmp(f, rom, sizeof(rom))) {
		say("NECEEPRM.BAK couldn't be written and read back the same: nothing changed.\r\n");
		return -1;
	}
	say("The EEPROM's copy: NECEEPRM.BAK, read back the same.\r\n");
	return 0;
}

/* the words that differ written, the EEPROM read again and compared */
static int write_words(const u16 *want)
{
	int i, n = 0, bad = 0;
	page3();
	WR(0x01, 0x80);
	ee_cmd(0x130, 9);		/* EWEN: 1 00 11xxxx */
	for (i = 0; i < 64; i++)
		if (rom[i] != want[i]) {
			if (ee_write(i, want[i]))
				bad = 1;
			n++;
		}
	ee_cmd(0x100, 9);		/* EWDS: 1 00 00xxxx */
	WR(0x01, 0x00);
	ee_read_all();
	page0();
	snprintf(line, sizeof(line), "%d word%s written%s; read back: %s\r\n", n, n == 1 ? "" : "s",
		 bad ? " (the EEPROM didn't say ready in time)" : "",
		 memcmp(rom, want, sizeof(rom)) ? "NOT as written" : "as written");
	say(line);
	return memcmp(rom, want, sizeof(rom)) ? -1 : 0;
}

static void inf_read(char *what)
{
	char b[200], *p;
	long h = Fopen("NECDUPLX.INF", 0), n;
	if (h < 0)
		return;
	n = Fread((short)h, sizeof(b) - 1, b);
	Fclose((short)h);
	if (n <= 0)
		return;
	b[n] = 0;
	nf_on = strstr(b, "NATFEATS=1") != NULL;
	yes = strstr(b, "YES=1") != NULL;
	rig = 1;
	if ((p = strstr(b, "DO=")) != NULL) {
		int i;
		for (i = 0; i < 9 && p[3 + i] > ' '; i++)
			what[i] = p[3 + i];
		what[i] = 0;
	}
}

static int upper_is(const char *a, const char *b)
{
	while (*a && *b) {
		char c = *a >= 'a' && *a <= 'z' ? (char)(*a - 32) : *a;
		if (c != *b)
			return 0;
		a++;
		b++;
	}
	return !*a && !*b;
}

/* 0 done or nothing to do, 1 refused or failed */
static int run(const char *what)
{
	u16 want[64];
	u8 c3_before, c3_after, b;
	int i, act;

	if (!chip_reset()) {
		say("No card answers on the cartridge port.\r\n");
		return 1;
	}
	id0 = RD(0x0a);
	id1 = RD(0x0b);
	snprintf(line, sizeof(line), "The chip's ID at $0A-$0B: $%02x $%02x%s\r\n", id0, id1,
		 id0 == 0x50 && id1 == 0x70 ? " ('Pp': an RTL8019AS)" : ": NOT an RTL8019AS");
	say(line);
	if (id0 != 0x50 || id1 != 0x70)
		return 1;
	chip_mac();
	snprintf(line, sizeof(line), "The card's address (its PROM): %02x:%02x:%02x:%02x:%02x:%02x\r\n",
		 mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
	say(line);
	if (!page3_ok())
		return 1;
	c3_before = config3();
	snprintf(line, sizeof(line), "CONFIG3 now: $%02x, %s duplex\r\n", c3_before, c3_before & 0x40 ? "full" : "half");
	say(line);

	page3();
	ee_read_all();
	page0();
	say("The EEPROM (93C46, 64 words):\r\n");
	show(rom);
	if (ee_dummy || all_same(rom, 0xffff) || all_same(rom, 0x0000)) {
		say(ee_dummy ? "No EEPROM answers (its READ's leading 0 is missing).\r\n"
			: "The EEPROM reads all the same: not a card's contents.\r\n");
		return 1;
	}
	order = find_order(rom);
	if (!order) {
		say("Words 2-4 aren't the card's address in either byte order: the EEPROM isn't what the chip loaded.\r\n");
		return 1;
	}
	b = byte_at(rom, 2);
	snprintf(line, sizeof(line), "Words 2-4 hold the address (byte 00H in each word's %s half).\r\n"
		 "Its bytes 00H-03H: CONFIG1 $%02x, CONFIG2 $%02x, CONFIG3 $%02x, CONFIG4 $%02x: %s duplex\r\n",
		 order == 2 ? "low" : "high", byte_at(rom, 0), byte_at(rom, 1), b, byte_at(rom, 3),
		 b & 0x40 ? "full" : "half");
	say(line);
	if (backup())
		return 1;

	act = upper_is(what, "HALF") ? 1 : upper_is(what, "FULL") ? 2 : upper_is(what, "RESTORE") ? 3 : 0;
	if (!act) {
		say("Nothing changed. NECDUPLX HALF or FULL sets the duplex, NECDUPLX RESTORE puts NECEEPRM.BAK back.\r\n");
		return 0;
	}
	memcpy(want, rom, sizeof(want));
	if (act == 3) {
		if (file_read(bak_name, want)) {
			say("NECEEPRM.BAK can't be read: nothing changed.\r\n");
			return 1;
		}
		if (all_same(want, 0xffff) || all_same(want, 0x0000) || find_order(want) != order) {
			say("NECEEPRM.BAK doesn't hold this card's address as the EEPROM does: nothing changed.\r\n");
			return 1;
		}
		if (!memcmp(want, rom, sizeof(want))) {
			say("The EEPROM holds NECEEPRM.BAK already: nothing to do.\r\n");
			return 0;
		}
		say("NECEEPRM.BAK:\r\n");
		show(want);
	} else {
		int k = order == 2 ? 0 : 8;	/* where byte 02H is in word 1 */
		if (act == 1)
			want[1] = (u16)(want[1] & ~(0x40 << k));
		else
			want[1] = (u16)(want[1] | (0x40 << k));
		if (want[1] == rom[1]) {
			snprintf(line, sizeof(line), "The EEPROM has %s duplex already: nothing to do.\r\n", act == 1 ? "half" : "full");
			say(line);
			return 0;
		}
	}
	for (i = 0; i < 64; i++)
		if (want[i] != rom[i]) {
			snprintf(line, sizeof(line), "Word %02x: $%04x -> $%04x\r\n", i, rom[i], want[i]);
			say(line);
		}
	if (!key_yes("Write this into the EEPROM? (Y/N) ")) {
		say("Nothing changed.\r\n");
		return 0;
	}
	if (write_words(want)) {
		say("The EEPROM doesn't hold what was written. Run NECDUPLX RESTORE before rebooting.\r\n");
		show(rom);
		return 1;
	}
	autoload();
	c3_after = config3();
	snprintf(line, sizeof(line), "The chip loaded the EEPROM again: CONFIG3 $%02x -> $%02x, %s duplex%s\r\n",
		 c3_before, c3_after, c3_after & 0x40 ? "full" : "half",
		 (c3_after ^ b) & 0x40 ? "" : " (as before)");
	say(line);
	return 0;
}

/* the command line's first word, from the basepage (crt0 hands main no
   argc or argv): a length byte at $80, then the text */
static void cmdline(char *what)
{
	const unsigned char *c = (const unsigned char *)_BasePage + 0x80;
	int n = c[0], i = 1, k = 0;
	if (n > 126)
		n = 126;
	while (i <= n && c[i] <= ' ')
		i++;
	while (i <= n && c[i] > ' ' && k < 9)
		what[k++] = (char)c[i++];
	if (k)
		what[k] = 0;
}

int main(void)
{
	char what[10] = "";
	long ssp;
	int r;
	inf_read(what);
	cmdline(what);
	say("NECDUPLX " VERSION ": the duplex in an EtherNEC's or NetUSBee's EEPROM\r\n");
	if (get_cookie(0x5354694BL)) {		/* 'STiK' */
		say("STinG is loaded and its driver uses the card. Boot without STinG (hold Control\r\n"
		    "while booting, or move STING.PRG out of AUTO), then run NECDUPLX again.\r\n");
		r = 1;
	} else {
		ssp = Super(0);
		cache_off();
		r = run(what);
		page0();
		cache_back();
		Super(ssp);
	}
	say(r ? "NECDUPLX done: nothing more was changed.\r\n" : "NECDUPLX done.\r\n");
	if (!rig) {
		say("Press a key.\r\n");
		Bconin(2);
	}
	return r;
}
