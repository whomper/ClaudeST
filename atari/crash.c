/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * crash.c - the crash catcher (see crash.h, and crash.S for the
 * exception entries), from EMail. The report gives the bombs, where they
 * went off as an offset into the program ("EMail+$1A2B4", which
 * common/tools/crashaddr.py turns into a function name with the build of
 * that version), the registers, likely callers from the stack and the
 * last status line.
 */
#include <stdarg.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "tos.h"
#include "crash.h"

/* the landing's stack and the report: taken when the catcher is
   installed (not in a desk accessory, which never installs it). The
   landing, the report and the app's crash_cleanup (alerts, closing its
   windows: the AES and VDI work on the system stack) used 424 bytes of
   it in EMail's check; test builds (CRASH_TEST) say how much on the
   emulator's console */
#ifndef CRASH_STACK
#define CRASH_STACK 4096
#endif
#define REP_SIZE 3000

/* shared with crash.S */
short crash_busy, crash_cpu, crash_fvec, crash_newsr;
long crash_regs[15], crash_usp;
extern long crash_old_term;		/* crash.S, in crash_term's XBRA header */
extern long *const crash_slot[12];	/* crash.S: each entry's XBRA "before" slot */
#define crash_old(i) (*crash_slot[i])
long crash_stack_top;
void crash_e2(void), crash_e3(void), crash_e4(void), crash_e5(void),
     crash_e6(void), crash_e7(void), crash_e8(void), crash_e11(void), crash_term(void);
long crash_take(unsigned short *f, long vec);
void crash_landing(void);
void crash_restore(void);

void (*crash_cleanup)(const char *what);
void (*crash_report)(const char *text, long n);
extern short _is_acc;			/* crt0.S */

/* the vectors caught: 2 to 8, and 11 (line F) but on TOS 1.0x
   (sup_install); a line F outside the program's code goes on to the
   handler before ours (crash_e11) */
static void (*const entry[12])(void) = {
	0, 0, crash_e2, crash_e3, crash_e4, crash_e5, crash_e6, crash_e7, crash_e8, 0, 0, crash_e11
};
static const char *const names[12] = {
	0, 0, "bus error, 2 bombs", "address error, 3 bombs", "illegal instruction, 4 bombs",
	"division by zero, 5 bombs", "CHK, 6 bombs", "TRAPV, 7 bombs", "privilege violation, 8 bombs", 0, 0,
	"line F (an FPU instruction or none), 11 bombs"
};
#define CAUGHT(i) ((i) >= 2 && (i) <= 11 && entry[i] != 0)

static int installed;
static int term_set;		/* MiNT: crash_term put on the process's own etv_term (Setexc 0x102) */
static const char *app = "the program", *app_version = "";
static char path[220];
static char note[80];
/* the program's code (crash.S looks at it too) and its end */
u32 crash_text_lo, crash_text_hi;
static u32 prog_hi;
#define text_lo crash_text_lo
#define text_hi crash_text_hi

/* what the exception left */
static long c_vec, c_pc, c_addr;
static short c_sr, c_has_addr;

/* TOS's own record of the last bombs, from $380 */
static long prev[27];
static const char *prev_name;
static void text_check(void);
static char prg[220];		/* the program's file (crash_program, else the folder and the app's name) */

void crash_note(const char *what)
{
	strncpy(note, what, sizeof(note) - 1);
}

/* ---------------- in the exception (supervisor mode) ---------------- */

/* a frame's size (0: unknown) and the address it faulted on, if any */
static long frame(const unsigned short *f, long vec, long *addr, short *has)
{
	long size;
#ifdef __mcoldfire__
	/* a ColdFire's frame: the format and vector, SR, PC, and as many bytes
	   again as the stack was out of line (the format, 4 to 7, less 4); an
	   access error's address is in the MMU's register, not the frame */
	(void)vec;
	(void)addr;
	*has = 0;
	size = f[0] >> 12;
	return size >= 4 && size <= 7 ? 8 + size - 4 : 0;
#endif
	*has = 1;
	if (!crash_cpu && vec <= 3) {	/* the 68000's long bus/address error frame */
		*addr = (long)f[1] << 16 | f[2];
		return 14;
	}
	if (!crash_cpu) {
		*has = 0;
		return 6;
	}
	switch (f[3] >> 12) {
	case 0: case 1: size = 8; *has = 0; break;
	case 2: case 3: size = 12; *addr = (long)f[4] << 16 | f[5]; break;
	case 4: size = 16; *addr = (long)f[4] << 16 | f[5]; break;
	case 7: size = 60; *addr = (long)f[10] << 16 | f[11]; break;
	case 8: size = 58; *addr = (long)f[5] << 16 | f[6]; break;
	case 9: size = 20; *has = 0; break;
	case 10: size = 32; *addr = (long)f[8] << 16 | f[9]; break;
	case 11: size = 92; *addr = (long)f[8] << 16 | f[9]; break;
	default: return 0;
	}
	if (vec > 3)
		*has = 0;
	return size;
}

