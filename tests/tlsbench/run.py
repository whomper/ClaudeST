#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""TLSBENCH.PRG (make) on a boot of one of the family's machines: a TLS
record's ChaCha20, Poly1305, the whole ChaCha20-Poly1305 open, AES-128
CTR and GHASH, each over 8 records of 16 KB. Prints each step's time,
KB/s and cycles a byte (at the machine's clock), and the sums (which
must not change with the code); tlsc_random and tlsc_random_fast for 64
bytes, the time and cycles a call; exit 1 when it didn't end.

    run.py WORK MACHINE [PRG]
"""
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "speed"))
import speed  # noqa: E402

pos = [x for x in sys.argv[1:] if not x.startswith("--")]
if len(pos) < 2:
    sys.exit(__doc__)
prg = pos[2] if len(pos) > 2 else os.path.join(HERE, "build", "TLSBENCH.PRG")
r = speed.Rig(pos[0], pos[1], display=os.environ.get("RIG_DISPLAY", ":96"))
try:
    r.put(prg, "")
    r.start("C:\\" + os.path.basename(prg), ready="TLB done", boot=900)
    desc = r.describe()
    lines = [l[4:] for l in r.console().splitlines() if l.startswith("TLB ")]
finally:
    r.stop()
args = r.m.args()
mhz = int(args[args.index("--cpuclock") + 1]) if "--cpuclock" in args else 8
print("a TLS record's work on the CPU, on", desc)
for l in lines:
    m = re.match(r"(\w+) (\d+) ms (\d+) KB/s sum (\w+)", l)
    if m:
        ms = int(m.group(2))
        cpb = ms / 1000.0 * mhz * 1e6 / (8 * 16384)
        print("  %-7s %6d ms  %5s KB/s  %5.0f cycles a byte  sum %s" % (m.group(1), ms, m.group(3), cpb, m.group(4)))
    m = re.match(r"call (\w+) (\d+) calls (\d+) ms sum (\w+)", l)
    if m:
        n, ms = int(m.group(2)), int(m.group(3))
        print("  %-7s %6d ms  %5d calls  %7.2f ms a call  %7.0f cycles a call" %
              (m.group(1), ms, n, ms / n, ms / 1000.0 * mhz * 1e6 / n))
sys.exit(0 if "done" in lines else 1)
