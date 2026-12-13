#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""busy_idle's turns with conn_flowing under FreeMiNT and XaAES
(../xaaes/run.py, `make base` there once): FLOWT.PRG takes turns as an app
does while data flows (timer 0) and while it waits for data (5 ms), with
TICK.PRG beside it on a 20 ms timer. Passes when TICK keeps at least half
its rate while FLOWT is asleep in each phase: other programs get their
turns. FLOWT's own turns a second are said for each: the waiting phase is
busy_idle as before conn_flowing (5 ms), the spin phase timer 0 with no
work, what a wait would be if the hint stayed set. XaAES answers both as
often (some 510 a second on the TT, 9 Dec 2026): a turn there costs the
same either way, and TICK keeps its 50 a second through all four.

    make prg && python3 run.py WORK [--machine tt|falcon]
"""
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
XA = os.environ.get("XAAES_RUN") or os.path.join(HERE, "..", "xaaes", "run.py")
ETOS = os.path.expanduser("~/.cache/aera/emutos-1.4/etos512us.img")

work = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else "/tmp/flowturn")
machine = sys.argv[sys.argv.index("--machine") + 1] if "--machine" in sys.argv else "tt"
subprocess.run([sys.executable, XA, work, ETOS, os.path.join(HERE, "build", "FLOWT.PRG"),
                "--copy", os.path.join(HERE, "build", "TICK.PRG"), "--cnf", "run c:\\TICK.PRG",
                "--machine", machine, "--steps", "until FLOWT done 300"], check=False)
log = open(os.path.join(work, "hatari.log"), "rb").read().decode("latin-1")
ticks = [(int(t), int(n)) for t, n in re.findall(r"TICK (\d+) (\d+)", log)]
phases = {}
for name, t0 in re.findall(r"FLOWT (\w+) from (\d+)", log):
    m = re.search(r"FLOWT %s to (\d+) turns (\d+)" % name, log)
    if m:
        phases[name] = (int(t0), int(m.group(1)), int(m.group(2)))


def tick_rate(t0, t1):
    """TICK's turns a second between two of FLOWT's times"""
    inside = [(t, n) for t, n in ticks if t0 <= t <= t1]
    if len(inside) < 2:
        return 0.0
    (ta, na), (tb, nb) = inside[0], inside[-1]
    return (nb - na) * 1000.0 / max(tb - ta, 1)


fails = 0
if set(phases) != {"asleep", "flowing", "waiting", "spin"}:
    print("FAIL: FLOWT's phases not all said:", sorted(phases))
    sys.exit(1)
base = tick_rate(*phases["asleep"][:2])
for name in ("asleep", "flowing", "waiting", "spin"):
    t0, t1, turns = phases[name]
    rate = tick_rate(t0, t1)
    own = turns * 1000.0 / max(t1 - t0, 1)
    ok = rate >= base / 2
    fails += not ok
    print("%s %s: TICK %.1f turns/s (alone %.1f), FLOWT %.1f turns/s" % ("ok  " if ok else "FAIL", name, rate, base, own))
print("all passed" if not fails else "FAILED")
sys.exit(1 if fails else 0)