static volatile long *low(long a);

/* TOS's BIOS and XBIOS calls keep the caller's registers in a block below
   savptr ($4A2), one a call, and give it back on return. A Supexec that a
   fault taken in it abandons never returns: its block is given back here,
   or each crash caught in one boot took another (measured: 46 bytes a
   crash on TOS 1.04, TOS 4.04 and EmuTOS on an ST, 48 on EmuTOS on a
   Falcon). savptr_user: savptr in user mode, worked out by sup_install;
   0: not known, left alone. The supervisor stack needs nothing: at Pterm
   GEMDOS goes back to the parent with the supervisor stack the parent had
   (Super(0) read it steady over the ten on all four) */
static long savptr_user, savptr_nested;

/* savptr inside a Supexec made from user mode (one block below
   savptr_user), and the interrupt level user mode runs at: a fault in the
   program's code in supervisor mode is landed (GEMDOS, the AES, Pterm)
   only from there, a Supexec or Super() of its own. Taken at interrupt
   time (an interrupt routine of the program's: a sound tick, the DSP's
   host port, a VBL), the main program may be inside GEMDOS, which isn't
   re-entrant: the landing's Fopen/Fwrite then wrote GEMDOS's half-done
   FAT and directory buffers to that drive (a tester's CT60, 16 Nov 2026:
   the partition EPlay loaded an MP3 from damaged after each crash). Such
   a fault goes on to TOS, as one outside the program does */
static long savptr_one = -1;
static unsigned short ipl_user = 0x0700;

static void sup_nested(void)
{
	savptr_nested = *low(0x4A2L);
}

/* the program is the process running now (GEMDOS's p_run, TOS 1.02 and
   later); supervisor mode */
static int ours_running(void)
{
	const unsigned char *h = (const unsigned char *)*low(0x4F2L);	/* _sysbase */
	long *run;
	if (h == 0 || *(const unsigned short *)(h + 2) < 0x0102)
		return 0;
	run = *(long *const *)(h + 0x28);
	return run != 0 && *run == (long)_BasePage;
}

/* the frame's size if the fault is the program's to handle, else 0 (on to
   TOS); notes what happened. Runs in the exception. */
long crash_take(unsigned short *f, long vec)
{
#ifdef __mcoldfire__
	const unsigned short *s = f + 1;	/* (a ColdFire's: SR and PC after the format word) */
#else
	const unsigned short *s = !crash_cpu && vec <= 3 ? f + 4 : f;
#endif
	long size;
	u32 pc = (u32)s[1] << 16 | s[2], old = (u32)crash_old(vec);
	/* a 68000 (and 68010) uses 24 bits of an address: TOS 1.x's own
	   handlers carry the vector's number in the top byte ($08FC0B0A) */
	u32 at = crash_cpu < 20 ? old & 0xFFFFFFUL : old;
	int rom = at >= 0xE00000UL && at < 0x1000000UL;
	if (s[0] & 0x2000) {
		/* supervisor mode: the program's own code there (a Supexec of its:
		   a DSP's host port, a hardware register) is ours; the system's,
		   a driver's or an interrupt's goes on to TOS, which leaves its
		   record of the bombs for the next start */
		if (pc < text_lo || pc >= text_hi)
			return 0;
		/* not at interrupt time (the level above user mode's), and not
		   inside another BIOS or XBIOS call (savptr neither user mode's
		   nor one Supexec's): see ipl_user */
		if ((s[0] & 0x0700) > ipl_user)
			return 0;
		if (savptr_user) {
			long sp = *low(0x4A2L);
			if (sp != savptr_user && sp != savptr_one)
				return 0;
		}
	} else if (pc < text_lo || pc >= prog_hi) {
		/* in someone else's code, with a handler of theirs before ours:
		   theirs. STinG gets into supervisor mode by running "or.w #0,sr"
		   in user mode and catching the privilege violation (protect_exec,
		   in TCP_open and others); taking it for a crash bombed every
		   connection. Line F outside the program is never ours: TOS
		   1.0x's ROM calls its own routines with it, an FPU emulator
		   runs the code it is. With TOS's own handler (in ROM), or while
		   the program is the process running (a wild jump of its own
		   through a pointer gone bad: on a machine whose drivers hook the
		   vectors, its bombs went to TOS and nothing said where), ours */
		if (vec == 11 || (!rom && (vec == 8 || !ours_running())))
			return 0;
	}
	if (!(size = frame(f, vec, &c_addr, &c_has_addr)))
		return 0;
	if ((s[0] & 0x2000) && savptr_user)
		*low(0x4A2L) = savptr_user;	/* the abandoned call's block back */
	c_vec = vec;
	c_sr = s[0];
	c_pc = (long)s[1] << 16 | s[2];
	crash_fvec = (short)(vec * 4);
	crash_newsr = s[0] & 0x0700;		/* user mode, the same interrupt level */
	crash_busy = 1;
	return size;
}

