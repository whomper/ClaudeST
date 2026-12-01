#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""An overlay that calls its program (src/ovl.h's ovl_imports), from the
overlay's ELF, and the C file of the addresses the program gives it:

    mkovl.py --tag TAG --list NAME --program PRG OVL.ELF OUT.OVL [OVL2.ELF OUT2.OVL ...] IMPORTS.C

TAG is the imports' part's four letters ("EWJI" for EWeb's EWEBJS.OVL,
"EWTI" for EWEBTW.OVL), NAME the C list's (js_imports: also NAME_n and
NAME_crc), PRG the program's name for the messages and IMPORTS.C's head
(EWEB.PRG). The tool began as EWeb's (its tools/mkovl.py, --tw for the
second tag), made the family's for EPDF's overlays (1 Dec 2026).

(more than one overlay: each one the program may load, a 68030's and a
68060's, with one list of imports, all of theirs, in each)

The ELF is linked at 0 with --emit-relocs and its imports left undefined
(tlsovl/ovl.ld's sections).
The file is a TOS program's: the header (flags 7: in TT RAM when there is
some), text and data, TOS's fixups for the places that hold an address
in the overlay, then the imports' part:

    TAG, the CRC of the imports' names, how many places, and for each
    its offset (a long) and the import's number (a word) and kind (a
    word: 0 the place holds an address, 1 a distance from the place)

