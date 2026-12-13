#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""The family's test machines (guidelines, The machines): one name for
each machine and screen, so that every rig starts the same Hatari.

    machines.py list
    machines.py args NAME[:SCREEN] HD        the Hatari arguments, one a line
    machines.py run NAME[:SCREEN] HD [HATARI ARGS...]

HD is the folder Hatari shows as C:. From a rig:

    import machines
    m = machines.Machine("Falcon:256", hd)
    subprocess.Popen(["hatari"] + m.args() + ["--auto", "C:\\\\APP.PRG"], env=m.env())
    print(m.describe())         # "Falcon:256, TOS 4.04" - put it in the report

The TOS: real TOS images (TOS 1.04 from an ST, TOS 4.04 from a Falcon; the
STE's tos162.img, where there is one) when
the folder $AERA_TOS (~/.aera/tos) has them, else EmuTOS 1.4, fetched once
into ~/.cache/aera. AERA_TOS=emutos takes EmuTOS always. The TOS images
are never put in git (Atari's copyright), nor sent anywhere.

Each machine starts with its own settings: its own HOME for Hatari (so no
NVRAM is shared between rigs), the Falcon's screen mode in its NVRAM and,
for a real TOS 4, in C:\\NEWDESK.INF (TOS 4's desktop takes the mode from
there), unless the rig brought its own. An ST or an STE, which has no clock, gets
C:\\AUTO\\CLOCK.PRG, setting this computer's date and time. Standard Python
only.

FireBee is a stand-in (15 Nov 2026), not a FireBee: on a FireBee (ColdFire
MCF5474, FireTOS) the family's 68000 programs run, FireTOS says _CPU 60 and
_CF_, and there is no DSP; twice a fault shipped because no rig looked like
that (PIC.OVL loaded for _CPU >= 20, ovl.c's movec cacr). The stand-in is a
Hatari Falcon with a 68060 and its FPU, no DSP, 14 MB ST RAM and 128 MB TT
RAM, always on EmuTOS (TOS 4.04 runs no 68060; describe() says "a
stand-in"), and C:\\AUTO\\FBSTAND.PRG gives it FireTOS's cookies: _CPU 60,
_CF_, _SND's bit 3 (the DSP) cleared (EmuTOS leaves it set under Hatari's
--dsp none). It catches what a 68000 build does when it finds a FireBee
(the _CF_ paths: tls_ovl.c's tlsfb.ovl, pic_ovl.c without PIC.OVL, ovl.c's
cpushl), not ColdFire code (TLSFB.OVL, EWEBFB.PRG; common/tests/coldfire
runs common's under qemu-m68k -cpu cfv4e), FireTOS's own 68000 emulation (an instruction the
ColdFire lacks still runs here, a 68060's set) nor the FireBee's hardware.
No NVDI on it (AERA_WITH_NVDI is for the Falcons, and the TT with AERA_NVDI_ON=Falcon,TT). common/tests/firebee
checks it from inside.

The network: m.network() puts FAKESTNG.PRG (made again with make in
tools/fakesting whenever its source changed) in C:\\AUTO, starts serial_bridge.py
on the other end of the serial port and gives Hatari's serial arguments;
the Atari's TCP connections become this computer's. m.stop() ends the
bridge. m.network(hold_ms=N) (or AERA_FAKESTING_HOLDMS=N in the
environment) has FAKESTNG hold every interrupt off for N ms (SR $2700)
each time a packet comes in, as a network driver at IPL 7 would
(C:\\FAKESTNG.INF, HOLDMS=N; 1 to 50): an app's behaviour under such holes.
It works on real TOS too: FAKESTNG makes the cookie jar TOS
1.04 lacks and turns off its XON/XOFF.

NVDI: m.nvdi() installs the NVDI copy 5.03 (C:\\AUTO\\NVDI.PRG, NVDI.INF,
ASSIGN.SYS, the GEMSYS drivers and the Bitstream fonts in C:\\BTFONTS) from
the folder $AERA_NVDI (~/.aera/nvdi/x), as the TOS images: commercial,
never in git nor sent anywhere. False when it isn't there (a rig that
needs it says so and stops). The rig's process takes NVDI out of the hd again when it ends (nvdi_remove, atexit): a kept work
directory never holds it. AERA_WITH_NVDI=1 installs it on every Falcon
a rig starts, so the hub runs an app's own rigs under NVDI unchanged. The GEMSYS\\STING (a network's settings)
and the accessories are left out. NVDI 5.03 boots on the Falcon's TOS 4.04
in about 30 s here, reading every font.

The family's accessories alongside: m.accs(["ECal", "EContact"]) puts those
programs' accessories from their latest releases (getrelease.py; the ST
editions on an ST) in C:\\, each with C:\\NAME.INF naming its folder
C:\\NAME so that no first-time question waits; a file the rig put there
itself is kept. AERA_WITH_ACCS=ECal,EContact does it on every machine a
rig starts, so the hub runs an app's own rigs with the others loaded, as
on the reference configuration. Name only the other programs, not the one under test.
"""
import hashlib
import atexit
import os
import shutil
import socket
import struct
import subprocess
import sys
import time
import urllib.request
import zipfile

# the reference configuration, the one every app's testing has once (decided 10 Nov 2026): a Falcon with TOS 4.04,
# 4 MB and NVDI, in the 256 colours the reference screen uses. The reference Falcon has 14 MB, but 4 MB runs it as well, and 4 MB
# is the stock Falcon (Falcon-4: 68030 at 16 MHz, no FPU). A rig takes it as machine ERZ_MACHINE with NVDI on
# (AERA_WITH_NVDI=1, or erz_env()); a container with no TOS images or NVDI runs the same machine on EmuTOS
# without NVDI and says so in describe(), and the hub runs it for real.
ERZ_MACHINE = "Falcon-4:256"



def nvdi_asked():
    """AERA_WITH_NVDI set to anything but empty or 0 (=0 used to turn NVDI on: any value did)"""
    return os.environ.get("AERA_WITH_NVDI", "").strip() not in ("", "0")

def nvdi_here(env=None):
    """True when the NVDI copy is on this computer (the folder Machine.nvdi() reads)"""
    e = os.environ if env is None else env
    src = e.get("AERA_NVDI", os.path.join(os.path.expanduser("~"), ".aera", "nvdi", "x"))
    return os.path.exists(os.path.join(src, "auto", "nvdi.prg"))


def erz_env(env=None):
    """the environment that makes a rig run the reference configuration: NVDI on every Falcon it starts. Where this
    computer has no NVDI it is left off (the stand-in: the same machine on EmuTOS, as describe() says), so a rig
    can call this unconditionally; AERA_WITH_NVDI set by hand still stops with 'no NVDI here'."""
    e = dict(os.environ if env is None else env)
    if nvdi_here(e):
        e["AERA_WITH_NVDI"] = "1"
    return e


# name: (what it is, Hatari's arguments, screens (the first is the default), real TOS file)
MACHINES = {
    "ST": ("a 1040 ST: 68000 at 8 MHz, 4 MB",
           ["--machine", "st", "--memsize", "4"], ["mono", "med", "low"], "tos104us.img"),
    "ST-1": ("an ST with 1 MB, the smallest the family's programs run on; no accessory runs here "
             "(decided 26 Nov 2026: each says so from its Desk entry and takes no memory)",
             ["--machine", "st", "--memsize", "1"], ["mono", "med", "low"], "tos104us.img"),
    "ST-2": ("an ST with 2 MB (a Mega ST 2), TOS 1.04: the smallest ST the family's accessories run on "
             "(decided 26 Nov 2026: none on a 1 MB ST); the accessories' ST rigs run here",
             ["--machine", "st", "--memsize", "2"], ["mono", "med", "low"], "tos104us.img"),
    "STE": ("an STE: 68000 at 8 MHz, 4 MB, its 8-bit DMA sound (EPlay's STE edition, 7 Nov 2026); "
            "TOS 1.62 (STE's own; 1.04 has no DMA sound), else EmuTOS",
            ["--machine", "ste", "--memsize", "4"], ["mono", "med", "low"], "tos162.img"),
    "TT": ("a TT030: 68030 at 32 MHz, 68882, 4 MB ST RAM and 16 MB TT RAM (68030 code in fast RAM)",
           ["--machine", "tt", "--cpuclock", "32", "--fpu", "68882", "--memsize", "4",
            "--ttram", "16", "--addr24", "off"], ["ttmed", "mono", "med", "ttlow"], "tos306.img"),
    "Falcon": ("the reference Falcon030 with a DFB1: 68030 and 68882 (Hatari's most, 32 MHz), "
               "14 MB ST RAM, 128 MB TT RAM, the DSP, VGA",
               ["--machine", "falcon", "--cpuclock", "32", "--fpu", "68882", "--memsize", "14",
                "--ttram", "128", "--addr24", "off", "--dsp", "emu", "--monitor", "vga"],
               ["16", "256", "65536"], "tos404.img"),
    "Falcon-4": ("a Falcon030 as sold: 68030 at 16 MHz, no FPU, 4 MB ST RAM and no TT RAM, the DSP, VGA "
                 "(decided 19 Oct 2026: the machine for all three accessories loaded at once)",
                 ["--machine", "falcon", "--cpuclock", "16", "--memsize", "4", "--ttram", "0",
                  "--addr24", "on", "--dsp", "emu", "--monitor", "vga"],
                 ["16", "256", "65536"], "tos404.img"),
    "FireBee": ("a stand-in for the FireBee (ColdFire MCF5474, FireTOS), as the family's 68000 programs "
                "see one: a Falcon with a 68060 and its FPU, 14 MB ST RAM, 128 MB TT RAM, no DSP, VGA, "
                "on EmuTOS (TOS 4.04 runs no 68060), C:\\AUTO\\FBSTAND.PRG setting FireTOS's cookies "
                "(_CF_, _CPU 60, _SND without the DSP)",
                ["--machine", "falcon", "--cpulevel", "6", "--cpuclock", "32", "--fpu", "internal",
                 "--memsize", "14", "--ttram", "128", "--addr24", "off", "--dsp", "none", "--monitor", "vga"],
                ["16", "256", "65536"], None),
    "CT63": ("a stand-in for a Falcon with a CT63 (68060 and its FPU, the Falcon's DSP), as the family's "
             "68000 programs see one: _CPU 60 with no _CF_ (tls060.ovl, vdec.ovl), 14 MB ST RAM, 128 MB TT RAM, "
             "VGA, on EmuTOS (TOS 4.04 runs no 68060; a CT63's own TOS isn't here); no 060 support package, "
             "so an instruction the 68060 traps stops it (tests the 060 builds, 8 Dec 2026)",
             ["--machine", "falcon", "--cpulevel", "6", "--cpuclock", "32", "--fpu", "internal",
              "--memsize", "14", "--ttram", "128", "--addr24", "off", "--dsp", "emu", "--monitor", "vga"],
             ["16", "256", "65536"], None),
}

SCREENS = {
    "mono": ["--monitor", "mono"],                       # SM124, 640x400 (a TT: 1280x960)
    "med": ["--monitor", "rgb", "--tos-res", "med"],     # 640x200, 4 colours
    "low": ["--monitor", "rgb", "--tos-res", "low"],     # 320x200, 16 colours
    "ttmed": ["--monitor", "vga", "--tos-res", "ttmed"],  # TT 640x480, 16 colours
    "ttlow": ["--monitor", "vga", "--tos-res", "ttlow"],  # TT 320x480, 256 colours (8 planes)
    "16": [],                                           # Falcon 640x480, 16 colours
    "256": [],                                          # Falcon 640x480, 256 colours
    "65536": [],                                        # Falcon 640x480, true colour (16 bits)
}
FALCON_MODE = {"16": 0x001A, "256": 0x001B,    # VGA | 80 columns | 4 or 8 planes
               "65536": 0x001C}                 # ... | 16 bits (R5G6B5, Motorola order)
# the FireBee and CT63 stand-ins' true colour: 640x480 (and 640x400) in 16
# bits panics EmuTOS 1.4 at its boot on a 68060 Falcon (its screen clear runs
# past ST RAM's end at 0xE00000: a bus error), so 640x200 on RGB, PAL (8 Dec 2026)
FIREBEE_MODE = {"65536": 0x002C}
STANDIN_060 = ("FireBee", "CT63")  # (the 68060 Falcons on EmuTOS)

EMUTOS = ("https://downloads.sourceforge.net/project/emutos/emutos/1.4/emutos-512k-1.4.zip",
          "1ef7bd25f61bcfc66d19debc2f0ebb0d5e5ba811ccd7f0fddfcb105bb72d1663", "etos512us.img")

# C:\AUTO\BOOTC.PRG, for real TOS images: Hatari's C: is no hard disk to
# TOS 1.04, which then counts A: as the boot drive (_bootdev) and programs
# that read it look for their files on an empty floppy drive; TOS 4.04 does
# the same on a 1 MB Falcon (EHypView's colour-test, 21 Oct 2026: it looked
# for A:\EHYPVIEW.INF). A hard disk driver sets C: on the real machine; this
# does the same, and changes nothing where C: is the boot drive already:
#   pea setboot(pc); move.w #38,-(sp); trap #14; addq.l #6,sp   Supexec
#   clr.w -(sp); trap #1                                          Pterm0
#   setboot: move.w #2,$446.w; rts
BOOTC = bytes.fromhex("487A000E" "3F3C0026" "4E4E" "5C8F" "4267" "4E41" "31FC00020446" "4E75")


# C:\AUTO\FBSTAND.PRG, for the FireBee stand-in: what FireTOS says that
# TOS on a Falcon doesn't, in the cookie jar (Supexec): _CPU 60 (added if
# missing), _CF_ (0x00010000; any value: the family's programs look only
# whether it is there), and _SND's bit 3 (the DSP) cleared. With no free
# slot (or no jar) it makes one of 128 in its BSS, copies the old one,
# puts it at 0x5A0 and stays resident (Ptermres keeping its basepage,
# text and BSS); else it ends with Pterm0. Made from FBSTAND_S with
# m68k-linux-gnu-as -m68000 and objcopy -O binary (tests/machines checks
# the bytes when the assembler is there).
FBSTAND_S = r"""
start:	move.l	4(%sp),%a0		| the basepage
	lea	bp(%pc),%a1
	move.l	%a0,(%a1)
	pea	super(%pc)
	move.w	#38,-(%sp)
	trap	#14			| Supexec
	addq.l	#6,%sp
	tst.l	%d0
	bne.s	keep
	clr.w	-(%sp)
	trap	#1			| Pterm0
keep:	clr.w	-(%sp)
	move.l	%d0,-(%sp)
	move.w	#49,-(%sp)
	trap	#1			| Ptermres(d0, 0)

| d6: bit 0 _CPU to add, bit 1 _CF_ to add; d5 the jar's slots;
| d0: the bytes to keep (0: none)
super:	movem.l	%d2-%d7/%a2-%a6,-(%sp)
	moveq	#0,%d7
	moveq	#3,%d6
	moveq	#0,%d5
	move.l	0x5a0.w,%a0
	move.l	%a0,%a1
	move.l	%a0,%d0
	beq.s	atend0			| no jar (TOS 1.04): a new one
scan:	move.l	(%a1),%d0
	beq.s	atend
	cmp.l	#0x5F435055,%d0		| _CPU: 60
	bne.s	1f
	moveq	#60,%d1
	move.l	%d1,4(%a1)
	bclr	#0,%d6
1:	cmp.l	#0x5F43465F,%d0		| _CF_ there already
	bne.s	2f
	bclr	#1,%d6
2:	cmp.l	#0x5F534E44,%d0		| _SND: no DSP
	bne.s	3f
	bclr	#3,7(%a1)
3:	addq.l	#8,%a1
	bra.s	scan
atend:	move.l	4(%a1),%d5
atend0:	move.l	%a1,%d4			| d4: the entries needed, the end's too
	sub.l	%a0,%d4
	lsr.l	#3,%d4
	addq.l	#1,%d4
	btst	#0,%d6
	beq.s	4f
	addq.l	#1,%d4
4:	btst	#1,%d6
	beq.s	5f
	addq.l	#1,%d4
5:	sub.l	%a3,%a3			| a3: the new jar (0: none)
	move.l	%a1,%a2			| a2: where the next entry goes
	cmp.l	%d5,%d4
	bls.s	add			| room in the jar
	moveq	#127,%d5		| a jar of 128 in the BSS
	addq.l	#1,%d5
	cmp.l	%d5,%d4
	bhi.s	done			| (never: more than 125 cookies)
	move.l	bp(%pc),%a4
	move.l	0x18(%a4),%a3		| p_bbase
	move.l	#0x100,%d7		| keep the basepage, text, data, BSS
	add.l	0x0c(%a4),%d7
	add.l	0x14(%a4),%d7
	add.l	0x1c(%a4),%d7
	move.l	%a3,%a2
	move.l	%a0,%a4
copy:	cmp.l	%a1,%a4
	beq.s	add
	move.l	(%a4)+,(%a2)+
	move.l	(%a4)+,(%a2)+
	bra.s	copy
add:	btst	#0,%d6
	beq.s	6f
	move.l	#0x5F435055,(%a2)+	| _CPU 60
	moveq	#60,%d0
	move.l	%d0,(%a2)+
6:	btst	#1,%d6
	beq.s	7f
	move.l	#0x5F43465F,(%a2)+	| _CF_
	move.l	#0x00010000,(%a2)+
7:	clr.l	(%a2)+
	move.l	%d5,(%a2)
	move.l	%a3,%d0
	beq.s	done
	move.l	%a3,0x5a0.w		| the new jar, once it is whole
done:	move.l	%d7,%d0
	movem.l	(%sp)+,%d2-%d7/%a2-%a6
	rts
bp:	.long	0
"""
FBSTAND = bytes.fromhex(
    "206F000443FA00F42288487A001C3F3C00264E4E5C8F4A80660442674E414267"
    "2F003F3C00314E4148E73F3E7E007C037A00207805A022482008673820116730"
    "0C805F435055660A723C23410004088600000C805F43465F6604088600010C80"
    "5F534E44660608A900030007508960CC2A29000428099888E68C528408060000"
    "67025284080600016702528497CB2449B88563307A7F5285B8856256287A005C"
    "266C00182E3C00000100DEAC000CDEAC0014DEAC001C244B2848B9C9670624DC"
    "24DC60F608060000670A24FC5F435055703C24C008060001670C24FC5F43465F"
    "24FC00010000429A2485200B670421CB05A020074CDF7CFC4E7500000000")
FBSTAND_BSS = 128 * 8


def ci_path(folder, name):
    """folder/name, found whatever the case of each part (Hatari's
    emulated drive keeps the case a program writes, and the family's
    programs write lowercase names: the guidelines, 6.6); the path as
    given when nothing matches"""
    path = folder
    for part in name.replace("\\", "/").split("/"):
        cand = os.path.join(path, part)
        if not os.path.exists(cand) and os.path.isdir(path):
            for f in os.listdir(path):
                if f.lower() == part.lower():
                    cand = os.path.join(path, f)
                    break
        path = cand
    return path


def clock():
    """C:\\AUTO\\CLOCK.PRG's code for an ST, which has no clock: it sets the
    date and time to this computer's local time, as one does on a real ST
    from the Control Panel (a few seconds behind by the time it runs):
      move.w #date,-(sp); move.w #$2B,-(sp); trap #1; addq.l #4,sp   Tsetdate
      move.w #time,-(sp); move.w #$2D,-(sp); trap #1; addq.l #4,sp   Tsettime
      move.l #both,-(sp); move.w #22,-(sp); trap #14; addq.l #6,sp   Settime
      clr.w -(sp); trap #1                                            Pterm0"""
    t = time.localtime(time.time() + 5)
    date = (t.tm_year - 1980) << 9 | t.tm_mon << 5 | t.tm_mday
    tod = t.tm_hour << 11 | t.tm_min << 5 | t.tm_sec // 2
    return (struct.pack(">HHHHHH", 0x3F3C, date, 0x3F3C, 0x2B, 0x4E41, 0x588F) +
            struct.pack(">HHHHHH", 0x3F3C, tod, 0x3F3C, 0x2D, 0x4E41, 0x588F) +
            struct.pack(">HIHHHH", 0x2F3C, date << 16 | tod, 0x3F3C, 22, 0x4E4E, 0x5C8F) +
            struct.pack(">HH", 0x4267, 0x4E41))


def write_prg(path, code, bss=0):
    """a TOS program of code alone (no data, no relocation), with bss bytes of BSS"""
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(struct.pack(">HIIIIIIH", 0x601A, len(code), 0, bss, 0, 0, 0, 0) + code + bytes(4))

# TOS 4's desktop file with the screen mode in the #E line's 5th and 6th
# values (Hatari's own TOS 2+ NEWDESK.INF otherwise)
NEWDESK = ("#a000000\r\n#b000000\r\n#c7770007000600070055200505552220770557075055507703111103\r\n"
           "#d                                             \r\n"
           "#K 4F 53 4C 00 46 42 43 57 45 58 00 00 00 00 00 00 00 00 00 00 00 00 00 52 00 00 4D 56 50 00 @\r\n"
           "#E 18 01 00 06 %02X %02X \r\n#Q 41 40 43 40 43 40 \r\n"
           "#W 00 00 02 0B 26 09 00 @\r\n#W 00 00 0A 0F 1A 09 00 @\r\n#W 00 00 0E 01 1A 09 00 @\r\n"
           "#W 00 00 04 07 26 0C 00 @\r\n#W 00 00 0C 0B 26 09 00 @\r\n#W 00 00 08 0F 1A 09 00 @\r\n"
           "#W 00 00 06 01 1A 09 00 @\r\n#N FF 04 000 @ *.*@ @ \r\n#D FF 01 000 @ *.*@ @ \r\n"
           "#G 03 FF 000 *.APP@ @ @ \r\n#G 03 FF 000 *.PRG@ @ @ \r\n#Y 03 FF 000 *.GTP@ @ @ \r\n"
           "#P 03 FF 000 *.TTP@ @ @ \r\n#F 03 04 000 *.TOS@ @ @ \r\n#M 00 01 00 FF C HARD DISK@ @ \r\n"
           "#M 00 00 00 FF A FLOPPY DISK@ @ \r\n#M 01 00 00 FF B FLOPPY DISK@ @ \r\n"
           "#T 00 03 02 FF   TRASH@ @ \r\n")


def emutos():
    """EmuTOS 1.4's 512 KB image (US), fetched once and checked"""
    cache = os.path.join(os.path.expanduser("~"), ".cache", "aera", "emutos-1.4")
    img = os.path.join(cache, EMUTOS[2])
    if not os.path.exists(img):
        os.makedirs(cache, exist_ok=True)
        z = os.path.join(cache, "emutos.zip")
        urllib.request.urlretrieve(EMUTOS[0], z)
        if hashlib.sha256(open(z, "rb").read()).hexdigest() != EMUTOS[1]:
            sys.exit("machines.py: %s is not the expected EmuTOS 1.4" % EMUTOS[0])
        with zipfile.ZipFile(z) as f:
            name = next(n for n in f.namelist() if n.endswith("/" + EMUTOS[2]))
            with f.open(name) as src, open(img, "wb") as dst:
                shutil.copyfileobj(src, dst)
    return img


def xvfb_stop(p, timeout=10):
    """end an Xvfb xvfb() started and wait for it to be gone (terminate alone
    returns while its socket still answers: the next rig took it for a
    display and Hatari found no X; EMail, 8 Nov 2026). None is fine."""
    if p is None:
        return
    p.terminate()
    try:
        p.wait(timeout)
    except subprocess.TimeoutExpired:
        p.kill()
        p.wait()


def xvfb(display, size="1024x768x24", timeout=20):
    """An X display for a rig: None when one answers on display already,
    else the Xvfb started on it, once it answers (Hatari started on a
    display that isn't up yet hangs and prints nothing; a fixed sleep was
    too short on a slow CI runner: EHypView found it)"""
    env = dict(os.environ, DISPLAY=display)

    def up():
        try:
            return subprocess.run(["xdpyinfo"], env=env, capture_output=True).returncode == 0
        except FileNotFoundError:   # no xdpyinfo: the server's socket answers
            # (a socket left by an Xvfb that was killed is only a file:
            # taken for a display, the rig's xdotool found no window)
            # (and a dying Xvfb's socket still answers for a moment: its lock
            # must name a process that is alive, EMail 8 Nov 2026)
            n = display.lstrip(":").split(".")[0]
            try:
                os.kill(int(open("/tmp/.X%s-lock" % n).read().strip()), 0)
            except (OSError, ValueError):
                return False
            sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            try:
                sock.connect("/tmp/.X11-unix/X" + n)
                return True
            except OSError:
                return False
            finally:
                sock.close()
    if up():
        return None
    # a lock left by an Xvfb that was killed (its process gone) keeps a new
    # one from starting: "Xvfb didn't start" (EMail, 26 Oct 2026)
    n = display.lstrip(":").split(".")[0]
    lock = "/tmp/.X%s-lock" % n
    try:
        pid = int(open(lock).read().strip())
        os.kill(pid, 0)
    except (OSError, ValueError):
        for f in (lock, "/tmp/.X11-unix/X" + n):
            try:
                os.remove(f)
            except OSError:
                pass
    p = subprocess.Popen(["Xvfb", display, "-screen", "0", size],
                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    end = time.time() + timeout
    while not up():
        if p.poll() is not None or time.time() > end:
            p.kill()
            sys.exit("machines.py: Xvfb on %s didn't start" % display)
        time.sleep(0.1)
    return p


def tos_version(path):
    v = struct.unpack(">H", open(path, "rb").read(4)[2:4])[0]
    return "%x.%02x" % (v >> 8, v & 0xFF)


class Machine:
    def __init__(self, spec, hd):
        name, _, screen = spec.partition(":")
        if name not in MACHINES:
            sys.exit("machines.py: no machine %r (%s)" % (name, ", ".join(MACHINES)))
        self.name, self.hd = name, os.path.abspath(hd)
        self.what, self.base, screens, real = MACHINES[name]
        self.screen = screen or screens[0]
        if self.screen not in screens:
            sys.exit("machines.py: %s has no screen %r (%s)" % (name, screen, ", ".join(screens)))
        tosdir = os.environ.get("AERA_TOS", os.path.join(os.path.expanduser("~"), ".aera", "tos"))
        path = os.path.join(tosdir, real) if real else ""
        self.real = bool(real) and tosdir != "emutos" and os.path.exists(path)
        self.tos = path if self.real else emutos()
        self.home = self.hd.rstrip("/") + ".home"
        # Hatari's sound: off unless a rig sets a rate (m.sound = 48000, or
        # AERA_SOUND=48000): with it off the Falcon's DMA never moves, and a
        # program timing itself by its sound's place waits for ever (EVideo,
        # 8 Dec 2026). SDL's dummy driver plays it (env())
        self.sound = int(os.environ.get("AERA_SOUND") or 0) or None

    def describe(self):
        return "%s:%s, %s" % (self.name, self.screen,
                              "TOS " + tos_version(self.tos) if self.real else "EmuTOS 1.4") + \
            (", a stand-in (a 68060 Falcon with FireTOS's cookies), not a FireBee"
             if self.name == "FireBee" else "") + \
            (", a stand-in (a 68060 Falcon, no _CF_), not a CT63" if self.name == "CT63" else "") + \
            (" (640x200 on RGB: EmuTOS panics at 640x480)" if self.name in STANDIN_060 and self.screen in FIREBEE_MODE
             else "") + \
            ("; with " + ", ".join(self.with_accs) if getattr(self, "with_accs", None) else "") + \
            ("; NVDI" if self.has_nvdi() else "") + \
            (" (the reference configuration)" if "%s:%s" % (self.name, self.screen) == ERZ_MACHINE and self.real and
             self.has_nvdi() else "")

    def args(self):
        """Hatari's arguments; also writes the machine's own settings"""
        os.makedirs(self.hd, exist_ok=True)
        if nvdi_asked() and self.nvdi_wanted() and not self.nvdi():
            sys.exit("machines.py: AERA_WITH_NVDI, but no NVDI here")
        if os.environ.get("AERA_WITH_ACCS"):
            self.accs([a for a in os.environ["AERA_WITH_ACCS"].split(",") if a.strip()])
        cfg = os.path.join(self.home, ".config", "hatari")
        os.makedirs(cfg, exist_ok=True)
        nv = bytearray(50)                  # the TT's and Falcon's NVRAM, past the clock
        if self.name.startswith("Falcon") or self.name in STANDIN_060:
            mode = FIREBEE_MODE.get(self.screen, FALCON_MODE[self.screen]) if self.name in STANDIN_060 \
                else FALCON_MODE[self.screen]
            nv[14:16] = struct.pack(">H", mode)
            inf = os.path.join(self.hd, "NEWDESK.INF")
            if self.real and not os.path.exists(inf):
                with open(inf, "w", newline="") as f:
                    f.write(NEWDESK % (mode >> 8, mode & 0xFF))
        if self.name.startswith("ST"):
            write_prg(os.path.join(self.hd, "AUTO", "CLOCK.PRG"), clock())
        if self.real:
            write_prg(os.path.join(self.hd, "AUTO", "BOOTC.PRG"), BOOTC)
        if self.name == "FireBee":
            write_prg(os.path.join(self.hd, "AUTO", "FBSTAND.PRG"), FBSTAND, FBSTAND_BSS)
        s = sum(nv[:48]) & 0xFF
        nv[48], nv[49] = ~s & 0xFF, s
        with open(os.path.join(cfg, "hatari.nvram"), "wb") as f:
            f.write(nv)
        # under NVDI, TOS's memory count as well (TOS 4.04 on Falcon-4 was
        # still counting after 45 s): fast-boot skips it
        fast = ["--fast-boot", "yes"] if self.has_nvdi() else []
        fb_rgb = ["--monitor", "rgb"] if self.name in STANDIN_060 and self.screen in FIREBEE_MODE else []
        return (["--tos", self.tos] + self.base + SCREENS[self.screen] + fb_rgb +
                ["--harddrive", self.hd, "--gemdos-drive", "C", "--sound", str(self.sound or "off"),
                 "--confirm-quit", "no"] + fast)

    def has_nvdi(self):
        """NVDI on this machine's C:, or coming at its boot (AERA_WITH_NVDI for it, NVDI here): describe() before
        args() says so too (EHypView, 17 Nov 2026)"""
        return os.path.exists(os.path.join(self.hd, "AUTO", "NVDI.PRG")) or \
            bool(nvdi_asked() and self.nvdi_wanted() and nvdi_here())

    def nvdi_wanted(self):
        """AERA_WITH_NVDI's machines: the Falcons, or the families AERA_NVDI_ON names (\"Falcon,TT\": the gate's TT
        row with NVDI, 17 Nov 2026). Never the FireBee stand-in"""
        fams = [f.strip() for f in (os.environ.get("AERA_NVDI_ON") or "Falcon").split(",") if f.strip()]
        return self.name not in STANDIN_060 and any(self.name.startswith(f) for f in fams)

    def nvdi(self):
        """the NVDI copy on C: (see above): True, or False when it isn't here"""
        src = os.environ.get("AERA_NVDI", os.path.join(os.path.expanduser("~"), ".aera", "nvdi", "x"))
        need = [os.path.join("auto", "nvdi.prg"), "nvdi.inf", "ASSIGN.SYS", "gemsys", "btfonts"]
        missing = [n for n in need if not os.path.exists(os.path.join(src, n))]
        if missing:
            if len(missing) < len(need):        # NVDI stops at its banner without GEMSYS
                print("machines.py: NVDI in %s lacks %s" % (src, ", ".join(missing)), file=sys.stderr)
            return False
        os.makedirs(os.path.join(self.hd, "AUTO"), exist_ok=True)
        shutil.copy(os.path.join(src, "auto", "nvdi.prg"), os.path.join(self.hd, "AUTO", "NVDI.PRG"))
        shutil.copy(os.path.join(src, "nvdi.inf"), os.path.join(self.hd, "NVDI.INF"))
        shutil.copy(os.path.join(src, "ASSIGN.SYS"), os.path.join(self.hd, "ASSIGN.SYS"))
        gemsys = os.path.join(self.hd, "GEMSYS")
        os.makedirs(gemsys, exist_ok=True)
        for f in os.listdir(os.path.join(src, "gemsys")):
            if os.path.isfile(os.path.join(src, "gemsys", f)):
                shutil.copy(os.path.join(src, "gemsys", f), os.path.join(gemsys, f.upper()))
        fonts = os.path.join(self.hd, "BTFONTS")
        if not os.path.exists(fonts):
            shutil.copytree(os.path.join(src, "btfonts"), fonts)
        if not getattr(self, "_nvdi_atexit", False):
            self._nvdi_atexit = True
            atexit.register(self.nvdi_remove)      # the NVDI copy is never left in a hd a rig keeps
        return True

    def nvdi_remove(self):
        """the NVDI copy taken out of the hd again (the rule: never in a kept hd, nor in git or a release):
        called when the rig's process ends, so a run's kept work directory has none of it"""
        for n in (os.path.join("AUTO", "NVDI.PRG"), "NVDI.INF", "ASSIGN.SYS"):
            try:
                os.remove(os.path.join(self.hd, n))
            except OSError:
                pass
        for n in ("GEMSYS", "BTFONTS"):
            shutil.rmtree(os.path.join(self.hd, n), ignore_errors=True)

    # the accessories, by program: (the Falcon's and TT's, the ST's); one
    # file for every Atari since TLS.OVL (the guidelines, 7.4: ECal 2.25,
    # EContact 1.64)
    ACCS = {"ECal": ("ECAL.ACC", "ECAL.ACC"), "EContact": ("ECONTACT.ACC", "ECONTACT.ACC"),
            "EHypView": ("EHYPVIEW.ACC", "EHYPVIEW.ACC")}

    def accs(self, apps):
        """the family's accessories alongside (see above); returns what was put
        on C:, e.g. ["ECal v2.16"]"""
        sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
        import hubonly
        hubonly.require("machines.py accs()")
        os.makedirs(self.hd, exist_ok=True)
        done = []
        for app in apps:
            app = app.strip()
            if app not in self.ACCS:
                sys.exit("machines.py: no accessory for %r (%s)" % (app, ", ".join(self.ACCS)))
            names = self.ACCS[app]
            f = names[1] if self.name.startswith("ST") else names[0]
            if any(os.path.exists(os.path.join(self.hd, n)) for n in names):
                continue                    # the rig's own
            cache = os.path.join(os.path.expanduser("~"), ".cache", "aera", "accs", app)
            os.makedirs(cache, exist_ok=True)
            subprocess.run([sys.executable, os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                                         "getrelease.py"), app, cache, f],
                           check=True, stdout=subprocess.DEVNULL)
            shutil.copy(os.path.join(cache, f), os.path.join(self.hd, f))
            stem = names[0][:-4]
            os.makedirs(os.path.join(self.hd, stem), exist_ok=True)
            inf = os.path.join(self.hd, stem + ".INF")
            if not os.path.exists(inf):
                with open(inf, "w", newline="") as fh:
                    fh.write("[OPTIONS]\r\nFOLDER=C:\\%s\r\n" % stem)
            tag = open(os.path.join(cache, app.upper() + ".VERSION")).read().strip()
            done.append("%s %s" % (app, tag))
        self.with_accs = done
        return done

    def network(self, rate=None, hold_ms=None, block=False, pool=None, udp_drop=0, udp_swap=0):
        """FAKESTNG and its bridge; Hatari's serial arguments. hold_ms (or
        AERA_FAKESTING_HOLDMS): interrupts held off that long a packet.
        pool (or AERA_FAKESTING_POOL): the biggest output buffer TCP_open
        gives, in bytes (E_NOMEM above it, as a small ALLOCMEM pool).
        block: the block transport (fakesting.c, at the top), through two
        files in C:\\AUTO instead of the serial port, for a rig that needs
        a real network card's speed (pace its server to the rate wanted);
        no serial arguments then. udp_drop=N loses every Nth datagram on
        its way to the Atari, udp_swap=N sends every Nth after the next
        (serial_bridge.py's FAKESTING_UDPDROP and FAKESTING_UDPSWAP)"""
        fs = os.path.join(os.path.dirname(os.path.abspath(__file__)), "fakesting")
        prg = os.path.join(fs, "FAKESTNG.PRG")
        subprocess.run(["make", "-s", "-C", fs], check=True)     # rebuilt when its source changed
        os.makedirs(os.path.join(self.hd, "AUTO"), exist_ok=True)
        shutil.copy(prg, os.path.join(self.hd, "AUTO", "FAKESTNG.PRG"))
        if hold_ms is None and os.environ.get("AERA_FAKESTING_HOLDMS"):
            hold_ms = int(os.environ["AERA_FAKESTING_HOLDMS"])
        if pool is None and os.environ.get("AERA_FAKESTING_POOL"):
            pool = int(os.environ["AERA_FAKESTING_POOL"])
        inf = os.path.join(self.hd, "FAKESTNG.INF")
        if hold_ms or pool:
            with open(inf, "w", newline="") as fh:
                fh.write(("HOLDMS=%d\r\n" % hold_ms if hold_ms else "") + ("POOL=%d\r\n" % pool if pool else ""))
        elif os.path.exists(inf):
            os.remove(inf)
        blk = [os.path.join(self.hd, "AUTO", n) for n in ("FAKESTNG.TX", "FAKESTNG.RX")]
        for p in blk:
            if os.path.exists(p):
                os.remove(p)
        benv = dict(os.environ)
        if udp_drop:
            benv["FAKESTING_UDPDROP"] = str(udp_drop)
        if udp_swap:
            benv["FAKESTING_UDPSWAP"] = str(udp_swap)
        if block:
            for p in blk:
                open(p, "wb").close()
            self.bridge = subprocess.Popen([sys.executable, os.path.join(fs, "serial_bridge.py")] + blk +
                                           ["--block"] + (["--rate", str(rate)] if rate else []),
                                           stderr=open(self.hd.rstrip("/") + ".bridge.log", "w"), env=benv)
            return []
        out, inp = self.hd.rstrip("/") + ".st_out", self.hd.rstrip("/") + ".st_in"
        for p in (out, inp):
            if os.path.exists(p):
                os.remove(p)
            os.mkfifo(p)
        self.bridge = subprocess.Popen([sys.executable, os.path.join(fs, "serial_bridge.py"), out, inp] +
                                       (["--rate", str(rate)] if rate else []),
                                       stderr=open(self.hd.rstrip("/") + ".bridge.log", "w"), env=benv)
        return ["--rs232-out", out, "--rs232-in", inp]

    def stop(self):
        if getattr(self, "bridge", None):
            self.bridge.kill()
            self.bridge.wait()
            self.bridge = None

    def env(self, env=None):
        e = dict(os.environ if env is None else env)
        e["HOME"] = self.home
        e.setdefault("SDL_VIDEODRIVER", "dummy")
        e.setdefault("SDL_AUDIODRIVER", "dummy")
        return e


def main(argv):
    if len(argv) < 2 or argv[1] not in ("list", "args", "run"):
        sys.exit(__doc__)
    if argv[1] == "list":
        for name, (what, _, screens, real) in MACHINES.items():
            print("%-7s %s\n        screens: %s; real TOS: %s" % (name, what, ", ".join(screens),
                                                                  real or "none, EmuTOS always"))
        return
    m = Machine(argv[2], argv[3])
    a = m.args()
    print(m.describe(), file=sys.stderr)
    if argv[1] == "args":
        print("\n".join(a))
    else:
        os.execvpe("hatari", ["hatari"] + a + argv[4:], m.env())


if __name__ == "__main__":
    main(sys.argv)