/* a system variable or vector (GCC won't take a constant address) */
static volatile long *low(long a)
{
	volatile long *p;
	__asm__("" : "=a"(p) : "0"(a));
	return p;
}

/* who had hooked a vector over ours by the time the program ended
   (crash_over): "bus error: NVDI" and so on */
static char over[160];
static int over_n;
static unsigned short hooked;	/* the vectors sup_install put the catcher on, by bit */
static int hk_safe(u32 a);

/* one piece onto over[], ", " between the vectors; by hand, as it runs
   from etv_term on the ending process's stack (no vsnprintf there) */
static void over_put(const char *t)
{
	if (t[0] != ':' && over_n)
		over[over_n++] = ',', over[over_n++] = ' ';
	while (*t && over_n < (int)sizeof(over) - 1)
		over[over_n++] = *t++;
}

/* ours off vector v: from the vector itself when ours is on top, else out
   of the XBRA chain of the programs that hooked it after us (the one whose
   "before" slot holds ours gets ours's "before"); supervisor mode. A chain
   without XBRA on top of ours can't be walked: noted, as an unhook that
   failed leaves the vector leading into the program's memory */
static void unhook(long v, long ours, long old, const char *what)
{
	u32 a = (u32)*low(v);
	int n;
	if (a == (u32)ours) {
		*low(v) = old;
		return;
	}
	if (crash_cpu < 20)
		a &= 0xFFFFFFUL;
	for (n = 0; n < 16 && hk_safe(a); n++) {
		long *p = (long *)a;
		if (p[-3] != 0x58425241L)	/* 'XBRA' */
			break;
		if (over_n < (int)sizeof(over) - 48) {
			u32 id = (u32)p[-2];
			int i;
			over_put(what);
			over_put(": ");
			for (i = 24; i >= 0; i -= 8) {
				char c = (char)(id >> i);
				over[over_n++] = c > ' ' && c < 127 ? c : '?';
			}
		}
		if ((u32)p[-1] == (u32)ours || (crash_cpu < 20 && ((u32)p[-1] & 0xFFFFFFUL) == (u32)ours)) {
			p[-1] = old;			/* out of the chain */
			return;
		}
		a = (u32)p[-1];
		if (crash_cpu < 20)
			a &= 0xFFFFFFUL;
	}
	if (over_n < (int)sizeof(over) - 72) {
		over_put(what);
		over_put(": hooked over, not taken off");
	}
}

const char *crash_over(void)
{
	return over;
}

/* the vectors as they were; supervisor mode */
void crash_restore(void)
{
	int i;
	if (!installed)
		return;
	over_n = 0;
	for (i = 2; i <= 11; i++)
		if (CAUGHT(i) && (hooked & (1 << i)))
			unhook(i * 4L, (long)entry[i], crash_old(i), names[i]);
	unhook(0x408L, (long)crash_term, crash_old_term, "etv_term");
	over[over_n] = 0;
	hooked = 0;
	installed = 0;
}

/* vector i holds TOS's own handler, the one that shows the bombs: the
   same as on vector j (TOS 2 to 4), the entry of a table of them 2 bytes
   apart (EmuTOS), or the vector's number in the top byte (TOS 1.0x) */
static int tos_default(int i, int j)
{
	u32 a = (u32)*low(i * 4L), b = (u32)*low(j * 4L);
	return a == b || a == b + 2UL * (u32)(i - j) ||
	       ((b >> 24) == (u32)j && a == ((b & 0xFFFFFFUL) | (u32)i << 24));
}

/* TOS 1.0x: its ROM calls its own routines through line F (its AES
   copies a dispatcher into RAM at every start and puts it on vector 11),
   from the AES and the VDI and from interrupts. Known by the version
   alone, whoever is on vector 11: an FPU emulator over the dispatcher
   passes those calls on to it, and the hook would cost an ST the same
   4 to 7% of its time */
static int tos1x(void)
{
	const unsigned char *h = (const unsigned char *)*low(0x4F2L);	/* _sysbase */
	return h != 0 && *(const unsigned short *)(h + 2) < 0x0200;
}

