#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""Every Devconnect in the files named (atari/snd.c, and a program's own
work at the matrix: EPlay's snddsp.c) that can play on the external clock
and names the codec (DAC) goes through snd_to_dac (atari/sndroute.h), but
for the two that are not the music: the external clock's measure (its
codec's adder off) and an FDI's lines set as Cubase Audio sets them. A WAV
or AIFF the DMA played on the FDI's clock went to the codec as well (EPlay
1.69), and the Falcon's analogue output gave digital noise.

route.py [--plays N] FILE...: at least N plays through snd_route (1): the
DMA's in snd.c, a program's DSP through snd_connect."""
import re
import sys

args_in = sys.argv[1:]
need = 1
if args_in[:1] == ["--plays"]:
    need = int(args_in[1])
    args_in = args_in[2:]
files = args_in or ["atari/snd.c"]
bad = 0
n = 0
for fn in files:
    src = open(fn).read()
    n += src.count("snd_route(DMAPLAY,") + src.count("snd_connect(DSPXMIT,")
    for m in re.finditer(r"Devconnect\(([^;]*)\);", src):
        args = m.group(1)
        line = "%s:%d" % (fn, src.count("\n", 0, m.start()) + 1)
        if "DAC" not in args or ("ext" not in args and "CLKEXT" not in args):
            continue
        if "snd_to_dac(" in args:
            print("ok    %s: through snd_to_dac" % line)
        elif "feed == 2" in args:
            print("ok    %s: the external clock's measure (the codec's adder off)" % line)
        elif args.startswith("DSPXMIT, DAC | EXTOUT, CLKEXT, 1,"):
            print("ok    %s: the FDI's lines set, as Cubase Audio does" % line)
        else:
            print("FAIL  %s: the codec on the external clock: %s" % (line, args))
            bad += 1
if n < need:
    print("FAIL  %d plays through snd_route, not %d" % (n, need))
    bad += 1
else:
    print("ok    %d plays through snd_route (the DAC given the ADC, its adder off, on the port alone)" % n)
print("route: %s" % ("%d failed" % bad if bad else "all passed"))
sys.exit(1 if bad else 0)
