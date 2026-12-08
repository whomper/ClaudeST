#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""test_libm's answers on each machine against the host's: the same x, the
answer at most 2 units in the last place apart (musl's tanh is within 2: the
host's C library is closer; both NaN, or the same bits,
count as the same). compare.py HOST.txt OTHER.txt ..."""
import struct
import sys


def rows(p):
    return [line.split() for line in open(p) if line.strip()]


def ulps(a, b):
    if a == b:
        return 0
    da, db = (struct.unpack(">d", bytes.fromhex(h))[0] for h in (a, b))
    if da != da and db != db:
        return 0
    ia, ib = (int(h, 16) for h in (a, b))
    if (ia >> 63) != (ib >> 63):
        return 1 << 62
    return abs(ia - ib)


host = rows(sys.argv[1])
failed = 0
for p in sys.argv[2:]:
    other = rows(p)
    bad = 0
    if len(other) != len(host):
        print("FAIL %s: %d answers, the host %d" % (p, len(other), len(host)))
        failed += 1
        continue
    for h, o in zip(host, other):
        u = ulps(h[2], o[2]) if h[:2] == o[:2] else 1 << 62
        if u > 2:
            bad += 1
            if bad <= 5:
                print("  %s: %s(%s) %s, the host %s" % (p, h[0], h[1], o[2], h[2]))
    print("%s %s: %d answers, %d more than 2 ulp from the host's" % ("ok  " if not bad else "FAIL", p, len(other), bad))
    failed += bad > 0
print("libm: %s" % ("all passed" if not failed else "FAILED"))
sys.exit(1 if failed else 0)
