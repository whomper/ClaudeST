# PIC.OVL

The Falcon's DSP and a 256-colour screen for pictures, in a file of its own
(`src/picovl.h`): 68030 code, loaded by a program on a 68020 or later
(`atari/pic_ovl.c`) into its own memory, as TLS.OVL is. An ST never loads it;
a program without it does the same work its own way, as it did before.

`make` builds `build/pic.ovl`; `make check` that it is `pic.ovl` byte for byte;
`make release` after raising `VERSION`. `tests/pic`'s `make testdsp` runs
`test_pic_ovldsp`: PIC.OVL's dither entries against the 68030's dither, the
same pens to the bit, at 4, 16 and 256 colours and the shares 16, 12, 8 and 4, and (`-P`) the check in
steps against the check in one. `tests/picsteps` times both stretches a
call at a time in Hatari, the one before against this one, and compares
chunky8's screen byte for byte, and `pic_ovl_dither`'s pens with the
68000's.

| Entry | What | Who may use it |
|---|---|---|
| `prepare`, `dither`, `dither_state` | a picture's pens on the DSP (`dsp/dither.a56`), checked once against the 68030's; `dither` through `atari/pic_ovl.c`'s `pic_ovl_dither` (12 Dec 2026), its poll the program's `pic_poll` | any program with PIC.OVL that dithers with `pic.c` (EChat's photos, its `pic_poll` yielding: `atari/coro.h`) |
| `near_load`, `near_save` | `pic.c`'s table of nearest pens (32 KB) kept in a file between starts, for its palette | any program dithering in 16 or 256 colours (EContact: `cache\near.dat`) |
| `dither_cells` | small picture cells shown at another size, dithered on the DSP, with a mask of one span a row | a small picture shown smaller or larger than kept (EContact's round contact photos) |
| `chunky8` | an 8-bit chunky picture to an 8-plane screen in two copies (a mask, the picture) | a small picture in 256 colours, transparent where it isn't (EContact's photos) |
| `soft` (1.3) | the share of each pixel's error the DSP's dither passes on (`pic_pal_soft`'s, in sixteenths; 16 at the start): `atari/pic_ovl.c` sends the program's before each dither; with an older PIC.OVL a soft dither is the 68030's, the same pens | any program that softens its dither (EContact's photos) |
| `quant`, `pens_take`, `pens_give` (1.4) | a picture's own colours: a median cut to at most 64 (`src/quant.c`), set in pens 192–255 and given back (`ui/picpens.c`), the guidelines 5.2 (decided 22 Nov 2026); `atari/pic_ovl.c`'s `pic_ovl_quant`, `pic_ovl_pens_take`, `pic_ovl_pens_give` (its unload gives them back); with an older PIC.OVL, or a program whose `PIC_HOST` has no `vs_color`, they answer 0 and pictures keep the screen's palette. `tests/pic`'s `make quant` | a program showing a picture in 256 colours whose window is on top (EContact's photos) |
| `quant_begin`, `quant_step`, `quant_end` (1.5) | `quant` as a job of about a budget of pixel visits a step (some 20 68030 instructions a visit), the same colours, so a 64 x 64 photo's 0.4 s on a stock Falcon goes in turns; `pic_ovl_quant_begin` gives NULL with 1.4. `tests/pic`'s `make quant` checks the job against `quant_565` | the same programs, in their event loop |
| `prepare_step`, `chunky8_prepare` (1.2) | `prepare`'s check and `chunky8`'s two copies a step a call, some 20 ms of a stock Falcon's each, for a GEM turn (`pic_ovl_step` takes the first, `pic_ovl_chunky8_prepare` the second; with an older PIC.OVL the one-shot calls as before) | any program with PIC.OVL |

The program lends it its memory, clock, log, files and two VDI calls
(`PIC_HOST`); both tables only ever grow at the end (`PICOVL_MAJOR` otherwise).
