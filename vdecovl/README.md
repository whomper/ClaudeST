<!-- SPDX-License-Identifier: GPL-2.0-or-later
     Copyright (C) 2026 AERA | Erez Yaary -->
# VDEC.OVL: H.264 and AAC decoded on the Atari

An MP4's pictures and sound decoded by FFmpeg 7.1 (`common/third_party/ffmpeg`:
the MOV demuxer, the H.264 and AAC decoders), for the machines fast enough:
EVideo's Direct on the CT63, the FireBee and the V4SA (decided 8 Dec 2026),
and EPlay's AAC stations later (the sound alone). `src/vdec.h` is the
interface, `src/vdecovl.h` the overlay as a program loads it.

| File | For | Built with |
|---|---|---|
| `vdec.ovl` | the standard package's VDEC.OVL: a 68060 (the CT63, a Falcon with a CT60), a 68040, the V4SA's 68080 | `-m68040 -mtune=68060` |
| `vdecfb.ovl` | the FireBee package's VDEC.OVL: its ColdFire (MCF5474) | `-mcpu=5475` |

Two, as the program's two packages (decided 8 Dec 2026). `-m68040
-mtune=68060` gives the `-m68060` build's code byte for byte (the same
instructions a second on a 68060, measured under QEMU), and no 64-bit
multiply or divide, which a 68060 traps to its software: `no060.py` reads
each object's code and stops the build on one, or on an FPU instruction
the 68060 traps; common's `atari/ll64.c` gives the 64-bit arithmetic.

`make` builds the two in `build/`, and `build/vdec_imports.c`, the list
of what they take from the program, which the program links. The overlays
aren't committed (decided 8 Dec 2026: 1.5 MB each, and only EVideo ships
them): EVideo's Makefile builds them from here, its release ships them.
`make check` checks each against `SUMS`, its SHA-256 from this commit (the
same bytes from the same sources and compiler: no paths, dates or build ids
in them); `make sums` writes `SUMS` again, after a change meant to change
them.

## How it is made

- **FFmpeg's files** (`ffsrc.mk`, 148 of them, and the headers they
  include) built freestanding: `-nostdinc`, with common's `atari/include`,
  `include/` here and `third_party/libm`'s `math.h`; `vdec_libc.h` given to
  each (`-include`) for what common's headers don't declare. Undeclared
  functions are errors (`-Werror=implicit-function-declaration`, with
  `int-conversion`, `incompatible-pointer-types` and `return-type`), so a
  float function is never called as an int one; and FFmpeg's files are
  never built with `-w`, which silences those errors too (the first build
  had: `sqrtf` called undeclared, its answer read from `d0`, AAC's noise
  scaled wrong). FFmpeg's own few warnings are named off (`FFWARN`).
  FFmpeg's `config.h` is in
  `ffconfig/m68k`, as `configure` wrote it (`third_party/ffmpeg/README.md`)
  with the operating system's `HAVE_` set 0 by hand and libm's to what
  `third_party/libm` has: `trunc`, `round`, `rint`, `cbrt`, `hypot`,
  `lrint`, `isnan`, `isinf` and `isfinite` 1, the float ones and the rest
  0 (FFmpeg's `libavutil/libm.h` makes them from the doubles).
- **`vdec.c`**: `vdec.h` on FFmpeg: an `AVIOContext` of its own on the
  caller's source (no protocols in the build), the MOV demuxer, the two
  decoders, the sound made signed 16-bit and interleaved (no swresample;
  as swresample does it: times 32768, to the nearest, clipped).
- **`vdec_libc.c`**: what FFmpeg takes of a C library beyond common's
  libc and libm: numbers read (`strtod`, `strtoll`), `bsearch`, `llabs`,
  `sqrt` as the FPU's instruction, the 64-bit float conversions that
  libgcc's 68020 code can't give, and stand-ins for what FFmpeg reaches
  only in paths VDEC never takes (its log, a file's dates, the
  environment). common's `atari/ll64.c` gives the 64-bit multiply and
  divide.
- **`include/stdatomic.h`**: C11's atomics as plain reads and writes (VDEC
  runs on one thread), before the compiler's: its CAS on FFmpeg's counts,
  ints 2 bytes from a long's place in their structs, is an instruction a
  68060 traps (vector 61: the first run on the 68060 stand-in in Hatari, 8
  Dec 2026; QEMU's 68060 runs it), and the ColdFire has none. `no060.py`
  stops the build on any CAS.
- **`head.c`**: `VDEC_OVL`, first in the text (`ovl.ld`: tlsovl's, each
  part's end at 32 bytes, as FFmpeg's tables are `DECLARE_ALIGNED(32)`).
- Linked at 0 with its calls to the program left undefined, and made an
  overlay by `tools/mkovl.py` (tag `VDCI`): 24 imports, all common libc's
  (`malloc`, `free`, `realloc`, the string functions, `snprintf`,
  `vsnprintf`, `qsort`, `strtol`, `strtoul`, `atoi`, `abs`).

## Memory

A program loads it when a video opens (`ovl_load_tail_pf`, with
`ovl_imports`; into TT RAM where there is some) and lets it go when the
video closes: its 1.5 MB of code and 386 KB of tables are held only while
a video plays. FFmpeg's own memory while it decodes comes from the
program's `malloc`: for a 256x144 clip, `tests/vdec` sees at most about
5.5 MB beside the overlay, on a heap of powers of two that rounds up.

## Tests

`common/tests/vdec` (`make test`): `vdec.c` on the host under ASan and
UBSan against the ffmpeg program's own decoding (the pictures byte for
byte, the sound at most 1 apart), a seek, the tx cap (a transform past
2048 points still made, and right), a source that isn't an MP4 and a clip
cut short; then each overlay under `qemu-m68k -cpu
m68060` and `m68040` (`vdec.ovl`) and `cfv4e` (`vdecfb.ovl`), loaded by `src/ovl.c` with its imports,
against the host's, picture for picture.

## The LGPL

FFmpeg is under the LGPL 2.1 or later. VDEC.OVL is a file of its own that
a user may rebuild from these sources (`make`) and put in the program's
place; `third_party/ffmpeg` has FFmpeg's sources as built, with the
family's one change as a patch.
