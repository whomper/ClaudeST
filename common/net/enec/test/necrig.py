#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""NECDUPLX.TTP in Hatari with the EtherNEC model (hatari/enec.c) and its
93C46, kept in a file between boots (HATARI_ENEC_EEPROM): one floppy, the
program in AUTO, NECDUPLX.INF (NATFEATS=1, DO=, YES=) written before each
boot. No network: the model's wire is left unanswered.

    python3 necrig.py [--hatari HATARI] [--machine ST|Falcon-4]... [--high]

--high: the model's EEPROM with each even byte in its word's high half
(HATARI_ENEC_EEHIGH), the other byte order NECDUPLX must find.

The steps: a card in full duplex shown and copied (NECEEPRM.BAK); HALF
answered N (nothing written); HALF answered Y (CONFIG3 $50 -> $10 after the
auto-load, only word 1 changed); a new boot sees half duplex from the
EEPROM and keeps the first copy (NECEEPRM.PRE beside it); RESTORE (back to
$50, the EEPROM as at first); FULL with full duplex already (nothing to do);
then the refusals: NECEEPRM.BAK of another card for RESTORE, an EEPROM that
reads all $FF."""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ENEC = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import run as enecrun  # noqa: E402

MTENV = dict(os.environ, MTOOLS_SKIP_CHECK="1")
HIGH = False


def mcopy(img, src, dst):
    subprocess.run(["mcopy", "-o", "-i", img, src, "::" + dst], check=True, env=MTENV)


def mread(img, name, tmp):
    out = os.path.join(tmp, "got")
    if os.path.exists(out):
        os.remove(out)
    r = subprocess.run(["mcopy", "-o", "-i", img, "::" + name, out], env=MTENV, capture_output=True)
    if r.returncode:
        return None
    with open(out, "rb") as f:
        return f.read()


def boot(hatari, machine, img, eeprom, tmp, do, yes, timeout=180):
    inf = os.path.join(tmp, "NECDUPLX.INF")
    with open(inf, "w") as f:
        f.write("NATFEATS=1\r\nDO=%s\r\nYES=%d\r\n" % (do, yes))
    mcopy(img, inf, "NECDUPLX.INF")
    args, tos = enecrun.MACHINES[machine]
    env = dict(os.environ, HOME=tmp, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy",
               HATARI_ENEC="47311,47312", HATARI_ENEC_FUDUP="1", HATARI_ENEC_EEPROM=eeprom)
    if HIGH:
        env["HATARI_ENEC_EEHIGH"] = "1"
    cmd = [hatari, "--confirm-quit", "no", "--natfeats", "yes", "--sound", "off", "--fast-forward", "yes",
           "--tos", os.path.join(enecrun.TOS, tos), "--disk-a", img, "--log-level", "error",
           "--statusbar", "no", "-z", "1"] + args
    p = subprocess.Popen(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                         errors="replace", bufsize=1)
    out, t0 = [], time.time()
    try:
        while time.time() - t0 < timeout:
            line = p.stdout.readline()
            if not line:
                break
            line = line.rstrip()
            if line:
                out.append(line)
                print("  %s %s: %s" % (machine, do, line), flush=True)
            if "NECDUPLX done" in line:
                break
    finally:
        p.terminate()
        try:
            p.wait(5)
        except subprocess.TimeoutExpired:
            p.kill()
    return "\n".join(out)


def rom(eeprom):
    with open(eeprom, "rb") as f:
        return f.read()


def one(hatari, machine):
    tmp = tempfile.mkdtemp()
    img = os.path.join(tmp, "boot.st")
    eeprom = os.path.join(tmp, "eeprom.bin")
    subprocess.run(["mkfs.fat", "-C", "-F", "12", "-f", "2", "-r", "112", "-s", "2", "-S", "512", img, "720"],
                   check=True, capture_output=True)
    subprocess.run(["mmd", "-i", img, "::AUTO"], check=True, env=MTENV)
    mcopy(img, os.path.join(ENEC, "build", "NECDUPLX.TTP"), "AUTO/NECDUPLX.PRG")
    fails = []

    def check(what, cond):
        print("  %s %s: %s" % (machine, "ok  " if cond else "FAIL", what), flush=True)
        if not cond:
            fails.append(what)

    o = boot(hatari, machine, img, eeprom, tmp, "SHOW", 0)
    first = rom(eeprom)
    check("shown: the ID, page 3 reached, full duplex", "('Pp': an RTL8019AS)" in o and "reached" in o
          and "CONFIG3 now: $50, full duplex" in o and "CONFIG3 $50, CONFIG4 $00: full duplex" in o)
    check("the byte order found from the address", ("byte 00H in each word's %s half" % ("high" if HIGH else "low")) in o)
    bak = mread(img, "NECEEPRM.BAK", tmp)
    check("NECEEPRM.BAK the EEPROM, high byte first",
          bak is not None and bak == (first if HIGH else b"".join(first[i + 1:i + 2] + first[i:i + 1] for i in range(0, 128, 2))))

    o = boot(hatari, machine, img, eeprom, tmp, "HALF", 0)
    check("HALF answered N: nothing written", ("Word 01: $5000 -> $1000" if HIGH else "Word 01: $0050 -> $0010") in o and "Nothing changed" in o
          and rom(eeprom) == first)

    o = boot(hatari, machine, img, eeprom, tmp, "HALF", 1)
    now = rom(eeprom)
    check("HALF: written, read back, CONFIG3 $50 -> $10", "read back: as written" in o
          and "CONFIG3 $50 -> $10, half duplex" in o)
    check("HALF: only byte 02H changed", now[2] == 0x10 and now[:2] == first[:2] and now[3:] == first[3:])

    o = boot(hatari, machine, img, eeprom, tmp, "SHOW", 0)
    check("a new boot: half duplex from the EEPROM", "CONFIG3 now: $10, half duplex" in o)
    check("NECEEPRM.BAK kept, NECEEPRM.PRE beside it", "holds an earlier EEPROM" in o
          and mread(img, "NECEEPRM.BAK", tmp) == bak and mread(img, "NECEEPRM.PRE", tmp) is not None)

    o = boot(hatari, machine, img, eeprom, tmp, "RESTORE", 1)
    check("RESTORE: CONFIG3 $10 -> $50, the EEPROM as at first", "CONFIG3 $10 -> $50, full duplex" in o
          and rom(eeprom) == first)

    o = boot(hatari, machine, img, eeprom, tmp, "FULL", 1)
    check("FULL with full duplex already: nothing to do", "full duplex already" in o and rom(eeprom) == first)

    other = bytearray(bak)
    other[4:10] = bytes([0x12, 0x34, 0x56, 0x78, 0x9a, 0xbc])
    with open(os.path.join(tmp, "other"), "wb") as f:
        f.write(other)
    mcopy(img, os.path.join(tmp, "other"), "NECEEPRM.BAK")
    with open(eeprom, "wb") as f:	# a different EEPROM from the copy, so RESTORE would write
        f.write(first[:2] + b"\x10" + first[3:])
    o = boot(hatari, machine, img, eeprom, tmp, "RESTORE", 1)
    check("RESTORE refuses another card's copy", "doesn't hold this card's address" in o
          and rom(eeprom) == first[:2] + b"\x10" + first[3:])

    with open(eeprom, "wb") as f:
        f.write(b"\xff" * 128)
    o = boot(hatari, machine, img, eeprom, tmp, "HALF", 1)
    check("an EEPROM all $FF: refused", "reads all the same" in o and rom(eeprom) == b"\xff" * 128)
    shutil.rmtree(tmp)
    return fails


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--machine", action="append")
    ap.add_argument("--high", action="store_true")
    ap.add_argument("--hatari", default=os.path.join(ENEC, "build", "hatari-src", "hatari", "build", "src", "hatari"))
    a = ap.parse_args()
    global HIGH
    HIGH = a.high
    fails = []
    for m in a.machine or ["ST", "Falcon-4"]:
        print("== %s" % m, flush=True)
        fails += ["%s: %s" % (m, f) for f in one(a.hatari, m)]
    print("== %s" % ("all passed" if not fails else "FAILED: " + "; ".join(fails)))
    sys.exit(1 if fails else 0)


if __name__ == "__main__":
    main()
