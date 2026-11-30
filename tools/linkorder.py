#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""An object's functions in a release's order, at link time.

The apps link with -ffunction-sections, so each function is a section of
its own (.text.NAME), and GCC emits them in an order of its own. When
shared code gains a function in the middle of a file (common's libc.c,
26 Nov 2026), the functions after it move by different amounts, and no
pad between objects can put them back where the speed rig measured them.
This puts them back:

  linkorder.py dump MAP OBJ > ORDER
      OBJ's .text sections in MAP's address order, one a line (MAP a
      release's link map, ld -Map; OBJ as the map names it, build/libc.o)

  linkorder.py partial ORDER OUT
      a script for ld -r (OUT) that makes one object's .text sections one
      .text section, those ORDER names first, in its order, then the rest
      (functions new since): the object keeps its place in the link, and
      its code inside is as it was in the release ORDER came from

In an ORDER file, a line +N is N bytes of gap (a function before it grew
since, so the ones after it go to their place modulo 256 again), and a
line starting # a note.

EFTP 2.18 (whomper/EFTP's Makefile, tools/libc.o.order) is the first user:
libc.o compiled, then partly linked in place with
  $(CC) -m68000 -nostdlib -r -Wl,-T,build/libc.ld -o build/libc.o.r build/libc.o
and mkfirebee.py, which replays only compiles, leaves the FireBee's libc.o
in GCC's own order.
"""
import os
import re
import sys


def dump(mapfile, obj):
    text = open(mapfile).read()
    found = []
    for m in re.finditer(r"^ (\.text\.\S+)\s*\n?\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+(\S+)", text, re.M):
        if m.group(4) == obj and int(m.group(3), 16):
            found.append((int(m.group(2), 16), m.group(1)))
    for _, name in sorted(found):
        print(name)


def partial(order, out):
    names = [s.strip() for s in open(order) if s.strip() and not s.startswith("#")]
    rows = "".join("    . += %d;\n" % int(n[1:]) if n.startswith("+") else "    *(%s)\n" % n for n in names)
    open(out, "w").write("/* made by tools/linkorder.py from %s */\nSECTIONS\n{\n  .text : {\n%s    *(.text .text.*)\n  }\n}\n"
                         % (os.path.basename(order), rows))


if __name__ == "__main__":
    a = sys.argv[1:]
    if len(a) == 3 and a[0] == "dump":
        dump(a[1], a[2])
    elif len(a) == 3 and a[0] == "partial":
        partial(a[1], a[2])
    else:
        sys.exit(__doc__)
