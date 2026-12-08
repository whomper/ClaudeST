#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""basereg.py - m68k code that reads or writes memory at an address whose
base and index are the same address register, (d8,An,An*k).

GCC 13 for the 68030 made one such instruction in QuickJS's
JS_CallInternal (OP_put_array_el: a test and branch on memory, the
shape's pointer and its hash mask given the one register), which read
from near address 0: a bus error on every Atari, EWeb's scripts stopped
with two bombs (6 Dec 2026; EWeb's quickjs-0003; the tool is EWeb's).
A compiler makes An+An*k only to multiply (lea, pea); anywhere else it
is that fault, so the build fails on it. Every app runs it over its
68000, 68030, 68060 and ColdFire ELFs in make test.

    basereg.py FILE.elf[:CPU] ...      (CPU as objdump's -m, 68030 if none)
"""
import re
import subprocess
import sys

SAME = re.compile(r'%(a[0-7])@\([^)]*,%\1:')


def check(path, cpu):
    out = subprocess.run(['m68k-linux-gnu-objdump', '-d', '-m', 'm68k:' + cpu, path],
                         capture_output=True, text=True, check=True).stdout
    func, bad = '?', []
    for line in out.splitlines():
        m = re.match(r'^[0-9a-f]+ <(.*)>:$', line)
        if m:
            func = m.group(1)
            continue
        parts = line.split('\t')
        if len(parts) < 3:
            continue
        ins = parts[2].strip()
        if ins.startswith(('lea', 'pea')) or not SAME.search(ins):
            continue
        bad.append('%s: %s in %s: %s' % (path, parts[0].strip().rstrip(':'), func, ins))
    return bad


def main(args):
    bad = []
    for a in args:
        path, _, cpu = a.partition(':')
        bad += check(path, cpu or '68030')
    for b in bad:
        print(b)
    if bad:
        print('basereg: %d access(es) at An+An*k: GCC\'s wrong code (common/tools/basereg.py)' % len(bad))
        return 1
    print('basereg: %d file(s), no access at An+An*k' % len(args))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
