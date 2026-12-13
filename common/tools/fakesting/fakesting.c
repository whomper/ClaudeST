/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * FAKESTNG.PRG - a stand-in for the STinG TCP/IP stack, for testing the
 * AERA apps in an emulator that has no network card (Hatari). It installs
 * a "STiK" cookie and a TRANSPORT_TCPIP table whose connections are
 * tunnelled over the serial port to serial_bridge.py (next to this file),
 * which makes the real TCP connections. Never install it on a real Atari.
 *
 * Based on Claude ST's FAKESTNG (whomper/atari_claude), which carries one
 * connection; this one multiplexes up to four, in frames:
 *
 *   Atari -> bridge   'O' cn ip[4] port[2]   open
 *                     'U' cn ip[4] port[2]   open a UDP connection (its
 *                                             data frames a datagram each;
 *                                             NAMESERVER's 10.0.2.3:53 the
 *                                             bridge's DNS, FAKESTING_DNS)
 *                     'D' cn len[2] data      send
 *                     'C' cn                  close
 *                     'A' cn len[2]           len bytes were read: the
 *                                             bridge may send that much more
 *                                             (a window, as TCP's, so a big
 *                                             download can't overflow the
 *                                             serial buffer or the rings)
 *   bridge -> Atari   'S' cn ok[1]            open result (1 = connected)
 *                     'P' cn port[2]          a UDP connection's port on the
 *                                             bridge's side, which the far
 *                                             end sends to (CNgetinfo's lport)
 *                     'D' cn len[2] data      received; on a UDP connection
 *                                             each datagram is len[2] data
 *                                             inside it, so that CNget_NDB
 *                                             hands one whole (CNget_block
 *                                             reads past the lengths)
 *                     'E' cn                  the server closed
 *
 * Holes (a network driver that holds interrupts off): C:\FAKESTNG.INF
 * with a line HOLDMS=N (1 to 50) makes FAKESTNG mask every interrupt (SR
 * $2700) for N ms each time a packet ('D') has come in, as a driver taking
 * a frame off its card at IPL 7 would: an app's interrupt (a sound fed
 * from a timer, say) waits that long, and the 200 Hz clock falls behind.
 * The time is Timer C's count, read in a loop while the mask is on.
 * common/tools/machines.py writes the file from network(hold_ms=N), or
 * from AERA_FAKESTING_HOLDMS=N in the rig's environment.
 *
 * A small pool (STinG's ALLOCMEM): a line POOL=N in the same file makes
 * TCP_open answer E_NOMEM for an output buffer bigger than N bytes, as
 * STinG does when its pool can't hold it: an app's fallback to a smaller
 * buffer can be seen working. machines.py writes it from network(pool=N),
 * or from AERA_FAKESTING_POOL=N.
 *
 * The block transport (machines.py network(block=True)): with a file
 * C:\AUTO\FAKESTNG.RX there at the start, the same frames go through two
 * files on Hatari's GEMDOS drive instead of the serial port: the bridge
 * appends what it sends to FAKESTNG.RX and FAKESTNG reads it a block at a
 * time, as a network card hands STinG whole packets; FAKESTNG appends to
 * FAKESTNG.TX what it sends. Over the serial port every byte costs the
 * emulated CPU a receive interrupt (Hatari takes one in at each Timer D
 * tick), which holds a Falcon to about 65 KB/s, a third of what a real
 * Falcon's network card carries; a rig paces its server to the rate it
 * wants instead. The files are opened in each call (Hatari ties a handle
 * to the process that opened it) and only grow: for a rig's run, not for
 * days.
 */
#include "tos.h"

#define NCONN  4
#define RXSIZE 16384

long get_dftab(void), TCP_open(void), TCP_close(void), TCP_send(void),
     TCP_wait_state(void), CNbyte_count(void), CNget_block(void),
     get_err_text(void), resolve(void), unsupported(void),
     getvstr(void), UDP_open(void), UDP_send(void), KRfree(void), CNget_NDB(void),
     CNgetinfo(void);

typedef struct {
	char magic[10];
	void *get_dftab, *etm_exec, *cfg, *basepage;
} DRV_LIST;

static DRV_LIST drivers = { "STiKmagic", get_dftab, unsupported, 0, 0 };

static struct {
	const char *module, *author, *version;
	void *fn[32];
} tpl = { "TRANSPORT_TCPIP", "fake", "01.00", {
	unsupported, KRfree, unsupported, unsupported, get_err_text, getvstr,
	unsupported, TCP_open, TCP_close, TCP_send, TCP_wait_state,
	unsupported, UDP_open, TCP_close, UDP_send, unsupported,
	CNbyte_count, unsupported, CNget_NDB, CNget_block, unsupported,
	resolve, unsupported, unsupported, unsupported, unsupported, CNgetinfo,
} };

static struct {
	short used, open, eof, refused;
	short udp;		/* a UDP connection: its data datagrams, len[2] each */
	u16 lport, rport;	/* (UDP) the bridge's port ('P'), the far end's */
	u32 rhost;
	long dg_left;		/* (UDP, CNget_block) bytes left of the datagram begun */
	unsigned char buf[RXSIZE];
	long head, tail;	/* ring buffer of received bytes */
} conn[NCONN];

/* what common/atari/tos.c takes from a C library (there is none here) */
unsigned long strlen(const char *s)
{
	const char *p = s;
	while (*p)
		p++;
	return p - s;
}

char *strcpy(char *d, const char *s)
{
	char *r = d;
	while ((*d++ = *s++))
		;
	return r;
}

static u32 get_long(const short *a) { return ((u32)(u16)a[0] << 16) | (u16)a[1]; }

/* What goes to the bridge waits in a queue and leaves a little at each
   call, as real STinG sends from its own queue: writing a request out
   of the serial port before returning held the machine for it */
#define TXSIZE 8192
static unsigned char txq[TXSIZE];
static long tx_head, tx_tail;

static long tx_room(void)
{
	return TXSIZE - 1 - ((tx_head - tx_tail) & (TXSIZE - 1));
}

static int blk;			/* the block transport (see the top) */
static long blk_pos;			/* how far FAKESTNG.RX has been read */
static const char blk_rx[] = "C:\\AUTO\\FAKESTNG.RX", blk_tx[] = "C:\\AUTO\\FAKESTNG.TX";

/* all that waits, appended to FAKESTNG.TX in one or two writes */
static void blk_flush(void)
{
	long fh;
	if (tx_tail == tx_head)
		return;
	fh = Fopen(blk_tx, 1);
	if (fh < 0)
		return;
	Fseek(0L, (short)fh, 2);
	while (tx_tail != tx_head) {
		long end = tx_head > tx_tail ? tx_head : TXSIZE;
		Fwrite((short)fh, end - tx_tail, txq + tx_tail);
		tx_tail = end & (TXSIZE - 1);
	}
	Fclose((short)fh);
}

/* The serial line is fed in the background, as STinG's driver sends from its queue: at each tick of the system
   timer (etv_timer, 50 Hz) the queue goes on into the serial port's own output buffer (the BIOS's, made 2 KB here),
   which the MFP's transmit interrupt empties, and the port is started when it stands idle. So TCP_send only
   queues, or answers E_OBUFFULL (waiting for the line there held a program with no turn, 765 ms for 7 KB on a
   Falcon, 12 Dec 2026). Not from Bconout: the BIOS isn't called from an interrupt */
#define MFP_TSR ((volatile unsigned char *)0xfffffa2dL)
#define MFP_UDR ((volatile unsigned char *)0xfffffa2fL)
static IOREC *txio;			/* the serial port's output buffer */
static char txbuf[2048];
static short tx_last = -1;		/* its head at the last tick */
static int tx_on;			/* the background sending is installed */

static short tx_most = 256;		/* the most a tick moves: 256 bytes on a 68000, 1 KB on a 68020 or better */

void tx_tick(void);
void tx_tick(void)
{
	short sr, hd, tl, sz, was_empty, n = 0;
	char *ob;
	if (blk || !txio)
		return;
	/* the queue into the port's buffer with the interrupts on (the transmit interrupt only takes from its head,
	   the tail moved once all is in): a run at a time, at most tx_most a tick (an 8 MHz ST's interrupt took half
	   its time moving 2 KB a tick byte by byte, 12 Dec 2026) */
	hd = txio->ibufhd;
	tl = txio->ibuftl;
	sz = txio->ibufsiz;
	ob = txio->ibuf;
	was_empty = hd == tl;
	while (tx_tail != tx_head && n < tx_most) {
		short room = (hd > tl ? hd - 1 : hd + sz - 1) - tl, k;
		long run = (tx_head > tx_tail ? tx_head : TXSIZE) - tx_tail;
		const unsigned char *src;
		char *dst;
		if (room <= 0)
			break;
		k = tl + 1 >= sz ? 0 : tl + 1;	/* the next byte's place */
		if (room > sz - k)
			room = sz - k;		/* up to the buffer's end */
		if (run > room)
			run = room;
		if (run > tx_most - n)
			run = tx_most - n;
		src = txq + tx_tail;
		dst = ob + k;
		n += (short)run;
		tl = k + (short)run - 1;
		tx_tail = (tx_tail + run) & (TXSIZE - 1);
		while (run-- > 0)
			*dst++ = (char)*src++;
	}
	__asm__ volatile("move.w %%sr,%0\n\tor.w #0x0700,%%sr" : "=d"(sr));
	txio->ibuftl = tl;
	hd = txio->ibufhd;
	/* the transmitter empty, and nothing for its interrupt to go on with (or it stood since the last tick): started
	   with the next byte, as Bconout starts it */
	if ((*MFP_TSR & 0x80) && hd != tl && (was_empty || hd == tx_last)) {
		hd = hd + 1 >= sz ? 0 : hd + 1;
		*MFP_UDR = (unsigned char)ob[hd];
		txio->ibufhd = hd;
	}
	tx_last = txio->ibufhd;
	__asm__ volatile("move.w %0,%%sr" : : "d"(sr));
}

/* n bytes of the queue gone out (all of it for TXSIZE): the block transport writes them; over the serial line the
   background takes them, waited for here (a request's few bytes; TCP_send doesn't wait) */
static void flush(long n)
{
	if (blk) {
		blk_flush();
		return;
	}
	if (!tx_on) {
		while (n-- > 0 && tx_tail != tx_head) {
			Bconout(1, txq[tx_tail]);
			tx_tail = (tx_tail + 1) & (TXSIZE - 1);
		}
		return;
	}
	{
		long q = (tx_head - tx_tail) & (TXSIZE - 1), left = q > n ? q - n : 0;
		u32 start = tos_hz200();
		while (((tx_head - tx_tail) & (TXSIZE - 1)) > left && tos_hz200() - start < 2000)
			;
	}
}

static void out(int c)
{
	if (!tx_room())
		flush(TXSIZE / 4);
	txq[tx_head] = (unsigned char)c;
	tx_head = (tx_head + 1) & (TXSIZE - 1);
}

/* The serial port's input buffer, read straight from memory as
   Bconin() would (the head moves on, then the byte there): two BIOS
   calls a byte held downloads to half the speed on a Falcon. Only the
   interrupt moves the tail, only this the head */
static IOREC *io;

static int in_ready(void) { return io->ibufhd != io->ibuftl; }

static int in_byte(void)
{
	short h = io->ibufhd + 1;
	if (h >= io->ibufsiz)
		h = 0;
	io->ibufhd = h;
	return (unsigned char)io->ibuf[h];
}

/* the block transport: what FAKESTNG.RX has gained, read into the serial
   buffer behind its tail (where the interrupt would have put it), as much
   as there is room for; the rest waits in the file */
static void blk_fill(void)
{
	short hd = io->ibufhd, tl = io->ibuftl, sz = io->ibufsiz;
	long fh = Fopen(blk_rx, 0);
	if (fh < 0)
		return;
	Fseek(blk_pos, (short)fh, 0);
	for (;;) {
		short w = tl + 1 >= sz ? 0 : tl + 1;	/* where the next byte goes */
		long run, got;
		if (w == hd)
			break;			/* full */
		run = hd > w ? hd - w : sz - w;
		got = Fread((short)fh, run, io->ibuf + w);
		if (got <= 0)
			break;
		blk_pos += got;
		tl = w + (short)got - 1;
		io->ibuftl = tl;
		if (got < run)
			break;
	}
	Fclose((short)fh);
}

/* File what the bridge has sent, byte by byte as it has come, keeping
   its place in a frame between calls: waiting for the rest of one held
   the machine (a frame takes 100 ms over an ST's serial line), which
   real STinG doesn't, and spoilt ECal's tests/hatari/bgsync_test.py timings */
static int rx_type = -1, rx_pos, rx_cn;	/* the frame begun, and how far */
static int hold_ms;			/* HOLDMS= (FAKESTNG.INF): a hole a packet */
static long pool;			/* POOL= (FAKESTNG.INF): the biggest output buffer TCP_open gives; 0 any */
static void hold(void);
static long rx_left;				/* 'D': data bytes still to come */

static void rx_byte(int c)
{
	if (rx_type < 0) {
		if (c == 'S' || c == 'D' || c == 'E' || c == 'P') {
			rx_type = c;
			rx_pos = 0;
		}
		return;
	}
	rx_pos++;
	if (rx_pos == 1) {
		rx_cn = c < NCONN ? c : NCONN;	/* NCONN: not ours, read past */
		if (rx_type == 'E') {
			if (rx_cn < NCONN && conn[rx_cn].open)
				conn[rx_cn].eof = 1;
			rx_type = -1;
		}
	} else if (rx_type == 'P') {
		if (rx_pos == 2) {
			rx_left = (long)c << 8;
		} else {
			if (rx_cn < NCONN)
				conn[rx_cn].lport = (u16)(rx_left | c);
			rx_type = -1;
		}
	} else if (rx_type == 'S') {
		if (rx_cn < NCONN) {
			conn[rx_cn].open = c == 1;
			conn[rx_cn].refused = c != 1;
		}
		rx_type = -1;
	} else if (rx_pos == 2) {
		rx_left = (long)c << 8;
	} else if (rx_pos == 3) {
		rx_left |= c;
		if (!rx_left)
			rx_type = -1;
	} else {
		/* only for a connection open (a closed one's last data may
		   still be on its way, and its number used again) */
		if (rx_cn < NCONN && conn[rx_cn].open) {
			long next = (conn[rx_cn].head + 1) % RXSIZE;
			if (next != conn[rx_cn].tail) {
				conn[rx_cn].buf[conn[rx_cn].head] = (unsigned char)c;
				conn[rx_cn].head = next;
			}
		}
		if (--rx_left == 0) {
			rx_type = -1;
			if (hold_ms)
				hold();
		}
	}
}

/* every interrupt masked for hold_ms: Timer C's count (38400 a second, 192
   a 200 Hz tick) read in a loop, its steps added up across its reloads */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Warray-bounds"	/* fixed hardware addresses */
static long sup_hold(void)
{
	volatile unsigned char *tcdr = (volatile unsigned char *)0xfffffa23L;
	long want = hold_ms * 384L / 10, got = 0;
	unsigned last, c;
	short sr;
	__asm__ volatile("move.w %%sr,%0\n\tmove.w #0x2700,%%sr" : "=d"(sr) :: "memory");
	last = *tcdr;
	while (got < want) {
		c = *tcdr;
		if (c != last) {
			got += c < last ? last - c : last + 192 - c;	/* (reloaded at 0 to 192) */
			last = c;
		}
	}
	__asm__ volatile("move.w %0,%%sr" :: "d"(sr) : "memory");
	return 0;
}
#pragma GCC diagnostic pop

static void hold(void)
{
	Supexec(sup_hold);
}

/* What has come, as real STinG's interrupts would have filed it, and a
   little of what goes. At most four ticks of the 200 Hz clock a call
   (15-20 ms): filing a byte costs about 0.2 ms on an 8 MHz ST, so 2 KB
   held a Mega ST for 450 ms (ECal's bgsync_test.py); a Falcon files
   far more in the same time */
static volatile int pumping;		/* (a call's pump runs: the timer's takes nothing meanwhile) */

static int rx_some(int most, u32 start);

/* n bytes from src to dst: longs where both have the same parity (a
   68000 takes no long at an odd address), else bytes. The block
   transport's copies (rx_some into the ring, CNget_block out of it) were
   byte loops, most of a Falcon-4's turn for a 32 KB part (EChat's
   viewer, 13 Dec 2026): the stand-in's cost, not the program's */
static void fcopy(unsigned char *dst, const unsigned char *src, long n)
{
	if (n >= 16 && !(((long)dst ^ (long)src) & 1)) {
		if ((long)dst & 1) {
			*dst++ = *src++;
			n--;
		}
		{
			unsigned long *d = (unsigned long *)dst;
			const unsigned long *s = (const unsigned long *)src;
			long q = n >> 4;
			while (q-- > 0) {
				d[0] = s[0];
				d[1] = s[1];
				d[2] = s[2];
				d[3] = s[3];
				d += 4;
				s += 4;
			}
			dst = (unsigned char *)d;
			src = (const unsigned char *)s;
			n &= 15;
		}
	}
	while (n-- > 0)
		*dst++ = *src++;
}

static void pump(void)
{
	u32 start = tos_hz200();
	pumping = 1;
	if (blk) {
		blk_flush();
		blk_fill();
	} else if (!tx_on)
		flush(16);
	rx_some(blk ? RXSIZE : 2048, start);
	pumping = 0;
}

/* (the system timer's, 50 times a second over the serial line, as real
   STinG's interrupt files what comes while the program is busy elsewhere:
   a datagram that came while the program drew was lost at the bridge, its
   window full, EVideo's UDP, 12 Dec 2026) at most a few hundred bytes */
void rx_tick(void);
void rx_tick(void)
{
	if (blk || !io || pumping || hold_ms || tx_most < 1024)
		return;		/* (not on a 68000: its timer, filing what came, held an ST from its own turns) */

	rx_some(tx_most, 0);

}

/* what has come, up to most bytes; with start, at most four ticks of the
   200 Hz clock from it (0: the timer's, no clock) */
static int rx_some(int most, u32 start)
{
	int n = 0;
	while (n < most && in_ready()) {
		/* a data frame's bytes in a run, straight into its ring: byte by
		   byte through rx_byte they cost a Falcon-4 some 450 cycles each,
		   a 128 kbit/s station over http 67 % of the music's rate (the
		   rest of its CPU the stand-in's), 100 % so. The frame's last
		   byte still goes through rx_byte (its end, HOLDMS=) */
		if (rx_type == 'D' && rx_pos >= 3 && rx_left > 1 && rx_cn < NCONN && conn[rx_cn].open) {
			long hd = conn[rx_cn].head, tl = conn[rx_cn].tail, k = rx_left - 1;
			short h = io->ibufhd, t = io->ibuftl, sz = io->ibufsiz;
			unsigned char *rb = conn[rx_cn].buf;
			const char *ib = io->ibuf;
			int run = 0;
			/* the block transport: in runs, as long as both rings go on */
			while (blk && k > 0 && h != t && run < 4096) {
				short s0 = h + 1 >= sz ? 0 : h + 1;	/* the next byte in */
				long m = (t >= s0 ? t + 1 : sz) - s0;
				long room = (tl > hd ? tl - 1 : tl ? RXSIZE : RXSIZE - 1) - hd;
				if (m > k)
					m = k;
				if (room > 0) {
					if (m > room)
						m = room;
					fcopy(rb + hd, (const unsigned char *)ib + s0, m);
					hd = (hd + m) & (RXSIZE - 1);
				}		/* a full ring: dropped, as below */
				h = s0 + (short)m - 1;
				k -= m;
				run += (int)m;
			}
			while (k > 0 && h != t && run < 512) {
				long nx = (hd + 1) & (RXSIZE - 1);
				if (++h >= sz)
					h = 0;
				if (nx != tl) {
					rb[hd] = (unsigned char)ib[h];
					hd = nx;
				}
				k--;
				run++;
			}
			io->ibufhd = h;
			conn[rx_cn].head = hd;
			rx_left -= run;
			rx_pos += run;
			n += run;
			if (start && tos_hz200() - start >= 4)
				break;
			continue;
		}
		rx_byte(in_byte());
		if ((++n & 63) == 0 && start && tos_hz200() - start >= 4)
			break;
	}
	return n;
}

long c_unsupported(const short *a) { (void)a; return -32; }
long c_get_err_text(const short *a) { (void)a; return (long)"fake STinG error"; }
long c_resolve(const short *a) { (void)a; return -13; }	/* E_CANTRESOLVE: use IP addresses */

/* STinG's configuration: NAMESERVER is the bridge's DNS (FAKESTING_DNS
   on the build machine), the rest unset ("0", as STinG answers) */
long c_getvstr(const short *a)
{
	const char *var = (const char *)get_long(a), *t = "NAMESERVER";
	while (*var && *var == *t)
		var++, t++;
	return (long)(*var || *t ? "0" : "10.0.2.3");
}

/* a UDP connection: opened at once (STinG's is), the bridge's answer
   ('S') awaited by the first datagram sent */
long c_UDP_open(const short *a)
{
	u32 ip = get_long(a);
	u16 port = (u16)a[2];
	short cn, i;
	for (cn = 0; cn < NCONN && conn[cn].used; cn++)
		;
	if (cn == NCONN)
		return -9;		/* E_NOCCB */
	conn[cn].used = 1;
	conn[cn].open = conn[cn].eof = conn[cn].refused = 0;
	conn[cn].head = conn[cn].tail = 0;
	conn[cn].udp = 1;
	conn[cn].lport = 0;
	conn[cn].rport = port;
	conn[cn].rhost = ip;
	conn[cn].dg_left = 0;
	out('U');
	out(cn);
	for (i = 3; i >= 0; i--)
		out((int)(ip >> (i * 8)));
	out(port >> 8);
	out(port);
	return cn;
}

long c_UDP_send(const short *a)
{
	short cn = a[0], len = a[3], i;
	const unsigned char *buf = (const unsigned char *)get_long(a + 1);
	u32 start = tos_hz200();
	if (cn < 0 || cn >= NCONN || !conn[cn].used || len < 0)
		return -9;
	while (!conn[cn].open && !conn[cn].refused && tos_hz200() - start < 400)
		pump();
	if (!conn[cn].open)
		return -9;
	out('D');
	out(cn);
	out(len >> 8);
	out(len);
	for (i = 0; i < len; i++)
		out(buf[i]);
	return 0;
}

long c_get_dftab(const short *a)
{
	const char *name = (const char *)get_long(a);
	const char *t = "TRANSPORT_TCPIP";
	while (*name && *name == *t)
		name++, t++;
	return (*name || *t) ? 0 : (long)&tpl;
}

long c_TCP_open(const short *a)
{
	u32 ip = get_long(a);
	u16 port = (u16)a[2];
	short cn, i;
	if (pool && (u16)a[4] > pool)
		return -6;		/* E_NOMEM: the pool can't hold that output buffer */
	for (cn = 0; cn < NCONN && conn[cn].used; cn++)
		;
	if (cn == NCONN)
		return -9;		/* E_NOCCB */
	conn[cn].udp = 0;
	conn[cn].used = 1;
	conn[cn].open = conn[cn].eof = conn[cn].refused = 0;
	conn[cn].head = conn[cn].tail = 0;
	out('O');
	out(cn);
	for (i = 3; i >= 0; i--)
		out((int)(ip >> (i * 8)));
	out(port >> 8);
	out(port);
	return cn;
}

long c_TCP_wait_state(const short *a)
{
	short cn = a[0];
	u32 start = tos_hz200();
	if (cn < 0 || cn >= NCONN || !conn[cn].used)
		return -9;
	while (!conn[cn].open && !conn[cn].refused) {
		pump();
		if (tos_hz200() - start > 200UL * a[2] + 400)
			return -16;	/* E_CNTIMEOUT */
	}
	return conn[cn].open ? 0 : -7;	/* E_REFUSE */
}

long c_TCP_send(const short *a)
{
	short cn = a[0], len = a[3], i;
	const unsigned char *buf = (const unsigned char *)get_long(a + 1);
	if (cn < 0 || cn >= NCONN || !conn[cn].open)
		return -9;
	if (len < 0)
		return -9;
	if (tx_room() < len + 4L) {
		/* the queue full: the block transport writes it out (a file's write, never long); over the serial line
		   E_OBUFFULL, as STinG answers when a connection's output buffer is full, and the program has its turn
		   while the background sends */
		if (blk || !tx_on)
			flush(len + 4L - tx_room());
		if (tx_room() < len + 4L)
			return -1;	/* E_OBUFFULL */
	}
	out('D');
	out(cn);
	out(len >> 8);
	out(len);
	/* the data in runs, as STinG copies a block into its buffer (out() a byte at a time, with the ring's
	   arithmetic, took an 8 MHz ST some 90 us a byte, 210 ms for a request and its first 2 KB, 12 Dec 2026) */
	for (i = 0; i < len;) {
		long run = TXSIZE - tx_head;
		unsigned char *dst = txq + tx_head;
		long k;
		if (run > len - i)
			run = len - i;
		for (k = 0; k < run; k++)
			*dst++ = buf[i++];
		tx_head = (tx_head + run) & (TXSIZE - 1);	/* (after the bytes: the timer's tick takes up to the head) */
	}
	return 0;
}

/* (UDP) the bytes in a connection's ring */
static long ring_count(short cn)
{
	return (conn[cn].head - conn[cn].tail + RXSIZE) % RXSIZE;
}

static int ring_get(short cn)
{
	int c = conn[cn].buf[conn[cn].tail];
	conn[cn].tail = (conn[cn].tail + 1) % RXSIZE;
	return c;
}

static void credit(short cn, long n)
{
	out('A');
	out(cn);
	out((int)(n >> 8));
	out((int)n);
}

/* (UDP) CNget_block: the datagrams' bytes one after another, their
   lengths read past (net_tos.c's DNS reads its answer so) */
static long udp_block(short cn, unsigned char *buf, short len)
{
	short n = 0;
	long took = 0;
	while (n < len && ring_count(cn) > 0) {
		if (!conn[cn].dg_left) {
			if (ring_count(cn) < 2)
				break;
			conn[cn].dg_left = (long)ring_get(cn) << 8;
			conn[cn].dg_left |= ring_get(cn);
			took += 2;
			continue;
		}
		buf[n++] = (unsigned char)ring_get(cn);
		conn[cn].dg_left--;
		took++;
	}
	if (took)
		credit(cn, took);
	return n ? n : (conn[cn].eof ? -3 : -2);
}

/* CNget_NDB: one datagram whole (a UDP connection's), in a block of its
   own; KRfree takes it back (a no-op: the blocks are FAKESTNG's) */
typedef struct ndb {
	char *ptr, *ndata;
	u16 len;
	struct ndb *next;
} NDB;
static NDB ndbs[4];
static unsigned char ndb_buf[4][2048];
static int ndb_next;

long c_CNget_NDB(const short *a)
{
	short cn = a[0];
	long n, L, i;
	NDB *d;
	if (cn < 0 || cn >= NCONN || !conn[cn].used || !conn[cn].udp)
		return 0;
	pump();
	n = ring_count(cn);
	if (n < 2 || conn[cn].dg_left)
		return 0;
	L = (long)conn[cn].buf[conn[cn].tail] << 8 | conn[cn].buf[(conn[cn].tail + 1) % RXSIZE];
	if (n < 2 + L)
		return 0;		/* (not all of it come yet) */
	ring_get(cn);
	ring_get(cn);
	d = &ndbs[ndb_next];
	d->ptr = d->ndata = (char *)ndb_buf[ndb_next];
	ndb_next = (ndb_next + 1) & 3;
	for (i = 0; i < L; i++) {
		unsigned char c = (unsigned char)ring_get(cn);
		if (i < (long)sizeof(ndb_buf[0]))
			d->ndata[i] = (char)c;
	}
	d->len = (u16)(L < (long)sizeof(ndb_buf[0]) ? L : (long)sizeof(ndb_buf[0]));
	d->next = 0;
	credit(cn, 2 + L);
	return (long)d;
}

long c_KRfree(const short *a) { (void)a; return 0; }

/* CNgetinfo: a UDP connection's ports and hosts (STinG's CIB: protocol,
   then the CAB's lport, rport, rhost, lhost; then the status) */
static struct { u16 protocol, lport, rport; u32 rhost, lhost; u16 status; } __attribute__((packed)) cib;

long c_CNgetinfo(const short *a)
{
	short cn = a[0];
	u32 start = tos_hz200();
	if (cn < 0 || cn >= NCONN || !conn[cn].used)
		return 0;
	pump();
	/* (a UDP connection's port comes in the bridge's 'P' after its 'S':
	   real STinG has it at UDP_open's return, so it is waited for here) */
	while (conn[cn].udp && !conn[cn].lport && !conn[cn].refused && tos_hz200() - start < 400)
		pump();
	cib.protocol = conn[cn].udp ? 17 : 6;
	cib.lport = conn[cn].lport;
	cib.rport = conn[cn].rport;
	cib.rhost = conn[cn].rhost;
	cib.lhost = 0;
	cib.status = 0;
	return (long)&cib;
}

long c_CNbyte_count(const short *a)
{
	short cn = a[0];
	long n;
	if (cn < 0 || cn >= NCONN || !conn[cn].used)
		return -9;
	pump();
	n = (conn[cn].head - conn[cn].tail + RXSIZE) % RXSIZE;
	if (n > 32000)
		n = 32000;
	if (n)
		return n;
	return conn[cn].eof ? -3 : -2;	/* E_EOF : E_NODATA */
}

long c_CNget_block(const short *a)
{
	short cn = a[0], len = a[3], n = 0;
	unsigned char *buf = (unsigned char *)get_long(a + 1);
	if (cn < 0 || cn >= NCONN || !conn[cn].used)
		return -9;
	pump();
	if (conn[cn].udp)
		return udp_block(cn, buf, len);
	/* the block transport: in runs, up to the ring's end and then from its
	   start (byte by byte with the ring's arithmetic, the stand-in cost the
	   CPU more than the program did) */
	while (blk && n < len && conn[cn].tail != conn[cn].head) {
		long tl = conn[cn].tail, hd = conn[cn].head;
		long run = (hd > tl ? hd : RXSIZE) - tl;
		const unsigned char *src = conn[cn].buf + tl;
		if (run > len - n)
			run = len - n;
		conn[cn].tail = (tl + run) & (RXSIZE - 1);
		n += (short)run;
		fcopy(buf, src, run);
		buf += run;
	}
	while (n < len && conn[cn].tail != conn[cn].head) {
		buf[n++] = conn[cn].buf[conn[cn].tail];
		conn[cn].tail = (conn[cn].tail + 1) % RXSIZE;
	}
	if (n) {
		out('A');
		out(cn);
		out(n >> 8);
		out(n);
	}
	return n ? n : (conn[cn].eof ? -3 : -2);
}

long c_TCP_close(const short *a)
{
	short cn = a[0];
	if (cn < 0 || cn >= NCONN || !conn[cn].used)
		return -9;
	out('C');
	out(cn);
	flush(TXSIZE);
	conn[cn].used = conn[cn].open = 0;
	return 0;
}

/* --- install --- */

static char rxbuf[16384];

/* a cookie jar of our own: TOS 1.04 and older have none (as STinG does,
   FAKESTNG makes one, and takes it away again at a reset: those TOSes
   don't clear _p_cookies, jar_reset in fstart.S does), and a full jar is
   moved into it */
#define OWNJAR 32
static long ownjar[OWNJAR * 2];
long old_resvalid, old_resvector;
void jar_reset(void);

#pragma GCC diagnostic ignored "-Warray-bounds"	/* fixed system variables */
static void sup_install(void)
{
	long *jar, i = 0;
	short sr;
	__asm__ volatile("move.l 0x5a0.w,%0" : "=a"(jar));
	if (!jar) {
		ownjar[1] = OWNJAR;		/* empty: the terminator holds the size */
		old_resvalid = *(volatile long *)0x426L;
		old_resvector = *(volatile long *)0x42aL;
		*(volatile long *)0x42aL = (long)jar_reset;
		*(volatile long *)0x426L = 0x31415926L;
		jar = ownjar;
	} else {
		while (jar[i * 2])
			i++;
		if (i + 1 >= jar[i * 2 + 1] && i + 2 <= OWNJAR) {	/* full: move it */
			long n;
			for (n = 0; n < i * 2; n++)
				ownjar[n] = jar[n];
			ownjar[i * 2] = 0;
			ownjar[i * 2 + 1] = OWNJAR;
			jar = ownjar;
		}
	}
	if (i + 1 < jar[i * 2 + 1]) {
		/* the terminator's value is the jar size; append before it */
		jar[i * 2 + 2] = 0;
		jar[i * 2 + 3] = jar[i * 2 + 1];
		jar[i * 2] = 0x5354694bL;	/* 'STiK' */
		jar[i * 2 + 1] = (long)&drivers;
	}
	*(volatile long *)0x5a0L = (long)jar;
	__asm__ volatile("move.w %%sr,%0\n\tor.w #0x0700,%%sr" : "=d"(sr) :: "memory");
	io->ibuf = rxbuf;
	io->ibufsiz = sizeof(rxbuf);
	io->ibufhd = io->ibuftl = 0;
	io->ibuflow = 4096;
	io->ibufhi = 12288;
	__asm__ volatile("move.w %0,%%sr" :: "d"(sr) : "memory");
}

/* tests only: with a file C:\FASTCLK, MFP timer C interrupts at 312 Hz
   instead of 200 (2457600 / 64 / 123), TOS's handler still counting
   each one in _hz_200: a 200 Hz clock that runs 1.56 times too fast, as
   on a real Falcon, for EFTP's tests/hatari/clock_test.py */
static void sup_fastclk(void)
{
	*(volatile unsigned char *)0xfffffa23L = 123;	/* timer C's data register */
}

/* C:\FAKESTNG.INF: HOLDMS=N, POOL=N */
static void read_inf(void)
{
	char b[128], *p;
	long h = Fopen("C:\\FAKESTNG.INF", 0), n;
	if (h < 0)
		return;
	n = Fread((short)h, sizeof(b) - 1, b);
	Fclose((short)h);
	if (n <= 0)
		return;
	b[n] = 0;
	for (p = b; *p; p++)
		if (p[0] == 'H' && p[1] == 'O' && p[2] == 'L' && p[3] == 'D' && p[4] == 'M' && p[5] == 'S' && p[6] == '=') {
			int v = 0;
			for (p += 7; *p >= '0' && *p <= '9'; p++)
				v = v * 10 + *p - '0';
			hold_ms = v > 50 ? 50 : v;
			break;
		}
	for (p = b; *p; p++)
		if (p[0] == 'P' && p[1] == 'O' && p[2] == 'O' && p[3] == 'L' && p[4] == '=') {
			long v = 0;
			for (p += 5; *p >= '0' && *p <= '9'; p++)
				v = v * 10 + *p - '0';
			pool = v;
			break;
		}
	if (hold_ms)
		Cconws("FAKESTNG: interrupts held off for HOLDMS= ms a packet\r\n");
	if (pool)
		Cconws("FAKESTNG: TCP_open's output buffers to POOL= bytes\r\n");
}

/* the serial port's output buffer made 2 KB, and tx_tick on the system timer (etv_timer, XBRA in fstart.S) */
extern long old_etv;
void my_etv(void);
static long sup_txon(void)
{
	short sr;
	__asm__ volatile("move.w %%sr,%0\n\tor.w #0x0700,%%sr" : "=d"(sr));
	txio->ibuf = txbuf;
	txio->ibufsiz = sizeof(txbuf);
	txio->ibufhd = txio->ibuftl = 0;
	txio->ibuflow = sizeof(txbuf) / 4;
	txio->ibufhi = sizeof(txbuf) * 3 / 4;
	old_etv = *(volatile long *)0x400L;
	*(volatile long *)0x400L = (long)my_etv;
	tx_on = 1;
	__asm__ volatile("move.w %0,%%sr" : : "d"(sr));
	return 0;
}

long fake_install(long *basepage)
{
	long h = Fopen("C:\\FASTCLK", 0);
	if (h >= 0) {
		Fclose((short)h);
		Supexec(sup_fastclk);
		Cconws("FASTCLK: timer C at 312 Hz\r\n");
	}
	read_inf();
	h = Fopen(blk_rx, 0);
	if (h >= 0) {
		Fclose((short)h);
		blk = 1;
		Cconws("FAKESTNG: the block transport (C:\\AUTO\\FAKESTNG.RX and .TX)\r\n");
	}
	/* a Falcon's AUX port is its SCC; Hatari wires the MFP port (6) */
	if ((get_cookie(0x5f4d4348L) >> 16) == 3)	/* '_MCH' */
		trap14_ww(44, 6);			/* Bconmap(6) */
	/* no flow control: the frames are binary, and TOS 1.04 starts with
	   XON/XOFF, which takes 0x11 and 0x13 out of the input (a length of
	   19 is 0x13) and stops sending at an XOFF */
	Rsconf(-1, 0, -1, -1, -1, -1);
	io = Iorec(0);
	Supexec(sup_install);
	/* (not on a 68060, the CT63 and FireBee stand-ins on EmuTOS: there the
	   background's bytes never left, and EVideo's Direct request (an HTTP
	   Range) timed out; Bconout as before, 13 Dec 2026) */
	if (!blk && get_cookie(0x5f435055L) < 60) {
		txio = io + 1;		/* (the output record follows the input one) */
		if (get_cookie(0x5f435055L) >= 20)	/* '_CPU' */
			tx_most = 1024;
		Supexec(sup_txon);
		Cconws("FAKESTNG: the serial line fed in the background\r\n");
	}
	Cconws("Fake STinG installed (TCP over serial)\r\n");
	return 0x100 + basepage[3] + basepage[5] + basepage[7];
}
