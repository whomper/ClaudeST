/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
|
| aeranec.S - AERANEC.STX, a STinG port driver for an EtherNEC or a
| NetUSBee: an RTL8019AS (a DP8390) in 8-bit mode on the cartridge port.
| A drop-in for ENEC.STX: the same port and driver name ("EtherNet"), the
| same cntrl codes and tables, set up the same way in STinG's CPX.
|
| What makes it faster than ENEC.STX:
|  - send: every datagram queued goes out in one poll (ENEC sends one), as
|    long as the poll has had less than SEND_TICKS of the 200 Hz clock;
|    the rest goes at the next poll. Small frames (ACKs, ARP) have a
|    transmit buffer of their own, so they are written while a big frame
|    is on the wire;
|  - receive (a 68020 or better): the 200 Hz timer takes frames off the
|    card between STinG's polls too, into a queue of 16 KB (the card holds
|    four full frames, which fill between two polls at 300 KB/s), and each
|    poll empties the card and the queue; on a 68000 the poll empties the
|    card straight into STinG's datagrams (movep.l: four bytes an
|    instruction);
|  - the 68030's data cache is off only while the card is touched, and only
|    where _CPU says 68030.
| Interrupts (01.06): nothing here waits with the IPL raised. Called with
| IPL 5 or more (an app's interrupt, or STinG polling from one), receive
| takes one frame a call, send writes one and only when the transmitter is
| free, and an overrun's 2 ms wait for the card to stop is left to the
| next call; the timer's frames are read after TOS's handler, at the
| interrupted code's IPL. cntrl 'AH' gives the longest stretch held.
| ARP as ENEC does it: a cache of 32, requests and answers. No checksum is
| worked out here: STinG's IP layer fills the header's and TCP/UDP theirs.
|
| The card: a read of $FA0000+reg*512 reads a register; a read of
| $FB0000+reg*512+val*2 writes val (the cartridge port can't write).
| Its 8 KB: a big transmit buffer at $40 (6 pages), a small one at $46
| (1 page), the receive ring $47-$5F (25 pages: four full frames).
|
| Interface: STinG's STX module conventions (Pure C cdecl: arguments on
| the stack, 16-bit ints as words, the result in d0; d0-d2/a0-a1 may be
| changed, the rest kept). Written fresh from STinG 1.26's headers.
|
| 68000 code, for every machine: built with m68k-linux-gnu-gcc -m68000.

	.text

| ---- the card -------------------------------------------------------------
RD	= 0xFA0000		| reads
WR	= 0xFB0000		| writes (by reading)
R_CR	= 0x00
R_PSTART = 0x01
R_PSTOP	= 0x02
R_BNRY	= 0x03
R_TPSR	= 0x04			| write; TSR when read
R_TBCR0	= 0x05
R_TBCR1	= 0x06
R_ISR	= 0x07
R_RSAR0	= 0x08
R_RSAR1	= 0x09
R_RBCR0	= 0x0a
R_RBCR1	= 0x0b
R_RCR	= 0x0c
R_TCR	= 0x0d
R_DCR	= 0x0e
R_RSR	= 0x0c			| read (page 0); RCR when written
R_IMR	= 0x0f
R_PAR0	= 0x01			| page 1
R_CURR	= 0x07			| page 1
R_MAR0	= 0x08			| page 1
R_DATA	= 0x10
R_RESET	= 0x1f

CR_STOP	= 0x01
CR_START = 0x02
CR_TXP	= 0x04
CR_RREAD = 0x08
CR_RWRITE = 0x10
CR_NODMA = 0x20
CR_PAGE1 = 0x40

ISR_PRX	= 0x01
ISR_PTX	= 0x02
ISR_RXE	= 0x04
ISR_TXE	= 0x08
ISR_OVW	= 0x10
ISR_RDC	= 0x40
ISR_RST	= 0x80

TX_BIG	= 0x40
TX_SMALL = 0x46
RX_START = 0x47
RX_STOP	= 0x60			| the ring's end on 8 KB; $80 where the card has 16 KB
				| (ring_probe: rx_stop, 01.03)

| 'AP' (01.05): ap_block's bytes
AP_VER	= 0			| 1
AP_CR0	= 1			| CR as the port's start found it
AP_CR3	= 2			| CR with page 3 chosen
AP_E0	= 3			| 9346CR as found
AP_EC0	= 4			| 9346CR after $C0 written (EEM 11)
AP_CFG	= 5			| CONFIG0-4 as found
AP_C2T	= 10			| CONFIG2 with BSELB turned over
AP_C2R	= 11			| and put back
AP_C3W	= 12			| CONFIG3 at EEM 11
AP_E00	= 13			| 9346CR after $00
AP_ID0	= 14			| page 0's 8019ID0 ('P') and ID1 ('p')
AP_ID1	= 15
AP_EE	= 16			| the EEPROM's words 0-4, high byte first
AP_DUMMY = 26			| the READ's dummy bit (0 from an EEPROM)
AP_E80	= 27			| 9346CR at EEM 10
AP_WANT	= 44			| AERANEC_DUPLEX = FULL
AP_P0	= 48			| page 0's registers 1, 3, 5 and 6

SEND_TICKS = 2			| a poll sends until it has had 10 ms
RECV_TICKS = 4			| and empties the ring for up to 20 ms

| the card's registers: a5 reads, a4 writes, a3 writes the data port, a2
| reads it
	.macro	getr reg, dst
	move.b	(\reg)*512(%a5),\dst
	.endm
	.macro	putc reg, val
	tst.b	((\reg)*512+((\val)&0xff)*2)(%a4)
	.endm
| a value in a data register (its low byte); d7 and a1 changed
	.macro	putd reg, dreg
	moveq	#0,%d7
	move.b	\dreg,%d7
	add.w	%d7,%d7
	lea	(\reg)*512(%a4),%a1
	tst.b	(%a1,%d7.w)
	.endm

| ---- STinG's structures (Pure C, word aligned) -----------------------------
P_NAME	= 0
P_TYPE	= 4
P_ACTIVE = 6
P_FLAGS	= 8
P_IP	= 12
P_MASK	= 16
P_MTU	= 20
P_MAXMTU = 22
P_SDDATA = 24
P_SEND	= 28
P_RCVDATA = 32
P_RECEIVE = 36
P_DROPPED = 40
P_DRIVER = 42
P_NEXT	= 46
P_SIZE	= 50

D_NEXT	= 30
D_BASEPAGE = 34

G_VHL	= 0			| IP_DGRAM: the header
G_LENGTH = 2
G_DEST	= 16
G_OPTIONS = 20
G_OPTLEN = 24
G_DATA	= 26
G_DATALEN = 30
G_TIMEOUT = 32
G_GATEWAY = 36
G_RECVD	= 40
G_NEXT	= 44
G_SIZE	= 48

T_KRMALLOC = 12			| TPL
T_KRFREE = 16
T_GETVSTR = 32
X_CHECK_TTL = 16		| STX
X_QUERY_CHAINS = 28
X_IP_DISCARD = 44

HZ200	= 0x4ba
COOKIES	= 0x5a0
TCDR	= 0xfa23		| MFP timer C's count (192 a 200 Hz tick), as .w
IPRB	= 0xfa0d		| its interrupt pending: bit 5

| ---- the start: STinG runs us with "STinG_Load" -----------------------------
	.globl	_start
_start:
	move.l	4(%sp),%a0
	move.l	%a0,basepage
	lea	128(%a0),%a1		| the command line: a length, then the text
	lea	load_word(%pc),%a2
	moveq	#0,%d0
	move.b	(%a1)+,%d0
	cmp.w	#10,%d0
	bne	not_sting
	moveq	#9,%d0
1:	cmpm.b	(%a1)+,(%a2)+
	dbne	%d0,1b
	bne	not_sting

	pea	probe(%pc)		| the card, the cookies
	move.w	#38,-(%sp)		| Supexec
	trap	#14
	addq.l	#6,%sp
	tst.l	%d0
	bne	no_card
	move.l	sting_cookie,%d0
	beq	no_sting
	move.l	%d0,%a3
	lea	stik_magic(%pc),%a1	| "STiKmagic"
	move.l	%a3,%a0
	moveq	#9,%d0
1:	cmpm.b	(%a0)+,(%a1)+
	dbne	%d0,1b
	bne	no_sting

	move.l	10(%a3),%a3		| get_dftab
	pea	tpl_name(%pc)
	jsr	(%a3)
	addq.l	#4,%sp
	move.l	%d0,tpl
	beq	no_sting
	move.l	%d0,%a0			| DEFAULT.CFG's AERANEC_DUPLEX = FULL: kept
	move.l	T_GETVSTR(%a0),%a0	| and reported only (01.05: an RTL8019AS's
	pea	dup_name(%pc)		| duplex is its EEPROM's, CONFIG3's FUDUP
	jsr	(%a0)			| can't be written)
	addq.l	#4,%sp
	tst.l	%d0
	beq.s	1f
	move.l	%d0,%a0
	move.b	(%a0),%d0
	and.b	#0xdf,%d0
	cmp.b	#'F',%d0
	bne.s	1f
	st	want_full
1:
	pea	stx_name(%pc)
	jsr	(%a3)
	addq.l	#4,%sp
	move.l	%d0,stx
	beq	no_sting

	clr.l	-(%sp)			| query_chains(&ports, &drivers, NULL)
	pea	chain_drivers
	pea	chain_ports
	move.l	%d0,%a0
	move.l	X_QUERY_CHAINS(%a0),%a0
	jsr	(%a0)
	lea	12(%sp),%sp
	move.l	basepage,%d0
	lea	my_driver,%a2
	move.l	%d0,D_BASEPAGE(%a2)
	lea	my_port,%a1
	move.l	%a2,P_DRIVER(%a1)
	move.l	chain_ports,%d0		| our port at the end of the chain
	beq.s	3f
2:	move.l	%d0,%a0
	move.l	P_NEXT(%a0),%d0
	bne.s	2b
	move.l	%a1,P_NEXT(%a0)
3:	move.l	chain_drivers,%d0	| our driver at the end of its chain
	beq.s	7f
5:	move.l	%d0,%a0
	move.l	D_NEXT(%a0),%d0
	bne.s	5b
	move.l	%a2,D_NEXT(%a0)
7:	pea	tc_install(%pc)		| the timer's hook
	move.w	#38,-(%sp)		| Supexec
	trap	#14
	addq.l	#6,%sp
	move.l	basepage,%a0		| stay: up to the end of the BSS
	move.l	24(%a0),%d0
	add.l	28(%a0),%d0
	tst.b	cpu_fast		| a 68000: without the queue (the BSS's
	bne.s	8f			| last 16 KB), which it doesn't use
	move.l	#rxq,%d0
8:	sub.l	%a0,%d0
	clr.w	-(%sp)
	move.l	%d0,-(%sp)
	move.w	#0x31,-(%sp)		| Ptermres
	trap	#1

not_sting:
	pea	msg_run(%pc)
	bra.s	say_quit
no_card:
	pea	msg_card(%pc)
	bra.s	say_quit
no_sting:
	pea	msg_sting(%pc)
say_quit:
	move.w	#9,-(%sp)		| Cconws
	trap	#1
	addq.l	#6,%sp
	move.w	#-1,-(%sp)
	move.w	#0x4c,-(%sp)		| Pterm
	trap	#1

| (supervisor) the cookies, then the card reset and its PROM read:
| d0 0 with the card's address in my_mac, else -1
probe:
	movem.l	%d2-%d7/%a2-%a6,-(%sp)
	move.l	COOKIES,%d0
	beq.s	4f
	move.l	%d0,%a0
1:	move.l	(%a0)+,%d0
	beq.s	4f
	move.l	(%a0)+,%d1
	cmp.l	#0x5354694b,%d0		| 'STiK'
	bne.s	2f
	move.l	%d1,sting_cookie
2:	cmp.l	#0x5f435055,%d0		| '_CPU'
	bne.s	1b
	cmp.l	#30,%d1
	seq	cpu030
	cmp.l	#20,%d1
	scc	cpu_fast		| a 68020 or better
	bra.s	1b
4:	move.l	0x8,old_buserr		| no card on the bus: a bus error, not bombs
	move.l	#probe_buserr,0x8
	move.l	%sp,probe_sp
	bsr	card_regs
	bsr	cache_off
	bsr	card_reset
	tst.w	%d0
	bne.s	9f
	moveq	#-1,%d0			| a DP8390's command register reads back
	putc	R_CR, CR_NODMA+CR_STOP	| (an empty port reads all ones)
	getr	R_CR, %d1
	cmp.b	#CR_NODMA+CR_STOP,%d1
	bne.s	9f
	putc	R_CR, CR_NODMA+CR_PAGE1+CR_STOP
	getr	R_CR, %d1
	cmp.b	#CR_NODMA+CR_PAGE1+CR_STOP,%d1
	bne.s	9f
	putc	R_CR, CR_NODMA+CR_STOP
	putc	R_DCR, 0x48		| bytes, FIFO at 8
	putc	R_RBCR0, 0
	putc	R_RBCR1, 0
	putc	R_IMR, 0
	putc	R_ISR, 0xff
	putc	R_RCR, 0x20		| monitor
	putc	R_TCR, 0x02		| loopback
	putc	R_RBCR0, 32
	putc	R_RBCR1, 0
	putc	R_RSAR0, 0
	putc	R_RSAR1, 0
	putc	R_CR, CR_RREAD+CR_START
	lea	my_mac,%a0		| the PROM has each byte twice
	moveq	#5,%d1
5:	move.b	(%a2),(%a0)+
	tst.b	(%a2)
	dbra	%d1,5b
	moveq	#19,%d1
6:	tst.b	(%a2)
	dbra	%d1,6b
	putc	R_CR, CR_NODMA+CR_START
	putc	R_ISR, ISR_RDC
	putc	R_CR, CR_NODMA+CR_STOP
	moveq	#0,%d0
9:	move.l	old_buserr,0x8
	bsr	cache_on
	movem.l	(%sp)+,%d2-%d7/%a2-%a6
	rts
probe_buserr:
	move.l	probe_sp,%sp		| (the exception's frame dropped)
	moveq	#-1,%d0
	bra.s	9b

| the reset: d0 0 when the card said so, -1 when nothing answered
card_reset:
	getr	R_RESET, %d1
	putd	R_RESET, %d1
	move.w	#20000,%d1
1:	getr	R_ISR, %d0
	btst	#7,%d0
	bne.s	2f
	dbra	%d1,1b
	moveq	#-1,%d0
	rts
2:	putc	R_ISR, 0xff
	moveq	#0,%d0
	rts

card_regs:
	lea	RD,%a5
	lea	WR,%a4
	lea	WR+R_DATA*512,%a3
	lea	RD+R_DATA*512,%a2
	rts

| the 68030's data cache off while the card is touched (supervisor); its
| CACR kept in cacr_saved. With the cache off, writes to memory don't reach
| it, so it is emptied when it goes back on
cache_off:
	tst.b	cpu030
	beq.s	1f
	.word	0x4e7a,0x0002		| movec cacr,d0
	move.l	%d0,cacr_saved
	and.w	#0xfeff,%d0		| ED off
	.word	0x4e7b,0x0002		| movec d0,cacr
1:	rts
cache_on:
	tst.b	cpu030
	beq.s	1f
	move.l	%d0,-(%sp)
	move.l	cacr_saved,%d0		| back on, emptied: what was written meanwhile
	or.w	#0x0800,%d0		| missed the cache (CD)
	.word	0x4e7b,0x0002		| movec d0,cacr
	move.l	(%sp)+,%d0
1:	rts

| the time in 1/38400 s (the 200 Hz count and timer C's), d0
now:
	move.l	%d2,-(%sp)
1:	move.l	HZ200,%d1
	moveq	#0,%d0
	move.b	(TCDR).w,%d0
	cmp.l	HZ200,%d1
	bne.s	1b
	neg.w	%d0
	add.w	#192,%d0
	move.l	%d1,%d2			| the count * 192
	lsl.l	#7,%d1
	lsl.l	#6,%d2
	add.l	%d2,%d1
	add.l	%d1,%d0
	move.l	(%sp)+,%d2
	rts

| the time in 1/38400 s as EPlay reads it, d0: the 200 Hz count and Timer
| C's, a step more where Timer C's interrupt is pending (with interrupts held
| off the count runs on while _hz_200 waits). Inside Timer C's interrupt,
| before TOS's handler, _hz_200 is a step behind, the same at both ends of a
| stretch. Stretches up to 10 ms; d1, d2 changed
fine:
1:	move.l	HZ200,%d1
	moveq	#0,%d0
	move.b	(TCDR).w,%d0
	move.b	(IPRB).w,%d2
	cmp.l	HZ200,%d1
	bne.s	1b
	btst	#5,%d2			| pending: _hz_200 a step behind the count
	beq.s	2f
	addq.l	#1,%d1
2:	tst.b	%d0
	bne.s	3f
	move.w	#192,%d0
3:	neg.w	%d0
	add.w	#192,%d0
	move.l	%d1,%d2			| the count * 192
	lsl.l	#7,%d1
	lsl.l	#6,%d2
	add.l	%d2,%d1
	add.l	%d1,%d0
	rts

| (d0 a stretch's start by fine, d3 where: 1 the timer's hook, 2 receive, 3
| send) the longest stretch with interrupts held off ('AH', 01.06), in us;
| d0 the stretch's, d1-d2 changed
held_note:
	move.l	%d0,-(%sp)
	bsr	fine
	sub.l	(%sp)+,%d0
	bsr	to_us
	cmp.l	ah_held,%d0
	bls.s	1f
	move.l	%d0,ah_held
	move.l	%d3,ah_where
1:	rts

| d0 a time in 1/38400 s (26.04 us): in us, at most 65535 (0 for a time
| gone back)
to_us:
	tst.l	%d0
	bpl.s	1f
	moveq	#0,%d0
	rts
1:	cmp.l	#2516,%d0
	bcs.s	2f
	move.l	#65535,%d0
	rts
2:	mulu.w	#625,%d0		| * 625 / 24
	divu.w	#24,%d0
	and.l	#0xffff,%d0
	rts

| d0 the SR a poll was called with: its IPL kept, the highest, in a0's long
ipl_note:
	lsr.w	#8,%d0
	and.l	#7,%d0
	cmp.l	(%a0),%d0
	bls.s	1f
	move.l	%d0,(%a0)
1:	rts

| ---- set_state(PORT *port, int16 state) ------------------------------------
my_set_state:
	movem.l	%d2-%d7/%a2-%a6,-(%sp)
	lea	my_port,%a0
	cmp.l	48(%sp),%a0
	bne	ss_no
	tst.w	52(%sp)
	beq.s	ss_off
	bsr	arp_init
	pea	card_open(%pc)
	move.w	#38,-(%sp)
	trap	#14
	addq.l	#6,%sp
	bra.s	ss_yes
ss_off:
	pea	card_close(%pc)
	move.w	#38,-(%sp)
	trap	#14
	addq.l	#6,%sp
	lea	my_port+P_SEND,%a2
	bsr	deplete
	lea	my_port+P_RECEIVE,%a2
	bsr	deplete
ss_yes:
	moveq	#1,%d0
	movem.l	(%sp)+,%d2-%d7/%a2-%a6
	rts
ss_no:
	moveq	#0,%d0
	movem.l	(%sp)+,%d2-%d7/%a2-%a6
	rts

| every datagram of a queue (a2 its head) given back to STinG
deplete:
	move.l	(%a2),%d0
	beq.s	2f
	move.l	%d0,%a0
	move.l	G_NEXT(%a0),(%a2)
	bsr	discard
	bra.s	deplete
2:	rts

| IP_discard(a0, TRUE)
discard:
	move.w	#1,-(%sp)
	move.l	%a0,-(%sp)
	move.l	stx,%a0
	move.l	X_IP_DISCARD(%a0),%a0
	jsr	(%a0)
	addq.l	#6,%sp
	rts

| (supervisor) the card on: the ring, our address, broadcasts taken
card_open:
	movem.l	%d2-%d7/%a2-%a6,-(%sp)
1:	tas	card_busy		| (the timer's work holds it at most a few
	bne.s	1b			| frames' time, at the IPL a Supexec has)
	sf	ovw_stop
	sf	ovw_on
	clr.w	q_put			| the queue empty
	clr.w	q_get
	bsr	card_regs
	bsr	cache_off
	bsr	card_reset
	putc	R_CR, CR_NODMA+CR_STOP
	bsr	duplex_set
	putc	R_DCR, 0x48
	putc	R_RBCR0, 0
	putc	R_RBCR1, 0
	putc	R_RCR, 0x20
	putc	R_TCR, 0x02
	bsr	ring_probe
	putc	R_CR, CR_NODMA+CR_STOP
	putc	R_TPSR, TX_BIG
	putc	R_PSTART, RX_START
	putc	R_BNRY, RX_START
	move.b	rx_stop,%d1
	putd	R_PSTOP, %d1
	putc	R_ISR, 0xff
	putc	R_IMR, 0
	putc	R_CR, CR_NODMA+CR_PAGE1+CR_STOP
	lea	my_mac,%a0
	move.b	(%a0)+,%d1
	putd	R_PAR0, %d1
	move.b	(%a0)+,%d1
	putd	R_PAR0+1, %d1
	move.b	(%a0)+,%d1
	putd	R_PAR0+2, %d1
	move.b	(%a0)+,%d1
	putd	R_PAR0+3, %d1
	move.b	(%a0)+,%d1
	putd	R_PAR0+4, %d1
	move.b	(%a0)+,%d1
	putd	R_PAR0+5, %d1
	putc	R_MAR0, 0
	putc	R_MAR0+1, 0
	putc	R_MAR0+2, 0
	putc	R_MAR0+3, 0
	putc	R_MAR0+4, 0
	putc	R_MAR0+5, 0
	putc	R_MAR0+6, 0
	putc	R_MAR0+7, 0
	putc	R_CURR, RX_START+1
	putc	R_CR, CR_NODMA+CR_STOP
	move.b	#RX_START+1,next_pkt
	putc	R_ISR, 0xff
	putc	R_CR, CR_NODMA+CR_START
	putc	R_TCR, 0x00
	putc	R_RCR, 0x04		| broadcasts too
	clr.b	tx_busy
	clr.w	wait_arp
	clr.b	arp_due
	st	card_up
	bsr	cache_on
	sf	card_busy
	movem.l	(%sp)+,%d2-%d7/%a2-%a6
	rts

card_close:
	movem.l	%d2-%d7/%a2-%a6,-(%sp)
1:	tas	card_busy
	bne.s	1b
	bsr	card_regs
	bsr	cache_off
	putc	R_CR, CR_NODMA+CR_STOP
	sf	card_up
	bsr	cache_on
	sf	card_busy
	movem.l	(%sp)+,%d2-%d7/%a2-%a6
	rts

| ---- cntrl(PORT *port, uint32 arg, int16 code) ------------------------------
my_cntrl:
	lea	my_port,%a0
	cmp.l	4(%sp),%a0
	bne	cn_param
	move.l	8(%sp),%a1		| arg
	move.w	12(%sp),%d1		| code
	cmp.w	#0x454e,%d1		| 'EN' the MAC address
	bne.s	1f
	lea	my_mac,%a0
	move.b	(%a0)+,(%a1)+
	move.b	(%a0)+,(%a1)+
	move.b	(%a0)+,(%a1)+
	move.b	(%a0)+,(%a1)+
	move.b	(%a0)+,(%a1)+
	move.b	(%a0)+,(%a1)+
	bra	cn_ok
1:	cmp.w	#0x4551,%d1		| 'EQ' the hardware we can be
	bne.s	2f
	move.l	#supp_hw,(%a1)
	bra	cn_ok
2:	cmp.w	#0x4554,%d1		| 'ET' set the type
	bne.s	3f
	move.w	10(%sp),%d0
	and.w	#7,%d0
	move.w	%d0,hw_type
	bra	cn_ok
3:	cmp.w	#0x4555,%d1		| 'EU' get it
	bne.s	4f
	move.w	hw_type,(%a1)
	bra	cn_ok
4:	cmp.w	#0x4553,%d1		| 'ES' the statistics (ENEC's table)
	bne.s	5f
	move.l	#stats,(%a1)
	bra	cn_ok
5:	cmp.w	#0x4541,%d1		| 'EA' the ARP cache (ENEC's table)
	bne.s	6f
	move.l	#arp_n,(%a1)
	bra	cn_ok
6:	cmp.w	#0x4151,%d1		| 'AQ' the queue: frames the timer took,
	bne.s	8f			| times it was full (AERANEC 01.02 on)
	move.l	aq_timer,(%a1)+
	move.l	aq_full,(%a1)
	bra	cn_ok
8:	cmp.w	#0x4143,%d1		| 'AC' the card's tallies and the transmit's
	bne.s	9f			| collisions (AERANEC 01.03 on): six longs
	lea	ac_block,%a0
	moveq	#AC_LONGS-1,%d0
7:	move.l	(%a0)+,(%a1)+
	dbra	%d0,7b
	bra	cn_ok
9:	cmp.w	#0x4144,%d1		| 'AD' the duplex (AERANEC 01.04 on): three
	bne.s	10f			| longs, CONFIG3 as found and as set, and
	moveq	#0,%d0			| 1 where full duplex was asked for
	move.b	ad_found,%d0
	move.l	%d0,(%a1)+
	move.b	ad_now,%d0
	move.l	%d0,(%a1)+
	moveq	#0,%d0
	tst.b	want_full
	beq.s	11f
	moveq	#1,%d0
11:	move.l	%d0,(%a1)
	bra	cn_ok
10:	cmp.w	#0x4150,%d1		| 'AP' the card's page 3 and EEPROM as the
	bne.s	12f			| port's start found them, and the carrier
	lea	ap_block,%a0		| at each send (AERANEC 01.05 on): AP_BYTES
	move.b	want_full,AP_WANT(%a0)
	moveq	#AP_BYTES/2-1,%d0
7:	move.w	(%a0)+,(%a1)+
	dbra	%d0,7b
	bra	cn_ok
12:	cmp.w	#0x4148,%d1		| 'AH' the longest time with interrupts held
	bne.s	13f			| off (AERANEC 01.06 on): AH_LONGS longs;
	lea	ah_block,%a0		| an argument of 0 starts the record again
	moveq	#AH_LONGS-1,%d0
	cmp.l	#0,%a1
	beq.s	14f
7:	move.l	(%a0)+,(%a1)+
	dbra	%d0,7b
	bra	cn_ok
14:	clr.l	(%a0)+
	dbra	%d0,14b
	bra	cn_ok
13:	cmp.w	#0x4154,%d1		| 'AT' our own times (AERANEC only)
	bne	cn_fnavail
	lea	at_block,%a0
	moveq	#AT_LONGS-1,%d0
7:	move.l	(%a0)+,(%a1)+
	dbra	%d0,7b
cn_ok:
	moveq	#0,%d0
	rts
cn_param:
	moveq	#-30,%d0		| E_PARAMETER
	rts
cn_fnavail:
	moveq	#-32,%d0		| E_FNAVAIL
	rts

| ---- the queue: frames taken off the card, kept in memory ------------------
| The card's ring holds four full frames, which at 300 KB/s and more fill
| between two of STinG's polls (Delay 10): the rest were lost, and TCP
| from the other end, with three segments or more in flight, collapsed.
| So the 200 Hz timer (tc_hook) takes frames off the card between the
| polls too, into this queue, without calling STinG; the poll (my_receive)
| takes what is left on the card, then hands the queue's datagrams to
| STinG. A record: the length of the bytes after the Ethernet header, the
| type, then the bytes, to an even length; a length of 0 says the queue
| goes on at its start. q_put is written by whoever holds the card's lock
| (card_busy), after its record; q_get by the poll alone, after the record
| is used: the queue needs no lock of its own.
RXQ_SIZE = 16384
TC_FAST	= 6			| frames a timer tick takes (a 68020 or better):
				| the ring's four, and two a missed tick left
TC_DEPTH = 2			| ticks whose work may wait at once (01.07):
				| one more than 01.06 allowed, so a tick that
				| comes during STinG's poll (the chain below
				| the hook) still takes frames off the card

| (d3 the record's size, even) d0 1 with a0 the record's place and q_new
| the queue's end after it, else d0 0; d1, d2 changed
q_alloc:
	moveq	#0,%d0
	move.w	q_put,%d0
	moveq	#0,%d1
	move.w	q_get,%d1
	cmp.l	%d1,%d0
	bcs.s	3f			| the end before the start: room between
	move.l	#RXQ_SIZE,%d2
	sub.l	%d0,%d2			| room to the buffer's end
	cmp.l	%d3,%d2
	bls.s	2f
1:	lea	rxq,%a0
	add.l	%d0,%a0
	add.w	%d3,%d0
	move.w	%d0,q_new
	moveq	#1,%d0
	rts
2:	cmp.l	%d3,%d1			| on at the start: room before q_get?
	bls.s	9f
	lea	rxq,%a0
	clr.w	(%a0,%d0.l)		| the mark: on at the start
	moveq	#0,%d0
	bra.s	1b
3:	sub.l	%d0,%d1
	cmp.l	%d3,%d1
	bhi.s	1b
9:	moveq	#0,%d0
	rts

| (supervisor, the card's lock held, its registers in a2-a5, the cache off)
| frames off the card into the queue: at most drain_left, while the queue
| has room; frames neither IP nor ARP are passed over
drain:
	tst.w	drain_left
	beq	dr_done
	putc	R_CR, CR_NODMA+CR_PAGE1+CR_START
	getr	R_CURR, %d0
	putc	R_CR, CR_NODMA+CR_START
	cmp.b	next_pkt,%d0
	beq	dr_done
	| the 8390's header: status, next page, count (with the CRC)
	putc	R_RBCR0, 4
	putc	R_RBCR1, 0
	putc	R_RSAR0, 0
	move.b	next_pkt,%d1
	putd	R_RSAR1, %d1
	putc	R_CR, CR_RREAD+CR_START
	movep.l	0(%a2),%d4		| status.next.countlo.counthi
	move.w	%d4,%d5
	rol.w	#8,%d5			| d5 = the count
	swap	%d4			| d4.b = next, d4 hi = status
	putc	R_CR, CR_NODMA+CR_START
	putc	R_ISR, ISR_RDC
	move.w	%d4,%d0			| the status: received whole, nothing else
	lsr.w	#8,%d0			| (a multicast and the deferral aside)
	and.b	#0x5f,%d0
	cmp.b	#0x01,%d0
	bne	dr_bad
	cmp.b	#RX_START,%d4
	bcs	dr_bad
	cmp.b	rx_stop,%d4
	bcc	dr_bad
	cmp.w	#64,%d5
	bcs	dr_bad
	cmp.w	#1518,%d5
	bhi	dr_bad
	move.w	%d5,%d6
	sub.w	#4+14,%d6		| d6 = the bytes after the Ethernet header
	moveq	#0,%d3			| its record's size
	move.w	%d6,%d3
	addq.w	#1+4,%d3
	and.w	#0xfffe,%d3
	bsr	q_alloc
	tst.w	%d0
	beq	dr_full			| no room: it stays on the card
	subq.w	#1,drain_left
	move.w	%d5,%d1
	subq.w	#4,%d1			| (no CRC)
	putd	R_RBCR0, %d1
	lsr.w	#8,%d1
	putd	R_RBCR1, %d1
	putc	R_RSAR0, 4
	move.b	next_pkt,%d1
	putd	R_RSAR1, %d1
	putc	R_CR, CR_RREAD+CR_START
	movep.l	0(%a2),%d0		| the two addresses: not wanted
	movep.l	0(%a2),%d0
	movep.l	0(%a2),%d0
	movep.w	0(%a2),%d0		| the type
	cmp.w	#0x0800,%d0
	beq.s	1f
	cmp.w	#0x0806,%d0
	bne.s	2f
1:	move.w	%d6,(%a0)+
	move.w	%d0,(%a0)+
	move.w	%d6,%d3
	bsr	card_in
	move.w	q_new,q_put		| the record is in the queue
2:	putc	R_CR, CR_NODMA+CR_START
	putc	R_ISR, ISR_RDC
	addq.w	#1,st_rx_packets
	addq.l	#1,at_frames_in
	addq.w	#1,dr_taken
	move.b	%d4,next_pkt		| the ring past it
	move.b	%d4,%d1
	subq.b	#1,%d1
	cmp.b	#RX_START,%d1
	bcc.s	3f
	move.b	rx_stop,%d1
	subq.b	#1,%d1
3:	putd	R_BNRY, %d1
	tst.b	ovw_on			| an overrun's recovery: on a 68020 or better
	beq	drain			| one frame taken is enough (the datasheet's
	tst.b	cpu_fast		| step 6), and the card takes frames again
	beq	drain			| while the rest are read; a 68000 reads the
	bsr	ovw_end			| ring empty first (it would only fill again)
	bra	drain

dr_full:
	addq.l	#1,aq_full
dr_done:
	rts

dr_bad:					| the ring's pointers lost: start it again
	addq.w	#1,st_rx_errors
	addq.w	#1,st_rx_frame_errors
	putc	R_CR, CR_NODMA+CR_PAGE1+CR_START
	getr	R_CURR, %d1
	putc	R_CR, CR_NODMA+CR_START
	move.b	%d1,next_pkt
	subq.b	#1,%d1
	cmp.b	#RX_START,%d1
	bcc.s	1f
	move.b	rx_stop,%d1
	subq.b	#1,%d1
1:	putd	R_BNRY, %d1
	rts

| ---- the 200 Hz timer (MFP timer C): frames off the card between polls ----
| Only when the card's lock is free (else the poll or the send has the card),
| the port is up and no overrun's recovery is under way (that is the
| poll's). Since 01.06 the frames are taken after TOS's handler: the hook
| gives it a frame of its own to return through (tc_work), so _hz_200 counts
| on time and Timer C's in-service bit is cleared before any frame is read,
| and the work runs at the IPL of the code the tick interrupted (0 to 5),
| where every interrupt that code lets through comes. A tick that comes
| while an earlier one's work waits (STinG polls below the hook, in the
| chain, for up to some milliseconds) gives its own work too, up to
| TC_DEPTH at once (01.07: 01.06 passed such ticks by, and a card of four
| frames filled during STinG's polls); its work finds the card's lock taken
| when the earlier work or STinG has the card, and ends. Before, the frames
| were read at IPL 5 inside Timer C's interrupt: up to six of them, some
| milliseconds with _hz_200 a step behind Timer C's count (a clock read
| from them, as EPlay's, came out 5 ms early, its tick's gap 5 ms too long),
| the VBL, the SCC and the MFP below Timer C held off. A tick that comes
| beyond TC_DEPTH only goes on to TOS's. The
| card's lock is taken in tc_work, not in the hook: STinG polls from its own
| Timer C hook, below ours in the chain, after TOS's handler and before our
| work, at the interrupted code's IPL when that is 3 or less (it looks at
| the stacked SR and doesn't poll above), and wants the card then.
| Times are Timer C's steps (26 us): a hook shorter than one reads 0.
	.long	0x58425241		| 'XBRA'
	.long	0x41454e43		| 'AENC'
old_tc:	.long	0
tc_hook:
	cmp.b	#TC_DEPTH,hook_busy	| (ticks whose work hasn't run yet: the
	bcc.s	9f			| chain below can be long, STinG's poll)
	tst.b	card_up
	beq.s	9f
	tst.w	my_port+P_ACTIVE
	beq.s	9f
	addq.b	#1,hook_busy
	movem.l	%d0-%d3,-(%sp)
	bsr	fine			| (both ends before TOS counts the tick)
	move.l	%d0,-(%sp)
	move.w	20(%sp),%d0		| the interrupted code's SR
	and.w	#0x0700,%d0
	or.w	#0x2000,%d0
	move.w	%d0,tc_sr
	move.l	(%sp)+,%d0		| the hook's own time with Timer C held
	moveq	#1,%d3
	bsr	held_note
	cmp.l	ah_hook,%d0
	bls.s	2f
	move.l	%d0,ah_hook
2:	movem.l	(%sp)+,%d0-%d3
	tst.w	(0x59e).w		| _longframe: TOS's handler's rte to tc_work
	beq.s	1f
	move.w	#0x0114,-(%sp)		| format 0, Timer C's vector
1:	pea	tc_work(%pc)
	move.w	tc_sr,-(%sp)		| (the interrupted code's IPL, supervisor)
	move.l	old_tc(%pc),-(%sp)
	rts
9:	addq.l	#1,ah_passed		| (a tick that takes nothing)
	move.l	old_tc(%pc),-(%sp)
	rts

tc_work:				| TOS's handler done (its rte: our SR)
	movem.l	%d0-%d7/%a0-%a6,-(%sp)
	move.w	%sr,%d4			| the interrupted code's IPL, this tick's
	tas	card_busy		| the card's lock taken only now: STinG's
	bne	60f			| poll runs in TOS's handler (etv_timer)
	tst.b	ovw_on			| and wants it
	bne	7f
	tst.b	ovw_stop
	bne	7f
	bsr	fine
	move.l	%d0,-(%sp)
	bsr	card_regs
	bsr	cache_off
	clr.w	dr_taken
	getr	R_ISR, %d0
	btst	#4,%d0			| an overrun: the poll's
	bne.s	2f
	move.w	#TC_FAST,drain_left
	bsr	drain
2:	bsr	cache_on
	moveq	#0,%d0
	move.w	dr_taken,%d0
	add.l	%d0,aq_timer
	cmp.l	ah_frames,%d0
	bls.s	3f
	move.l	%d0,ah_frames
3:	bsr	fine
	sub.l	(%sp)+,%d0
	bsr	to_us
	cmp.l	ah_work,%d0
	bls.s	4f
	move.l	%d0,ah_work
4:	cmp.w	#0x2500,%d4		| at IPL 5 (no MFP held): the longest
	bcs.s	5f			| held stretch too
	cmp.l	ah_held,%d0
	bls.s	5f
	move.l	%d0,ah_held
	moveq	#1,%d0
	move.l	%d0,ah_where
5:
7:	sf	card_busy
	bra.s	6f
60:	addq.l	#1,ah_passed		| the card held: nothing taken this tick
6:	subq.b	#1,hook_busy
	movem.l	(%sp)+,%d0-%d7/%a0-%a6
	rte

| (supervisor) the hook in, at the load
tc_install:
	tst.b	cpu_fast		| (a 68000: none)
	beq.s	1f
	move.l	0x114,old_tc
	move.l	#tc_hook,0x114
1:	rts

| ---- receive(PORT *port): the queue, the card, the queue again ------------
my_receive:
	tst.b	cpu_fast		| a 68000: as 01.01
	beq	my_receive68
	movem.l	%d2-%d7/%a2-%a6,-(%sp)
	lea	my_port,%a6
	cmp.l	48(%sp),%a6
	bne	rx_quit
	tst.w	P_ACTIVE(%a6)
	beq	rx_quit
	tst.b	card_up
	beq	rx_quit
	addq.l	#1,at_rx_calls
	move.w	%sr,%d0			| STinG's IPL ('AH'): 5 or more, interrupts
	lea	ah_ipl_rx,%a0		| held off: one frame a call, no waiting
	bsr	ipl_note
	sf	raised
	move.w	%sr,%d0
	and.w	#0x0700,%d0
	cmp.w	#0x0500,%d0
	bcs.s	2f
	st	raised
	bsr	fine
	move.l	%d0,t_raised
2:
	tst.b	cpu_fast		| the times (NETTEST's 'AT') on a 68020 or
	beq.s	1f			| better: on an ST the poll's time is the
	bsr	now			| program's, every bit of it
	move.l	%d0,t_enter
1:	bsr	rx_queue		| what the timer took: older than the card's
	tas	card_busy		| the timer has the card: the queue alone
	bne	rx_after
	bsr	card_regs
	bsr	cache_off
	move.l	HZ200,d_start
	tst.b	ovw_stop		| an overrun's stop under way
	bne.s	1f
	getr	R_ISR, %d0
	btst	#4,%d0			| overrun?
	beq.s	rx_next
	bsr	overrun
	bra.s	2f
1:	bsr	ovw_go
2:	tst.b	ovw_stop		| (raised: the card still stopped)
	bne.s	rx_done
rx_next:
	move.l	HZ200,%d0
	sub.l	d_start,%d0
	cmp.l	#RECV_TICKS,%d0
	bcc.s	rx_done
	move.w	#1,drain_left
	bsr	drain
	tst.w	drain_left		| one taken: on
	bne.s	rx_done
	tst.b	raised			| (interrupts held off: one a call)
	beq.s	rx_next
rx_done:
	bsr	tallies
	tst.b	ovw_on
	beq.s	9f
	bsr	ovw_end
9:	getr	R_ISR, %d0		| the receive bits acknowledged
	and.b	#ISR_PRX+ISR_RXE,%d0
	beq.s	1f
	putd	R_ISR, %d0
1:	bsr	cache_on
	sf	card_busy
	bsr	rx_queue
rx_after:
	tst.b	raised
	beq.s	1f
	move.l	t_raised,%d0
	moveq	#2,%d3
	bsr	held_note
1:	tst.b	cpu_fast
	beq.s	rx_quit
	bsr	now
	sub.l	t_enter,%d0
	add.l	%d0,at_rx_time
rx_quit:
	movem.l	(%sp)+,%d2-%d7/%a2-%a6
	rts

| the queue's records to STinG: IP datagrams onto the port's receive queue,
| ARP to its table
rx_queue:
	moveq	#0,%d0
	move.w	q_get,%d0
	cmp.w	q_put,%d0
	beq.s	9f
	lea	rxq,%a5
	add.l	%d0,%a5
	move.w	(%a5)+,%d6		| d6 the bytes after the Ethernet header
	bne.s	1f
	clr.w	q_get			| the mark: on at the start
	bra.s	rx_queue
1:	move.w	(%a5)+,%d1		| the type
	move.w	%d6,%d2
	addq.w	#1+4,%d2
	and.w	#0xfffe,%d2
	add.w	%d2,%d0
	move.w	%d0,rq_after
	cmp.w	#0x0800,%d1
	bne.s	2f
	bsr	rx_ip
	bra.s	3f
2:	bsr	rx_arp
3:	move.w	rq_after,q_get
	bra.s	rx_queue
9:	rts

| an overrun: the DP8390's way out (National's datasheet and AN-874): stop,
| RBCR cleared, 2 ms, loopback, start; then the ring is read as always
| (rx_next) and ovw_end clears OVW, leaves loopback and sends again a frame
| the stop cut off: on a 68020 or better once the first frame is out of the
| ring, on a 68000 once it is empty (or at the poll's end). Nothing that
| was in the ring is thrown away.
overrun:
	addq.w	#1,st_rx_over_errors
	addq.l	#1,at_lost
	getr	R_CR, %d0		| was a frame going out?
	move.b	%d0,ovw_cr
	putc	R_CR, CR_NODMA+CR_STOP
	bsr	fine
	move.l	%d0,ovw_t0
	st	ovw_stop
| the stop's 2 ms (a whole transmit's time and more: National's later
| datasheets call RST no sure sign), waited for here; with interrupts held
| off (raised, 01.06) not waited for: a later poll goes on once they are up
ovw_go:
	tst.b	raised
	bne.s	2f
1:	bsr	fine
	sub.l	ovw_t0,%d0
	cmp.l	#77,%d0
	bcs.s	1b
	bra.s	3f
2:	bsr	fine
	sub.l	ovw_t0,%d0
	cmp.l	#77,%d0
	bcs.s	9f
3:	putc	R_RBCR0, 0
	putc	R_RBCR1, 0
	sf	ovw_resend
	btst	#2,ovw_cr
	beq.s	4f
	getr	R_ISR, %d0
	and.b	#ISR_PTX+ISR_TXE,%d0
	seq	ovw_resend		| it was, and didn't finish: again after
4:	putc	R_TCR, 0x02
	putc	R_CR, CR_NODMA+CR_START
	sf	ovw_stop
	st	ovw_on
9:	rts

| the overrun's end, once the ring is read (or the poll's time is up: the
| frames still in it are the next poll's, now that OVW is cleared)
ovw_end:
	putc	R_ISR, ISR_OVW
	putc	R_TCR, 0x00
	sf	ovw_on
	tst.b	ovw_resend
	beq.s	1f
	sf	ovw_resend
	putc	R_CR, CR_NODMA+CR_TXP+CR_START
1:	rts

| an IP datagram, d6 bytes of it in the queue at a5: into an IP_DGRAM on
| the port's receive queue (ENEC's checks)
rx_ip:
	cmp.w	#20,%d6
	bcs	ri_quit
	pea	G_SIZE
	bsr	krmalloc
	tst.l	%d0
	beq	ri_nomem
	move.l	%d0,%a6			| a6 the datagram
	move.l	%d0,%a0
	move.l	(%a5)+,(%a0)+		| the header, 20 bytes
	move.l	(%a5)+,(%a0)+
	move.l	(%a5)+,(%a0)+
	move.l	(%a5)+,(%a0)+
	move.l	(%a5)+,(%a0)+
	clr.l	G_OPTIONS(%a6)
	clr.l	G_DATA(%a6)
	clr.l	G_NEXT(%a6)
	sf	ri_short
	move.w	G_LENGTH(%a6),%d0
	cmp.w	%d6,%d0
	bhi	ri_free			| longer than the frame
	moveq	#0,%d3
	move.b	G_VHL(%a6),%d3
	and.w	#15,%d3
	lsl.w	#2,%d3			| d3 the header's length
	cmp.w	#20,%d3
	bcs	ri_free
	cmp.w	%d0,%d3
	bhi	ri_free
	move.w	%d3,%d1
	sub.w	#20,%d1
	move.w	%d1,G_OPTLEN(%a6)
	beq.s	2f
	ext.l	%d1
	move.l	%d1,-(%sp)
	bsr	krmalloc
	tst.l	%d0
	seq	ri_short
	beq	ri_free
	move.l	%d0,G_OPTIONS(%a6)
	move.l	%d0,%a0
	move.w	G_OPTLEN(%a6),%d1
	lsr.w	#2,%d1
	subq.w	#1,%d1
1:	move.l	(%a5)+,(%a0)+
	dbra	%d1,1b
2:	move.w	G_LENGTH(%a6),%d3
	moveq	#0,%d0
	move.b	G_VHL(%a6),%d0
	and.w	#15,%d0
	lsl.w	#2,%d0
	sub.w	%d0,%d3			| d3 the data's length
	move.w	%d3,G_DATALEN(%a6)
	moveq	#0,%d0
	move.w	%d3,%d0
	addq.w	#1,%d0
	and.w	#0xfffe,%d0
	bne.s	3f
	moveq	#2,%d0
3:	move.l	%d0,-(%sp)
	bsr	krmalloc
	tst.l	%d0
	seq	ri_short
	beq	ri_free
	move.l	%d0,G_DATA(%a6)
	move.l	%d0,%a0
	bsr	mem_in			| d3 bytes to a0
	move.l	a6_port,%a1
	move.l	%a1,G_RECVD(%a6)
	lea	P_RECEIVE(%a1),%a0	| on the end of the receive queue
4:	move.l	(%a0),%d0
	beq.s	5f
	move.l	%d0,%a0
	lea	G_NEXT(%a0),%a0
	bra.s	4b
5:	move.l	%a6,(%a0)
	moveq	#0,%d0
	move.w	G_LENGTH(%a6),%d0
	add.l	%d0,P_RCVDATA(%a1)
ri_quit:
	lea	my_port,%a6
	rts
ri_free:
	move.l	%a6,%a0			| what was taken given back
	move.l	G_OPTIONS(%a0),%d0
	beq.s	1f
	move.l	%d0,-(%sp)
	bsr	krfree
1:	move.l	G_DATA(%a6),%d0
	beq.s	2f
	move.l	%d0,-(%sp)
	bsr	krfree
2:	move.l	%a6,-(%sp)
	bsr	krfree
	tst.b	ri_short		| no memory for its parts: a drop, not a length
	bne.s	ri_nomem
	addq.w	#1,st_rx_length_errors
ri_nomem:
	lea	my_port,%a6
	addq.w	#1,P_DROPPED(%a6)
	addq.w	#1,st_rx_dropped
	rts

a6_port:
	.long	my_port

| KRmalloc(the long on the stack): d0; the argument taken off
krmalloc:
	move.l	tpl,%a0
	move.l	T_KRMALLOC(%a0),%a0
	move.l	4(%sp),-(%sp)
	jsr	(%a0)
	addq.l	#4,%sp
	move.l	(%sp)+,%a0
	addq.l	#4,%sp
	jmp	(%a0)
krfree:
	move.l	tpl,%a0
	move.l	T_KRFREE(%a0),%a0
	move.l	4(%sp),-(%sp)
	jsr	(%a0)
	addq.l	#4,%sp
	move.l	(%sp)+,%a0
	addq.l	#4,%sp
	jmp	(%a0)

| d3 bytes from the card's data port to a0 (even): sixteen at a time
card_in:
	move.w	%d3,%d1
	lsr.w	#4,%d1
	bra.s	2f
1:	movep.l	0(%a2),%d0
	move.l	%d0,(%a0)+
	movep.l	0(%a2),%d0
	move.l	%d0,(%a0)+
	movep.l	0(%a2),%d0
	move.l	%d0,(%a0)+
	movep.l	0(%a2),%d0
	move.l	%d0,(%a0)+
2:	dbra	%d1,1b
	move.w	%d3,%d1
	and.w	#15,%d1
	bra.s	4f
3:	move.b	(%a2),(%a0)+
4:	dbra	%d1,3b
	rts

| d3 bytes from a5 (even) to a0 (even): sixteen at a time
mem_in:
	move.w	%d3,%d1
	lsr.w	#4,%d1
	bra.s	2f
1:	move.l	(%a5)+,(%a0)+
	move.l	(%a5)+,(%a0)+
	move.l	(%a5)+,(%a0)+
	move.l	(%a5)+,(%a0)+
2:	dbra	%d1,1b
	move.w	%d3,%d1
	and.w	#15,%d1
	bra.s	4f
3:	move.b	(%a5)+,(%a0)+
4:	dbra	%d1,3b
	rts

| an ARP frame (a5, d6 bytes): the 28 bytes taken, then ENEC's rules
rx_arp:
	cmp.w	#28,%d6
	bcs	ra_quit
	lea	arp_in,%a0
	moveq	#28,%d3
	bsr	mem_in
	lea	arp_in,%a0
	cmp.l	#0x00010800,(%a0)	| Ethernet, IP
	bne	ra_quit
	cmp.w	#0x0604,4(%a0)
	bne	ra_quit
	moveq	#28,%d0
	add.l	%d0,my_port+P_RCVDATA
	move.l	14(%a0),%d0		| the sender's IP
	bsr	arp_find
	move.l	%a1,%d2			| was it there?
	beq.s	1f
	lea	arp_in+8,%a0		| its address brought up to date
	move.l	(%a0)+,4(%a1)
	move.w	(%a0)+,8(%a1)
1:	lea	arp_in,%a0
	move.l	24(%a0),%d0		| for us?
	cmp.l	my_port+P_IP,%d0
	bne.s	ra_quit
	tst.l	%d2
	bne.s	2f
	move.l	14(%a0),%d0
	lea	8(%a0),%a1
	bsr	arp_enter
2:	lea	arp_in,%a0
	cmp.w	#2,6(%a0)		| an answer: we are done waiting
	bne.s	3f
	clr.w	wait_arp
	bra.s	ra_quit
3:	cmp.w	#1,6(%a0)		| a question: answer it at the send
	bne.s	ra_quit
	lea	arp_out,%a1
	move.l	8(%a0),(%a1)		| to the asker
	move.w	12(%a0),4(%a1)
	move.w	#2,20(%a1)		| an answer
	move.l	my_port+P_IP,28(%a1)
	move.l	8(%a0),32(%a1)
	move.w	12(%a0),36(%a1)
	move.l	14(%a0),38(%a1)
	st	arp_due
ra_quit:
	rts

| ---- receive on a 68000: as 01.01, straight from the card ------------------
| An 8 MHz 68000 has no time to spare: the queue's extra copy and the timer's
| work cost it more than the frames they save (on an emulated ST, TCP in 72
| -> 66 KB/s and UDP in without loss 200 -> 149 KB/s), so there the poll
| empties the card into STinG's datagrams itself, as aeranec-2 did, and the
| timer's hook isn't put in.
my_receive68:
	movem.l	%d2-%d7/%a2-%a6,-(%sp)
	lea	my_port,%a6
	cmp.l	48(%sp),%a6
	bne	rx_quit68
	tst.w	P_ACTIVE(%a6)
	beq	rx_quit68
	tst.b	card_up
	beq	rx_quit68
	addq.l	#1,at_rx_calls
	move.w	%sr,%d0			| STinG's IPL ('AH'): 5 or more, interrupts
	lea	ah_ipl_rx,%a0		| held off: one frame a call, no waiting
	bsr	ipl_note
	sf	raised
	move.w	%sr,%d0
	and.w	#0x0700,%d0
	cmp.w	#0x0500,%d0
	bcs.s	2f
	st	raised
	bsr	fine
	move.l	%d0,t_raised
2:
	tst.b	cpu_fast		| the times (NETTEST's 'AT') on a 68020 or
	beq.s	1f			| better: on an ST the poll's time is the
	bsr	now			| program's, every bit of it
	move.l	%d0,t_enter
1:
	bsr	card_regs
	bsr	cache_off
	move.l	HZ200,d_start
	clr.w	dr_taken
	tst.b	ovw_stop		| an overrun's stop under way
	bne.s	1f
	getr	R_ISR, %d0
	btst	#4,%d0			| overrun?
	beq.s	rx_next68
	bsr	overrun
	bra.s	2f
1:	bsr	ovw_go
2:	tst.b	ovw_stop		| (raised: the card still stopped)
	bne	rx_done68
rx_next68:
	tst.b	raised			| (interrupts held off: one a call)
	beq.s	1f
	tst.w	dr_taken
	bne	rx_done68
1:
	move.l	HZ200,%d0
	sub.l	d_start,%d0
	cmp.l	#RECV_TICKS,%d0
	bcc	rx_done68
	putc	R_CR, CR_NODMA+CR_PAGE1+CR_START
	getr	R_CURR, %d0
	putc	R_CR, CR_NODMA+CR_START
	cmp.b	next_pkt,%d0
	beq	rx_done68
	| the 8390's header: status, next page, count (with the CRC)
	putc	R_RBCR0, 4
	putc	R_RBCR1, 0
	putc	R_RSAR0, 0
	move.b	next_pkt,%d1
	putd	R_RSAR1, %d1
	putc	R_CR, CR_RREAD+CR_START
	movep.l	0(%a2),%d4		| status.next.countlo.counthi
	move.w	%d4,%d5
	rol.w	#8,%d5			| d5 = the count
	swap	%d4			| d4.b = next, d4 hi = status
	putc	R_CR, CR_NODMA+CR_START
	putc	R_ISR, ISR_RDC
	move.w	%d4,%d0			| the status: received whole, nothing else
	lsr.w	#8,%d0			| (a multicast and the deferral aside)
	and.b	#0x5f,%d0
	cmp.b	#0x01,%d0
	bne	rx_bad68
	cmp.b	#RX_START,%d4
	bcs	rx_bad68
	cmp.b	rx_stop,%d4
	bcc	rx_bad68
	cmp.w	#64,%d5
	bcs	rx_bad68
	cmp.w	#1518,%d5
	bhi	rx_bad68
	| the frame, after the header: dest, source, type, then the rest
	move.w	%d5,%d6
	sub.w	#4+14,%d6		| d6 = the bytes after the Ethernet header
	move.w	%d5,%d1
	subq.w	#4,%d1			| (no CRC)
	putd	R_RBCR0, %d1
	lsr.w	#8,%d1
	putd	R_RBCR1, %d1
	putc	R_RSAR0, 4
	move.b	next_pkt,%d1
	putd	R_RSAR1, %d1
	putc	R_CR, CR_RREAD+CR_START
	movep.l	0(%a2),%d0		| the two addresses: not wanted
	movep.l	0(%a2),%d0
	movep.l	0(%a2),%d0
	movep.w	0(%a2),%d0		| the type
	cmp.w	#0x0800,%d0
	bne.s	1f
	bsr	rx_ip68
	bra.s	2f
1:	cmp.w	#0x0806,%d0
	bne.s	2f
	bsr	rx_arp68
2:	putc	R_CR, CR_NODMA+CR_START
	putc	R_ISR, ISR_RDC
	addq.w	#1,st_rx_packets
	addq.l	#1,at_frames_in
	addq.w	#1,dr_taken
	move.b	%d4,next_pkt		| the ring past it
	move.b	%d4,%d1
	subq.b	#1,%d1
	cmp.b	#RX_START,%d1
	bcc.s	3f
	move.b	rx_stop,%d1
	subq.b	#1,%d1
3:	putd	R_BNRY, %d1
	tst.b	ovw_on			| an overrun's recovery: on a 68020 or better
	beq	rx_next68			| one frame taken is enough (the datasheet's
	tst.b	cpu_fast		| step 6), and the card takes frames again
	beq	rx_next68			| while the rest are read; a 68000 reads the
	bsr	ovw_end			| ring empty first (it would only fill again)
	bra	rx_next68

rx_bad68:					| the ring's pointers lost: start it again
	addq.w	#1,st_rx_errors
	addq.w	#1,st_rx_frame_errors
	putc	R_CR, CR_NODMA+CR_PAGE1+CR_START
	getr	R_CURR, %d1
	putc	R_CR, CR_NODMA+CR_START
	move.b	%d1,next_pkt
	subq.b	#1,%d1
	cmp.b	#RX_START,%d1
	bcc.s	1f
	move.b	rx_stop,%d1
	subq.b	#1,%d1
1:	putd	R_BNRY, %d1
rx_done68:
	bsr	tallies
	tst.b	ovw_on
	beq.s	9f
	bsr	ovw_end
9:	getr	R_ISR, %d0		| the receive bits acknowledged
	and.b	#ISR_PRX+ISR_RXE,%d0
	beq.s	1f
	putd	R_ISR, %d0
1:	bsr	cache_on
	tst.b	raised
	beq.s	1f
	move.l	t_raised,%d0
	moveq	#2,%d3
	bsr	held_note
1:	tst.b	cpu_fast
	beq.s	rx_quit68
	bsr	now
	sub.l	t_enter,%d0
	add.l	%d0,at_rx_time
rx_quit68:
	movem.l	(%sp)+,%d2-%d7/%a2-%a6
	rts

rx_ip68:
	cmp.w	#20,%d6
	bcs	ri_quit68
	pea	G_SIZE
	bsr	krmalloc
	tst.l	%d0
	beq	ri_nomem68
	move.l	%d0,%a6			| a6 the datagram
	move.l	%d0,%a0
	movep.l	0(%a2),%d0		| the header, 20 bytes
	move.l	%d0,(%a0)+
	movep.l	0(%a2),%d0
	move.l	%d0,(%a0)+
	movep.l	0(%a2),%d0
	move.l	%d0,(%a0)+
	movep.l	0(%a2),%d0
	move.l	%d0,(%a0)+
	movep.l	0(%a2),%d0
	move.l	%d0,(%a0)+
	clr.l	G_OPTIONS(%a6)
	clr.l	G_DATA(%a6)
	clr.l	G_NEXT(%a6)
	sf	ri_short
	move.w	G_LENGTH(%a6),%d0
	cmp.w	%d6,%d0
	bhi	ri_free68			| longer than the frame
	moveq	#0,%d3
	move.b	G_VHL(%a6),%d3
	and.w	#15,%d3
	lsl.w	#2,%d3			| d3 the header's length
	cmp.w	#20,%d3
	bcs	ri_free68
	cmp.w	%d0,%d3
	bhi	ri_free68
	move.w	%d3,%d1
	sub.w	#20,%d1
	move.w	%d1,G_OPTLEN(%a6)
	beq.s	2f
	ext.l	%d1
	move.l	%d1,-(%sp)
	bsr	krmalloc
	tst.l	%d0
	seq	ri_short
	beq	ri_free68
	move.l	%d0,G_OPTIONS(%a6)
	move.l	%d0,%a0
	move.w	G_OPTLEN(%a6),%d1
	lsr.w	#2,%d1
	subq.w	#1,%d1
1:	movep.l	0(%a2),%d0
	move.l	%d0,(%a0)+
	dbra	%d1,1b
2:	move.w	G_LENGTH(%a6),%d3
	moveq	#0,%d0
	move.b	G_VHL(%a6),%d0
	and.w	#15,%d0
	lsl.w	#2,%d0
	sub.w	%d0,%d3			| d3 the data's length
	move.w	%d3,G_DATALEN(%a6)
	moveq	#0,%d0
	move.w	%d3,%d0
	addq.w	#1,%d0
	and.w	#0xfffe,%d0
	bne.s	3f
	moveq	#2,%d0
3:	move.l	%d0,-(%sp)
	bsr	krmalloc
	tst.l	%d0
	seq	ri_short
	beq	ri_free68
	move.l	%d0,G_DATA(%a6)
	move.l	%d0,%a0
	bsr	card_in			| d3 bytes to a0
	move.l	a6_port,%a1
	move.l	%a1,G_RECVD(%a6)
	lea	P_RECEIVE(%a1),%a0	| on the end of the receive queue
4:	move.l	(%a0),%d0
	beq.s	5f
	move.l	%d0,%a0
	lea	G_NEXT(%a0),%a0
	bra.s	4b
5:	move.l	%a6,(%a0)
	moveq	#0,%d0
	move.w	G_LENGTH(%a6),%d0
	add.l	%d0,P_RCVDATA(%a1)
ri_quit68:
	lea	my_port,%a6
	rts
ri_free68:
	move.l	%a6,%a0			| what was taken given back
	move.l	G_OPTIONS(%a0),%d0
	beq.s	1f
	move.l	%d0,-(%sp)
	bsr	krfree
1:	move.l	G_DATA(%a6),%d0
	beq.s	2f
	move.l	%d0,-(%sp)
	bsr	krfree
2:	move.l	%a6,-(%sp)
	bsr	krfree
	tst.b	ri_short		| no memory for its parts: a drop, not a length
	bne.s	ri_nomem68
	addq.w	#1,st_rx_length_errors
ri_nomem68:
	lea	my_port,%a6
	addq.w	#1,P_DROPPED(%a6)
	addq.w	#1,st_rx_dropped
	rts

| an ARP frame: the 28 bytes read, then ENEC's rules
rx_arp68:
	cmp.w	#28,%d6
	bcs	ra_quit68
	lea	arp_in,%a0
	moveq	#28,%d3
	bsr	card_in
	lea	arp_in,%a0
	cmp.l	#0x00010800,(%a0)	| Ethernet, IP
	bne	ra_quit68
	cmp.w	#0x0604,4(%a0)
	bne	ra_quit68
	moveq	#28,%d0
	add.l	%d0,my_port+P_RCVDATA
	move.l	14(%a0),%d0		| the sender's IP
	bsr	arp_find
	move.l	%a1,%d2			| was it there?
	beq.s	1f
	lea	arp_in+8,%a0		| its address brought up to date
	move.l	(%a0)+,4(%a1)
	move.w	(%a0)+,8(%a1)
1:	lea	arp_in,%a0
	move.l	24(%a0),%d0		| for us?
	cmp.l	my_port+P_IP,%d0
	bne.s	ra_quit68
	tst.l	%d2
	bne.s	2f
	move.l	14(%a0),%d0
	lea	8(%a0),%a1
	bsr	arp_enter
2:	lea	arp_in,%a0
	cmp.w	#2,6(%a0)		| an answer: we are done waiting
	bne.s	3f
	clr.w	wait_arp
	bra.s	ra_quit68
3:	cmp.w	#1,6(%a0)		| a question: answer it at the send
	bne.s	ra_quit68
	lea	arp_out,%a1
	move.l	8(%a0),(%a1)		| to the asker
	move.w	12(%a0),4(%a1)
	move.w	#2,20(%a1)		| an answer
	move.l	my_port+P_IP,28(%a1)
	move.l	8(%a0),32(%a1)
	move.w	12(%a0),36(%a1)
	move.l	14(%a0),38(%a1)
	st	arp_due
ra_quit68:
	rts


| ---- the ARP cache: ENEC's table (count, filler, recent, 32 entries) ------
ARP_NUM = 32
A_IP	= 0
A_MAC	= 4
A_USED	= 10
A_SIZE	= 12

arp_init:
	lea	arp_tab,%a0
	move.w	#ARP_NUM*A_SIZE/2-1,%d0
1:	clr.w	(%a0)+
	dbra	%d0,1b
	move.l	#arp_tab,arp_recent
	lea	my_mac,%a0		| our address in the frames we make
	lea	arp_out,%a1
	move.l	(%a0),6(%a1)
	move.w	4(%a0),10(%a1)
	move.l	(%a0),22(%a1)
	move.w	4(%a0),26(%a1)
	lea	eth_hdr,%a1
	move.l	(%a0),6(%a1)
	move.w	4(%a0),10(%a1)
	rts

| d0 an IP: a1 its entry, or 0
arp_find:
	lea	arp_tab,%a1
	moveq	#ARP_NUM-1,%d1
1:	tst.w	A_USED(%a1)
	beq.s	2f
	cmp.l	A_IP(%a1),%d0
	beq.s	3f
2:	lea	A_SIZE(%a1),%a1
	dbra	%d1,1b
	sub.l	%a1,%a1
3:	rts

| d0 an IP, a1 its 6-byte address: into the next entry round the table
arp_enter:
	move.l	arp_recent,%a0
	move.l	%d0,A_IP(%a0)
	move.l	(%a1)+,A_MAC(%a0)
	move.w	(%a1)+,A_MAC+4(%a0)
	move.w	#1,A_USED(%a0)
	lea	A_SIZE(%a0),%a0
	cmp.l	#arp_tab+ARP_NUM*A_SIZE,%a0
	bcs.s	1f
	lea	arp_tab,%a0
1:	move.l	%a0,arp_recent
	rts

| ---- send(PORT *port): every datagram queued, within SEND_TICKS -----------
my_send:
	movem.l	%d2-%d7/%a2-%a6,-(%sp)
	lea	my_port,%a6
	cmp.l	48(%sp),%a6
	bne	tx_quit
	tst.b	card_up
	beq	tx_quit
	addq.l	#1,at_tx_calls
	tst.b	arp_due			| nothing to send: back at once (on an ST
	bne.s	1f			| the poll's every cycle is the program's,
	tst.l	P_SEND(%a6)		| whose answer may make this very poll)
	beq	tx_quit
1:	tst.b	ovw_stop		| an overrun's stop: the card's back at a
	bne	tx_quit			| later poll
	tas	card_busy		| the timer has the card: the next poll
	bne	tx_quit
	move.w	%sr,%d0			| STinG's IPL ('AH'): 5 or more, interrupts
	lea	ah_ipl_tx,%a0		| held off: one frame a call, no waiting
	bsr	ipl_note
	sf	raised
	move.w	%sr,%d0
	and.w	#0x0700,%d0
	cmp.w	#0x0500,%d0
	bcs.s	2f
	st	raised
	bsr	fine
	move.l	%d0,t_raised
2:
	tst.b	cpu_fast
	beq.s	2f
	bsr	now
	move.l	%d0,t_enter
2:	bsr	card_regs
	bsr	cache_off
	move.l	HZ200,d_start
	clr.w	sent_now
	tst.b	arp_due			| an ARP answer first
	beq.s	tx_next
	tst.b	raised			| (interrupts held off: only with the
	beq.s	3f			| transmitter free, no waiting for it)
	bsr	tx_check
	bne.s	tx_next
3:	lea	arp_out,%a0
	bsr	tx_arp
	sf	arp_due
	addq.w	#1,sent_now
tx_next:
	tst.b	cpu_fast		| frames come in while STinG sends (its ACKs,
	beq.s	0f			| a window's updates): the card emptied into
	move.w	#TC_FAST,drain_left	| the queue between them, as the timer would,
	tst.b	raised			| whose ticks miss while the lock is ours
	beq.s	4f			| (with interrupts held off, one)
	move.w	#1,drain_left
4:	bsr	drain
0:	tst.b	raised			| interrupts held off: one frame a call,
	beq.s	5f			| and only with the transmitter free
	tst.w	sent_now
	bne	tx_done
	bsr	tx_check
	bne	tx_done
5:	tst.w	P_ACTIVE(%a6)
	beq	tx_done
	move.l	P_SEND(%a6),%d0
	beq	tx_done
	move.l	HZ200,%d1
	sub.l	d_start,%d1
	cmp.l	#SEND_TICKS,%d1
	bcc	tx_done
	move.l	%d0,%a5			| (a5 again below)
	move.l	%d0,-(%sp)		| check_dgram_ttl: too old is thrown away
	move.l	stx,%a0
	move.l	X_CHECK_TTL(%a0),%a0
	move.l	G_NEXT(%a5),%d3
	jsr	(%a0)
	addq.l	#4,%sp
	lea	RD,%a5
	tst.w	%d0
	beq.s	1f
	move.l	%d3,P_SEND(%a6)
	bra	tx_next
1:	move.l	P_SEND(%a6),%a3		| a3 the datagram (the data port's a3 back later)
	move.l	P_MASK(%a6),%d1
	move.l	P_IP(%a6),%d2
	and.l	%d1,%d2			| our network
	move.l	G_DEST(%a3),%d4
	move.l	%d4,%d0
	and.l	%d1,%d0
	cmp.l	%d2,%d0
	beq.s	3f			| on it: straight there
	move.l	G_GATEWAY(%a3),%d4
	move.l	%d4,%d0
	and.l	%d1,%d0
	cmp.l	%d2,%d0
	beq.s	3f			| else through the gateway
	move.l	G_NEXT(%a3),P_SEND(%a6)	| else nowhere
	move.l	%a3,%a0
	bsr	discard
	addq.w	#1,P_DROPPED(%a6)
	addq.w	#1,st_tx_dropped
	bra	tx_next
3:	lea	eth_hdr,%a0
	move.l	G_DEST(%a3),%d0		| a broadcast?
	not.l	%d1
	and.l	%d1,%d0
	cmp.l	%d1,%d0
	bne.s	4f
	moveq	#-1,%d0
	move.l	%d0,(%a0)
	move.w	%d0,4(%a0)
	bra.s	6f
4:	move.l	%d4,%d0
	bsr	arp_find
	move.l	%a1,%d0
	beq.s	5f
	move.l	A_MAC(%a1),(%a0)
	move.w	A_MAC+4(%a1),4(%a0)
	bra.s	6f
5:	tst.w	wait_arp		| not known: ask (once in 200 polls)
	beq.s	51f
	subq.w	#1,wait_arp
	bra	tx_done
51:	lea	arp_out,%a0
	moveq	#-1,%d0
	move.l	%d0,(%a0)
	move.w	%d0,4(%a0)
	move.w	#1,20(%a0)
	move.l	P_IP(%a6),28(%a0)
	clr.l	32(%a0)
	clr.w	36(%a0)
	move.l	%d4,38(%a0)
	bsr	tx_arp
	moveq	#60,%d0
	add.l	%d0,P_SDDATA(%a6)
	move.w	#200,wait_arp
	bra	tx_done
6:	bsr	tx_ip			| a3 the datagram
	move.l	G_NEXT(%a3),P_SEND(%a6)
	move.l	%a3,%a0
	bsr	discard
	addq.w	#1,sent_now
	bra	tx_next
tx_done:
	move.w	sent_now,%d0
	cmp.w	at_most+2,%d0
	bls.s	1f
	move.w	%d0,at_most+2
1:	bsr	cache_on
	sf	card_busy
	tst.b	raised
	beq.s	2f
	move.l	t_raised,%d0
	moveq	#3,%d3
	bsr	held_note
2:
	tst.b	cpu_fast
	beq.s	tx_quit
	bsr	now
	sub.l	t_enter,%d0
	add.l	%d0,at_tx_time
tx_quit:
	movem.l	(%sp)+,%d2-%d7/%a2-%a6
	rts

| (supervisor, the card stopped, page 0, its registers in a2-a5) the duplex,
| looked at, not set (01.05). The RTL8019AS's datasheet (Realtek LS003.8,
| 2000-08-20: 5.1.1's page 3 table, 5.1.2.2's CONFIG3, 6.1's initial values,
| 6.3's 9346 contents) has CONFIG3 read only but for SLEEP and PWRDN (bits
| 2-1, writable with 9346CR's EEM bits at 11); FUDUP (bit 6) comes from
| the 93C46 EEPROM's CONFIG3 byte (byte 2) at power-up or an auto-load, in
| jumper mode too. 01.04 wrote it and a real card kept $50: the datasheet's
| answer (NECDUPLX.TTP changes the EEPROM's byte, where that is wanted).
| What the card has is kept in ap_block for 'AP' (NETTEST 6 prints it):
| CR, 9346CR, CONFIG0-4, page 0's registers at the same offsets, a test
| that page 3's writes reach the chip (CONFIG2's BSELB, writable at EEM 11,
| turned over and back: the card has no boot ROM on the cartridge port),
| the 8019's ID bytes and the EEPROM's first five words, read (EEM 10)
duplex_set:
	lea	ap_block,%a0
	move.b	#1,AP_VER(%a0)
	moveq	#0,%d0
	getr	R_CR, %d0
	move.b	%d0,AP_CR0(%a0)
	getr	0x0a, %d0		| 8019ID0, 'P'
	move.b	%d0,AP_ID0(%a0)
	getr	0x0b, %d0		| 8019ID1, 'p'
	move.b	%d0,AP_ID1(%a0)
	getr	0x01, %d0		| page 0 at page 3's offsets, to set beside
	move.b	%d0,AP_P0(%a0)		| them: CLDA0, BNRY, NCR, FIFO (a page
	getr	0x03, %d0		| select that didn't take would read these
	move.b	%d0,AP_P0+1(%a0)	| for 9346CR, CONFIG0, CONFIG2, CONFIG3)
	getr	0x05, %d0
	move.b	%d0,AP_P0+2(%a0)
	getr	0x06, %d0
	move.b	%d0,AP_P0+3(%a0)
	putc	R_CR, CR_NODMA+CR_STOP+0xc0	| page 3
	getr	R_CR, %d0
	move.b	%d0,AP_CR3(%a0)
	getr	0x01, %d0		| 9346CR
	move.b	%d0,AP_E0(%a0)
	getr	0x03, %d0		| CONFIG0
	move.b	%d0,AP_CFG(%a0)
	getr	0x04, %d0		| CONFIG1
	move.b	%d0,AP_CFG+1(%a0)
	getr	0x05, %d0		| CONFIG2
	move.b	%d0,AP_CFG+2(%a0)
	getr	0x06, %d0		| CONFIG3
	move.b	%d0,AP_CFG+3(%a0)
	move.b	%d0,ad_found
	getr	0x0d, %d0		| CONFIG4
	move.b	%d0,AP_CFG+4(%a0)
	putc	0x01, 0xc0		| 9346CR: EEM 11, CONFIG1-3 writable
	getr	0x01, %d0
	move.b	%d0,AP_EC0(%a0)
	move.b	AP_CFG+2(%a0),%d1	| CONFIG2: PL1-0 as they are, BSELB
	and.b	#0xe0,%d1		| turned over, read, and put back
	eor.b	#0x20,%d1
	putd	0x05, %d1
	getr	0x05, %d0
	move.b	%d0,AP_C2T(%a0)
	eor.b	#0x20,%d1
	putd	0x05, %d1
	getr	0x05, %d0
	move.b	%d0,AP_C2R(%a0)
	getr	0x06, %d0		| CONFIG3 at EEM 11 (not written: FUDUP
	move.b	%d0,AP_C3W(%a0)		| can't be)
	putc	0x01, 0x00		| 9346CR: EEM 00
	getr	0x01, %d0
	move.b	%d0,AP_E00(%a0)
	getr	0x06, %d0
	move.b	%d0,ad_now
	bsr	ee_read
	putc	R_CR, CR_NODMA+CR_STOP	| page 0
	rts

| (page 3, EEM 00, a0 ap_block) the 93C46's words 0-4 (CONFIG1-4, then the
| Ethernet address) read through 9346CR at EEM 10, "9346 programming", where
| bits 3-0 are the EECS, EESK, EEDI and EEDO pins. Each: CS up, READ (a start
| bit, 10) and six address bits clocked in on SK's rise, a 0 from the EEPROM
| (no EEPROM: the pin as it floats, kept in AP_DUMMY), 16 bits out, MSB
| first, then CS down. The 93C46 starts write-disabled and only EWEN (00 11)
| lets it write: never sent. d3-d6 changed
ee_read:
	putc	0x01, 0x80		| EEM 10, CS down
	getr	0x01, %d0
	move.b	%d0,AP_E80(%a0)
	clr.b	AP_DUMMY(%a0)
	lea	AP_EE(%a0),%a1
	moveq	#0,%d3			| the word
1:	putc	0x01, 0x88		| CS up
	move.w	#0x180,%d4		| 1 10 aaaaaa
	or.w	%d3,%d4
	moveq	#8,%d5
2:	btst	%d5,%d4
	beq.s	3f
	putc	0x01, 0x8a		| DI 1
	putc	0x01, 0x8e		| SK up
	putc	0x01, 0x8a
	bra.s	4f
3:	putc	0x01, 0x88		| DI 0
	putc	0x01, 0x8c
	putc	0x01, 0x88
4:	dbra	%d5,2b
	getr	0x01, %d0		| the dummy 0 (time for DO: twice)
	getr	0x01, %d0
	and.b	#1,%d0
	or.b	%d0,AP_DUMMY(%a0)
	moveq	#0,%d6
	moveq	#15,%d5
5:	putc	0x01, 0x8c		| SK up: the next bit on DO
	getr	0x01, %d0
	getr	0x01, %d0
	putc	0x01, 0x88
	lsr.b	#1,%d0			| DO into X
	addx.w	%d6,%d6
	dbra	%d5,5b
	move.b	%d6,1(%a1)		| (a1 may be odd: by bytes)
	lsr.w	#8,%d6
	move.b	%d6,(%a1)
	addq.l	#2,%a1
	putc	0x01, 0x80		| CS down
	addq.w	#1,%d3
	cmp.w	#5,%d3
	blo.s	1b
	putc	0x01, 0x00		| EEM 00
	rts

| the card's own tallies (page 0, cleared when read): frames it threw away
| with a bad CRC or alignment, and missed for want of room ('AC', 01.03)
tallies:
	moveq	#0,%d0
	getr	0x0d, %d0		| CNTR0: frame alignment
	add.l	%d0,ac_align
	getr	0x0e, %d0		| CNTR1: CRC
	add.l	%d0,ac_crc
	getr	0x0f, %d0		| CNTR2: missed
	add.l	%d0,ac_missed
	rts

| (supervisor, the card stopped, in loopback and monitor, its registers in
| a2-a5) how much memory the card has. A NetUSBee or EtherNEC in 8-bit mode
| answers at $40-$5F (8 KB: a ring of four full frames); a card with 16 KB
| holds its own bytes at $60-$7F too, while $40-$5F keep theirs (not the
| same memory seen twice), and its ring then reaches $80: nine frames
ring_probe:
	move.b	#RX_STOP,rx_stop
	moveq	#0x40,%d2
	bsr	pg_write
	moveq	#0x5f,%d2
	bsr	pg_write
	moveq	#0x60,%d2
	bsr	pg_write
	moveq	#0x7f,%d2
	bsr	pg_write
	moveq	#0x40,%d2
	bsr	pg_check
	bne.s	9f
	moveq	#0x5f,%d2
	bsr	pg_check
	bne.s	9f
	moveq	#0x60,%d2
	bsr	pg_check
	bne.s	9f
	moveq	#0x7f,%d2
	bsr	pg_check
	bne.s	9f
	move.b	#0x80,rx_stop
9:	rts

| page d2's first 32 bytes: a pattern of its own (d2 * 3, then 7 more each)
pg_write:
	moveq	#32,%d5
	bsr	dma_out
	moveq	#31,%d6
	move.b	%d2,%d3
	add.b	%d2,%d3
	add.b	%d2,%d3
	lea	WR+R_DATA*512,%a3
1:	moveq	#0,%d1
	move.b	%d3,%d1
	add.w	%d1,%d1
	tst.b	(%a3,%d1.w)
	addq.b	#7,%d3
	dbra	%d6,1b
	move.w	#2000,%d1		| the last byte in
2:	getr	R_ISR, %d0
	btst	#6,%d0
	dbne	%d1,2b
	putc	R_ISR, ISR_RDC
	rts

| Z set if page d2 holds pg_write's pattern
pg_check:
	putc	R_RBCR0, 32
	putc	R_RBCR1, 0
	putc	R_RSAR0, 0
	putd	R_RSAR1, %d2
	putc	R_CR, CR_RREAD+CR_START
	moveq	#31,%d6
	move.b	%d2,%d3
	add.b	%d2,%d3
	add.b	%d2,%d3
	moveq	#0,%d4
1:	move.b	(%a2),%d0
	cmp.b	%d3,%d0
	beq.s	2f
	moveq	#1,%d4
2:	addq.b	#7,%d3
	dbra	%d6,1b
	putc	R_CR, CR_NODMA+CR_START
	putc	R_ISR, ISR_RDC
	tst.w	%d4
	rts

| the transmitter free (1.2 ms for the longest frame; longer in half
| duplex, deferring to the frames coming in and backing off after a
| collision). Called with interrupts let through: STinG's IPL 3
tx_wait:
	tst.b	tx_busy
	beq.s	2f
	move.w	#30000,%d1
1:	getr	R_CR, %d0
	btst	#2,%d0
	dbeq	%d1,1b
	sub.w	#30000,%d1
	neg.w	%d1
	ext.l	%d1
	add.l	%d1,at_tx_spins
	bra.s	tx_free

| Z set when the transmitter is free, without waiting (01.06: with
| interrupts held off); d0, d1 changed
tx_check:
	tst.b	tx_busy
	beq.s	1f
	getr	R_CR, %d0
	btst	#2,%d0
	bne.s	1f			| (Z clear: still sending)
	bsr.s	tx_free
	moveq	#0,%d0			| Z
1:	rts

| (the frame sent) its collisions counted, the transmitter free
tx_free:
	getr	R_TPSR, %d0		| TSR: the frame's collisions ('AC', 01.03)
	moveq	#0,%d1
	getr	0x05, %d1		| NCR: how many
	and.w	#15,%d1
	add.l	%d1,ac_coll
	btst	#3,%d0			| aborted, too many
	beq.s	3f
	addq.l	#1,ac_abort
3:	btst	#7,%d0			| out of the window: a duplex mismatch's mark
	beq.s	4f
	addq.l	#1,ac_owc
4:
	putc	R_ISR, ISR_PTX+ISR_TXE
	sf	tx_busy
2:	rts

| a remote write of d5 bytes at page d2: started
dma_out:
	putd	R_RBCR0, %d5
	move.w	%d5,%d1
	lsr.w	#8,%d1
	putd	R_RBCR1, %d1
	putc	R_RSAR0, 0
	putd	R_RSAR1, %d2
	putc	R_CR, CR_RWRITE+CR_START
	rts

| the remote write done, then the frame (d5 bytes, page d2) on the wire
dma_end_send:
	move.w	#2000,%d1		| the last byte in
1:	getr	R_ISR, %d0
	btst	#6,%d0
	dbne	%d1,1b
	bne.s	2f
	addq.l	#1,at_rdc_late
2:	putc	R_ISR, ISR_RDC
	bsr	tx_wait
	addq.l	#1,ap_sends		| RSR's DFR, the carrier, as the frame goes
	moveq	#0,%d0			| (01.05: a live bit, or one kept from the
	getr	R_RSR, %d0		| last frame in? NETTEST 6 shows which)
	tst.b	%d0
	bpl.s	3f
	addq.l	#1,ap_dfr
3:	putd	R_TPSR, %d2
	putd	R_TBCR0, %d5
	move.w	%d5,%d1
	lsr.w	#8,%d1
	putd	R_TBCR1, %d1
	putc	R_CR, CR_NODMA+CR_TXP+CR_START
	st	tx_busy
	move.b	%d2,tx_page
	addq.w	#1,st_tx_packets
	addq.l	#1,at_frames_out
	rts

| a 60-byte ARP frame (a0) through the small buffer
tx_arp:
	move.l	%a0,%a6
	bsr	small_free
	moveq	#TX_SMALL,%d2
	moveq	#60,%d5
	bsr	dma_out
	moveq	#59,%d6
	lea	WR+R_DATA*512,%a3
1:	moveq	#0,%d1
	move.b	(%a6)+,%d1
	add.w	%d1,%d1
	tst.b	(%a3,%d1.w)
	dbra	%d6,1b
	bsr	dma_end_send
	lea	my_port,%a6
	rts

| the small buffer not on the wire
small_free:
	tst.b	tx_busy
	beq.s	1f
	cmp.b	#TX_SMALL,tx_page
	bne.s	1f
	bsr	tx_wait
1:	rts

| the datagram a3 as a frame: eth_hdr, its header, options and data, to
| at least 60 bytes; small ones through the small buffer, the rest the big
tx_ip:
	moveq	#14+20,%d5
	add.w	G_OPTLEN(%a3),%d5
	move.w	%d5,%d6			| d6 the header part
	add.w	G_DATALEN(%a3),%d5
	moveq	#0,%d7
	cmp.w	#60,%d5
	bcc.s	1f
	moveq	#60,%d7
	sub.w	%d5,%d7			| d7 bytes of padding
	moveq	#60,%d5
1:	move.l	%d5,%d0
	ext.l	%d0
	add.l	%d0,P_SDDATA(%a6)
	cmp.w	#256,%d5
	bhi.s	2f
	bsr	small_free
	moveq	#TX_SMALL,%d2
	bra.s	3f
2:	tst.b	tx_busy			| the big buffer: not while it goes out
	beq.s	21f
	cmp.b	#TX_BIG,tx_page
	bne.s	21f
	bsr	tx_wait
21:	moveq	#TX_BIG,%d2
3:	move.w	%d7,-(%sp)
	bsr	dma_out
	move.l	%a3,-(%sp)
	lea	WR+R_DATA*512,%a3
	lea	eth_hdr,%a0
	moveq	#14,%d3
	bsr	card_out
	move.l	(%sp),%a0		| the IP header
	moveq	#20,%d3
	bsr	card_out
	move.l	(%sp),%a1
	move.w	G_OPTLEN(%a1),%d3
	beq.s	4f
	move.l	G_OPTIONS(%a1),%a0
	bsr	card_out
4:	move.l	(%sp),%a1
	move.w	G_DATALEN(%a1),%d3
	beq.s	5f
	move.l	G_DATA(%a1),%a0
	bsr	card_out
5:	move.l	(%sp)+,%a0		| (the datagram, for the caller)
	move.w	(%sp)+,%d7
	bra.s	7f
6:	tst.b	(%a3)			| the padding: zeros
7:	dbra	%d7,6b
	move.l	%a0,-(%sp)
	bsr	dma_end_send
	move.l	(%sp)+,%a3
	rts

| d3 bytes from a0 to the card's data port (a3): eight at a time
card_out:
	move.w	%d3,%d4
	lsr.w	#3,%d4
	bra.s	2f
1:	.rept	8
	moveq	#0,%d1
	move.b	(%a0)+,%d1
	add.w	%d1,%d1
	tst.b	(%a3,%d1.w)
	.endr
2:	dbra	%d4,1b
	and.w	#7,%d3
	bra.s	4f
3:	moveq	#0,%d1
	move.b	(%a0)+,%d1
	add.w	%d1,%d1
	tst.b	(%a3,%d1.w)
4:	dbra	%d3,3b
	rts

| ---- constants -------------------------------------------------------------
load_word:	.ascii	"STinG_Load"
stik_magic:	.asciz	"STiKmagic"
tpl_name:	.asciz	"TRANSPORT_TCPIP"
stx_name:	.asciz	"MODULE_LAYER"
msg_run:	.asciz	"AERANEC.STX: a STinG module, loaded by STinG.\r\n"
msg_card:	.asciz	"AERANEC.STX: no EtherNEC or NetUSBee answers on the cartridge port.\r\n"
msg_sting:	.asciz	"AERANEC.STX: STinG not found.\r\n"
s_name:		.asciz	"EtherNet"
s_version:	.asciz	"01.09"
dup_name:	.asciz	"AERANEC_DUPLEX"
s_author:	.asciz	"AERA | Erez Yaary"
s_none:		.asciz	"No selection"
s_ne2000:	.asciz	"NE2000"
	.even

	.data
	.even
my_port:
	.long	s_name			| name
	.word	3			| type L_SER_BUS
	.word	0			| active
	.long	0			| flags
	.long	0xffffffff		| ip_addr
	.long	0xffffffff		| sub_mask
	.word	1500, 1500		| mtu, max_mtu
	.long	0, 0, 0, 0		| stat_sd_data, send, stat_rcv_data, receive
	.word	0			| stat_dropped
	.long	0, 0			| driver, next
my_driver:
	.long	my_set_state, my_cntrl, my_send, my_receive
	.long	s_name, s_version
	.word	((2026-1980)<<9)|(12<<5)|7
	.long	s_author
	.long	0, 0			| next, basepage
supp_hw:
	.long	s_none, s_ne2000, 0
hw_type:
	.word	-1
eth_hdr:				| the Ethernet header of each IP frame
	.byte	0,0,0,0,0,0, 0,0,0,0,0,0, 0x08,0x00
arp_out:				| the ARP frame we send (60 bytes)
	.byte	0,0,0,0,0,0, 0,0,0,0,0,0, 0x08,0x06
	.word	1, 0x0800
	.byte	6, 4
	.word	1
	.byte	0,0,0,0,0,0
	.long	0
	.byte	0,0,0,0,0,0
	.long	0
	.space	18
| ENEC's ARP table ('EA' points here)
arp_n:		.word	ARP_NUM
		.word	0
arp_recent:	.long	0
arp_tab:	.space	ARP_NUM*A_SIZE

	.bss
	.even
basepage:	.space	4
sting_cookie:	.space	4
tpl:		.space	4
stx:		.space	4
chain_ports:	.space	4
chain_drivers:	.space	4
cacr_saved:	.space	4
old_buserr:	.space	4
probe_sp:	.space	4
d_start:	.space	4
t_enter:	.space	4
t_raised:	.space	4		| when a raised call began (fine's)
ovw_t0:		.space	4		| when the overrun's stop began (fine's)
my_mac:		.space	6
sent_now:	.space	2
wait_arp:	.space	2
arp_in:		.space	28
| ENEC's statistics table ('ES')
stats:
st_rx_packets:	.space	2
st_tx_packets:	.space	2
st_rx_errors:	.space	2
st_tx_errors:	.space	2
st_rx_dropped:	.space	2
st_tx_dropped:	.space	2
st_multicast:	.space	2
st_collisions:	.space	2
st_rx_length_errors: .space 2
st_rx_over_errors: .space 2
st_rx_crc_errors: .space 2
st_rx_frame_errors: .space 2
		.space	2*7
| our times ('AT'): calls and 1/38400 s, frames, the most sent in one poll
at_block:
at_rx_calls:	.space	4
at_rx_time:	.space	4
at_tx_calls:	.space	4
at_tx_time:	.space	4
at_frames_in:	.space	4
at_frames_out:	.space	4
at_most:	.space	4
at_lost:	.space	4
at_rdc_late:	.space	4		| remote writes the card never finished
at_tx_spins:	.space	4		| turns spent waiting for the transmitter
AT_LONGS = 10
| 'AH' (01.06): the longest stretch with interrupts held off, in us, and
| where (1 the timer's hook, 2 receive, 3 send); the highest IPL STinG
| called receive and send with; the hook's longest time before TOS's 200 Hz
| handler ran (Timer C's interrupt held: _hz_200 late), in us; its longest
| work after it, in us, and the most frames it took in one
ah_block:
ah_held:	.space	4
ah_where:	.space	4
ah_ipl_rx:	.space	4
ah_ipl_tx:	.space	4
ah_hook:	.space	4
ah_work:	.space	4
ah_frames:	.space	4
ah_passed:	.space	4		| (01.07) ticks that took nothing: the card
					| held, or TC_DEPTH ticks' work waiting
AH_LONGS = 8
aq_timer:	.space	4		| frames the timer took off the card
aq_full:	.space	4		| times the queue had no room
ac_block:				| 'AC': the card's tallies, the transmit's
ac_crc:		.space	4
ac_align:	.space	4
ac_missed:	.space	4
ac_coll:	.space	4		| collisions, counted by the card
ac_abort:	.space	4		| frames given up after 16
ac_owc:		.space	4		| collisions out of the window
ac_ring:	.space	3		| the ring's pages, in its last byte
rx_stop:	.space	1		| the ring's end (ring_probe)
AC_LONGS = 7
q_put:		.space	2
q_get:		.space	2
q_new:		.space	2
rq_after:	.space	2
drain_left:	.space	2
dr_taken:	.space	2
card_busy:	.space	1		| the card's lock (tas)
hook_busy:	.space	1		| ticks whose work hasn't ended
	.even
tc_sr:		.space	2		| the SR TOS's handler returns to tc_work with
next_pkt:	.space	1
tx_busy:	.space	1
tx_page:	.space	1
arp_due:	.space	1
card_up:	.space	1
cpu030:		.space	1
cpu_fast:	.space	1		| _CPU 20 or more
ovw_on:		.space	1		| an overrun's recovery under way (loopback)
ovw_resend:	.space	1		| the frame the stop cut off, to send again
ovw_stop:	.space	1		| the card stopped for it, the 2 ms not yet up
ovw_cr:		.space	1		| CR as the overrun found it
raised:		.space	1		| this call came with IPL 5 or more (01.06)
ri_short:	.space	1		| rx_ip: memory refused
ad_found:	.space	1		| CONFIG3 as the card had it ('AD', 01.04)
ad_now:		.space	1		| and as duplex_set left it
want_full:	.space	1		| DEFAULT.CFG's AERANEC_DUPLEX = FULL
	.even
ap_block:				| 'AP' (01.05): what the port's start found
	.space	28
ap_sends:	.space	4		| frames sent
ap_dfr:		.space	4		| of them, with RSR's DFR set at the send
	.space	8			| (reserved)
	.space	4			| AP_WANT, AP_DEFON, two spare
	.space	4			| AP_P0
AP_BYTES = 52
	.even
rxq:		.space	RXQ_SIZE	| the queue
