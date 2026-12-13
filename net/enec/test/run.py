#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""ENEC.STX against AERANEC.STX under real STinG 1.26, in Hatari with an
EtherNEC on the cartridge port (hatari/), against this computer (root:
a TAP interface, hatari/wire.py):

    sudo python3 test/run.py [--machine ST|Falcon-4] [--driver enec|aeranec]
                             [--size 4] [--sting DIR] [--enec FILE]
                             [--halfsw] [--full] [--stx FILE]

Each run boots a floppy: AUTO\\STING.PRG, AUTO\\STTEST.PRG, STING\\ with
TCP.STX, UDP.STX and the driver, DEFAULT.CFG (MSS 1460, window 5840,
THREADING 10: Delay 10) and ROUTE.TAB. STinG 1.26's files come from its
release (sting126.zip; --sting: the folder it was unpacked into), ENEC.STX
from the EtherNEC release (--enec). STTEST's lines come through NatFeats.
NETDROP=N and ARPFLUSH=S go to wire.py for the robustness runs.
--halfsw puts the card on a half-duplex switch port (the model's
HATARI_ENEC_HALFSW: the wire's time, deferral and collisions), --full the
card's EEPROM in full duplex (HATARI_ENEC_FUDUP; else half). --stx runs
another build of AERANEC.STX (an earlier one, for before and after). The last two
parts tick at 997 Hz on Timer A, as EPlay does, and print the tick's
longest gap ("ticking").
--eftp runs STTESTE.PRG instead: TCP in once as STTEST takes it, then three
times as EFTP takes it while it downloads (the program spinning on the
200 Hz clock through Supexec, a read at each step of it), the last with the
tick.
"""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ENEC = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(ENEC, "hatari"))
import wire  # noqa: E402

TOS = os.path.expanduser("~/.aera/tos")
MACHINES = {
    "ST": (["--machine", "st", "--memsize", "4", "--monitor", "mono"], "tos104us.img"),
    "Falcon-4": (["--machine", "falcon", "--cpuclock", "16", "--memsize", "4", "--ttram", "0",
                  "--addr24", "on", "--dsp", "emu", "--monitor", "vga"], "tos404.img"),
}

CFG = """ALLOCMEM    = 200000
ACTIVATE    = TRUE
THREADING   = 10
FRAG_TTL    = 60
ICMP_GMT    = -60
ICMP_AD     = 10
ICMP_FLAG   = 0
TCP_PORT    = 1024
MSS         = 1460
RCV_WND     = 5840
DEF_RTT     = 1500
DEF_TTL     = 64
TCP_ICMP    = 1
UDP_PORT    = 1024
UDP_ICMP    = 1
USERNAME    = atari
HOSTNAME    = atari
FULLNAME    = atari
NAMESERVER  = 192.168.77.10
DOMAIN      = local
DNS_CACHE   = 8
DNS_SAVE    = FALSE
"""


def floppy(path, sting, driver_file, driver_name, sttest, size):
    if os.path.exists(path):
        os.remove(path)
    subprocess.run(["mkfs.fat", "-C", "-F", "12", "-f", "2", "-r", "112", "-s", "2", "-S", "512",
                    path, "720"], check=True, capture_output=True)
    work = tempfile.mkdtemp()
    os.makedirs(os.path.join(work, "AUTO"))
    os.makedirs(os.path.join(work, "STING"))
    shutil.copy(os.path.join(sting, "AUTO", "STING.PRG"), os.path.join(work, "AUTO", "STING.PRG"))
    shutil.copy(sttest, os.path.join(work, "AUTO", "STTEST.PRG"))
    if CHAIN:
        shutil.copy(os.path.join(ENEC, "build", "CHAIN.PRG"), os.path.join(work, "AUTO", "CHAIN.PRG"))
    with open(os.path.join(work, "AUTO", "STING.INF"), "w") as f:
        f.write("A:\\STING\\\r\n")
    for x in ("TCP.STX", "UDP.STX"):
        shutil.copy(os.path.join(sting, "STING", x), os.path.join(work, "STING", x))
    shutil.copy(driver_file, os.path.join(work, "STING", driver_name))
    with open(os.path.join(work, "STING", "DEFAULT.CFG"), "w") as f:
        f.write(CFG.replace("\n", "\r\n"))
    with open(os.path.join(work, "STING", "ROUTE.TAB"), "w") as f:
        f.write("0.0.0.0\t\t0.0.0.0\t\tEtherNet\t0.0.0.0\r\n")
    env = dict(os.environ, MTOOLS_SKIP_CHECK="1")
    # AUTO's order is the directory's: STING.PRG first (CHAIN.PRG before it)
    subprocess.run(["mmd", "-i", path, "::AUTO", "::STING"], check=True, env=env)
    for d, names in (("AUTO", (["CHAIN.PRG"] if CHAIN else []) + ["STING.PRG", "STING.INF", "STTEST.PRG"]),
                     ("STING", ["TCP.STX", "UDP.STX", driver_name, "DEFAULT.CFG", "ROUTE.TAB"])):
        for n in names:
            subprocess.run(["mcopy", "-i", path, os.path.join(work, d, n), "::%s/%s" % (d, n)],
                           check=True, env=env)
    shutil.rmtree(work)


HALFSW = False
FULL = False
STX = None
STT = "STTEST.PRG"
CHAIN = False


def run(machine, driver, hatari, sting, enec, size, timeout=900):
    args, tos = MACHINES[machine]
    tmp = tempfile.mkdtemp()
    img = os.path.join(tmp, "boot.st")
    if driver == "enec":
        floppy(img, sting, enec, "ENEC.STX", os.path.join(ENEC, "build", STT), size)
    else:
        floppy(img, sting, STX or os.path.join(ENEC, "build", "AERANEC.STX"), "AERANEC.STX",
               os.path.join(ENEC, "build", STT), size)
    env = dict(os.environ, HOME=tmp, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy",
               HATARI_ENEC="%d,%d" % (wire.HATARI_PORT, wire.OUR_PORT))
    if HALFSW:
        env["HATARI_ENEC_HALFSW"] = "1"
    if FULL:
        env["HATARI_ENEC_FUDUP"] = "1"
    cmd = [hatari, "--confirm-quit", "no", "--natfeats", "yes", "--sound", "off", "--fast-forward", "no",
           "--tos", os.path.join(TOS, tos), "--disk-a", img, "--log-level", "error",
           "--statusbar", "no", "-z", "1"] + args
    t0 = time.time()
    p = subprocess.Popen(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, bufsize=1)
    out = []
    try:
        while time.time() - t0 < timeout:
            line = p.stdout.readline()
            if not line:
                break
            line = line.rstrip()
            if line:
                out.append(line)
                print("  %s/%s %.1f: %s" % (machine, driver, time.time() - t0, line), flush=True)
            if "STTEST done" in line or "never answered" in line or "didn't come on" in line:
                break
    finally:
        p.terminate()
        try:
            p.wait(5)
        except subprocess.TimeoutExpired:
            p.kill()
        for line in p.stdout.read().split("\n") if p.stdout else []:
            if line.strip():
                out.append(line.strip())
                print("  %s/%s: %s" % (machine, driver, line.strip()), flush=True)
    shutil.rmtree(tmp)
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--machine", action="append")
    ap.add_argument("--driver", action="append")
    ap.add_argument("--size", default="4")
    ap.add_argument("--hatari", default=os.path.join(ENEC, "build", "hatari-src", "hatari", "build", "src", "hatari"))
    ap.add_argument("--sting", required=True)
    ap.add_argument("--enec", required=True)
    ap.add_argument("--halfsw", action="store_true")
    ap.add_argument("--full", action="store_true")
    ap.add_argument("--stx")
    ap.add_argument("--eftp", action="store_true")
    ap.add_argument("--chain", action="store_true")
    a = ap.parse_args()
    global HALFSW, FULL, STX, STT, CHAIN
    CHAIN = a.chain
    if a.eftp:
        STT = "STTESTE.PRG"
    HALFSW, FULL, STX = a.halfsw, a.full, a.stx and os.path.abspath(a.stx)
    stats = wire.start(lambda m: print("  wire:", m, flush=True))
    res = {}
    for m in a.machine or ["ST", "Falcon-4"]:
        for d in a.driver or ["enec", "aeranec"]:
            before = dict(stats)
            print("== %s, %s" % (m, d), flush=True)
            out = run(m, d, a.hatari, a.sting, a.enec, a.size)
            delta = {k: stats[k] - before[k] for k in stats if isinstance(stats[k], int)}
            print("  wire: %s; %s" % (delta, stats["ping"]), flush=True)
            stats["ping"] = ""
            res[(m, d)] = (out, delta)
    print("== summary")
    for (m, d), (out, delta) in res.items():
        kb = [x.split("KB/s ")[1] for x in out if "KB/s" in x]
        print("%-9s %-8s KB/s out,in,out,in: %s, ticking in,out: %s  resent by the Atari %d, to it %d" %
              (m, d, ",".join(kb[:4]), ",".join(kb[4:]), delta["resent_by_atari"], delta["resent_to_atari"]))
        for x in out:
            if "longest gap" in x or "deferred" in x or "EFTP's way" in x:
                print("    " + x.split(": ", 1)[-1] if ": enec" not in x else "    " + x)


if __name__ == "__main__":
    main()
