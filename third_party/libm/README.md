<!-- SPDX-License-Identifier: GPL-2.0-or-later
     Copyright (C) 2026 AERA | Erez Yaary -->
# musl's maths functions, for the family

The double-precision functions of musl's libm for the Atari builds that need
real maths with no C library of their own: EWeb's scripts (QuickJS's `Math`
and number formatting, `EWEBJS.OVL`) and VDEC.OVL's FFmpeg (its AAC tables,
`common/vdecovl`). Moved here from EWeb's `third_party/libm` (8 Dec 2026),
so the family keeps one copy. Under musl's MIT licence (`COPYRIGHT`). The
hosts use their own C library's.

| What | Where from |
|---|---|
| musl 1.2.5, `src/math` (the files in `src/`), `src/internal/libm.h`, `arch/generic/fp_arch.h` | https://git.musl-libc.org/cgit/musl (the mirrors https://github.com/kraj/musl and https://github.com/ifduyue/musl), tag `v1.2.5`, commit `0784374d561435f7c787a555aeab8ede699ed298` |

The files in `src/` are musl's as they are (`frexp.c` and `fabsf.c` added
for VDEC, from the same commit). The family's own, GPL-2.0-or-later:

- `include/`: `math.h`, `fenv.h`, `endian.h` (what the functions and their
  callers include, for a freestanding 68000-family machine with an FPU:
  round to nearest, no exception flags, big-endian) and `features.h`
  (musl's `hidden` and `weak_alias`, given to each file with
  `-include features.h`). EWeb's `eweb/` folder, its files as they were
  but for `math.h`'s head, `M_SQRT1_2`, `frexp` and `fabsf`;
- `fpu.c`: `sqrtl`, which `hypot` uses in long double: the FPU's own
  square root (EWeb's `eweb_fpu.c`).

Built with the caller's processor flags and `-include features.h -Isrc
-Iinclude`: EWeb's with `-m68030 -m68881` (its `TOSJS_CFLAGS`: only
`LIBM` and `-I$(LIBM)/eweb` change, to `common/third_party/libm` and
`-I$(LIBM)/include`), VDEC's with `-m68060`, `-m68040` or `-mcpu=5475`
(the FireBee's ColdFire; its FPU works in doubles). `tests/libm` checks
each function on the 68030, the 68040, the 68060 and the ColdFire under
QEMU against the host's C library.