/* the vectors left to another handler, or chained after one, for the
   app's log (crash_vectors): "" when every one is ours over TOS's own */
static char vec_note[96];
static int hk_safe(u32 a);

/* vector 11's handler before ours, by its XBRA name if it has one
   (supervisor mode) */
static void vec_note_line_f(void)
{
	u32 a = (u32)*low(0x2CL);
	if (crash_cpu < 20)
		a &= 0xFFFFFFUL;
	if (hk_safe(a) && ((const long *)a)[-3] == 0x58425241L) {	/* 'XBRA' */
		u32 id = (u32)((const long *)a)[-2];
		char n[5];
		int i;
		for (i = 0; i < 4; i++) {
			char c = (char)(id >> (24 - 8 * i));
			n[i] = c > ' ' && c < 127 ? c : '?';
		}
		n[4] = 0;
		snprintf(vec_note, sizeof(vec_note), "line F chained after XBRA '%s' ($%06lX)", n,
			 (unsigned long)a);
	} else {
		snprintf(vec_note, sizeof(vec_note), "line F chained after $%06lX (no XBRA)", (unsigned long)a);
	}
}

const char *crash_vectors(void)
{
	return vec_note;
}

static void sup_install(void)
{
	volatile long *rec = low(0x380L);
	long in = *low(0x4A2L), block;
	/* line F (vector 11), but not on TOS 1.0x (the guidelines' Speed):
	   its ROM calls its own routines through line F, from the AES and
	   the VDI, so the hook was on 4 to 7% of all an ST's time (EFTP's
	   profiles, 26 Oct 2026); a line F in the program then bombs as
	   before. Elsewhere it is taken whoever holds it: TOS's own handler,
	   or an FPU emulator's, a 68040's or 68060's FPU package (CT60), a
	   driver's. crash_e11 takes a line F only in the program's code,
	   which has no FPU instruction (no AERA program has one in its
	   TEXT; EWeb's are in EWEBJS.OVL); any other goes on to the handler
	   before ours at once. The one it was is named for the app's log
	   (crash_vectors): 0.57's 11 bombs on a real Falcon left no
	   CRASH.LOG, vector 11 not being TOS's there */
	int i, tos1 = tos1x(), own11 = tos_default(11, 7) || tos_default(11, 3);
	if (tos1)
		snprintf(vec_note, sizeof(vec_note), "line F left to TOS 1.0x (its ROM calls through it)");
	else if (!own11)
		vec_note_line_f();
	if (rec[0] == 0x12345678L) {		/* proc_lives: TOS saw bombs */
		for (i = 0; i < 27; i++)
			prev[i] = rec[i];
		rec[0] = 0;			/* told once */
	}
	/* savptr in user mode: this Supexec took one block, and the one
	   nested in it takes another the same size */
	Supexec(sup_nested);
	block = in - savptr_nested;
	savptr_user = block > 0 && block <= 128 ? in + block : 0;
	savptr_one = in;
	{
		unsigned short sr;
		__asm__ volatile("move.w %%sr,%0" : "=d"(sr));
		ipl_user = sr & 0x0700;		/* (a Supexec keeps its caller's level) */
	}
	for (i = 2; i <= 11; i++) {
		if (i == 11 && tos1)
			continue;
		if (CAUGHT(i)) {
			crash_old(i) = *low(i * 4L);
			*low(i * 4L) = (long)entry[i];
			hooked |= 1 << i;
		}
	}
	crash_old_term = *low(0x408L);	/* etv_term */
	*low(0x408L) = (long)crash_term;
	installed = 1;
}

/* ---------------- the report (user mode) ---------------- */

static char *rep;
static int rl;

