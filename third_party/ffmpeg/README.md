<!-- SPDX-License-Identifier: GPL-2.0-or-later
     Copyright (C) 2026 AERA | Erez Yaary -->
# FFmpeg in the family

What VDEC.OVL (`common/vdecovl`) builds of FFmpeg: the MOV/MP4 demuxer, the
H.264 and AAC decoders and their parsers, for EVideo's Direct (playing an
MP4 decoded on the Atari itself: the CT63, the FireBee and the V4SA; decided
8 Dec 2026) and, later, EPlay's AAC stations. Under the LGPL 2.1 or later
(`COPYING.LGPLv2.1`): built with no `--enable-gpl` and no `--enable-nonfree`,
so nothing GPL-only or non-free of FFmpeg's is in it. VDEC.OVL is a file of
its own beside the program, which the LGPL allows a user to rebuild or
replace (`common/vdecovl/README.md` says how).

| What | Where from |
|---|---|
| FFmpeg 7.1, the 400 files the build needs (`libavcodec`, `libavformat`, `libavutil`, `compat`) and `COPYING.LGPLv2.1` | https://git.ffmpeg.org/ffmpeg.git (the mirror https://github.com/FFmpeg/FFmpeg), tag `n7.1`, commit `b08d7969c550a804a59511c7b83f2dd8cc0499b8` |

Only those files were taken: the sources `common/vdecovl/ffsrc.mk` lists
and every header they include, for the Atari's build and the host's (both
the same 400, found with `gcc -MM`); no configure, Makefiles, tests,
programs, documentation or assembly. What FFmpeg's `configure` writes
(`config.h`, `config_components.h`, the codec, parser and format lists) is
in `common/vdecovl/ffconfig/`, for the m68k and for the host, made with:

    configure --enable-cross-compile --cross-prefix=m68k-linux-gnu- --arch=m68k --cpu=68060 --target-os=none \
      --disable-everything --disable-programs --disable-doc --disable-network --disable-pthreads \
      --disable-w32threads --disable-os2threads --disable-avdevice --disable-avfilter --disable-swresample \
      --disable-swscale --disable-postproc --disable-iconv --disable-zlib --disable-bzlib --disable-lzma \
      --disable-asm --disable-debug --disable-runtime-cpudetect --disable-protocols --disable-hwaccels \
      --disable-faan --disable-iamf --enable-decoder=h264,aac --enable-demuxer=mov --enable-parser=h264,aac

and for the host the same with `--target-os=linux` (no cross compiler,
no `--arch` or `--cpu`) and `--disable-vaapi --disable-vdpau --disable-xlib
--disable-libdrm`. The m68k's `config.h` then has the operating system's
`HAVE_` set 0 by hand (it has none), and libm's to what
`common/third_party/libm`'s `math.h` gives (`common/vdecovl/README.md`).

## Local changes

Each is in `patches/` as a patch against FFmpeg's tag (`git am` or `patch
-p1` applies it in FFmpeg's tree), so that an update can carry it again.
The files here have them applied. They are the family's own; nothing is
sent upstream.

| Patch | Why |
|---|---|
| `0001-tx-tables-up-to-2048.patch` | Memory: `libavutil/tx_template.c` keeps a table for every power of two up to 2^21 points, 17 MB of BSS for the Atari. Its tables and split-radix codelets are cut to 2048: AAC's decoder sets up its transforms when it opens (96 to 1024 points, its LTP's 1024, SBR's 64 and 32), whatever the stream; a larger power of two is still made, by FFmpeg's slower kinds of transform with no table of its own, and right, as `tests/vdec` checks. VDEC.OVL's BSS 17 MB -> 386 KB. |
| `0002-m68k-get-cabac.patch` | Speed: CABAC's `get_cabac_inline` for the 68020 and better and the ColdFire in GCC's inline assembly (`libavcodec/m68k/cabac.h`, included by `cabac_functions.h` on m68k as x86's and arm's are), `get_cabac` inlined on m68k: low and range kept in registers, each table through a register of its own. The same bits as the C (`tests/vdec`: the host's pictures on the 68060, 68040 and ColdFire). Under QEMU, 2 s of a 256x144 clip: CABAC 37.9 M -> 34.1 M instructions on a 68060, 40.5 M -> 36.4 M on the ColdFire. `VDEC_NO_CABAC_ASM` leaves it out. |