as each place that names something of the program's gets its address there
(R_68K_32) or the distance to it (R_68K_PC32, PLT32) added when it is
loaded (ovl_imports). IMPORTS.C lists their addresses in the same order,
with the same CRC, so an overlay from another build is refused.
"""
import struct
import sys
import zlib

import os  # noqa: E402

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from elf2tos import read_elf  # noqa: E402

R_68K_32, R_68K_16, R_68K_8, R_68K_PC32, R_68K_PLT32 = 1, 2, 3, 4, 13
PC_KINDS = (R_68K_PC32, R_68K_PLT32)
SHN_ABS = 0xFFF1
SHF_ALLOC = 2
HEAD = """/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/* Made by common/tools/mkovl.py: what %s takes from %s, in its order. */
"""


def load(elf):
    """an overlay's ELF: its image, TOS's fixups, and the places that name
    something of the program's (offset, name, kind)"""
    data, secs = read_elf(elf)
    by = {s["name"]: s for s in secs}
    text, dat, bss = by[".text"], by.get(".data"), by.get(".bss")
    tsize = text["size"]
    dsize = dat["size"] if dat else 0
    bsize = bss["size"] if bss else 0
    if text["addr"] != 0:
        sys.exit(".text must be linked at 0")
    if dat and dsize and dat["addr"] != tsize:
        sys.exit(".data must follow .text directly")
    if bss and bsize and bss["addr"] != tsize + dsize:
        sys.exit(".bss must follow .data directly")
    # nothing else may be loaded (a .got or .init_array would be lost)
    for s in secs:
        if s["flags"] & SHF_ALLOC and s["size"] and s["name"] not in (".text", ".data", ".bss"):
            sys.exit("%s: a loaded section mkovl.py doesn't know" % s["name"])
    image = bytearray(data[text["off"]:text["off"] + tsize])
    if dsize:
        image += data[dat["off"]:dat["off"] + dsize]

    symtab = by[".symtab"]
    strtab = secs[symtab["link"]]

    def sym(i):
        name, value, _, info, _, shndx = struct.unpack_from(">IIIBBH", data, symtab["off"] + i * 16)
        end = data.index(b"\0", strtab["off"] + name)
        return data[strtab["off"] + name:end].decode(), value, info >> 4, shndx

    fixups, places = [], []
    for s in secs:
        if s["type"] != 4:  # SHT_RELA
            continue
        if secs[s["info"]]["name"] not in (".text", ".data", ".ovlhead"):
            continue
        for i in range(s["size"] // 12):
            r_off, r_info, _ = struct.unpack_from(">IIi", data, s["off"] + i * 12)
            kind, si = r_info & 0xFF, r_info >> 8
            name, _, bind, shndx = sym(si) if si else ("", 0, 0, 1)
            if r_off & 1:
                sys.exit("odd relocation at %x" % r_off)
            if shndx == 0 and si:
                if bind == 2:       # weak, and nothing defines it: stays 0
                    continue
                if kind == R_68K_32:
                    places.append((r_off, name, 0))
                elif kind in PC_KINDS:
                    places.append((r_off, name, 1))
                else:
                    sys.exit("%s: relocation %d at %x can't reach the program" % (name, kind, r_off))
            elif kind == R_68K_32:
                # an address in the overlay (not a number: no symbol, or
                # an absolute one)
                if si and shndx != SHN_ABS:
                    fixups.append(r_off)
            elif kind in (R_68K_16, R_68K_8):
                sys.exit("%s: a 16- or 8-bit address at %x can't be moved" % (name, r_off))
    return image, fixups, places, tsize, dsize, bsize


def reloc_of(fixups):
    fixups = sorted(fixups)
    reloc = bytearray()
    if fixups:
        reloc += struct.pack(">I", fixups[0])
        prev = fixups[0]
        for a in fixups[1:]:
            d = a - prev
            if d == 0:
                continue
            while d > 254:
                reloc.append(1)
                d -= 254
            reloc.append(d)
            prev = a
        reloc.append(0)
    else:
        reloc += b"\0\0\0\0"
    return reloc


def main():
    # --tag TAG --list NAME --program PRG ELF OVL [ELF OVL ...] IMPORTS.C:
    # overlays for one program (a 68030's and a 68060's) share one list of
    # imports, all theirs
    args = sys.argv[1:]
    opt = {}
    while args[:1] and args[0] in ("--tag", "--list", "--program") and len(args) > 1:
        opt[args[0]] = args[1]
        args = args[2:]
    if set(opt) != {"--tag", "--list", "--program"} or len(opt["--tag"]) != 4:
        sys.exit(__doc__)
    magic, table, prog = opt["--tag"].encode(), opt["--list"], opt["--program"]
    if len(args) < 3 or len(args) % 2 != 1:
        sys.exit(__doc__)
    ovls = [(args[i], args[i + 1], load(args[i])) for i in range(0, len(args) - 1, 2)]
    names = sorted(set(n for _, _, o in ovls for _, n, _ in o[2]))
    index = {n: i for i, n in enumerate(names)}
    crc = zlib.crc32("\n".join(names).encode()) & 0xFFFFFFFF
    for elf, out, (image, fixups, places, tsize, dsize, bsize) in ovls:
        imp = bytearray(magic + struct.pack(">II", crc, len(places)))
        for off, n, k in sorted(places):
            imp += struct.pack(">IHH", off, index[n], k)
        hdr = struct.pack(">HIIIIIIH", 0x601A, tsize, dsize, bsize, 0, 0, 7, 0)
        with open(out, "wb") as f:
            f.write(hdr + image + reloc_of(fixups) + imp)
        print("%s: text %d, data %d, bss %d, %d fixups, %d imports at %d places" %
              (out, tsize, dsize, bsize, len(fixups), len(set(n for _, n, _ in places)), len(places)))
    what = " and ".join(os.path.basename(o) for _, o, _ in ovls)
    with open(args[-1], "w") as f:
        f.write(HEAD % (what, prog) + "\n")  # (no headers: each is named here as bytes, functions too)
        for n in names:
            f.write("extern char %s[];\n" % n)
        f.write("\nconst void *const %s[] = {\n" % table)
        for n in names:
            f.write("\t%s,\n" % n)
        if not names:
            f.write("\t0,\n")
        f.write("};\nconst unsigned long %s_n = %d, %s_crc = 0x%08xUL;\n" % (table, len(names), table, crc))


if __name__ == "__main__":
    main()
