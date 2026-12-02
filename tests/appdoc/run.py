#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""atari/link.ld's per-document block (.bss.appdoc): make test. Two objects'
marked variables (a.c, b.c) both inside __appdoc_start..__appdoc_end, the
block their size, the program's own .bss after it; a marked variable with
a value refused (by GCC in C, by tools/appdoc_check.py in assembly); and a
program that marks nothing (plain.c) linked to the same PRG, byte for
byte, with link.ld as it was before the block (git's copy from before it,
or OLD_LD=)."""
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
COMMON = os.path.dirname(os.path.dirname(HERE))
CC = os.environ.get("M68KCC", "m68k-linux-gnu-gcc")
B = os.path.join(HERE, "build")
LD = os.path.join(COMMON, "atari", "link.ld")
CHECK = os.path.join(COMMON, "tools", "appdoc_check.py")
ELF2TOS = os.path.join(COMMON, "tools", "elf2tos.py")
FLAGS = ["-m68000", "-O1", "-ffreestanding", "-fno-pic", "-fno-pie", "-fdata-sections", "-ffunction-sections"]
fails = 0


def check(ok, what):
    global fails
    print("%s  %s" % ("ok  " if ok else "FAIL", what))
    if not ok:
        fails += 1


def cc(src):
    o = os.path.join(B, os.path.basename(src)[:-2] + ".o")
    subprocess.run([CC] + FLAGS + ["-c", "-o", o, os.path.join(HERE, src)], check=True)
    return o


def link(objs, ld, out):
    subprocess.run([CC, "-m68000", "-nostdlib", "-static", "-no-pie", "-Wl,--emit-relocs", "-Wl,-T," + ld,
                    "-Wl,--build-id=none", "-Wl,-z,noexecstack", "-Wl,--no-warn-rwx-segments", "-o", out] + objs,
                   check=True)
    return out


def nm(elf):
    r = subprocess.run([CC.replace("gcc", "nm"), elf], capture_output=True, text=True, check=True)
    return {ln.split()[2]: int(ln.split()[0], 16) for ln in r.stdout.splitlines() if len(ln.split()) == 3}


def main():
    if subprocess.run(["sh", "-c", "command -v " + CC], capture_output=True).returncode:
        print("appdoc: SKIPPED (no %s)" % CC)
        return 0
    os.makedirs(B, exist_ok=True)
    a, b, plain = cc("a.c"), cc("b.c"), cc("plain.c")
    elf = link([a, b], LD, os.path.join(B, "ab.elf"))
    s = nm(elf)
    lo, hi = s["__appdoc_start"], s["__appdoc_end"]
    inside = [n for n in ("a_doc", "a_doc2", "b_doc") if lo <= s[n] < hi]
    check(len(inside) == 3, "both objects' marked variables in the block: %s" % inside)
    check(hi - lo >= 26 and hi - lo <= 32, "the block their size (%d bytes)" % (hi - lo))
    check(s["a_app"] >= hi and s["b_app"] >= hi, "the program's own .bss after it")
    check(subprocess.run([sys.executable, CHECK, a, b, elf], capture_output=True).returncode == 0,
          "appdoc_check.py: the block NOBITS")
    r = subprocess.run([CC] + FLAGS + ["-c", "-o", os.path.join(B, "badc.o"), os.path.join(HERE, "bad.c")],
                       capture_output=True, text=True)
    check(r.returncode != 0 and "zero initializers" in r.stderr, "an initialised one in C: GCC refuses it")
    bad = os.path.join(B, "bad.o")
    subprocess.run([CC, "-m68000", "-c", "-o", bad, os.path.join(HERE, "bad.S")], check=True)
    r = subprocess.run([sys.executable, CHECK, bad], capture_output=True, text=True)
    check(r.returncode == 1 and "PROGBITS" in r.stdout, "one with a value in assembly: appdoc_check.py refuses it")
    old = os.environ.get("OLD_LD")
    if not old:
        old = os.path.join(B, "old.ld")
        r = subprocess.run(["git", "-C", COMMON, "log", "-1", "--format=%H", "-S", "__appdoc_start", "--", "atari/link.ld"],
                           capture_output=True, text=True)
        before = (r.stdout.strip() + "~") if r.stdout.strip() else "HEAD"
        r = subprocess.run(["git", "-C", COMMON, "show", before + ":./atari/link.ld"], capture_output=True)
        if r.returncode or b"__appdoc_start" in r.stdout:
            print("appdoc: the plain program's comparison SKIPPED (no link.ld from before the block: OLD_LD=)")
            old = None
        else:
            open(old, "wb").write(r.stdout)
    if old:
        prg = []
        for k, ld in (("new", LD), ("old", old)):
            e = link([plain], ld, os.path.join(B, "plain-%s.elf" % k))
            p = os.path.join(B, "plain-%s.prg" % k)
            subprocess.run([sys.executable, ELF2TOS, e, p], check=True, stdout=subprocess.DEVNULL)
            prg.append(open(p, "rb").read())
        check(prg[0] == prg[1], "a program that marks nothing: its PRG byte for byte as before the block")
    print("appdoc: %s" % ("FAILED" if fails else "all passed"))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
