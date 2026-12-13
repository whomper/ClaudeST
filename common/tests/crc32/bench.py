#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""CRCB.PRG (crc32.c before) and CRCA.PRG (this tree's), made by make bench,
each on a boot of its own of one of the family's machines: 256 KB from an
even address and from an odd one, 3 times each. Prints the times and the
cycles a byte (the machine's clock times the time over the bytes), and exit
1 when a CRC differs between the two or a program didn't end.

    bench.py WORK MACHINE MHZ          (ST 8, Falcon-4 16)
"""
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "speed"))
import speed  # noqa: E402

if len(sys.argv) < 4:
    sys.exit(__doc__)
work, machine, mhz = sys.argv[1], sys.argv[2], float(sys.argv[3])
got, desc = {}, ""
for name in ("CRCB", "CRCA"):
    r = speed.Rig(os.path.join(work, name), machine, display=os.environ.get("RIG_DISPLAY", ":95"))
    try:
        r.put(os.path.join(HERE, "build", name + ".PRG"))
        r.start("C:\\%s.PRG" % name, ready="CRB done", boot=600)
        desc = r.describe()
        got[name] = [l[4:] for l in r.console().splitlines() if l.startswith("CRB ")]
    finally:
        r.stop()
print("crc32_update on", desc)
bad = 0
rows = {}
for name in ("CRCB", "CRCA"):
    if "done" not in got.get(name, []):
        print("  %s didn't end" % name)
        bad = 1
    for l in got.get(name, []):
        m = re.match(r"(\w+) (\d+) bytes: (\d+) (\d+) (\d+) ms, crc (\w+)", l)
        if m:
            ms = min(int(m.group(i)) for i in (3, 4, 5))
            rows.setdefault(m.group(1), {})[name] = (ms, ms * mhz * 1000.0 / int(m.group(2)), m.group(6))
for where, v in sorted(rows.items()):
    b, a = v.get("CRCB"), v.get("CRCA")
    same = b and a and b[2] == a[2]
    bad |= not same
    print("  %-4s address: before %s, after %s, %s" % (
        where, "%d ms (%.0f cycles a byte)" % b[:2] if b else "-", "%d ms (%.0f cycles a byte)" % a[:2] if a else "-",
        "the same CRC" if same else "CRC DIFFERS"))
sys.exit(bad)
