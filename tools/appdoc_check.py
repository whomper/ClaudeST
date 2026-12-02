#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""The per-document block (atari/link.ld's .bss.appdoc) checked in a
program's objects or its linked ELF:

    appdoc_check.py FILE.o|FILE.elf...

Each .bss.appdoc section must be NOBITS: a variable there with a non-zero
initialiser makes it PROGBITS, and the program's copy of the block would
hold a value the linker put in .data's place (the build fails). In a linked
ELF, __appdoc_start and __appdoc_end are printed with the block's size.
Exit 0 when all are clean, 1 when one isn't."""
import struct
import sys

SHT_PROGBITS, SHT_NOBITS, SHT_SYMTAB = 1, 8, 2


def sections(data):
    (shoff,) = struct.unpack_from(">I", data, 0x20)
    shentsize, shnum, shstrndx = struct.unpack_from(">HHH", data, 0x2E)
    secs = []
    for i in range(shnum):
        f = struct.unpack_from(">IIIIIIIIII", data, shoff + i * shentsize)
        secs.append(dict(name=f[0], type=f[1], addr=f[3], off=f[4], size=f[5], link=f[6], entsize=f[9]))
    st = secs[shstrndx]
    for s in secs:
        s["name"] = data[st["off"] + s["name"]:data.index(b"\0", st["off"] + s["name"])].decode()
    return secs


def symbols(data, secs):
    out = {}
    for s in secs:
        if s["type"] != SHT_SYMTAB:
            continue
        strs = secs[s["link"]]
        for k in range(s["size"] // 16):
            name, value = struct.unpack_from(">II", data, s["off"] + k * 16)
            n = data[strs["off"] + name:data.index(b"\0", strs["off"] + name)].decode()
            out[n] = value
    return out


def check(path):
    data = open(path, "rb").read()
    if data[:4] != b"\x7fELF" or data[4] != 1 or data[5] != 2:
        print("%s: not a 32-bit big-endian ELF" % path)
        return False
    secs = sections(data)
    ok = True
    for s in secs:
        if s["name"] == ".bss.appdoc" and s["type"] != SHT_NOBITS:
            print("%s: .bss.appdoc is %s: a variable in it has a non-zero initialiser" %
                  (path, "PROGBITS" if s["type"] == SHT_PROGBITS else "type %d" % s["type"]))
            ok = False
    sym = symbols(data, secs)
    if "__appdoc_start" in sym and "__appdoc_end" in sym:
        print("%s: the per-document block %d bytes at %x" %
              (path, sym["__appdoc_end"] - sym["__appdoc_start"], sym["__appdoc_start"]))
    return ok


def main(argv):
    if not argv:
        sys.exit(__doc__)
    return 0 if all([check(p) for p in argv]) else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
