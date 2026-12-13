#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""mkg711.py [OUT]: src/g711.c, G.711's u-law and A-law codes decoded to 16-bit
samples (ITU-T G.711, as FFmpeg's pcm_mulaw and pcm_alaw decode them: a byte's
code to the same sample, so ffmpeg -f mulaw's output plays as ffmpeg plays it)."""
import sys


def ulaw(c):
    u = ~c & 0xFF
    t = ((u & 0x0F) << 3) + 0x84
    t <<= (u & 0x70) >> 4
    return 0x84 - t if u & 0x80 else t - 0x84


def alaw(c):
    a = c ^ 0x55
    t = a & 0x0F
    seg = (a & 0x70) >> 4
    t = (t + t + 1 + 32) << (seg + 2) if seg else (t + t + 1) << 3
    return t if a & 0x80 else -t


def table(name, f):
    v = [f(c) for c in range(256)]
    rows = ["\t" + ", ".join("%6d" % x for x in v[i:i + 8]) + "," for i in range(0, 256, 8)]
    return "const short %s[256] = {\n%s\n};\n" % (name, "\n".join(rows))


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else "src/g711.c"
    with open(out, "w") as f:
        f.write("/* SPDX-License-Identifier: GPL-2.0-or-later\n * Copyright (C) 2026 AERA | Erez Yaary */\n"
                "/*\n * g711.c - G.711's codes decoded (g711.h). Made by tools/mkg711.py: change it there.\n */\n"
                '#include "g711.h"\n\n' + table("g711_ulaw", ulaw) + "\n" + table("g711_alaw", alaw))


if __name__ == "__main__":
    main()
