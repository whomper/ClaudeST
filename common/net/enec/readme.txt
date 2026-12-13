AERANEC.STX: a faster STinG driver for the EtherNEC and the NetUSBee
=====================================================================

What it is: a STinG port driver for the RTL8019AS on the cartridge port
(an EtherNEC, or a NetUSBee's network side), written in 68000 assembly,
for every ST, STE, TT and Falcon. It replaces ENEC.STX and behaves the
same to STinG: the same port, "EtherNet", the same settings in STinG's
Ports dialog, the same ARP. What it does faster:
  - it sends everything STinG has queued at each poll (ENEC.STX sends one
    datagram a poll), while the poll has had less than 10 ms;
  - on a TT or Falcon it takes frames off the card 200 times a second,
    between STinG's polls too, into a queue of 16 KB, so the card's ring
    (four full frames) doesn't overflow while STinG waits; on an ST each
    poll empties the ring straight into STinG's datagrams; reading four
    bytes an instruction;
  - small frames (acknowledgements, ARP) have a transmit buffer of their
    own on the card, so they are written while a big frame goes out;
  - on a 68030 the data cache is off only while the card is touched.

What AERANEC 1.09 (driver 01.09) changes
  - 01.09 is 01.07 again: 01.08's frames taken off the card while a send
    waits made TCP in slower on a real Falcon, with a card of four frames
    on a half-duplex port, at every Receive Window tried. NETTEST 9 stays.
  - A card of four frames (8 KB) on a busy home network: Receive Window
    4380, 2920 if NETTEST still shows frames missed. With 5840 the four
    frames a server sends fill the card's ring, and a broadcast or a
    frame sent again that comes with them is lost, each costing TCP about
    250 ms; 4380 leaves room for them and was the fastest on a real
    Falcon.

What AERANEC 1.08 (driver 01.08, NETTEST 9) changes
  - On a TT or Falcon on a half-duplex switch port, a send waits while
    frames come in, and until 01.07 the driver held the card all that
    time: the 200 Hz timer couldn't take frames off it, and a card of
    four frames filled, and each frame lost cost TCP a wait of about
    250 ms. 01.08 takes the card's frames into its queue while a send
    waits. In the
    emulator (a card of four frames, a half-duplex port) it took about
    170 frames a download that way, sent with a third of the waiting,
    and ran at the same speed; the emulator lost no frames with either
    driver, so a real machine decides whether 01.08 cures it.
  - NETTEST 9 keeps the screen short, a line a run cut to the screen's
    width, and writes the detail in NETTEST.LOG alone.
  - Until 01.08 is shown to cure it: a card of four frames on a
    half-duplex port, Receive Window 2920.

What aeranec-9 (driver 01.07) changes
  - On a TT or Falcon, 01.06 took the card's frames after TOS's 200 Hz
    handler, and a tick that came while the last one's work still
    waited (STinG polls in the chain below the driver, for up to some
    milliseconds) took nothing off the card: in the emulator a quarter
    of the ticks of a download taken as EFTP takes it. A card of four
    frames could fill in between and lose frames, each costing TCP a
    wait of about 250 ms. 01.07 lets such a tick do its own work, up to
    two at once: in the same download 53 ticks took nothing, against
    about 600 with 01.06. The longest stretch held off is the same
    (104 us), and so is the speed in the emulator.
  - The driver counts the ticks that took nothing (the card held, or two
    ticks' work already waiting) in its 'AH' record's last long.

What aeranec-8 (driver 01.06) changes
  - Nothing in the driver. aeranec.zip is now the whole package: the
    driver, NECDUPLX 3 and NETTEST 8, with readme.txt on installing them
    and this file as aeranec.txt (until now that package was netusbee.zip).

What aeranec-7 (driver 01.06) changes
  - On a TT or Falcon, the 200 Hz timer took up to six frames off the
    card inside Timer C's interrupt, at IPL 5, before TOS's handler had
    counted the tick: up to 1.2 ms on an emulated stock Falcon. All that
    time the 200 Hz clock was a step behind Timer C's count, so a program
    that reads its time from the two (EPlay does) found its sound timer's
    ticks 6 ms apart when they were 1.1 ms apart. 01.06 runs TOS's
    handler first and takes the frames after it, at the IPL of the code
    the tick interrupted: the clock is on time and every interrupt that
    code allows comes. The hook itself now holds Timer C for under 60 us.
  - When STinG (or a program) calls the driver at IPL 5 or more, the
    driver no longer waits for the card there: it takes one frame a
    call, sends a frame only when the transmitter is free (on a
    half-duplex switch it can wait 2 ms or more behind other frames and
    collisions), and leaves an overrun's 2 ms wait for the card to stop
    to the next call.
  - It records the longest stretch it kept interrupts held off, and
    where, and NETTEST writes it in NETTEST.LOG after each part: "the
    longest time with interrupts held off: N us" (cntrl 'AH').
  - Measured in the emulator (an EtherNEC on a stock Falcon and an 8 MHz
    ST, STinG 1.26, a tick at 997 Hz on Timer A as EPlay has it, TCP in
    and out, the switch in full and in half duplex with its deferrals
    and collisions): the tick's longest gap by EPlay's clock 6.0 ms with
    01.05 on the Falcon, 1.1 ms with 01.06; the longest stretch held off
    1223 us with 01.05, 104 us with 01.06; an ST was 1.1 ms with both
    (no timer there). The speed is the same, within the runs' spread
    (Falcon 210-224 KB/s out, 179-213 in; ST 77-79 out, 68-76 in).

What aeranec-6 (driver 01.05) changes
  - 01.04 set the card to half duplex by writing CONFIG3's FUDUP bit. A
    real card read back $50 (full duplex) afterwards: the write did not
    take. Realtek's RTL8019AS datasheet says why: CONFIG3 is read only
    but for its SLEEP and PWRDN bits. FUDUP comes from the card's 93C46
    EEPROM (its CONFIG3 byte) at power-up, in every configuration mode,
    jumper mode too. No register can change it. 01.05 doesn't try; it
    looks at the card and says what it found.
  - When STinG turns the port on, the driver reads the chip's page 3
    (CR, 9346CR, CONFIG0 to CONFIG4), the same offsets in page 0 to set
    beside them, the chip's ID ("Pp"), checks that writes reach page 3
    (CONFIG2's boot ROM bit turned over and back), and reads the
    EEPROM's first five words (the configuration bytes and the card's
    address). It only reads the EEPROM: the chip can't write it without
    a command the driver never sends. NETTEST 6 prints all of it.
  - It counts, at each frame it sends, whether the card hears a frame
    coming in at that moment (RSR's DFR bit). NETTEST 6 prints it for
    each part: "the carrier: heard at N of M sends". (Whether the bit
    follows the wire as it happens or keeps the last frame's state isn't
    in the datasheet; the counts show which.)
  - NECDUPLX.TTP (its own release, necduplx-N) changes the duplex where
    it lives, in the card's EEPROM, and can put the EEPROM back.
  - AERANEC_DUPLEX = FULL no longer changes anything; it is still shown.

What aeranec-5 (driver 01.04) changes
  - The card is set to half duplex when STinG turns the port on. Some
    cards come from their EEPROM in full duplex, but the card sends only
    10BASE-T's link pulses, so a switch's auto-negotiation takes it as
    half duplex. Then, while TCP data comes in, every acknowledgement
    the Atari sends at the same moment is a collision to the switch: it
    cuts the frame it is sending, the card (in full duplex it ignores
    collisions) takes the cut frame in as a bad CRC, and TCP waits a
    quarter of a second or more for each. In half duplex the card hears
    the collision too and both ends send again at once: the card's
    collisions count goes up a little, bad CRCs stay at 0.
  - NETTEST 4 says which duplex the card is in, and how the card had it
    before: "the card in half duplex (CONFIG3 $00, was $40)". Where the
    number after "was" has its $40 bit ($40, $50, $C0...), the card had
    been in full duplex.
  - A switch port set by hand to 10 Mbit/s full duplex needs the card in
    full duplex too. For that, add this line to STinG's DEFAULT.CFG (in
    the STING folder) and reboot:
        AERANEC_DUPLEX = FULL
    Without the line, or with any other value, the card is half duplex.
  - On an emulated stock Falcon with the card started in full duplex
    and a half-duplex switch (Receive Window 4380), TCP from the other
    machine at full duplex had 2 to 8 bad CRCs a run, frames sent again
    and waits of 280 to 740 ms (167 KB/s at best); in half duplex none
    of them, waits of 60 ms (204 KB/s).

What aeranec-4 (driver 01.03) changes
  - The card's memory is measured when STinG turns the port on. Most
    drivers use 8 KB of it, a receive ring of four full frames; where
    the card has 16 KB (its pages $60-$7F hold their own bytes, not the
    first half's again) the ring takes the rest: nine full frames. TCP
    with a Receive Window of 5840 sends four full segments at once, which
    filled four frames' ring to the last page: one frame lost now and
    then, and each loss stops TCP for a quarter of a second (STinG sends
    no early acknowledgement for it; the other machine waits for its
    timer). On an emulated Falcon with the program busy 20 ms after each
    read, as a program saving to disk is: three of five runs lost a
    frame with four frames' ring, none with nine. With every interrupt
    held off for half a second each 64 KB (a disk driver that masks
    them), four frames' ring at 5840 lost a frame in two runs of five,
    at 4380 and 2920 in none, and nine frames' ring at 5840 in none.
  - While STinG sends (its acknowledgements, the window's updates), the
    card is emptied into the queue between datagrams: the timer can't
    take frames while the send has the card.
  - The card's own counts are kept: frames it threw away with a bad CRC
    or alignment, frames it missed, and the collisions when sending (a
    collision out of its window is the mark of a duplex mismatch with the
    switch). NETTEST 4 prints them, and the ring's size.

What aeranec-3 (driver 01.02) changes
  - The card's receive ring holds four full frames. At 300 KB/s and more
    it filled between two of STinG's polls (Delay 10: 10 ms apart), and
    the frames that didn't fit were lost; TCP from the other machine,
    with three segments or more in flight, slowed to a crawl. The driver
    now also takes frames off the card from the 200 Hz system timer, every
    5 ms, into a queue in memory, and STinG's poll hands them on. The
    timer's work runs with the keyboard's and MIDI's interrupts let
    through, and never calls STinG. On a TT or Falcon (a 68020 or better)
    only, where it takes 16 KB more memory: on an 8 MHz ST the extra copy
    cost more than it saved, so an ST works as with aeranec-2.
  - NETTEST 3 and 4 show how many frames the timer took ("AERANEC's timer").

What aeranec-2 (driver 01.01) fixes
  - When more came in than the machine could take, the card's receive ring
    overflowed and aeranec-1 started the card again, throwing away every
    frame in the ring. It now recovers as National's datasheet says (stop,
    2 ms, loopback, start, the ring read, then out of loopback), keeping
    what the ring holds and sending again a frame the stop cut off. On a
    Falcon or TT one frame is taken before the card is let out of loopback,
    on an ST the whole ring.
  - Frames whose status also carried the multicast or deferral bit were
    taken for a lost ring and the ring was started again.
  - A frame dropped because STinG had no memory for it was counted as a
    length error; it is counted as a drop now.
  - On an ST the driver no longer reads the clock in every poll, and a poll
    with nothing to send returns at once: the time is the program's.

Install
  1. In the STING folder (usually C:\STING), rename ENEC.STX to ENEC.STY.
     STinG loads only files ending .STX, so it stays there, unused.
  2. Copy aeranec.stx into the STING folder.
  3. Reboot. The port is still called EtherNet: its address, mask and
     other settings in STinG's CPX stay as they were.
  If your STING folder has ENEC3.STX rather than ENEC.STX, rename that one
  to ENEC3.STY instead: only one driver may answer for the card.

STinG's settings with AERANEC
    STinG CPX, Delay:                                10 (its least)
    STinG Protocols CPX, TCP, MSS:                   1460
    STinG Protocols CPX, TCP, Receive Window:        see "Which Receive
                                                     Window" below
    STinG Protocols CPX, TCP, Initial RTT and TTL:   leave as they are
    The card's duplex (NECDUPLX.TTP):                half, unless the
                                                     switch port is set
                                                     to full by hand
  A Delay of 20 halves the echo and loses UDP on a Falcon. An MSS of 536
  halves TCP both ways.
  Don't set the MSS to 512 or 1024: TCP.STX 01.35 adds the MSS to a
  16-bit congestion window, which then comes round to exactly 0 after
  some 60 acknowledgements on a link that loses nothing, and STinG stops
  for good (any driver; a link that loses a frame early hides it).
  1460 and 536 don't come round to 0.

Which Receive Window
  The Receive Window is how much the other machine may send before it
  waits for the Atari's answer: 2920 is two full frames, 4380 three,
  5840 four. More in flight is faster, most of all over the internet,
  where each answer takes tens of milliseconds to come back. But it all
  arrives at once, and the card must hold it until the driver takes it
  off. NETTEST.LOG says how much the card holds: "the card's receive ring
  25 pages (4 full frames)" on most cards (8 KB), 9 full frames where the
  card has 16 KB. A frame that doesn't fit is lost, and each loss stops
  TCP for a quarter of a second.

    The card holds 9 frames (any Atari):         5840
    A TT or Falcon, the card holds 4 frames:     4380 (5840 loses frames
                                                 whenever other traffic
                                                 comes with them), 2920 if
                                                 NETTEST shows frames missed
    An ST or STE (8 MHz), the card holds 4:      4380, or 2920 if NETTEST
                                                 shows frames missed
    A program that writes to a slow disk while
    it downloads, or a busy machine:             one step down

  2920 never fills a ring of 4 frames, even with the machine late (a disk
  write, another program): the safe choice, at a cost in speed. An 8 MHz
  ST empties the card only at STinG's poll (a TT or Falcon also takes
  frames off it 200 times a second), so an ST is the one most likely to
  need it. 8760 and more had frames sent again on every machine tried.

  How to tell: run NETTEST and read part 5's runs (or the web test's).
  Each run is one line; it names missed frames or overruns only when
  there were any. None, with a longest wait under 100 ms: the window is
  right. Missed frames or overruns, with waits of 250 ms or more: the
  card was full; take the window a step down (5840 to 4380, 4380 to
  2920), reboot and run NETTEST again. NETTEST.LOG has every count.

  NETTEST 9 (9 Dec 2026) keeps the screen short: a line a run, cut to
  the screen's width (40 columns in ST low), and what went wrong on it.
  The driver's counts, the card's registers and the Pi's side are in
  NETTEST.LOG alone.

  Measured in the emulator (an 8 MHz ST and a stock Falcon, the card at
  full speed, each setting changed alone): a Receive Window of 4380
  brought a Falcon 213 KB/s in by TCP, 191 with 5840 and 142 with 2920,
  and an ST 71 (69). With a ring of four frames, 5840 lost a frame in two
  runs of five when the program was busy (four frames' worth arrives at
  once); with nine frames' ring 5840 lost none.

  Measured on a real Falcon (a 68030 accelerator board, TOS 4.04, STinG
  1.26, Delay 10, MSS 1460, Receive Window 5840, a card holding 4 frames
  in half duplex, AERANEC 01.06, NETTEST 8, 8 Dec 2026):
    TCP to a Raspberry Pi on the home network:        240 KB/s
    The web test, speed.cloudflare.com, a server
    about 80 ms away:                                  72 to 75 KB/s,
                                                       every run clean
    The web test, a nearer Cloudflare server:          177 to 183 KB/s in
                                                       clean runs; 103 to
                                                       110 KB/s in runs
                                                       where the card's
                                                       ring overflowed
                                                       (12 to 14 overruns,
                                                       7 to 9 frames
                                                       missed, waits of
                                                       255 to 260 ms)
    The line itself: 0 bad CRC in every run.
  Over the internet the speed is the window over the time an answer
  takes: 5840 bytes every 80 ms is 73 KB/s, whatever the card. On the
  home network the 5840 window gave the most; over the internet a ring
  of four frames sometimes overflowed with it, which is when 4380 is
  worth trying.

Going back
  Delete AERANEC.STX (or rename it AERANEC.STY), rename ENEC.STY back to
  ENEC.STX, and reboot.

If it doesn't work
  If STinG says at boot that no EtherNEC or NetUSBee answers, the card
  wasn't found on the cartridge port. Send back what the screen says at
  boot, and whether ENEC.STX works on the same machine.

Licence: GPL-2.0-or-later. Copyright (C) 2026 AERA | Erez Yaary.