static void add(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void add(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	if (rl < REP_SIZE - 1)
		rl += vsnprintf(rep + rl, REP_SIZE - rl, fmt, ap);
	va_end(ap);
	if (rl > REP_SIZE - 1)
		rl = REP_SIZE - 1;
}

/* "$00E1A2B4 (EMail+$01A2B4)" */
static void where(u32 a)
{
	add("$%08lX", (unsigned long)a);
	if (a >= text_lo && a < text_hi)
		add(" (%s+$%06lX)", app, (unsigned long)(a - text_lo));
}

static void header(const char *what)
{
	unsigned short d = (unsigned short)Tgetdate(), t = (unsigned short)Tgettime();
	rl = 0;
	add("---- %02u.%02u.%04u %02u:%02u:%02u  %s %s: %s\r\n", d & 31, (d >> 5) & 15,
	    1980 + (d >> 9), t >> 11, (t >> 5) & 63, (t & 31) * 2, app, app_version, what);
	add("CPU 680%02d, machine %ld, %s at $%08lX-$%08lX\r\n", crash_cpu,
	    get_cookie(0x5F4D4348L) >> 16, app, (unsigned long)text_lo, (unsigned long)text_hi);
}

static void regs(const long *d, const long *a, long usp)
{
	int i;
	add("D0-D7");
	for (i = 0; i < 8; i++)
		add(" %08lX", (unsigned long)d[i]);
	add("\r\nA0-A6");
	for (i = 0; i < 7; i++)
		add(" %08lX", (unsigned long)a[i]);
	add("\r\nUSP %08lX\r\n", (unsigned long)usp);
}

static void save(void)
{
	long h = Fopen(path, 1);
	if (h >= 0)
		Fseek(0, (short)h, 2);
	else
		h = Fcreate(path, 0);
	if (h >= 0) {
		Fwrite((short)h, rl, rep);
		Fclose((short)h);
	}
	if (crash_report)
		crash_report(rep, rl);
}

void crash_landing(void)
{
	const char *name = names[c_vec];
	u32 sp = (u32)crash_usp;
	int i, n;
	header(name);
	add("at ");
	where((u32)c_pc);
	add(", SR %04X", (unsigned short)c_sr);
	if (c_has_addr) {
		add(", accessing ");
		where((u32)c_addr);
	}
	add("\r\n");
	if (c_pc >= (long)text_lo + 4 && c_pc < (long)text_hi - 6) {
		const unsigned short *p = (const unsigned short *)((c_pc - 4) & ~1L);
		add("code around it:");
		for (i = 0; i < 6; i++)
			add(" %04X", p[i]);
		add("\r\n");
	}
	regs(crash_regs, crash_regs + 8, crash_usp);
	/* return addresses into the program on the stack: likely callers */
	if (sp >= text_lo && sp < prog_hi && !(sp & 1)) {
		const u32 *s = (const u32 *)sp;
		add("callers?");
		for (i = n = 0; i < 256 && n < 12 && (u32)(s + i) + 4 <= prog_hi; i++)
			if (s[i] > text_lo && s[i] < text_hi && !(s[i] & 1)) {
				add(" +$%06lX", (unsigned long)(s[i] - text_lo));
				n++;
			}
		add("\r\n");
	}
	if (note[0])
		add("last status: %s\r\n", note);
	text_check();
	save();
	Supexec(crash_restore);
	if (crash_cleanup)
		crash_cleanup(name);
#ifdef CRASH_TEST
	{
		const unsigned char *p = (const unsigned char *)(crash_stack_top - CRASH_STACK + 4);
		char s[60];
		while (*p == 0xA5)
			p++;
		snprintf(s, sizeof(s), "crash: %ld bytes of the stack used\n", crash_stack_top - (long)p);
		nf_debug(s);
	}
#endif
	Pterm(1);
}

/* ---------------- who hooks the system ---------------- */

/* A crash outside the program (TOS's record of it) is mostly something
   that runs at interrupt time: a network or USB driver from the timer, a
   VBL routine. Its report says who sits on the interrupt and trap
   vectors, by their XBRA names (the 4 letters a hooking program puts
   before its handler), and where each chain ends: the next crash names
   them. Read in supervisor mode (the vectors are protected on a TT or a
   Falcon); only an even address in ST RAM, TT RAM or the ROM is
   followed. */
static char hk[400];
static int hkl;

static int hk_safe(u32 a)
{
	u32 st = (u32)*low(0x42EL);			/* phystop */
	if ((a & 1) || a < 0x800UL + 12)
		return 0;
	if (a < st || (a >= 0xE00000UL && a < 0xF00000UL))
		return 1;
	return a >= 0x01000000UL && *low(0x5A8L) == 0x1357BD13L && a < (u32)*low(0x5A4L);	/* ramvalid, ramtop */
}

static void hk_chain(const char *name, long vec)
{
	u32 a = (u32)*low(vec);
	int n;
	if (crash_cpu < 20)
		a &= 0xFFFFFFUL;			/* TOS 1.x: the vector's number on top */
	if (hkl < (int)sizeof(hk) - 40)
		hkl += snprintf(hk + hkl, sizeof(hk) - hkl, " %s", name);
	for (n = 0; n < 8 && hk_safe(a); n++) {
		const long *p = (const long *)a;
		u32 id = (u32)p[-2];
		int i;
		if (p[-3] != 0x58425241L)		/* 'XBRA' */
			break;
		if (hkl < (int)sizeof(hk) - 8) {
			hk[hkl++] = ' ';
			for (i = 24; i >= 0; i -= 8) {
				char c = (char)(id >> i);
				hk[hkl++] = c > ' ' && c < 127 ? c : '?';
			}
		}
		a = (u32)p[-1];
		if (crash_cpu < 20)
			a &= 0xFFFFFFUL;
	}
	if (hkl < (int)sizeof(hk) - 12)
		hkl += snprintf(hk + hkl, sizeof(hk) - hkl, " $%06lX;", (unsigned long)a);
}

static void sup_hooks(void)
{
	hkl = 0;
	hk_chain("HBL", 0x68L);
	hk_chain("VBL", 0x70L);
	hk_chain("timer-C", 0x114L);
	hk_chain("ACIA", 0x118L);
	hk_chain("timer-B", 0x120L);
	hk_chain("timer-A", 0x134L);
	hk_chain("etv_timer", 0x400L);
	hk_chain("GEMDOS", 0x84L);
	hk_chain("BIOS", 0xB4L);
	hk_chain("XBIOS", 0xB8L);
	hk[hkl] = 0;
}

/* ---------------- setting up ---------------- */

void crash_install(const char *workdir, const char *name, const char *version)
{
	long *bp = (long *)_BasePage;
	int n;
	char *mem;
	if (installed || term_set || _is_acc)
		return;
	if (get_cookie(0x4D694E54L)) {		/* MiNT: it catches crashes itself, but not the end of a process
						   killed by a signal for programs that put a handler on etv_term */
		/* etv_term is the process's own there, set by Setexc(0x102) and by nothing else: a write to $408
		   (what crash_install does on TOS) is never called, even at a plain Pterm (rig, FreeMiNT 1.17).
		   crash_term goes on it, so that a handler a program puts on the vector after this, with
		   Setexc(0x102) too, finds it as the one before it, and chains to it as on TOS: crash_term
		   restores nothing here (installed stays 0) and goes on to the vector it found, if there was
		   one. A SIGKILL calls no etv_term at all; SIGTERM, SIGBUS and Pterm do */
		long old = Setexc(0x102, -1L);
		if (old != (long)crash_term) {
			crash_old_term = old;
			Setexc(0x102, (long)crash_term);
			term_set = 1;
		}
		return;
	}
	if (get_cookie(0x4D616758L))		/* MagX */
		return;
	if (!rep) {
		mem = (char *)acc_core(CRASH_STACK + REP_SIZE, -1);
		if ((long)mem <= 0)
			return;
		crash_stack_top = ((long)mem + CRASH_STACK) & ~3L;
		rep = mem + CRASH_STACK;
#ifdef CRASH_TEST
		memset(mem, 0xA5, CRASH_STACK);	/* to see how much is used */
#endif
	}
	app = name;
	app_version = version;
	n = snprintf(path, sizeof(path), "%s", workdir);
	if (n > 0 && path[n - 1] != '\\' && n < (int)sizeof(path) - 1)
		path[n++] = '\\', path[n] = 0;
	strncat(path, "crash.log", sizeof(path) - strlen(path) - 1);
	if (!prg[0]) {
		/* (the family's programs are named as their files: EVideo, EVIDEO.PRG) */
		memcpy(prg, path, (size_t)n);
		prg[n] = 0;
		strncat(prg, name, sizeof(prg) - strlen(prg) - 13);
		strcat(prg, ".prg");
	}
	crash_cpu = (short)get_cookie(0x5F435055L);	/* _CPU: 0 on a plain ST */
#ifdef __mcoldfire__
	if (crash_cpu < 20)
		crash_cpu = 40;		/* (a ColdFire's addresses are 32 bits, whatever the cookie says) */
#endif
	text_lo = (u32)bp[2];
	text_hi = text_lo + (u32)bp[3];
	prog_hi = (u32)bp[6] + (u32)bp[7];		/* the end of the BSS */
	Supexec(sup_install);
	if (prev[0] == 0x12345678L) {
		/* proc_dregs $384, proc_aregs $3A4 (A7 = SSP), proc_enum $3C4,
		   proc_usp $3C8, proc_stk $3CC: the exception's frame */
		long vec = (prev[17] >> 24) & 0xff, addr;
		const unsigned short *f = (const unsigned short *)&prev[19];
		const unsigned short *st;
		short has;
		u32 pc;
		const char *name;
		if (!CAUGHT(vec))
			vec = prev[17];		/* the number as a long */
		name = CAUGHT(vec) ? names[vec] : "an exception";
		st = !crash_cpu && vec <= 3 ? f + 4 : f;
		pc = (u32)st[1] << 16 | st[2];
		header("found TOS's record of a crash before this run");
		add("%s at ", name);
		where(pc);
		add(", SR %04X", st[0]);
		if (frame(f, vec, &addr, &has) && has) {
			add(", accessing ");
			where((u32)addr);
		}
		add("\r\n(in %s if the offset is given and %s was loaded at the same address)\r\n", app, app);
		regs(&prev[1], &prev[9], prev[18]);
		add("SSP %08lX, stack", (unsigned long)prev[16]);
		for (n = 0; n < 16; n++)
			add(" %04X", f[n]);
		add("\r\n");
		if (pc < text_lo || pc >= text_hi) {
			Supexec(sup_hooks);
			add("hooks now (XBRA names, then where each chain ends):%s\r\n", hk);
		}
		save();
		if (pc >= text_lo && pc < text_hi)
			prev_name = name;
	}
}

void crash_remove(void)
{
	if (term_set) {		/* MiNT: ours off the vector if it is the one on it (a program's own over it stays) */
		if (Setexc(0x102, -1L) == (long)crash_term)
			Setexc(0x102, crash_old_term);
		term_set = 0;
		return;
	}
	Supexec(crash_restore);
}

const char *crash_log(void)
{
	return path;
}

const char *crash_previous(void)
{
	return prev_name;
}

#ifdef CRASH_TEST
static void crash_test_sup(void)
{
	volatile long *p = (volatile long *)0xFFFFFA40L;	/* no TT MFP here */
	(void)*p;
}

int crash_test(short scan)
{
	static volatile long *volatile bad;
	static void (*volatile ill)(void);
	static const unsigned short illegal[] = { 0x4afc };
	if (scan == 0x3b) {		/* F1: bus error in the program */
		bad = (long *)0x10L;
		*bad = 0;
	} else if (scan == 0x3c) {	/* F2: bus error in its code, supervisor mode */
		Supexec(crash_test_sup);
	} else if (scan == 0x3f) {	/* F5: the same outside the program: the bombs */
		/* tst.l $FFFFFA40; rts, in memory of its own */
		static const unsigned short sup_out[] = { 0x4AB9, 0xFFFF, 0xFA40, 0x4E75 };
		unsigned short *m = acc_core(sizeof sup_out, -1);
		if ((long)m <= 0)
			return 1;
		memcpy(m, sup_out, sizeof sup_out);
		Supexec(m);
	} else if (scan == 0x3d) {	/* F3: illegal instruction */
		ill = (void (*)(void))illegal;
		ill();
	} else if (scan == 0x3e) {	/* F4: address error (68000) */
		bad = (long *)0x20001L;
		*bad = 0;
	} else {
		return 0;
	}
	return 1;
}
#else
int crash_test(short scan)
{
	(void)scan;
	return 0;
}
#endif

/* ---------------- the code as it is and as the file has it ---------------- */

/* the program's file, for the report's comparison of its code (a crash in
   code that was overwritten: what changed, where); without it, the folder
   given to crash_install and the app's name with .prg */
void crash_program(const char *file)
{
	strncpy(prg, file, sizeof(prg) - 1);
	prg[sizeof(prg) - 1] = 0;
}

/* After a crash, with the report being written: the TEXT in memory against
   the file's, fixed up for the address it was loaded at, read in pieces
   into a static buffer (no malloc in the crash path; nothing at the start,
   where 400 KB summed would cost a stock Falcon). Each range that differs
   (gaps under 16 bytes joined), at most 8: its place, length and first 32
   bytes as they are and as the file has them. A file that can't be read or
   isn't this program is one line; the rest of the report stands */
#define TC_BUF 1024
#define TC_RANGES 8
static unsigned char tc_buf[TC_BUF];

static int tc_read(long h, void *b, long n)
{
	return Fread((short)h, n, b) == n;
}

/* the next fixup's offset from the TEXT's start, -1 at the end */
static long tc_fx, tc_fpos;	/* (and where the fixups' next bytes are in the file) */
static unsigned char tc_fb[64];
static int tc_fn, tc_fi;

/* one handle, sought before each read: two on one file shared their place
   under Hatari's GEMDOS drive */
static int tc_byte(long h)
{
	if (tc_fi >= tc_fn) {
		long n = Fseek(tc_fpos, (short)h, 0) == tc_fpos ? Fread((short)h, sizeof(tc_fb), tc_fb) : 0;
		if (n <= 0)
			return 0;
		tc_fpos += n;
		tc_fn = (int)n;
		tc_fi = 0;
	}
	return tc_fb[tc_fi++];
}

static void tc_next(long h)
{
	int b;
	if (tc_fx < 0)
		return;
	for (;;) {
		b = tc_byte(h);
		if (b == 0) {
			tc_fx = -1;
			return;
		}
		if (b == 1) {
			tc_fx += 254;
			continue;
		}
		tc_fx += b;
		return;
	}
}

/* a byte of the handler-before slot in an XBRA block ('XBRA', the id,
   then that long): written by design when the vector was hooked */
static int tc_xbra(const unsigned char *mem, long a)
{
	long x;
	for (x = a & ~1L; x > a - 4; x -= 2)
		if (x >= 8 && mem[x - 8] == 'X' && mem[x - 7] == 'B' && mem[x - 6] == 'R' && mem[x - 5] == 'A')
			return 1;
	return 0;
}

static void tc_hex(const char *what, const unsigned char *p, long n)
{
	long i;
	add("  %s", what);
	for (i = 0; i < n && i < 32; i++)
		add("%s%02X", i & 3 ? "" : " ", p[i]);
	add("\r\n");
}

static void text_check(void)
{
	long h, len = (long)(text_hi - text_lo), o = 0, at = -1, last = -1, n, i;
	unsigned short hd[14];
	unsigned char was[32];
	int ranges = 0, more = 0;
	long diff = 0;
	const unsigned char *mem = (const unsigned char *)text_lo;
	if (!prg[0])
		return;
	h = Fopen(prg, 0);
	if (h < 0) {
		add("code check: %s not opened (%ld)\r\n", prg, h);
		return;
	}
	if (!tc_read(h, hd, 28) || hd[0] != 0x601A || (long)((u32)hd[1] << 16 | hd[2]) != len) {
		add("code check: %s isn't this program's file\r\n", prg);
		Fclose((short)h);
		return;
	}
	{
		long tl = (long)((u32)hd[1] << 16 | hd[2]), dl = (long)((u32)hd[3] << 16 | hd[4]),
		     sl = (long)((u32)hd[7] << 16 | hd[8]);
		unsigned char f4[4];
		tc_fn = tc_fi = 0;
		tc_fx = -1;
		tc_fpos = 28 + tl + dl + sl + 4;
		if (Fseek(tc_fpos - 4, (short)h, 0) >= 0 && tc_read(h, f4, 4))
			tc_fx = (long)((u32)f4[0] << 24 | (u32)f4[1] << 16 | (u32)f4[2] << 8 | f4[3]);
		if (tc_fx == 0)
			tc_fx = -1;		/* (no fixups) */
	}
	while (o < len) {
		n = len - o < TC_BUF ? len - o : TC_BUF;
		if (Fseek(28 + o, (short)h, 0) != 28 + o || !tc_read(h, tc_buf, n)) {
			add("code check: %s ends early\r\n", prg);
			break;
		}
		while (tc_fx >= 0 && tc_fx < o + n) {
			unsigned char *q = tc_buf + (tc_fx - o);
			if (tc_fx + 4 > o + n) {
				if (o + n < len) {
					n = tc_fx - o;	/* (the piece ends before a fixup's long; the next reads it whole) */
					break;
				}
				/* (a long across the TEXT's end: its bytes here not compared) */
				memcpy(q, mem + tc_fx, (size_t)(len - tc_fx));
				tc_next(h);
				continue;
			}
			u32 v = (u32)q[0] << 24 | (u32)q[1] << 16 | (u32)q[2] << 8 | q[3];
			v += text_lo;
			q[0] = (unsigned char)(v >> 24), q[1] = (unsigned char)(v >> 16);
			q[2] = (unsigned char)(v >> 8), q[3] = (unsigned char)v;
			tc_next(h);
		}
		for (i = 0; i < n; i++) {
			long a = o + i;
			if (mem[a] == tc_buf[i] || tc_xbra(mem, a))
				continue;
			diff++;
			if (at >= 0 && a - last < 16) {
				if (a - at < 32)
					was[a - at] = tc_buf[i];
				last = a;
				continue;
			}
			if (at >= 0) {
				add("  +$%06lX, %ld bytes\r\n", (unsigned long)at, last - at + 1);
				tc_hex("now:  ", mem + at, last - at + 1);
				tc_hex("file: ", was, last - at + 1);
			}
			if (ranges == TC_RANGES) {
				more = 1;
				at = -1;
				continue;
			}
			if (!ranges)
				add("code changed since it was loaded (in memory against %s):\r\n", prg);
			ranges++;
			at = last = a;
			memcpy(was, mem + a, sizeof(was));	/* (bytes past the range: the same in both) */
			was[0] = tc_buf[i];
		}
		o += n;
	}
	if (at >= 0) {
		add("  +$%06lX, %ld bytes\r\n", (unsigned long)at, last - at + 1);
		tc_hex("now:  ", mem + at, last - at + 1);
		tc_hex("file: ", was, last - at + 1);
	}
	if (more)
		add("  and more: %ld bytes changed in all\r\n", diff);
	else if (o >= len && !ranges)
		add("code check: the code is as its file has it\r\n");
	Fclose((short)h);
}
