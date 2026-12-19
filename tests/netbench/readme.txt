NETTEST 4: the network measured through STinG and its driver
============================================================

What it tells: how fast the Atari moves data to and from the Pi through
STinG and whichever driver STinG has loaded for the card. It runs the
same measurements as NETTEST 2, but through STinG: ping, UDP both ways,
echo, and TCP both ways. Run it once with ENEC.STX and once with
AERANEC.STX to compare the two drivers on your machine.

What NETTEST 7 adds: a test without a Pi
  - Run nettest4.ttp with WEB as its parameter (or press Return alone when
    it asks for the Pi's address). It downloads 2,000,000 bytes five
    times over plain HTTP from speed.cloudflare.com (else from
    ipv4.download.thinkbroadband.com), each on a new TCP connection, and
    shows each run's speed and longest wait, with AERANEC the card's own
    counts in it (bad CRC, collisions, missed), then a verdict: bad CRCs
    with no collisions (or the card's FUDUP bit set) are a card in full
    duplex on a switch port in half duplex: run NECDUPLX HALF. With
    another driver it says the counts aren't available. STinG must reach
    the internet (a gateway in ROUTE.TAB, a NAMESERVER in DEFAULT.CFG).
  - The Pi's tests are as in NETTEST 6; the first line says NETTEST 7.
  - With AERANEC 01.06 (aeranec-7) on, the port's counts end with "the
    longest time with interrupts held off: N us": the longest stretch
    the driver kept every interrupt below its own waiting (a sound
    played from a timer, the 200 Hz clock). Under about 1000 is as it
    should be.

What NETTEST 6 adds (with AERANEC 01.05, aeranec-6)
  - At its start, what the driver found on the card's chip: lines
    beginning "AERANEC: page 3:" (its configuration registers, the same
    offsets in page 0, the chip's ID, a check that writes reach page 3,
    and the EEPROM's first words), then "page 3 reached: ... CONFIG3 is
    CONFIG3" when every check agrees, and what duplex the EEPROM gives
    the card.
  - After each part, "the carrier: heard at N of M sends": how often a
    frame was coming in while the card sent one.
  - The program is still nettest4.ttp; its first line says NETTEST 6.

What NETTEST 4 adds to NETTEST 3
  - After each part, what the driver counted in that part alone: frames in
    and out, the card's overruns, frames dropped, AERANEC's timer's frames;
    with AERANEC 01.03 (aeranec-4) also the card's own counts (bad CRC,
    misaligned, missed, the collisions when sending) and its ring's size;
    with AERANEC 01.04 (aeranec-5) the card's duplex at the start, as the
    driver set it and as the card had it ("the card in half duplex
    (CONFIG3 $00, was $40)").
  - TCP from the Pi runs five times, not twice, each with its longest
    wait, the driver's counts in it, and what the Pi's Linux saw: how
    many segments it sent again, and its longest wait (netbench 4).
  - NETTEST 2 (nettest.tos) now also says how much memory the card's chip
    has ("the chip's memory: pages ...").

The zip also holds NETTEST 2 (nettest.tos). It measures the card without
STinG, and its figures are the ceiling any driver could reach.

What netbench 5 adds (16 Dec 2026)
  - It can run all the time as the Gateway's `net` service, which keeps
    every run and shows it in the Gateway's dashboard: each Atari's
    address has its own state, a UDP flood goes only to an address that
    said HELLO in the last five minutes (at most 4096 KB/s for 30 s), and
    REPORT (NETTEST 10) gives the Atari's side of a run. Run by hand, as
    below, it works as before; every NETTEST from 4 on works with it.

On the Pi
  Copy netbench.py to the Pi (or download nettest.zip there with curl
  and unzip it) and run it in a terminal:
      python3 netbench.py
  It needs nothing installed and no root. It listens on port 8799, UDP
  and TCP, until you press Ctrl+C, and prints what it sees. NETTEST 4
  and later need this netbench.py (version 4 or later). NETTEST 2 and 3 work with it too.

On the Atari: NETTEST 4, through STinG
  1. Boot with STinG as usual, with the driver you want to measure in the
     STING folder:
       - ENEC.STX: the driver you had;
       - AERANEC.STX: rename ENEC.STX to ENEC.STY, copy aeranec.stx in
         (from the latest aeranec release), and reboot.
     Keep STinG's settings (MSS, receive window, Delay) the same for both
     runs, so that only the driver differs.
  2. Copy nettest4.ttp into a folder of its own and run it from the
     desktop. Type the Pi's address (such as 192.168.1.10) when the
     desktop asks for parameters, or press Return and type it when
     NETTEST4 asks. It is kept in NETTEST.INF beside the program.
  3. It takes about two minutes. Press a key at the end.
  4. NETTEST.LOG is left beside the program. Rename it (ENEC.LOG,
     AERANEC.LOG) before the next run, which writes a new NETTEST.LOG.
  NETTEST 4 changes none of STinG's settings. Its first lines name the
  driver STinG has (its version and author), and STinG's MSS, receive
  window and Delay.
  The settings that measured best with AERANEC, on an ST and a Falcon
  alike (aeranec-2's readme has the figures): STinG CPX, Delay 10; STinG
  Protocols CPX, TCP, MSS 1460 and Receive Window 4380. Never an MSS of
  512 or 1024: TCP.STX 01.35's congestion window then comes round to 0
  and STinG stops for good.

On the Atari: NETTEST 2, without STinG
  Boot without STinG (hold Control while booting, or move STING.PRG out
  of AUTO). Run nettest.tos and type this Atari's address and the Pi's.

Send back
  The two NETTEST.LOG files, one for each driver.
