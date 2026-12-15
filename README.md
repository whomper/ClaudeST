# AERA common code

This is the code the AERA Atari programs share. Each app carries a copy in its own `common/` folder, so
it still clones and builds on its own. The copy is pulled with `git subtree` from this repo's `common`
branch, which holds just this folder and is kept up to date by a workflow.

**Change shared code here, never in an app's `common/`.** Then, in each app:

    tools/sync-common.sh        # git subtree pull --prefix=common <AERA-Atari> common --squash

git subtree makes its squash commit with `git commit-tree`, which doesn't sign it, so GitHub shows it
as Unverified. `tools/sync-common.sh` (and `tools/sync-gateway.sh`) end with
`sh common/tools/sign-subtree.sh BEFORE`, which makes that commit again, signed, with the merge on top
(the template's `tools/sync-common.sh` has it).

## Who uses it

| App | Since | Check when it moved |
|---|---|---|
| EFTP | 14 Oct 2026 | programs byte-identical before/after; unit, FTP/FTPS and gateway tests |
| EMail | 14 Oct 2026 | programs byte-identical; unit and Dovecot tests (plain, Falcon TLS, stunnel gateway) |
| ECal | 14 Oct 2026 | programs byte-identical; unit, gateway and Radicale tests (same results as before) |
| EContact | 14 Oct 2026 | programs byte-identical; unit, low-memory and Radicale tests |
| ClaudeST | 14 Oct 2026 | layout and bridge tests; demo recording (Falcon, serial) and STinG through FAKESTNG (ST): every screenshot the same as the old build's |
| EHypView | 14 Oct 2026 | unit, ASan, big-endian (QEMU) and golden tests; Atari report equal to the host's; GUI test (45 checks) |

## What's here (layer 1)

These files were the same code in ECal, EContact, EMail and EFTP when they moved here (October 2026).

| Folder | Files | What they are |
|---|---|---|
| `atari/` | `link.ld`, `nf.S`, `sting.S`, `dsprsa.c/.h` | linker script; NatFeats; STinG's calling glue; RSA on the Falcon's DSP |
| `atari/include/` | `ctype.h` `limits.h` `stdio.h` `string.h` `strings.h` | the parts of the freestanding C library headers every app shares |
| `src/` | `bidi.c/.h`, `ctime.c/.h`, `futil.c`, `secret.c/.h` | Hebrew right-to-left layout; dates and times; safe file writes (`pf_save` writes `NAME.IN$` and renames it over `NAME.INF`; `tests/futil`) and the INF made again with its notes and unknown lines kept (`pf_inf_text`, `futil.h`; guidelines 6.1); password encryption |
| `ui/` | `dsp.c` | checks the DSP and turns it on for a Direct connection |
| `dsp/` | `rsa.a56`, `rsa_prog.h`, `mkh.py` | the DSP program (source, and as a C array); `ec.a56` since 18 Oct 2026, `jpeg.a56` since 20 Oct 2026, `dither.a56` since 21 Oct 2026 (below) |
| `tools/` | `elf2tos.py`, `mkroots.c`, `build-hcp.sh` | ELF to TOS program header; root certificates to `ROOTS.DAT`; `build-hcp.sh DIR` builds the `hcp` help compiler (th-otto/hypview at a fixed commit) for `make help` and the Release workflow |
| `third_party/bearssl/` | BearSSL 0.6 | TLS for a Direct connection (MIT licence); as upstream: TLS.OVL builds `tlsovl/i31_montmul_030.c` (its loop in 68030 assembly) in place of `src/int/i31_montmul.c` |
| `certs/` | `CACERT.PEM` | Mozilla's root certificates (MPL 2.0) |

### What the app provides
The shared files include headers that each app keeps itself, because their contents differ per app.
These are found through the app's `-I` paths:

- `plat.h`: the platform layer (`pf_*`). Used by `futil.c`, `secret.c` and `ui/dsp.c`.
- `util.h`, `conn.h`, `tls.h`: used by `ui/dsp.c` and `secret.c`.
- `ui.h`: the app's GEM layer, used by `ui/dsp.c`.
- the rest of the C library: `stdlib.h` and `tos.h` in `atari/include/`, plus `libc.c`.

### Build flags
Add the shared folders after the app's own, so an app header always wins:

```make
CFLAGS += -Iatari/include -Icommon/atari/include -Isrc -Icommon/src -Iatari -Icommon/atari -Iui
BSSL   := common/third_party/bearssl
LDFLAGS += -Wl,-T,common/atari/link.ld
```

Then add pattern rules for `common/src/%.c`, `common/atari/%.c`, `common/ui/%.c` and the two `.S`
files. `binary/CACERT.PEM` is copied from `common/certs/`. EFTP's Makefile is the reference.

## Layer 2a: merged copies (14 Oct 2026)

These had drifted between the apps; each is now the most complete copy, with every app's additions:

| Files | Taken from | What the others gain |
|---|---|---|
| `atari/sting.c/.h`, `atari/net_tos.c` | EFTP | `net_close_wait()` (close once everything sent has gone out); **and a random DNS query ID** (was the fixed "TR", which let anyone on the network answer for the name server) |
| `atari/cpucheck.c` | EUpdate | `main()` of a program built for the 68020 or better, built `-m68000`: on an ST the program's `cpu_alert` and quit, else `app_main()` (the app defines `cpu_need`, `cpu_alert`, `app_main`) |
| `atari/gem.c` `evnt_multi_` | a report, 28 Oct | drops the second `WM_ARROWED` the AES sends for one click on a window's arrow or slider track (the same one, the very next event, the button up: the window moved two pages a click), which TOS 4.04 sends every click and TOS 1.04 now and then (ClaudeST's finding); not on EmuTOS, MagiC or MiNT; `tests/arrowed` (ARTEST.PRG in Hatari) checks it |
| `atari/gem_emu.c` `evnt_multi_emu` (gem.h names `evnt_multi_` so for the apps) | EPDF's scroll bar, 4 Dec | on EmuTOS's own AES, a press on a window's arrow or track gives its first `WM_ARROWED`, then none for 250 ms, then at most one each 60 ms (EmuTOS 1.4 repeats at once: a 20 ms click gave four); gem.o's code unchanged (639e6b6 put it in `evnt_multi_` and moved gem.o, 03da703). Link `gem_emu.o` after the program's other objects; a program without it links to gem.c's weak alias, `evnt_multi_` as before; `tests/arrowed` |
| `atari/gem.c` `evnt_multi_`, `key_state_init`; `atari/gem.h` `key_shift` | the hub, task #139 (9 Nov 2026) | a key typed while the program is busy keeps its Shift, Ctrl and Alt: TOS's AES gives kstate as it is when the program reads the key (0 after a long draw). `evnt_multi_` sets conterm's bit 3 (the BIOS keyboard buffer's entries then carry the shift state of the moment), reads the waiting keys' state before the AES call and puts it in kstate when the AES gives that key; not under MagiC or MiNT; `appl_exit` puts the bit back. `key_state_init()` right after `appl_init` for a program with a long start. `key_shift(kstate, key)` is the fallback from the code (Shift+letter, cursor keys, Home, Insert, F1 to F10). Tests: `tests/busykeys` (`KEYT.PRG`, 23 keys typed busy and idle on ST:mono and Falcon:16) |
| `atari/gem.c` `app_dir()` | EMail's finding | the program's own folder from its `shel_read` command, not the current one, which TOS 1.04/4.04 leave at the desktop's when another program starts it; `tests/appdir` checks it on a real FAT floppy |
| `tools/oddaccess.py` | hub | word and long accesses at an odd stack or frame offset in a 68000 ELF's functions (GCC's initialised char arrays): run by `make test` |
| `atari/tos.c` | ECal | `boot_drive()`; 32-bit multiply and divide with `mulu.w`/`divu.w` instead of bit loops (checked against the 68020's own instructions on 2 million cases under QEMU); `__clzsi2`/`__ctzsi2` (EPDF), libgcc's being 68020 code |
| `atari/include/tos.h` | EFTP + ECal | `Dfree`, `Fattrib`, `Fdatime`, `Drvmap`, `boot_drive` |
| `atari/include/stdlib.h` | ECal | `heap_add()` (the accessories' fixed heap) |
| `src/util.c/.h` | ECal | `sb_room()` |
| `src/tz.c/.h` | ECal | a small cache of the last zones looked up; `tz_offset()` keeps the last four zone-years with their two changes (ECal 2.6's `tzm_offset`), so a series of events no longer works out summer time from the rules each time; `tz_offset_rules()` is the slow way, for tests |
| `src/charset.c/.h`, `charset_tab.h` | EMail | ECal and EContact lose the mail-proxy guesswork EMail dropped (it could take real text for already-converted Atari text) |

## Layer 2b: TLS and connections (14 Oct 2026)

| Files | Taken from | What the others gain |
|---|---|---|
| `src/tls.c/.h` | EFTP (itself ECal + EMail) | ECal's TLS session resumption for EMail; EMail's ChaCha20-first handshake (twice as fast as AES-GCM on a 68030) for ECal and EContact |
| `src/tls_none.c` | EFTP | the ST editions' stand-in, until TLS.OVL (below); names the Falcon edition from `TLS_FULL_EDITION` |
| `src/conn.c/.h` | EFTP + EMail | one API: `conn_open(name, host, port, bufsize, sec, err, errlen)` with `bufsize` 0 for `conn_bufsize` (16 KB; EMail lowers it on a small Atari); `SEC_STARTTLS`; EFTP's Stop (`conn_stop`), raw reads (`conn_read`: 0 = closed, -1 = timeout/stopped), `conn_pending`, `conn_close_flush`; ECal's handshake timing; a block-buffered log flushed at each milestone, capped at 256 KB (`conn_log_max`) with a roll-over to `NAME.OLD` (9 Nov 2026; `conn_log_size = pf_handle_size` gives the size from the open handle, else one `pf_size` a run; apps need `pf_seek`, `pf_remove`, `pf_rename`, `pf_size` in `plat.h`), and `conn_log_start("NAME x.y")`, one start line an app may write (`tests/loghold`); `conn_waiting(c)`, the bytes come and not yet read without reading any (its buffer, TLS's `tls_waiting` from TLS.OVL 1.24, -1 from an older one, and the stack's `net_avail`, a weak reference: EPlay's station tells the computer behind from the station slow, 8 Dec 2026; `tests/connwait`, `tests/tlsfiles` ahead, `tests/tlsovl`); `conn_flowing`, 1 for the turn pf_idle is about to take between pieces of data, 0 after it (ui/busy.c's timer 0) |
| `src/translate.c/.h` | translation service (7 Nov 2026, standards/TRANSLATION-SERVICE.md) | the client of the Pi's translategate: `translate_status`, `translate_languages`, `translate_piece` (one request of up to 8 KB UTF-8), and `translate_atari` (Atari text in and out, split at paragraph ends, a turn before each piece, nothing partial on a failure). Plain HTTP/1.0 on `conn.c`; an app calls it only with Translate On. The text and the answer never reach `conn_logfile`. Tests: `tests/translate` (stand-in network, 83 checks). 4.3 KB on a 68000 |
| `ui/badge.c/.h` | EPlay (its bar's badges, 0.27) | a small boxed label in the system font's 6 x 6 ("44.1 KHZ", "DSP", the Hebrew keyboard's badge), so every app's badges look alike: made once as its text changes into a one-plane form from the Line-A font's glyphs, box and all, and drawn with one transparent raster copy (on a stock Falcon 750 us against the VDI's 4,950). `badge_init(vdi_h, text_h)`, `badge_draw(&b, x, y, rh, s, pen, clip)`; where the font isn't TOS's the text is the VDI's (`badge_vdi` says so). Tests: `tests/badge` (the form on the build machine; `BADGECMP.PRG` against the VDI's own drawing, byte for byte) |
| `ui/transport.c/.h` | EPlay (its bar's controls; for EVideo, 6 Dec 2026) | a player's controls, so every player's look and work alike: Previous, 10 s back, Play/Pause, 10 s forward and Next round the middle (their size from the font's cell, `ch`), the times either side of the position, the speaker and the volume. `tp_colours(flags)` takes the pens (`tp_pen[TP_BAR]` .. `TP_HDR`): the theme in pens 16 to 22 on 65536 colours (`tp_colours_back()` gives them back), a standard palette's own or the nearest on 256, the nearest of 16, black and white on a mono screen or with `TPC_MONO` on any; `tp_init(pool, words, sysfont)` the ST RAM its masks are drawn from (about 100 words at a VGA's cell) and the app's switch to the system font for the times; `tp_layout(&controls, &volume)`, `tp_area`, `tp_hit(x, y)` (`TP_PREV` .. `TP_VOL`), `tp_pos_at(x)` (0 to 1000), `tp_vol_at(x, max)`; `tp_begin(&clip)`, `tp_draw(TPP_PLAY \| TPP_NAV \| TPP_TIME \| TPP_VOL, &state)` with the state in a `TP_STATE` (playing, loaded, can_prev, can_next, can_skip, the button held, live; the place and the length in ms; the volume and its most), `tp_end()`. One cache of the VDI's attributes: an app drawing round them uses `tp_box`, `tp_line`, `tp_text` or calls `tp_forget()`. `tp_mask_disc` and `tp_mask_draw` for an app's own round signs. Tests: `tests/transport` (the layout, the masks, the pens, what each state draws, against a VDI into memory; ASan and UBSan); EPlay's `tests/hatari/bar_shots.py` (its bar the same, pixel for pixel, before and after the move, on Falcon-4:256, Falcon-4:16, Falcon:65536 and the STE's mono) |
| `ui/textsel.c/.h` | text selection in a read-only view (7 Nov 2026, EMail's "Translate..." on highlighted words) | a model with no AES or VDI call: the selection as logical (line, column) pairs, press/double/triple click/drag/Shift+click, the lines to redraw (`ts_dirty`), the screen runs of a line (`ts_rects`, with the app's `runs` for a mixed Hebrew/Latin line), `ts_inside` for the right-click, `ts_text` (a wrapped line joined with a space), a generation number so a selection of rebuilt lines is never drawn, `ts_autoscroll`. The app gives `line`, `col_at`, `x_of` callbacks, so fixed grids, proportional and vector fonts fit. Tests: `tests/textsel` |

An app provides `net_close_wait()` in its `plat.h` (declared; the code is in `atari/net_tos.c`).

## Layer 2c: runtime (14 Oct 2026)

| Files | Taken from | What the others gain |
|---|---|---|
| `atari/crt0.S` | ECal | starts as a desk accessory or a program (`_is_acc`); stack size from `STACK_SIZE` (default 48 KB) |
| `atari/libc.c` | EContact + EMail | the accessory's fixed heap (`heap_add`); a heap that doubles (16 MB in six GEMDOS blocks); EMail's ST/TT RAM counts (`heap_st`, `heap_tt`); a long-word `memset`; heap sort instead of shell sort (no quadratic case) |
| `atari/gem.c/.h` | ECal + EContact + EFTP | `appl_getinfo`, iconify messages, `vsl_type`; the clipboard (`scrp_read/write`); EFTP's VDI attribute cache; the AES event type is `AEVENT` |

## ClaudeST and EHypView (14 Oct 2026)

What they brought in:
- **EHypView:** a corrected `atari/nf.S`. NatFeats read their argument at 4(sp), so the earlier copy's
  lookup always failed and `nf_debug()` never printed under Hatari. Also `nf_find()`, and the VDI
  calls `v_bar`, `v_rbox`, `v_rfbox`, `vsl_ends`, `vr_trnfm`, `vst_unload_fonts`, and the names
  for the horizontal slider (`HSLIDE`, `LFARROW`, `RTARROW`, `WF_HSLIDE`, `WF_HSLSIZE`), the
  arrow actions (`WA_*`), the writing modes (`MD_*`) and the fill styles (`FIS_*`) in `gem.h`.
- **ClaudeST:** the serial port calls (`Rsconf`, `Bconmap`, `Bcostat`, `DEV_AUX`, the `BAUD_*`
  codes) in `tos.h`.
- `appl_write()` now takes a `const` message.

In EFTP, EMail, ECal and EContact only `gem.o` and `nf.o` changed: every other object file builds the
same as before.

## Layer 3: GEM building blocks (October 2026)

| File | From | What it does |
|---|---|---|
| `atari/crash.c/.S/.h` | EMail | the crash catcher: a crash in the program (2 to 8 and 11 bombs) writes `CRASH.LOG` and quits tidily: in its own code, in user mode or in a Supexec of its (TOS's savptr given back), and a wild jump out of it while it is the process running (but not a privilege violation another program's handler is there for, STinG's, nor line F outside it); line F in the program's code whoever holds vector 11 (TOS's own, an FPU emulator's, a 68040/68060 FPU package's: any other line F goes on to it at once; no AERA program has an FPU instruction in its TEXT), but not on TOS 1.0x, whose ROM calls through line F (the guidelines' Speed); `crash_vectors()` names what it left or chained after ("line F chained after XBRA 'XXXX' ($123456)"), for the app's log; TOS's record of a crash in the system is added at the next start, with who hooks the interrupt and trap vectors (their XBRA names, and where each chain ends: the interrupt-time code a crash in the system most often is). `crash_install(workdir, "ECal", version)`, in a program only (a desk accessory never installs it, and takes no memory for it). `crash_report = conn_log_append` adds the report to the protocol log too. Test builds (`-DCRASH_TEST`) crash on purpose with F1 to F5 (`crash_test()` in the app's key handler). `tests/crash/run.py` checks every kind of crash in Hatari on a 68000 and a 68030 (one TOS image for both, or `--st` and `--falcon` each its own), ten in one boot, and an FPU emulator on vector 11 (another program's line F its, the program's own caught, the emulator named); `tests/crash/app_crash.py` checks an app's own handling (its alert and a tidy exit, for a crash in user and in supervisor mode; TOS's record in CRASH.LOG after a reset); `crash_log()` is where CRASH.LOG is. **The terminate vector (hub, 9 Nov 2026):** on TOS `crash_term` is on `$408` (etv_term), written in supervisor mode, and restores the vectors however the program ends. Under MiNT the vector is the process's own: only `Setexc(0x102, ...)` sets it, a write to `$408` is never called, even at a Pterm (rig, FreeMiNT 1.17 + XaAES, `tests/xaaes/termcheck.py`). There `crash_install` puts `crash_term` on it with `Setexc` (and no exception vectors: MiNT catches crashes), where it restores nothing and passes on to the handler it found (`crash_old_term`, 0: none: `crash_term` now returns then); a program's own handler goes on top of it with `Setexc(0x102, ...)` too (`old = Setexc(0x102, -1)` first, and it ends by going on to `old`), on TOS as on MiNT. It is called at a Pterm, by SIGTERM and by SIGBUS, never for SIGKILL. `tests/crash` checks TOS unchanged (TOS 1.04 ST, TOS 4.04 Falcon, EmuTOS 1.4) |
| `atari/crash_none.c` | | the same calls, doing nothing, for an edition that is only ever a desk accessory (ECal's and EContact's ST editions) |
| `tools/crashaddr.py` | EMail | turns the offsets in a `CRASH.LOG` into function names, from the ELF file of the same build |
| `tools/getrelease.py` | | another AERA program for a test, from its GitHub release (guidelines 1.2): `getrelease.py EHypView DIR EHYPVIEW.PRG` takes the latest, `EHypView@v1.8` a given one, and writes `DIR/EHYPVIEW.VERSION` so the report can name it; `--source AERA-Gateway DIR gateway/eftpgate.py` takes files of the source at the latest release's tag, for a program whose release carries no files. Standard Python only; `xl/tools/getrelease.py` is the same file |
| `tools/machines.py` | | the family's test machines (guidelines, The machines): `ST`, `ST-1`, `TT` and `Falcon`, each with its screens (`Falcon:256`). `Machine(name, hd).args()` gives Hatari's arguments and `env()` its own HOME (its own NVRAM), `network()` FAKESTNG and its bridge; real TOS from `$AERA_TOS` (`~/.aera/tos`, never in git) or EmuTOS 1.4. An ST gets `C:\AUTO\CLOCK.PRG` (the date and time; an ST has no clock) and, with TOS 1.04, `C:\AUTO\BOOTC.PRG` (C: as the boot drive). `python3 tools/machines.py list`; tested by `tests/machines/test_machines.py`. Standard Python only |
| `tools/mkhelp.py` | EPlay (EPDF's, EContact's, EMail's, EHypView's before it) | the family's help generator (guidelines 4.3): `mkhelp.py docs/GUIDE.md VERSION build/NAME.STG [--app A] [--database D] [--subject S] [--help-page P]` makes the app's `docs/GUIDE.md` into an ST-Guide source, a page a `## ` section, tables in columns, every line within 75, links between sections, the Atari character set, the same file each time; then `helpfront.py page` puts the front page in as Main and hcp compiles it. Standard Python only. `tests/help/test_mkhelp.py` checks it (and compiles it with hcp when there is one) |
| `tools/helpfront.py`, `tools/gemimg.py`, `help/NAME.IMG` | | the family's help front page (guidelines 4.3): `helpfront.py page docs/front.json IN.STG OUT.STG` makes the Main node from the app's `docs/front.json` (welcome, window, diagram, contents; `**bold**`, `[[Page]]` and `[[text\|Page]]` in its texts) and copies the pictures next to OUT.STG for hcp; standard Python only. `helpfront.py thumb SCREEN.PNG docs/help/WINDOW.IMG x,y,w,h [bx,by ...]` makes the half-size window picture with numbered badges once (Pillow; commit it). `help/NAME.IMG` are the banners, drawn by AERA-Atari's `brand/tools/mkhelpbanner.py`; `gemimg.py` writes 16-colour GEM IMGs in the standard palette and their monochrome masks. `tests/help/test_helpfront.py` checks a page (and compiles it with hcp when there is one) |
| `tools/pens/` | EWeb (webgate, AERA-Gateway's `pens/`) | `aerapens`: a picture made into an Atari screen's pens on the Pi's gateway with the Atari's own `src/pic.c` (decode, scaler, dither), so the pens are the very ones the Atari would make; both of EWeb's builds in one program (libjpeg-turbo as EWEB.PRG, TJpgDec as EWEBST.PRG: pic.c again with `pens_tj.h`'s names). One length-prefixed request on stdin (`AEPQ`), EWeb's `EWPN` pens on stdout after a line naming the AERA-Atari commit and the build; nothing else opened (systemd runs one a connection on webgate's socket); pictures of 16 million pixels at most, made 4 million at most. The forms are in `aerapens.c`. `make -C common/tools/pens` for this machine, `make pi` for a Pi (arm64, armhf, static); AERA-Gateway builds it on the Pi from its `pens/common/` copy. `tests/pic/pens.py` (`make pens` there) checks every build, under QEMU, against the same code as 68030 and 68000 code; `make fuzzpens` fuzzes its requests (libFuzzer, ASan, UBSan; seeds and finds in `tests/pic/fuzz/pens`) |
| `tools/fakesting/` | every app's network rigs (`machines.py` `network()`) | the Hatari rigs' network (Hatari has no network card): `FAKESTNG.PRG` (`make -C common/tools/fakesting`, then into `C:\AUTO`) stands in for STinG (on TOS 1.04 too: it makes the cookie jar that TOS lacks and turns off its XON/XOFF) and carries up to four TCP connections over the emulated serial port to `serial_bridge.py FROM_ATARI TO_ATARI`, which makes the real ones. Never on a real Atari. As real STinG it never holds the machine: sends wait in a queue, received bytes are filed as they come, read straight from the serial buffer for at most 20 ms a call (ECal's background syncing measures its gaps through it: a Mega ST stays within 100 ms), and the bridge sends no more than the Atari has said it has room for (EFTP's downloads). `C:\FASTCLK` sets timer C to 312 Hz, a 200 Hz clock 1.56 times too fast, as on a real Falcon (EFTP's `clock_test.py`). EFTP's `net_test.py` passes with it (Falcon, and the ST edition on 1 MB), its downloads twice as fast as with EFTP's own copy. A connection's number used again at once (a page stopped with Esc, then the next) no longer gets the last of the old one's data: the bridge sends nothing of a socket that is no longer the connection's, and FAKESTNG files data only for a connection open (19 Oct 2026, found by EWeb's pictures rig) |
| `ui/help.c/.h` | ECal + EContact | the Help key: `help_show(dir, "ECAL.HYP", page)` sends `VA_START "DIR\ECAL.HYP page"` when the guide is in the app's folder `DIR` (wherever that is), else `"*:\ECAL.HYP page"` to the viewer that runs: the one `STGUIDE=` names in the AES's environment (`shel_envrn`; MiNT's and MagiC's users name their own viewer there), then EHypView, ST-Guide and HypView; on MiNT and MagiC, with none running, the program `STGUIDE=` names is started, else EHYPVIEW.PRG (`tests/help/prg_help.py`, under XaAES); 0 when none runs. The string is in memory the viewer may read (`av_shared()`); `help_init()` takes it at start-up. `tests/help/app_help.py` checks an app's Help key in Hatari with a stand-in viewer. `help_key(dir, hyp, page, "Keys")` is the Help key: the viewer, else an alert saying to install EHypView or ST-Guide, with a button for what the app shows itself (guidelines 4.3) |
| `ui/av.c/.h` | EHypView + EContact | the AV protocol (guidelines 4.1): `av_init("EWEB\|EWEBST")` tells the desktop's AV server (`AVSERVER`, else Thing, jinnee or Gemini) that we take VA_START, under the name the AES knows us by; `av_message()` takes a VA_START, keeps its own copy and answers AV_STARTED; `av_arg()` takes the next (quoted) file name off it; `av_exit()` says AV_EXIT when a program quits; `av_send(name, text)` hands another program a string (EContact's `mailto:` to EMail), in memory it may read (`av_shared()`: Mxalloc 0x2B under MiNT and MagiC, static on plain TOS). `av_window(h, 1)` tells the desktop an accessory opened a window (AV_ACCWINDOPEN), so files dropped on it come as VA_DRAGACCWIND. `av_command()` is the command line a program was started with (the desktop's way to open a file with it), as a VA_START string. `tests/av` checks it on the build machine, and `app_av.py` checks an app in Hatari with a stand-in AV server, `THING.ACC`, which also drops files (`dropfiles`) and text (`drop`, AP_DRAGDROP under MiNT), puts text on the clipboard (`clip`) and writes down what is there (`clipshow`) |
| `ui/alert.c/.h` | ECal + EContact | `alert(def, "[3][Can't reach %s.|...][ OK ]", host)`: form_alert's string with printf formatting, words wrapped into lines of 30 characters, at most 5 lines, brackets in the text made parentheses, an empty line kept (EmuTOS reads `||` as `|`), Hebrew put into display order; `alert_hebrew` lets an app map the letters for its font. Since 17 Oct 2026 the box is our own, built as EmuTOS's `fm_alert` builds it (the icon, our own 32 by 32 drawings of `!`, `?` and stop; the lines; up to 3 buttons, the default one marked) in the system font's cells, and run by `ui/dialog.c` with the screen under it saved and put back: Return gives the default button, **Esc and Undo the last one** (guidelines 3.5, 6.2), on every AES. What it can't show that way (4 buttons, one over 20 characters, a screen too small) goes to form_alert. It returns 1 to 3 as before; an app links `dialog.o` too. `tests/alert` checks the text and the tree's layout in five screen modes on the build machine. `screen_check(app, width)`: on a screen narrower than 640 pixels an alert says so (guidelines 5.2). `alert_refused(app, verb, path, takes)`: a file handed over that the app doesn't take (VA_START, a drop; guidelines 4.2), a stop alert in 6.2's words, "EChat can't send PARTY.GIF:" and then what it does take; EChat first |
| `ui/dialog.c/.h` | | the dialog loop (guidelines 3.5): `dlg_do(tree, start, cancel)` is form_do written out with `evnt_multi`, `form_keybd`, `form_button` and `objc_edit` (Return, Tab and the arrows, clicks, the double-click bit as form_do), where **Undo ends it at once with `cancel`**, the fields as they were, and so does Esc in a dialog without a text field; **in a text field Esc empties the field**, as form_do does (a tester's report, 27 Oct 2026: GEM's way); `dlg_cancel_key(key, in_field)` says the same for an app's own loop, and the dialog window's closer is Undo; `cancel` -1 for a dialog with no button that does nothing (EFTP's Skip\|Resume\|Replace during a transfer): Undo then gives -1. `dlg_modal(tree, start, cancel)` does the rest of the modal dance (`wind_update`, `form_center`, `form_dial`, drawing, the exit object deselected) and returns the object; `dlg_modal_save` puts the screen back itself, as form_alert does. `dlg_countdown(tree, obj, 60, "Send again in %u:%02u", "Send it again")` before it (EChat's sign-in; the hub, Dec 2026): the button greyed, its text counting the minutes and seconds down in a buffer of dialog.c's, only that button drawn and only when its text changes, then its own text and live at zero; a press on it (or Return on it) is refused meanwhile, Esc and Undo as ever; dlg_do asks evnt_multi for a timer (tos_ms, no new dependency) only while a button of its tree counts, so other dialogs wait as before; it counts on across dlg_do calls; `dlg_countdown_left` the seconds left, 4 at once, their slots from the heap. dlg_do reaches it through one pointer that only `dlg_countdown` sets, so an app that never calls it links none of it (`make gc` in `tests/dialog` checks so with `nm`). (Not `dlg_run`: ECal's and EContact's FIELD engine has one.) An app moves over by `form_do(tree, 0)` becoming `dlg_do(tree, 0, CANCEL)`, or its whole dialog function `dlg_modal(tree, 0, CANCEL)`. `tests/dialog`: `make test` against a stand-in AES that clears a field on Esc as TOS's does (and a fake clock: a countdown's texts, refusals, Esc and Undo, no timer without one; then `make gc`: a dialog program linked as the apps link, without the countdown and with it, read with `nm`); `make prg` and `run.py etos512us.img` run DLGT.PRG in Hatari with EmuTOS in ST high, medium, low and the Falcon's VGA mode, and `--xaaes` under FreeMiNT and XaAES (`../xaaes`): alerts answered with Return, Esc, Undo and a click, a dialog's field typed into, then Esc (emptied), Undo, Return and a click. Built with `-DDLG_TRACE`, `dlg_modal` says where each exit button is on the emulator's console, for a rig to click |
| `ui/dlgbuild.c/.h` | EMail 2.14 | the object-tree builder every dialog was hand-rolling (guidelines 5.6, 5.7, 6.1): `db_init` or `db_alloc` (the arrays: the caller's, or one block from the heap while the dialog is up), `db_begin(w, h)` (the OUTLINED root), `db_add`, `db_text`, `db_edit`/`db_field` (a field, in the family's thin frame), `db_long` (a field that holds more than it shows, 5.4), `db_button`, `db_band` (the title band, white on black), `db_tick` (the family's tick box, drawn as EMail's: the bitmaps, `db_tick_flip`, groups of choices, greyed ones), `db_end` (the list ended, the objects fixed with `rsrc_obfix_all`, no AES call each, and `dlg_3d`). Places are characters in the low byte and pixels in the high one, as an object has them before `rsrc_obfix`. A table that is full leaves the rest out (`lost` counts it; a spare object that isn't in the tree takes the writes), never a write past it. `dlgbuild.h` has a complete example, run in `tests/settings` |
| `ui/settings.c/.h` | EMail 2.14 | the family's Settings dialog (guidelines 6.1): the band, the list of pages with its black bar, each page's heading and line, Cancel and OK, at the guidelines' places (SW 13, SX 15, PW 42, values at SX + 30, Cancel at W - 24, OK at W - 12), run by `dlg_do`; `settings_run(title, pages, n, page_width, height, user)` or `settings_dialog(&def)` (list width, first page, the object table's size, a `check` hook that can refuse OK). An app gives its pages' names and a function each that adds that page's objects with `set_text`, `set_tick`, `set_field`, `set_long`, `set_popup` (the pop-up button of 5.7, opened by `popup_m()` over the button, the choice ticked), `set_button`, `set_value`, `set_frame`, `set_y`; the values are its own variables, put back on Cancel, Esc and Undo. Hooks for the Hebrew keyboard's badge and for the app's own windows after a pop-up. In a window under MiNT and MagiC as `dialog.h` does it. `tests/settings`: `make test` (geometry, pages, values, keys, limits, in a window; ASan and UBSan); `make prof` and `python3 run.py WORK MACHINE` build SETDEMO.PRG (EMail 2.14's six pages and EHypView 1.39's two) and compare it in Hatari, pixel for pixel, with those releases' own Settings on TOS 1.04 and TOS 4.04; `--xaaes` under FreeMiNT and XaAES |
| `ui/mbar.c/.h` | EHypView | the menu bar, built at run time from the app's table of titles and items (`{ "Open...", "^O", C_OPEN }`): no resource file, the system font's size, shortcuts right-aligned, the Desk menu's separator and accessory slots added. `mbar_object()` and `mbar_command()` map between commands and objects. `tests/menu` walks the tree as the AES does, with AddressSanitizer |
| `ui/gemui.h` | | what `popup.c`, `aboutbox.c` and `iconify.c` take from the app's own drawing code (its `ui.h`): the screen's sizes, `fill`, `frame`, `hline`, `line_col`, `text_at` with `TX_BOLD`, `TX_INVERSE`, `TX_LTR`, `TX_DIM`, `clip_on`, `clip_off`, `font_sys_push/pop`, `st_ram`; the compiler checks the app keeps to it |
| `ui/popup.c/.h` | ECal + EContact | right-click menus and choice pop-ups: at the mouse, in the system font, click or press-drag-release, arrows, Return and Esc; `-` separators, `~` disabled, the check mark; `popup_area` for the app's repaint; `popup_alt()` opens above the row it is for when there is no room below. **Two label contracts (D15, 9 Nov 2026):** `popup_m()` / `popup_m_alt()` add the margin themselves, a label is its words (`"Text"`, `"~Text"`, `"\x08" "Text"`, and `"~\x08" "Text"` greyed and ticked at once, as the menu bar shows a state that can't change now), every text 2 cells in and the tick in the margin; `popup()` / `popup_alt()` are unchanged, the label carries its padding (text 4 cells in). An app changes its calls and drops its padding in one commit when it syncs. `tests/popup`: `make test` (both contracts, ASan and UBSan), `make size` |
| `ui/aboutbox.c/.h` | ECal | the About box: `about_show(&ABOUT)` with the name, version, tagline, up to three lines of the app's own and its icon; in the small font, the licence line always and up to three of the app's (the trademarks it names); `about_ram()` for "TT RAM"; `about_icon16()` for the colour icon. In the same frame, `text_box(title, text)` shows plain text, and `crash_offer(app, where)`, at start-up after a crash TOS recorded, says so and offers to show the report from CRASH.LOG (guidelines 6.4) |
| `ui/aboutline.c/.h` | | the About box's status lines in the family's words (guidelines 1.3): `about_net_line(buf, n, net_stack(), ABOUT_DIRECT, ABOUT_ONLINE)` gives "STinG  •  Direct  •  online", `about_mem_line(buf, n)` "TT RAM  •  Free: 98.2 MB TT, 3.1 MB ST"; the app writes the line between them. `tests/about` checks the words on the build machine |
| `ui/fontsel.c/.h` | ECal | the family's Font dialog (guidelines 5.3), laid out as NVDI's WDIALOG selector: the **Family** list (one row per family, the system font first), beside it the **Style** list (Regular, Italic, Bold, Bold Italic, then the others by weight) and the **Size** list, then the Type line, a sample in the font chosen ("The quick brown fox jumps over the lazy dog"), OK and Cancel; 48 by 17 cells of the system font (decided 20 Oct 2026: no Hebrew samples, no Pt: field, a quarter smaller than the first). Only the system font and the fixed-width GDOS fonts with letters are listed ('i', 'W' and 'm' as wide at 12 points; not Symbol Monospaced, whose 'A' has no Unicode letter, nor a font named Symbol, Dingbats, Wingdings...); each is measured once and the answer kept in the app's `NAME.FNT` (`#FNT2`: `1 name<tab>id<tab>family<tab>style<tab>format`; earlier files' fixed-width answers are measured again for the letters). Families and styles from `vqt_xfntinfo` (`atari/gem.c`; NVDI's Courier 10 Pitch says "Roman") or from the name's trailing Bold, Italic, Light... The sizes are the ones `vst_point` gives for 6 to 36 points. Keys: Up and Down in the list with the ring (Shift: a page), Tab, Shift+Tab, Left and Right between the lists, a letter to a family, Return OK, Esc and Undo Cancel; a row is chosen by a press of the button, never where the pointer rests; the type line and sample wait until no key does. `fontsel_run(&fs)` with the app's current font, `NAME.FNT`'s path, whether the GDOS fonts are loaded (the program's are loaded there; an accessory's never: without them it lists `NAME.FNT`'s for the next start and says so), and its hooks: `apply` (OK: take it and save), `message` (EMail's PEOPLE answers). Every clip it sets on `vdi_h` is off before it returns. `fontsel_hebrew()` says where a font has its Hebrew; `fontsel_usable()` answers the font protocol. `tests/fontsel`: the names, the styles' order and `NAME.FNT`'s lines on the build machine |
| `ui/langs.c/.h` | hub (8 Nov 2026; standards/TRANSLATION-SERVICE.md, "Managing the installed languages") | the family's Languages dialog for the apps that translate (EMail, EWeb, EPDF), opened from Settings beside "Translate into": `langs_run(&l)` with the Gateway's address and port. The list is asked of the Gateway when it opens (`GET /languages?all=1`, the busy bee and Esc to stop; a failure is an alert and the dialog doesn't open), every language a tick box with its size in MB and its name (English first, always ticked, then by name; a name the Atari set can't show is shown by its code), the total line "Installed 229 MB of 600 MB" (the Gateway's numbers) and a two-line message: ticking past the room is refused with the MB that don't fit. 48 by 18 cells of the system font; the list has the family's pane bar (`panebar.c`), a row is picked on the press and ticked on the release (5.8), Space ticks, Up and Down (Shift: a page), Home, a letter, Return OK, Esc and Undo Cancel; 3D where the AES has it, in a window on MiNT and MagiC. Only the row that changed and the total line are drawn again. **Nothing is sent while the user ticks and Cancel sends nothing; OK sends one `POST /languages`** (the installs and removals together), and a refusal leaves the dialog open with an alert. The answer is a job number (`langs.job`, 0: nothing to do), followed by `langs_job_begin` and `langs_job_step(&job, now_ms)` from the app's event loop: it asks `GET /job` no oftener than every 2 s (a few seconds' wait at most), and gives the status line's words ("Installing languages: 120 of 290 MB", "Languages installed", "The Gateway could not install: why", "The Gateway doesn't answer: is it on?") and `langs_job_permille()` for the progress bar (`progbar_fill`); the Gateway not answering is waited for 90 s, since it restarts itself when the job ends. Built with `-DLANGS_PURE_ONLY`, the words, the tick rules, the order, the scroll arithmetic and the job's polling run on the build machine. Tests: `tests/langs` (`make test`: 93 checks on the build machine; `LANGT.PRG` with `fakegate.py`, a stand-in translategate, in Hatari: `run.py WORK MACHINE [--nvdi]`, the network as an app has it; `speed_test.py` the guidelines' times; `shots/`: what it draws on each machine) |
| `ui/filepick.c/.h`, `src/dirlist.c/.h` | EPlay (its Add files, decided 4 Nov 2026) | the family's file dialog for several files at once, which TOS's file selector can't give: `filepick_run(&spec, dir, recent, take, idle)`. The AES's own objects (3D where the AES has it, in a window on MiNT and MagiC), Selectric's ways: the drive at the folder line's start, the last ten folders, the app's types (`DL_TYPE`: a name and its extensions), the sort, a mask, each file's size and date, a click, Shift-click, a drag, Control+A, All and None, the count and bytes; folders taken whole (a `\\` at the end); `idle()` every 20 ms while it is open. `FP_SPEC` gives the title, the default button, the empty Folders line, the rigs' log name and the types. It draws with the app's own drawing (`gemui.h`). 9 Nov 2026 (D26 to D28, C8, C9, C15): the four pop-up buttons are outlined `G_BOXTEXT`s with the arrow in the last cell and open their list with the ticked row over the button (`pop_over`, the one place a pop-up is opened from: `popup()`'s own "over this button" call will replace it); Esc empties the filter and never closes the dialog (Cancel or Undo only); Cancel at 18, Add at 30, 10 wide; with `spec->log` the rigs' console gets `geom` (the buttons' places). **Long names (hub, 9 Nov 2026):** under MiNT (cookie) the folder is read with `Dopendir` (mode 0) and `Dxreaddir`, whole names as the file system has them (`DENT.name` points into the list's own pool; up to 255 characters, `DL_NAME`; dot files, hidden and system files left out as `Fsfirst` leaves them): `Fsfirst` and `Fsnext` leave out every name that doesn't fit the DTA's 14 bytes, in the TOS and in the MiNT domain alike (rig, FreeMiNT 1.17, ext2: 2 of 6 files). No `Pdomain` call is needed, since `Fopen` takes a long name from a TOS-domain process (same rig). A name that doesn't fit the column ends in `...`. TOS, EmuTOS and MagiC read as before. The apps' own `Fsfirst` loops (`plat_tos.c`, EPlay's folder walk) have the same gap; `tests/xaaes/lfntest.c` is the probe. **"Use the system file selector" (decided 9 Nov 2026; off by default):** `extern short filepick_system;` (filepick.h; a global the app sets from its Settings, not a field of `FP_SPEC`, which the apps keep `const`): when set, `filepick_run()` opens the AES's own selector through `fsel_exinput` (titled with `spec->title` where the AES is 1.4 or newer) on `dir` instead of this dialog, hands the one file it gives to `take()`, leaves its folder in `dir` and first in `recent[]`, and returns 1, or 0 on Cancel. One file, as plain TOS gives; the selector's mask is `*.*` (the app's types are not applied); `idle()` isn't called while it is open; the closing click is settled by `fsel_settle` (so an app links `ui/fsel.c` as well). `dl_folder_of`, `dl_join` and `dl_recent_front` in `src/dirlist.c` do the path work on the host (`tests/dirlist`). Checked in Hatari on TOS 4.04 and EmuTOS (`tests/filepick/run.py`: a name typed and taken, Cancel, our dialog not opened) and under XaAES (`xaaes.py`). **Double clicks under XaAES:** `evnt_multi_` asks two clicks for the plain 1, 1, 1 press wait as well as 0x101 (`tests/filepick/xaaes.py`). Tests: `tests/dirlist` (the folder, on the build machine), `tests/filepick` (`FPTEST.PRG`: the keys, the mask, Esc, the pop-ups' places, Cancel and Undo, double clicks; `xaaes.py`: FreeMiNT with XaAES, double clicks and an ext2 drive of long names; `--old` against EPlay's own is out of date) |
| `ui/clip.c/.h`, `ui/clipedit.c` | EContact | the GEM clipboard (guidelines 4.4): `clip_put(text, n)` writes SCRAP.TXT in the AES's clipboard folder (made when it isn't there, else `\CLIPBRD` on the boot drive or the drive the program runs from), the other `SCRAP.*` gone, lines ending CR LF, and tells the other programs (SC_CHANGED) where the AES broadcasts; a long text (a whole document) goes in slices, `clip_put_begin()`, `clip_put_step(text, n)` each slice, `clip_put_end(ok)` (EPDF, 31 Oct 2026): 16 KB a write (32 KB on a 68020 or better), no file open between the calls, the old clipboard kept when given up before the first piece; `clip_put` is the three at once; `clip_get(buf, size)` reads it, lines ending `'\n'`; `clip_line()` keeps the first line for a field of one; `clip_key(key)` tells ^C ^X ^V; `clip_edit(tree, obj, &idx, key)` does them on a dialog's edit field through `objc_edit`, so the field's length and template hold. `tests/dd` checks it on the build machine |
| `ui/dd.c/.h` | | things dropped on a window (guidelines 4.2): `dd_message(msg, DD_WANT_FILES \| DD_WANT_TEXT, &d)` takes AP_DRAGDROP (MiNT, MagiC: the pipe `U:\PIPE\DRAGDROP.xx`, as cflib's `dd_open`), offering ARGS and `.TXT`, refusing what isn't wanted (DD_EXT, DD_NAK) or is too long (DD_LEN), and VA_DRAGACCWIND from the desktop; files come quoted as VA_START's, text with `'\n'` line ends. `tests/dd` checks the protocol on the build machine with a stand-in pipe |
| `ui/iconify.c/.h` | ECal | iconified windows (guidelines 5.1): `icon_kind(kind)` adds the iconifier where the AES can iconify; `icon_redraw(h, area, icon, icon16, "3 new")` draws the window as the app's icon, in colour with 16 colours or more, with a short status under it when there is room, through the rectangle list over the work area as it is now. `tests/av/app_av.py` with `icon NAME` and `uniconify NAME` in THING.ACC's script sends an app WM_ICONIFY and WM_UNICONIFY under EmuTOS (which can't shrink the window, so the icon is drawn in the whole of it) |
| `ui/bell.c/.h`, `tools/mkbell.py` | EMail (its new-mail bell, decided 27 Nov 2026) | a soft bell, with the family's rules for sound (guidelines 5.13): `bell_init()` (before an accessory's first event: an ST-RAM copy of the sample through `acc_core` when the image is in TT RAM), `bell_ring(on)` (starts it and returns), `bell_poll()` (each event turn: once it has ended, the settings it changed go back and the sound is unlocked), `bell_free()` (a program's end: a bell still ringing stopped and put back). DMA sound (STE, TT) plays the sample `mkbell.py` makes at build time (an E5 bell with its hum and a soft, damped room, 8-bit signed mono, 12517 Hz, 1.7 s, 21 KB, peak -6 dBFS), the YM a three-voice chime through Dosound, its first voice at the chip's full level (decided 1 Dec 2026; the user's volume still never touched), 2.84 s. The Falcon always gets the chime, its DMA never started (decided 1 Dec 2026: with the matrix as TOS sets it, DMA playback feeds the DSP port's output too, and a digital audio interface there got the sample as noise); silent there when the port takes the ADC, which can carry the chip. Never takes sound from someone else: on the Falcon only if `Locksnd()` succeeds (let go at once), on an STE or TT not while the DMA plays, on the YM not while Dosound does; busy means silent, no wait, no retry. Puts back what it changes (the DMA's mode); never the volume; register 7's port bits as they were. One NatFeats line each time: `BELL dma`, `BELL ym`, `BELL silent: off`/`busy`/`none`, and `BELL back` when its settings go back. With `--gc-sections` an app that doesn't call it carries none of it. `tests/bell` checks it on the build machine |
| `ui/accmem.c/.h` | | An accessory's memory (guidelines 2.1): `acc_heap_take(first, tt_first, HEAPKB, MEMKB)` before the first event call (a quarter of what is free at the first start where 2 MB or more is, else half; then what it measured), `acc_mem_kb()` and `acc_mem_moved()` for MEMKB=, `acc_mem_full_kb()` when it ran out, `acc_mem_line()` for the log. `tests/accmem` checks it on the build machine |
| `ui/notify.c/.h` | | notifications through BGEM.NG (guidelines 4.5): `notify_init("EMAIL   ")` at start-up, `notify_message(msg)` on every message, `notify_send(title, text, buttons, id)` (0 where no BGEM.NG answers that it shows notifications: the app tells it its own way), `notify_clicked(id, button)`. `tests/notify`: `make test` on the build machine; `notify.py` under XaAES against a stand-in BUBBLE.PRG |
| `ui/tooltip.c/.h` | EFTP, EHypView | the family's tooltip (guidelines 3.4, D18): `tip_init(repaint)` after `appl_init`, `tip_tick(which, x, y, text_fn)` after each `evnt_multi_`, `tip_wait(ms)` for its timer, `tip_hide()`. 700 ms, a short sentence with the key in brackets (`Stop (Esc)`), one line or two (`\|`), BubbleGEM first where it runs, else a box in the system font on a byte, drawn once in a clip of its own; any event takes it away. 1.2 KB of 68000 code, 280 bytes of BSS. `tests/popup`: `make test` (the delay, the box, the events, BubbleGEM) |
| `ui/twin.c/.h` | | NAME.PRG and NAME.ACC on one machine (guidelines 2.3), one in use at a time: `twin_handover(av_command())` at the PRG's start hands the command line to the ACC (VA_START, then AV_STARTED) where the AES lists its programs (`appl_search`: MagiC, XaAES, N.AES) and the PRG quits; `twin_prg()` tells the ACC its PRG runs (under single TOS the program in front, asked with TWIN_ASK, which `av_message()` answers), and `twin_pass(s)` hands it the ACC's AC_OPEN or VA_START. `tests/twin` checks it on the build machine with a stand-in AES |
| `ui/statbar.c/.h` | EWeb's status bar drawn EPDF's way (decided 14 Dec 2026; EChat first) | the family's status bar across the foot of a main window (WINDOWS.md 2.3, the guidelines 5.9): a line along its top, one line of words in the system font a cell in from the left on a byte (cut with "..." when too long), the progress ribbon along its foot (`progbar_fill`), on `pen[P_PANEL]` with 16 colours or more, else white. The caller owns a `STATBAR`: `statbar_place(&sb, win, x, y, w)` after a layout (`statbar_height()` high), `statbar_draw(&sb, &clip)` in a redraw, `statbar_text(&sb, words)`, `statbar_progress(&sb, done, whole)`, `statbar_show(&sb, words, done, whole)` (both in one pass) and `statbar_clear(&sb)` draw at once through the window's rectangle list only what changed (the cells whose letters differ, the ribbon's new part), each pixel once (on a colour the system font's glyphs by one `vrt_cpyfm` in two pens, from text.c's new `text_sys_form`; under NVDI the VDI's text, off the screen where `offdraw` can); `progbar_pens(vdi_h, statbar_ground())` at the start. Tests: `tests/statbar` (the words fitted and cut, the cells a change draws, the ribbon's pixels, steps against the bar drawn whole) |
| `tests/xaaes/` | | FreeMiNT 1.17.0 with XaAES in Hatari: an AES that iconifies, multitasks and does drag and drop, where EmuTOS's can't. `make base` fetches FreeMiNT from the Sparemint archive (checked against its SHA-256; it isn't kept here) and makes the C: drive, an IDE disk image (`fatimg.py`), since FreeMiNT can't read Hatari's emulated drive. `run.py WORK EMUTOS.IMG APP.PRG --steps "..."` starts an app there and drives it: clicks, drags, keys, screenshots, and waits for what it says through NatFeats. `app_icon.py` checks an app's iconify with XaAES's own gadgets (guidelines 5.1); `--later S` starts the app S seconds after XaAES (`LATER.PRG`), once the accessories are in, for the PRG/ACC hand-over; `make check TOS=...` checks the rig itself. **Memory protection (hub, 9 Nov 2026):** `run.py --mem-prot` runs it with `MEM_PROT=YES` in mint.ini and Hatari's `--mmu on` (the default stays off, as before; FreeMiNT 1.17 on Hatari 2.4.1's Falcon takes it at the same speed). `memprot.py` is the check that a program with an interrupt handler or callback of its own needs the Global flag: `INTTEST.PRG` (PRGFLAGS 7: bits 4-5 = 0, private) and `INTTESTG.PRG` (0x17: global) put a routine on the vertical blank queue whose code and counter are in the program's memory; without protection both count, with it the private one kills MiNT (`Operating system killed`, as EPlay's did) and the global one counts. The other rigs take `--mem-prot` too (`filepick/xaaes.py`, `ext2check.py`, `termcheck.py`, `tests/dialog/run.py --xaaes`) and `ICONTEST.PRG` runs with it: they all pass with the family's private programs. `elf2tos.py`'s default stays `PRGFLAGS=0`; the apps set 7 and an app with an interrupt of its own sets 0x17 (EPlay). `termcheck.py` is `atari/crash.c`'s etv_term check; `lfntest.c` a probe for long names on an ext2 drive (`run.py --ext2`) |


## Layer 4: network security (October 2026, the guidelines' section 7)

| File | What it does |
|---|---|
| `atari/dns.h` | the answer in a nameserver's reply, for `net_tos.c`'s DNS client (MiNTnet): every count and length checked against what came, positions in `long`s (a reply claiming 32767 questions used to wrap a `short` and read before the buffer). `tests/dns` checks it and fuzzes it on the build machine. `net_tos.c` also refuses a host name too long for its query, and waits for a STinG connection a second at a time, so Esc can stop it |
| `ui/busy.c/.h` | the busy bee, and Esc or Undo to stop the network meanwhile (guidelines 7.1): `busy_bee(on)` for the app's `busy()`, `pf_idle = busy_idle` (while the bee shows it reads the keys: Esc and Undo set `conn_stop`, any other key is kept), and in the main loop `conn_stop = 0` and `busy_key(&ev)` before `evnt_multi_`, so a key typed while busy comes through afterwards. `conn.c` then opens nothing more and says "stopped" (logged as `!! stopped`). A turn taken while data comes (`conn_flowing`, set by conn.c's turns after a read that brought bytes and by TLS.OVL 1.25's while it decrypts) waits 0 ms for the events instead of 5: TOS 4.04's AES takes 15-18 ms for the timer's wait, and a stock Falcon's 100 headers through a Direct connection went from 5.15 to 4.20 s (EMail's dlspeed_test, 9 Dec 2026); a wait for data keeps 5 ms (`tests/connslice`, `tests/flowturn` under XaAES) |
| `src/secret.c/.h` | `secret_encode()` returns 0 when it has to write a password as it is (no `NAME.KEY` to be had, too long), and calls `secret_warn(keyfile)` the first time in a run: the app's alert (guidelines 7.2). `tests/secret` checks it |
| `src/util.c`, `src/tz.c` | an `SBUF` grows to 1 GB at most, and refuses sizes that would overflow; a time zone offset's digits stop at four (both found by fuzzing) |
| `tests/fuzz/fuzz_net.c/.h` | the network for an app's fuzz targets: `fuzz_net_set(data, n)`, and the program's own protocol code hears the input, in pieces of 1 to 97 bytes. `FUZZ_NET_NEXT` splits the input into one part per connection, in the order they are opened (FTP's commands and data); without it, every connection carries on where the last one stopped |
| `tests/fuzz/replay.c` | runs a fuzz target on files, without libFuzzer: an app's `make test` runs its seeds and `tests/fuzz/found` (what once broke a parser) under AddressSanitizer and UBSan with the build machine's compiler, 10 s at most each |

Each networked app has `make fuzz` (clang with libFuzzer, `FUZZTIME` seconds per target) and
`tests/fuzz/` with its targets, `mkseeds.py`, `seeds/` and `found/`:

| App | Targets | What fuzzing found |
|---|---|---|
| ECal | `dav`, `ics`, `rrule`, `xml`, `inflate` | a repeated `BYMONTHDAY`/`BYYEARDAY`/`BYWEEKNO`/`BYSETPOS` writing past its array; overflows in `BYDAY` ordinals, durations and alarm triggers; XML with no text |
| EContact | `dav`, `vcard`, `jpeg`, `xml`, `inflate` | a JPEG with a second SOF leaking; a cut-short scan read for ever; a DQT read past its segment; TJpgDec's IDCT overflowing (now built with `-fwrapv`) |
| EMail | `imap`, `pop3`, `smtp`, `mime` | an IMAP literal of minus five bytes (memmove of -1) or of gigabytes; a POP3 `STAT` count sizing three arrays past 32 bits; EHLO extensions one byte past their buffer |
| EFTP | `ftp`, `list` | nothing; a multi-line reply is now kept to 8 KB |

## The heap (16 Oct 2026)

`atari/libc.c`'s `malloc`, `free`, `calloc` and `realloc` no longer walk a list of every free block
(K&R's, 14% of ECal's calendar reading in its profile). Blocks carry their size at both ends, so a
freed block joins its free neighbours at once; free blocks are in lists by size (one per size up to
508 bytes, then four per power of two), and the block that new ones are cut from is kept out of the
lists. An allocated block costs 4 bytes instead of 8. `heap_add`, the GEMDOS block sizes (512 KB, then
doubling, at most 40 blocks), `heap_st` and `heap_tt` are as they were; `realloc` now grows a block in
place when the one after it is free, and `calloc` refuses a size that overflows.

| In Hatari (EmuTOS) | K&R | now |
|---|---|---|
| 3000 calendar events' blocks, 8 MHz ST | 56.8 s | 11.2 s |
| the same, 16 MHz Falcon | 8.5 s | 4.6 s |
| 33000 `malloc`/`free` pairs, ST / Falcon | 4.9 s / 1.3 s | 4.2 s / 1.4 s |
| the same mixed calls on a 600 KB fixed heap (an accessory's), until one fails | 7000-11000 | 43000-850000 |

`tests/heap`: `make test` runs the heap on the build machine with ASan and UBSan, and as 68000 code
under QEMU (four-byte sizes and pointers): an accessory's heap filled and emptied, the GEMDOS growth,
little memory, TOS 1.x, the 40-block limit, and millions of mixed calls with every block's bytes and
the heap's structure checked. `make prg` and `run.py etos512us.img` run `HEAPT.PRG` in Hatari on a
68000 ST (where an odd address bombs) and a 68030 Falcon.

## The clock (16 Oct 2026)

`tos_ms()` in `atari/tos.c` is milliseconds by TOS's 200 Hz counter (`_hz_200`), right even when
something has set MFP timer C faster and still calls TOS's handler each time. On a real Falcon the
counter runs at 312 Hz, so EFTP showed a 16-second transfer as 25 and its speeds 1.56 times too low.
At its first call `tos_ms()` measures the counter against timer C's own count-down, which runs off the
MFP's crystal however the timer is set, for 6 of the counter's steps (30 ms when all is well, busy, once per run); more
than 3% off, it scales its times. `tos_clock()` is `""` on a true clock, else the line for an app's log
("the 200 Hz clock runs at 312.5 Hz: times corrected"). The code is EFTP's (whomper/EFTP a1e3b44).
An app's `pf_ms()` becomes `return tos_ms();`.

`Supexec` now goes through `tos_supexec()`, a function GCC can't see into. Called straight through
`trap14_wl()`, GCC took a static that the supervisor routine wrote as unchanged when nothing else took
its address (the trap's "memory" clobber doesn't cover it): `nf_debug()` dropped its first line in
every app, and `tos_ms()` dropped its correction.

`tests/clock`: `make prg` and `run.py etos512us.img` run `CLOCKT.PRG` in Hatari on an ST and a Falcon,
once with timer C at 312 Hz (a file `C:\FASTCLK`) and once at 200 Hz, and time the 8 seconds it counts
by `tos_ms()` with the build machine's clock: 8.04 and 8.00 s on the ST, 8.00 and 7.94 s on the Falcon.

## Background work (16 Oct 2026)

`ui/bgwork.c` lets an accessory, or a program, do background work without making the machine feel
slow (guideline 2.2, "A quiet start"). Work waits for its start (`START=` in the INF: `now`,
`opened`, or seconds after boot; the family's default is 60 s), runs in slices of 40 ms (80 ms on a
68000) with an event call between them, rests for 2 s after the mouse moves or a key or button is
pressed or when the program in front keeps the machine, and stops while the app's program edition
runs. It allocates nothing, so an accessory may use it at any time. Built with `-DAES_PROFILE`,
`atari/gem.c` reports every stretch between event calls over 50 ms to the emulator's console
(`AESGAP <ms> ms <tag>`).

`tests/bgwork`: `make test` checks the rules on the build machine (four planted bugs, all caught);
`make prg` and `run.py etos512us.img` run `BGT.PRG` in Hatari: 300 ms of work in one go shows as
300 ms, and 3 s of work through bgwork never held the machine longer than 85 ms on an ST (80 ms
slices) and 40 ms on a Falcon (40 ms slices).

## Speed (26 Oct 2026)

The guidelines' Speed section (the stock machines set it) times what the user waits for as the
longest stretch between event calls. Built with `-DAES_PROFILE=20`, `atari/gem.c` also reports the
start, from `appl_init` to the first event call, as `AESSTART <ms> ms`. `tests/speed/speed.py` is
the family's speed rig: an app's own `tests/hatari/speed.py` imports it, starts its program on one
of the family's machines, does the user's actions one at a time (keys, clicks, menu entries), and
checks each action's longest stretch against the guidelines' time (`speed.LINE`, `PAGE`, `DIALOG`,
`WINDOW`, `ACC`, `START`); `report()` prints the table. `make prg` and
`speed.py --selftest WORK [MACHINE]` run `SPT.PRG`, whose stretches are known (300, 30, 200 and
80 ms). On `ST` (TOS 1.04) and `Falcon-4` (TOS 4.04) each is read back to the millisecond, and only
the 200 ms one is over its time.

Every build keeps its four longest stretches with what started each (a key, WM_REDRAW, or the
app's `aes_profile_tag`): `aes_slowest()` gives them as one line for the app's log, so a real
machine says where it waits. `tests/speed/vdt.py WORK MACHINE [--nvdi]` runs `VDT.PRG`, which
times the VDI: text on and off a byte, fills, screen copies, and under NVDI a GDOS font (FreeMono)
as runs and a letter at a time. On TOS a dialog, a popup and the About box keep the screen under
them and put it back (`dialog.c`'s `dlg_under`), so nothing under them is drawn again.
`tests/mem` checks `libc.c`'s `memcpy`, `memmove`, `memset` and `memchr` (68000 loops by hand)
against plain C under qemu-m68k, as 68000 and 68030 code.
`src/inflate.c` also unpacks a piece at a time (`inflate_open`, `inflate_read`): a file of any
size through a 32 KB window, with a turn for GEM between pieces; `tests/inflate` checks it against
`inflate_raw` and zlib (every level and strategy, stored blocks after compressed ones). `str_istr`
looks for the needle's first letter before comparing the rest (`tests/istr`).
`src/ctime.c` divides with one `divu.w` where a quotient fits in 16 bits (the days of 1970 to
2149, a day's minutes, a 400-year cycle's parts), not libgcc's long division (`tests/ctime`, also as
68000 code). `pf_wopen`, `pf_wwrite` and `pf_wclose` save a file a piece at a time, as `pf_save`
does in one (`tests/futil`).
A TLS connection takes a turn for GEM (`pf_idle`) every 40 ms wherever it works long: a record's
ChaCha20-Poly1305 in 2 KB pieces (`src/chapol.c`, `tests/chapol` against BearSSL's), an AES-GCM
record's AES-CTR and GHASH the same way (`src/gcmfast.c`: four T-tables, the rounds in 68030 assembly,
`atari/gcm030.S`, and Shoup's 8-bit GHASH tables; `tests/gcm` against BearSSL's), the DSP's
curves (`atari/dspec.c`, back to user mode between commands) and RSA (`atari/dsprsa.c`, the answer
waited for in user mode), the chain's certificates, and a record that trickles in.
A server's alert 20 or 47 after a connection whose work was partly the DSP's, or a curve's job that
took over three times its usual turns with its self-test then wrong, leaves the DSP alone for the
session (`tls_dsp_distrust`, `src/dsptrust.h`, `tests/dsptrust`, `tests/tlsfiles`'s dsp case): RSA,
the curves and Poly1305 on the 68030, the connection tried again (`TLS_RETRY_68030`).
TLS.OVL's cryptography is offered on its own too (`src/tlscrypto.h`, `tlsc_*`, since 1.26): hashes,
AES-256-IGE, a modular exponentiation and PBKDF2-HMAC-SHA512 in steps for EChat, and since 1.27
ChaCha20-Poly1305 (`tlsc_aead`) for EWeb's saved passwords, and since 1.28 random bytes (`tlsc_random`,
BearSSL's HMAC-DRBG seeded as TLS's own randomness, fresh jitter stirred in at every call) for EChat, and
since 1.31 SHA-256 in pieces (`tlsc_sha256_begin`, `_update`, `_end`, the state the caller's `TLSC_SHA256`)
for EChat's received packets hashed across GEM turns, and since 1.32 `tlsc_random_fast`, the same DRBG
stirred every 16th call and at least every 4 KB drawn (common decides, not the caller), about half
`tlsc_random`'s time for 64 bytes (19.4 ms against 40.5 on a Falcon-4:16, `tests/tlsbench`); `tests/tlscrypto` checks the sealing and
the key derivation against RFC 8439 and Python's hashlib, here and as 68030 code, and
`tests/coldfire`'s `test_tlsfb` the ColdFire's.
AES-256-IGE (MTProto's, EChat's photos) is T-table AES in 68030 assembly both ways in the 68030 and
68060 builds (`atari/ige030.S`, `ige030_enc` and `ige030_dec`: BearSSL's key schedules, gcmfast.c's
`gcm_te` for encryption, and the inverse tables `ige_td` and `ige_is`, 4.25 KB, made at the first
call by tlscrypto.c), the ColdFire's and the build machine's BearSSL's aes_big a block at a time;
`tests/tlscrypto` checks both ways against Python's (`mkige.py`: 3 keys, 16 bytes to 64 KB) and the C
path, the qemu-m68k run through the assembly (its calls counted). TLSBENCH on Falcon-4 (16 MHz, cycles a
byte): 299 encrypting and 302 decrypting, against the C's 572 and 673 (`tests/tlsbench`'s `ige`, `iged`,
`igec`, `igedc`).

## People from EContact (17 Oct 2026)

EMail and ECal show people by name and let the user pick them in EContact by asking EContact, with
the family's one message besides the AV protocol's, PEOPLE (0x4E43, guideline 4.1). CONTACTS.TXT
and EContact's integration patches go; nothing reads another app's files.
- `ui/av_people.c`: `av_people(id, text)` sends a PEOPLE string (laid out as VA_START, answered with
  AV_STARTED, one at a time, lost after 3 s). Only the apps that send PEOPLE (EMail, ECal, EContact)
  link it; the others don't carry its 1K buffer and code (EFTP measured 1.3 KB on a 1 MB ST).
- `ui/av.c`: `av_message()` hands PEOPLE strings over as `AV_PEOPLE`; `av_name()` is the name the
  AES knows us by.
- `ui/people_ask.c`: the asker's side (`people_name(addr)` gives the name at once, or 0 while it is
  being asked; `people_pick()`; `people_message()`; `people_poll()` each turn; a callback when names
  come or change) and EContact's (`people_question()`, `people_next()`, `people_answer()`, which cuts
  answers into whole commands of at most 1 KB). Memory is taken once, in `people_init()`.
- `ui/people_file.c`: EContact's CONTACTS.TXT when EContact isn't loaded, an option the user turns on
  in EMail's or ECal's Settings (guidelines 4.1, 21 Oct 2026): `people_file(folder, message)` on,
  `people_file(0, 0)` off. Names come from the file, read in 2 KB pieces, once a round of questions
  and not again while it is unchanged; `people_pick()` opens the people dialog on the file (Find
  line, list with a scroll bar, a click marks, a double click takes one, Return the marked). The
  apps that offer the option link it (with `plat.h`'s `pf_info`, `pf_load`).

`tests/people`: `make test`, the asker against a pretend EContact and EContact's side (seven planted
bugs, all caught), and the names from a CONTACTS.TXT (pieces, case, unchanged, rewritten, missing);
`tests/av` checks PEOPLE in and out.

`tests/tz`: `make test`, 83 million offsets from the kept zone-years against the rules: every built-in
zone around each change from 1990 to 2040, random moments, a zone whose rules change at the same
address, and one that changes on new year's day (four planted bugs, all caught).

## Elliptic curves on the DSP (18 Oct 2026, from EWeb)

The handshake's elliptic curves, done by the Falcon's DSP56001 as `dsprsa.c` does RSA. On a 50 MHz
68030 BearSSL's `br_ec_all_m31` takes 8 million instructions for an X25519 key exchange, 21 million to
check an ECDSA P-256 signature and 119 million for P-384 (BearSSL's P-384 code is generic): EWeb's
first fetch of Wikipedia, whose certificates are ECDSA only, spent 86 seconds in the handshake.

| File | What it does |
|---|---|
| `dsp/ec.a56`, `dsp/ec_prog.h` | arithmetic modulo a prime (up to 527 bits) on the DSP: 128 numbers held there, each command a 24-bit word (Montgomery product by product scanning, sum, difference, out, is-zero). `cd dsp && a56 ec.a56 && python3 mkh.py a56.out ec_prog.h dsp_ec_prog ec.a56` |
| `src/ecdsp.c/.h` | BearSSL's `br_ec_impl` with the curves worked out as streams of those commands: P-256, P-384, P-521 (Jacobian, 4-bit windows) and Curve25519 (RFC 7748's ladder); `ecdsp_vrfy_asn1` checks a whole ECDSA signature there, the inverse modulo the order included (2 to 6 million 68030 instructions in BearSSL's). The secret scalars give the DSP the same commands whatever their bits. Any other curve, or a DSP that can't be had, goes to `br_ec_all_m31` |
| `atari/dspec.c/.h` | the port: Dsp_Lock, the bootstrap, the host port; the job runs in supervisor mode on the program's own stack (`Super(0)`, not `Supexec`) |
| `ui/dsp_ec.c` | `falcon_dsp_ec_init()`, after `falcon_dsp_init()`: when Falcon mode and the DSP are on, every handshake's curves go to the DSP (`tls_set_ec`), after a self-test (RFC 7748's first X25519 example) the first time; `falcon_dsp_ec_state()` says "DSP" or "68030"; each operation is in the log ("ECDSA P-384 on the DSP, 780 ms") |
| `src/tls.c/.h`, `src/conn.c/.h` | `tls_set_ec()`, `tls_ec_fast()`. With the curves on the DSP the first hello offers ECDSA as well as RSA, instead of asking for RSA and connecting again; `c->tls_ms` counts the tries a server refused, and `c->tls_tries` says how many it took |

It is opt-in: an app builds `ecdsp.c`, `dspec.c` and `dsp_ec.c`, declares the two calls in its `ui.h`
and calls `falcon_dsp_ec_init()`; an app that doesn't builds exactly as before.

Times on the DSP (32 MHz), counted on Hatari's DSP core: X25519 0.23 s, an ECDSA P-256 check 0.40 s,
P-384 0.78 s, P-521 1.7 s (for P-384: 40 s or more on the 68030). In EWeb's Hatari rig a handshake with
an ECDSA certificate (a P-256 key, signed with P-384) took 1.1 s, but Hatari runs the DSP more than
twice as fast as a real one when the 68030 is set to 32 MHz: count on about 2 s.

On a DFB1 (EWeb 0.6, Wikipedia, the 68030's caches off): P-384 0.94 s, P-256 0.44 s, X25519 0.24 s;
the handshake 12.8 s, of which 4.5 s on the DSP.

## The handshake in the log (18 Oct 2026, from EWeb)

Every app with a connection log gets these. `conn.c` keeps a TLS handshake's lines in the log's buffer
until the handshake ends: written out one at a time, each cost about half a second on a DFB1's disk,
which was a quarter of the handshake. `tls.c` logs the handshake's steps through `tls_log` (conn.c sets
it): the random seed ready (`SEED.DAT` read and written), the server's first answer after the hello,
the server's certificates (how many, their bytes, the time spent decoding and checking them against
the time they took to arrive), and how much of the handshake was waiting for the network.
`dsp_ec.c`'s self-test line gives its own time, and leaves it out of the first operation's.

## Handshakes: the seed, the roots' names, the signatures already checked (18 Oct 2026, from EWeb)

From the DFB1's log (EWeb 0.7, Wikipedia): saving `SEED.DAT` took 2.9 s of an 8.5 s handshake, and
BearSSL spent 3.8 million 68030 instructions finding each certificate's issuer among the 121 roots.
In `src/tls.c`:

- **`SEED.DAT`** is written once a session, over the old one in place when the app's `plat.h`
  defines `PF_UPDATE` ("an existing file, written over from the start, not truncated": `Fopen(path,
  1)` on TOS, `O_WRONLY` on POSIX); otherwise with `pf_save` as before. An app adds `PF_UPDATE` to
  its `plat.h` and `pf_open` to get it.
- **The roots' names** are hashed once a session: the X.509 engine's name hash is `tls.c`'s own
  SHA-256, which remembers a root's (BearSSL itself unchanged).
- **Signatures already checked** (ECDSA, of certificates) are remembered: 64 SHA-256 keys of the
  curve, key, signed hash and signature, after a check that succeeded; `tls_sigs_path` keeps them
  between sessions (EWeb: `SIGS.DAT`), empty keeps them for the session. Names, dates, uses and the
  chain to a root are still BearSSL's to decide. The log's certificates line says how many were
  known.

## `ROOTS.DAT` told by `CACERT.PEM`'s date; the answer's times (18 Oct 2026, from EWeb)

From EWeb 0.8's log on a DFB1: reading the root certificates took 1.5 s a run, mostly reading all
186 KB of `CACERT.PEM` for the checksum that says `ROOTS.DAT` was made from it.

- `ROOTS.DAT` has a new layout (`MAILROOTS2`: CACERT.PEM's size, checksum and date). The old one
  (`MAILROOTS1`) is still read. `tools/mkroots` writes the new one with no date.
- New hook `tls_file_stamp` (`tls.h`): a function giving a file's date and time, 0 if missing; an app
  sets it to its `pf_stamp` (or leaves it NULL: the checksum every time, as before). With it, the
  first run that checks the checksum writes the date into `ROOTS.DAT` (in place with `PF_UPDATE`;
  a `MAILROOTS1` file is written again, once), and later runs compare size and date only. A
  different `CACERT.PEM` (another size or date) is checked by its checksum again.
- After a TLS request, the log gets "the answer's first bytes came N ms after the request" and "its
  first N bytes decrypted N ms after the request". `conn.c` writes TLS lines outside a handshake as
  " .. ", which doesn't write the log out at once.

`tests/ec`: `make test` checks `ecdsp.c` against BearSSL with a C model of `ec.a56` (key exchanges and
signature checks on every curve, RFC 7748's vectors, doublings and the point at infinity inside a
check, points off the curve, good and bad signatures with short and long hashes: 902 checks);
`./fetch-hatari.sh` then `make sim` runs the same through `ec.a56` itself on Hatari's DSP core
(fetched, not kept here) and prints the DSP's time for each kind of operation.

## Pictures (19 Oct 2026, from EContact and EWeb)

Decided 19 Oct 2026: the family's picture code in one place, for EWeb's pages and
EContact's photos. EContact and ECal keep their own copies until their sessions move them over.

| Files | From | What it does |
|---|---|---|
| `src/inflate.c/.h` | ECal and EContact (the same file), with EWeb's limit | gzip, zlib and raw DEFLATE; `max` caps what it unpacks (`-1` past it): pass `LONG_MAX` for the old behaviour |
| `third_party/tjpgd/` | EContact | ChaN's TJpgDec R0.03 with EContact's two 68000 changes (`README.txt`) and its configuration: small, for the 68000 programs |
| `src/jpegdc.c/.h` | EContact | the JPEGs TJpgDec won't take (progressive, SOF1, CMYK...), from each 8x8 block's average |
| `third_party/libjpeg-turbo/`, `src/pic_lj8.c` | libjpeg-turbo 3.1.4 | the decoder only, 8-bit (`AERA.md`): every JPEG a page has, unpacked at n/8 of its size; for a 68030 with memory to spare (EWeb). On a 68030 1.4 times as quick as TJpgDec at full size, three times on a photo shown at 40%, five on a big one shown small |
| `src/png.c/.h` | new | PNG: every colour type and depth, interlaced, `tRNS`; rows out as they are unfiltered, so a picture that isn't interlaced is never whole in memory at four bytes a pixel |
| `third_party/nsgif/` | NetSurf | libnsgif, unchanged (`AERA.md`) |
| `third_party/libwebp/` | libwebp 1.6.0 | Google's decoder only, unchanged but for its build settings and a float-free `random_utils.c` (`AERA.md`; BSD licence); with `-DPIC_LIBWEBP` (EWeb's `EWEB.PRG`, 24 Oct 2026). 93 KB of 68030 code in `EWEB.PRG`; a lossy picture takes about 193 68030 instructions a pixel at any size shown (a JPEG 96 at its size, 32 shown at a third: libjpeg unpacks it smaller), so 1 megapixel is about 40 s on a DFB1 |
| `src/pic.c/.h` | new | `pic_kind`, `pic_size` from the header, `pic_decode(data, len, w, h, max_px, &why)`: JPEG, PNG or GIF (WebP with `-DPIC_LIBWEBP`) straight to the size shown (averaged when smaller, a JPEG unpacked smaller first; repeated when larger), RGB 5-6-5 with an alpha only when it has one; `pic_dither` to the screen's pens (Floyd-Steinberg, serpentine; a colour wanted past the cube's edges finds the pen that lies that way, so light blue on 16 colours stays blue). JPEG by TJpgDec and jpegdc, or with `-DPIC_LIBJPEG` by libjpeg-turbo. A lossy WebP comes to the scaler a band of rows at a time (libwebp's `VP8Io`), never whole; a lossless one is whole while it is decoded (libwebp's way, 8 bytes a pixel); an animated one isn't taken |

`tests/pic`: `fetch.sh` (PngSuite, libjpeg-turbo's and libnsgif's test pictures, at fixed commits),
then `make test` compares every picture with Pillow, with each JPEG decoder (PNG, GIF and lossless
WebP the same in every pixel, JPEG and lossy WebP close: their chroma, nearest rather than
smoothed), shrunk and enlarged against a model of the scaler, dithered, and cut short or damaged
under AddressSanitizer and UBSan; WebP (made by Pillow: lossy and lossless, with alpha, an odd
size, a big one, an animation that is refused) in libjpeg-turbo's builds, refused in TJpgDec's;
`make test68k` checks that the 68030 builds (qemu-m68k) give the very same bytes.

Build: `-Icommon/third_party/nsgif/include`, and either `-Icommon/third_party/tjpgd` with
`jpegdc.c` and `tjpgd.c` (built with `-fwrapv`: its IDCT wraps on damaged data, as it does on the
68000) or libjpeg-turbo's flags (its `AERA.md`) with `pic_lj8.c`; for WebP too, `-DPIC_LIBWEBP
-DHAVE_CONFIG_H -Icommon/third_party/libwebp` and libwebp's files (its `AERA.md`, `tests/pic/Makefile`'s
`WP_SRC`). `atari/include/stdio.h` names `FILE` (no functions) for libjpeg's prototypes.

### JPEGs and the dither on the DSP (20 and 21 Oct 2026, from EWeb)

With libjpeg-turbo (`-DPIC_LIBJPEG`) the Falcon's DSP56001 can decode a baseline JPEG: libjpeg reads
its headers, `pic.c` sends the scan's bytes as the DSP asks for them (the 0 after each `$FF` taken
out), and the DSP unpacks the Huffman codes, transforms, makes the colours and sends each MCU's
pixels back from its host interrupt while it decodes the next. So a stock Falcon's 68030 only copies
bytes in and pixels out: it was the slower half when it unpacked the codes itself (the first version,
a DSP that took the transform and colours: 8.5 s on the 68030 against 2.6 s with the DSP on a stock
Falcon, 2.1 s and 1.1 s on a DFB1X; the stock Falcon is the one to make fast, as most have one).

| File | What it does |
|---|---|
| `dsp/jpeg.a56`, `dsp/jpeg_prog.h` | the Huffman codes (an 8-bit lookahead table for the code, and for AC coefficients a 9-bit one, made on the DSP, giving the run and value at once when the code and value fit, as libjpeg-turbo's fast path does; longer codes by maxcode), dequantising, the transform straight to n/8 of the size (each pixel the mean of the ones it covers, any n from 2 to 8; only the rows and columns a block uses; a block of its DC alone filled at once), the colours from Y Cb Cr with the chroma repeated over the luma it covers, each channel's bits from a table at Y + its term (libjpeg's way; the tables made on the DSP for 5-6-5 or R G B), the pixels sent by the host interrupt from one buffer while the next MCU goes into the other. A picture shown smaller it shrinks too (the scaler's centre mapping): each pixel's R, G and B as sums into the box of the pixel shown it falls in, the boxes going on into the next MCU or row of MCUs carried, the rest sent as their means, rounded as the scaler does; so only the pixels shown come back, the same as the scaler's. Two parts: the bootstrap loads the first 512 words, which load the rest into external memory (`mkh.py` writes both). `cd dsp && a56 jpeg.a56 && python3 mkh.py a56.out jpeg_prog.h dsp_jpeg_prog jpeg.a56` |
| `src/pic.c/.h` | `pic_dsp` (a `PIC_DSP` port, NULL: the 68030 does it all): JPEGs of one scan, grey or Y Cb Cr with the chroma halved at most, 8-bit, Huffman-coded, shown at 2/8 or more go to the DSP; progressive and arithmetic-coded ones of the same kinds (21 Oct 2026) have libjpeg read their scans into coefficients (`jpeg_read_coefficients`, on the 68030) and the DSP do the rest from them (each block's coefficients sent in zigzag order to its last other than 0, asked for as the scan is: `jpeg.a56`'s V_SCALE bit 1); CMYK stays with libjpeg. The first such JPEG checks the DSP on a known picture, against libjpeg's own decode; a DSP that gets it wrong or stops answering is left alone for the session. `pic_dsp_state()` says "DSP", "68030" or "-" (not tried yet) |
| `atari/dspjpeg.c/.h` | the port, for both programs (`begin(PIC_DSP_JPEG)` or `begin(PIC_DSP_DITHER)`): Dsp_Lock for the whole picture, the bootstrap, the host port (the scan's words in one `Supexec`, two bytes a word; each MCU's pixels in another, each word waited for; so the program's polls run in user mode); a picture that ended cleanly leaves the program at its commands, and the next for the same program asks it (PING: "JPG" or "DTH") instead of loading it again |

| `dsp/dither.a56`, `dsp/dither_prog.h` | (21 Oct 2026) `pic_dither`'s Floyd-Steinberg for 3 pens or more, the very pens the 68030's `dither_many` gives: serpentine, each component wanted limited to -128..383 by the accumulator's limiter, its pen from a near table of 32 x 32 x 32 cells (three to a word, worked out the first time a cell is wanted by `nearest_far`'s own search, kept while the program and the palette stay), the next row's errors written over the row's own as each is done. The rows come in by the host's receive interrupt into a ring of two while the last is dithered (the wait takes a word itself as well: Hatari 2.4.1 raises no interrupt for a word sent while the DSP had none waiting), the pens go back three to a word from the transmit interrupt. `cd dsp && a56 dither.a56 && python3 mkh.py a56.out dither_prog.h dsp_dither_prog dither.a56` |

It is opt-in: an app builds `dspjpeg.c` and sets `pic_dsp = &dspjpeg_port` when `dspjpeg_present()`.
`pic_dither` then has the DSP dither pictures of 1024 pixels or more and up to 1280 wide to 3 pens
or more (two keep their own dither on the 68030): the 68030 sends the palette's tables once, each
row's pixels and reads the pens of the row before; the first time, a known picture (some of it
clear) is dithered both ways and must give the same pens, or the 68030 dithers from then on
(`pic_dither_state()`: "DSP", "68030" or "-"); `pic_dsp_dither` (1) 0 leaves it to the 68030.
`pic_dsp_shrink` (1) has the DSP shrink a picture shown smaller when its boxes are 16 pixels or
fewer and its tables fit (else the R G B rows come back for the scaler); the tests set it to 0 to
compare the two, which give the same bytes.
`tests/pic`: `make testdsp` runs every check of `make test` with `jpeg.a56` on Hatari's DSP core
(`dsp_sim.c`; `../ec/fetch-hatari.sh` first): 361 checks, the damaged files under AddressSanitizer
and UBSan included. Against Pillow it is closer than libjpeg's fast transform for 4:4:4 and grey
(its transform is exact) and a little further for 4:2:0 (it repeats the chroma, as TJpgDec does,
where libjpeg blends it). `PIC_DSP_CYCLES=1` prints the DSP's cycles, `PIC_DSP_PROFILE=FILE` writes
them for each address (the first part and the rest), `PIC_DSP_TRACE=ADDR` (and `PIC_DSP_FOLLOW=N`) and
`PIC_DSP_DUMP=[x]ADDR,N` (at the end) or `PIC_DSP_DUMPAT=PC,N,[x]ADDR,LEN` (the Nth time it is at PC) show its registers and memory; `PIC_DSP_SHRINK=0` leaves shrinking to the scaler; `PIC_DSP_RELOAD=1` loads the program for every picture. `make testdsp` also dithers every picture both ways, to 4, 16 and 256 colours at its size and at 61 x 37 (`test_pic -X`): 432 dithers, the same pens to the bit. On Hatari's stock Falcon the 480 x 320 photo is dithered to 16 colours in 9.6 s on the 68030 and 1.14 s on the DSP; at 192 x 128 to 256 colours, 1.74 s and 0.23 s (the DSP takes 174 cycles a pixel). On Hatari's stock Falcon (16 MHz, its DSP;
`PICBENCH.TTP` in EWeb, its `PHOTO.JPG`) a 480 x 320 photo takes 4.64 s on the 68030 and 0.58 s with
the DSP (the first version: 1.40 s); shown at 192 x 128, 3.07 s and 0.45 s (0.69 s before the DSP
shrank it); a 1024 x 683 photo shown at 600 x 400, 18.5 s and 2.0 s. A progressive JPEG's transform, colours and upsampling were two thirds of libjpeg's work on the 68030 (6.85 s for the photo saved progressive, its scans' codes the rest); they are the DSP's now. Hatari runs a stock Falcon
about 1.8 times as fast as a real one. The R G B tables' red is exact since (it was one below for some
reds, and took one from green and blue).

The scaler sums a JPEG's rows (solid, each pixel shown from 257 or fewer) in 16 bits, a third of the
memory the five longs of a picture with alpha take: a third less time shrinking on the 68030.
A `PIC_PAL`'s nearest-pen table (32 KB) is made only for more than 4 pens, by `pic_pal_init`
(`pic_pal_free` gives it back; a `PIC_PAL` starts zeroed): monochrome and 4-colour screens work each
pen out, and EWeb's 1 MB ST got its 32 KB back.

## TLS.OVL: one program for every Atari (24 Oct 2026)

The design: the TLS (`src/tls.c`, BearSSL, the DSP's `ui/dsp.c`, `ui/dsp_ec.c`, `src/ecdsp.c`,
`atari/dsprsa.c`, `atari/dspec.c`, as 68030 code) in a file of the family's own, `TLS.OVL`, which
every program carries next to it; no ST editions. The guidelines, 7.4.

| Files | What |
|---|---|
| `src/tlsovl.h` | the program and TLS.OVL meet here: `TLS_HOST` (what the program lends: memory, files, network, clock, log) and `TLS_OVL` (tls.h's calls and the DSP's), both only ever growing at the end (`TLS_HOST`'s `flowing`, the program's `conn_flowing`, since 1.25: an older program's table, without it, is still taken); `TLSOVL_MAJOR` for a change that can't; the program's calls (`tls_ovl_path`, `tls_ovl_load`, `tls_ovl_version`, `tls_ovl_unload`) |
| `src/ovl.c/.h` | loads a file in TOS's program format into malloc'd memory and applies its fixups, in one go and closed before `pf_idle`: no Pexec, no memory of TOS's own, no file open across an event call, so an accessory loads it into its heap |
| `atari/tls_ovl.c` | the program's side: tls.h's calls handed on, TLS.OVL loaded at the first need (a 68020 or better: the `_CPU` cookie; the CPU's caches cleared after), the settings copied over before each call; "TLS.OVL 1.0 loaded, 139 KB, 50 ms" in the log |
| `ui/dsp_ovl.c` | `falcon_dsp_init()` and the rest, for a program with TLS.OVL |
| `tlsovl/` | TLS.OVL itself: `head.c` (its table, the program's calls through `TLS_HOST`), `ovl.ld`, `src/plat.h`, `VERSION`; `make`, `make check` (the committed `TLS.OVL` is its sources' build: the build is reproducible), `make release` |
| `tests/tlsovl/` | the loader on the build machine with the real TLS.OVL and hand-made fixup tables, good and damaged |

`src/tls.c` answers `tls_ovl_*` too, as a program with the TLS built in (EWeb, the build machine's
tests). `atari/libc.c` builds its strings and `vsnprintf` without the heap for TLS.OVL
(`LIBC_NO_HEAP`); `ui/dsp.c` and `ui/dsp_ec.c` build without the app's `opt` (`TLSOVL_BUILD`).

Tried with EFTP 1.48's code, EFTP.PRG linked with TLS.OVL: 201,199 bytes (1.48: 313,927; EFTPST.PRG
200,977). FTPS in Hatari on the Falcon with real TOS 4.04, RSA on the DSP and the data connections
resuming the session (`secure_test.py ftps`, all passed: a 4,150 ms handshake against 4,125 ms with
the TLS built in); the same program on the 1 MB ST through the gateway (`secure_test.py sftp`,
`net_test.py`, all passed); without TLS.OVL, "TLS.OVL is missing" and no crash.

## Sound (5 Dec 2026, from EPlay)

EPlay's sound layer, for every program that plays sound (EVideo first): `atari/snd.c/.h` (the
Falcon's matrix and its 16-bit DMA through the XBIOS's sound calls, the TT's and the STE's 8-bit DMA
at their registers, an external clock on the DSP port measured, and all of it put back as it was
found), `atari/sndfb.c` (the same calls over the XBIOS's sound calls alone: the FireBee, a Milan's
GSXB, a Vampire's 68080), `atari/feed.c/.h` and `feed.S` (a tick from the MFP's Timer A that feeds
the ring from memory, so nothing the sound needs waits on GEM), `atari/feedfb.c` (that tick from
GEM's turns where there is no interrupt), `atari/ym.c/.h` (the YM2149 written from the tick, the
keyboard's click and the bell off meanwhile), `atari/sndroute.h` (where the matrix sends a sound:
the codec only on a clock it can play), `atari/sndcall.h` (the XBIOS's sound calls and their
numbers) and `atari/xalloc.h` (`Mxalloc` where TOS has it, `Malloc` on a TOS that hasn't: an ST's
ring). EPlay 1.70's code, the names `snd_*`, `feed_*`, `ym_*`; nothing of EPlay's own is in it (its
DSP decoder, its playlist, the FDI).

The external clock's measure (220 ms of the DMA counted at `snd_init`'s first `snd_take`) only
while `snd_ext_use` is 1: a program that plays at the Falcon's own rates alone sets it to 0 before
`snd_init`, and starts that much sooner (EVideo, 7 Dec 2026: 430 ms to 120 on a Falcon).

What a program does with it (EVideo's ring: `snd_open_raw`):

| Need | Calls |
|---|---|
| the sound, or a clear "busy" | `snd_init(&why)` once at the start: 0 when the machine has no DMA sound (`snd_fail` `SND_FAIL_NODMA`) or the XBIOS's sound is held (`SND_FAIL_BUSY`), `why` a sentence for an alert in the program's own words. Then `snd_take()` before playing: 0 when another program holds the sound system (`Locksnd`); the program says so and does not retry by itself. `snd_give()` when it stops. The sound is held only while it plays |
| what the machine plays | `snd_formats()`: `SND_S8_MONO`, `SND_S8_STEREO` (signed 8-bit), `SND_S16_STEREO` (16-bit big-endian); a Falcon all three, a TT or an STE the 8-bit two, the XBIOS's sound alone 16-bit stereo. `snd_rate_list(&rates)`: the DMA's own rates, highest first (a Falcon 49,170 to 8,195 Hz, an STE 50,066 to 6,258, a TT down to 12,517, the FireBee 49,170); `snd_open_raw` takes a Falcon's external clock's rate (`snd_ext_rate`, 0: none) as well |
| a ring of its own, in the DMA's form | `snd_open_raw(rate, form, frames)` (ST RAM, silent, stopped; taken again only for a larger one), then `snd_room()`, `snd_raw_ptr(&n)` (bytes: n frames there before the ring's end) and `snd_wrote(n)`; `snd_play()`; `snd_close()` |
| the DMA's place as the clock | `snd_played()`: the DMA's frames since the open, 32 bits, only ever up, a plain read outside the tick; brought up to date by `snd_update()` from the tick (`feed_on(tick, hz)`), and where the sound is the XBIOS's alone by `snd_poll()` and `feed_poll()` from GEM's turn (there it steps with the 200 Hz clock between `Buffptr`'s words: 5 ms) |
| pause and resume | `snd_pause()`: the DMA stopped where it is, the ring turned so that what was written plays first, the sound given back (`snd_give`). `snd_resume()`: taken again (0: another program has it, still paused), set up again (the codec's volume as it was), played on; `snd_played()` kept, `snd_paused()` |
| silence where it falls behind | `snd_quiet(lead)` from the tick: with fewer than `lead` frames written ahead, silence up to it, never the ring's old sound. A stretch counts once in `snd_underruns` (until the program writes again), its frames in `snd_silent`: the program's own place is `snd_played() - snd_silent` |
| everything given back | `snd_exit()` at the end (the ring, the matrix's registers, the 8-bit DMA's, the codec's adder); and however the program ends (a crash, a MiNT signal it can hear), `term_install()` once at the start (`atari/term.c/.h`, below): its terminate handler calls `feed_term()`, `ym_term()` and `snd_term()` where they are linked, so that a crash leaves no DMA running, no Timer A taken, no sound locked |

EPlay's own rings (`snd_open`: 16-bit frames at the file's rate, `snd_ptr`, resampled to the 8-bit
DMA's rate by `snd_wrote`; `snd_put8_raw`) are there too; a program uses one kind or the other.

**The terminate handler** (`atari/term.c/.h`, 6 Dec 2026, EPlay's term.c made the family's):
`term_install()` puts a handler on the terminate vector (etv_term, `Setexc(0x102)`) on crash.h's chain,
before or after `crash_install`. Its entry has an XBRA header (`'AETM'`). It runs once, in supervisor
mode, however the program ends: a Pterm, a crash after the catcher's report, or under MiNT a signal the
process can hear (SIGTERM, SIGBUS, SIGILL; never SIGKILL). It takes itself off the vector (out of the
XBRA chain when another hooked it after). Then, in this order: `feed_term()` and `ym_term()` (the tick
stopped first), the program's own `term_app()` (a weak hook: EPlay's DSP and its host port; after the
tick, which could otherwise turn its interrupt on again), and `snd_term()`. Each of the three is called only
where it is linked (weak references) and only if it was set up. No AES or VDI; `snd_term`'s Unlocksnd is the one
XBIOS call. NatFeats: "AERA term: the tick and the sound put away". `tests/term`: the walk off the vector
on the build machine (`make test`); TERMSND.PRG (`make prg`, `run.py`) plays sound in a child that
crashes (TOS 4.04, TOS 1.62), quits with everything running, or is killed under FreeMiNT (SIGTERM,
SIGBUS, SIGILL). The parent then finds Timer A, the DMA and the sound free, and plays.

**The volume** (`atari/sndvol.c`, in snd.h; 6 Dec 2026, EPlay's play.c without its ReplayGain and FDI):
0 silent to `SND_VOL_MAX` (24) full, 0 dB, logarithmic as EPlay's (decided 17 Nov 2026):
- `snd_vol_att(v)` gives the steps of 1.5 dB down, to 18 dB, then 3 dB to 39, then 6 dB to 60.
- `snd_gain_of(att)` gives a step's Q15 gain.
- `snd_set_att(att, mute)` sets the hardware's share of an attenuation (1.5 dB steps, any size: a program's
  own cut added, EPlay's ReplayGain on the STE's LMC) and returns the gain left for the samples (32768: as
  they are; 0: silent; a program's boost goes on it). `snd_set_volume(v)` is
  `snd_set_att(snd_vol_att(v), v <= 0)`. Call either at each change and after each `snd_take`/`snd_resume`.
  The share:
  - the STE: its LMC1992, all of it;
  - the TT: the samples, all of it;
  - a Falcon's own sound: the samples, all of it, the codec at 0 dB (its attenuation is the DAC's
    alone, not the DSP port's; EPlay, 16 Nov 2026);
  - the XBIOS's sound alone: the codec to 22.5 dB, the rest on the samples.
- `snd_scale(p, bytes, form, gain)` puts that gain on a raw ring's bytes as they are written. Signed 8-bit
  goes through a table made at each new gain; 16-bit uses a 16 x 16 multiply below 32768, and over it (a
  program's own gain on top, EPlay's ReplayGain) it clips. At 32768 nothing is touched. The 8-bit table is
  made again at each new gain, so no caller sets a new gain each block while a volume glides.

On an 8 MHz 68000 (`tests/sndvol`, VOLT.PRG): a second of 8-bit mono at 12.5 kHz takes 77 ms, the table
15 ms at each new gain; 8-bit stereo at 25 kHz takes 308 ms; 16-bit stereo at 49 kHz takes 1.5 s, beyond
the ST, which never plays it (the STE's whole volume is its LMC1992's). `tests/sndvol`: the steps, the
split per machine and the scaling on the build machine (`make test`).

Weak hooks, as `gem_emu.c` does `evnt_multi_emu`: `snd_exit_hook()` runs in `snd_exit` before the
sound is given back (EPlay's FDI lines put back), `snd_is_080()` says a Vampire's 68080 (EPlay's
test in its decoder); empty or 0 when the program has none. A program with its own work at the
matrix (EPlay's DSP and FDI, its `snddsp.c`) has `sndcall.h`, `snd_connect(DSPXMIT, ext, pre)` (its
play routed as the DMA's are), `snd_open_to(rate, ext, feed)` (the ring to the DSP's receive),
`snd_ext_measure()`, `snd_rates`/`snd_prescales`, `snd_put_regs()` and `snd_port_digital` (1 when
something digital is on the DSP port: the codec kept silent on its clock).

Built three ways: `-DSND_XB_ONLY` (the FireBee's build: `sndfb.c` and `feedfb.c` as `snd.o` and
`feed.o`, no `snd.c`), `-DSND_68000` (an STE's build: `snd.c` with no XBIOS-only path, the 68000's
way of writing the 8-bit ring), or neither (`snd.c` and `feed.c`, with `sndfb.c` and `feedfb.c` built
again as `sndxb.o` with `-DSND_XB_IN` and `feedxb.o` with `-DFEED_XB_IN`, chosen at `snd_init`). The
tick's functions are `HOT_CODE` (`src/hotcode.h`), so a program links with
`-Wl,--sort-section=name`. The tick runs in an interrupt: no TOS, GEM or VDI call in it.

Tests: `tests/snd` (`make test`): `sndroute.h` against a model of the Falcon's matrix (each
destination keeps its source until a Devconnect names it; the codec on an FDI's clock plays noise);
`route.py`, every Devconnect in `snd.c` that names the codec on the external clock through it (a
program runs it on its own file too: `route.py --plays 2 common/atari/snd.c atari/snddsp.c`); and
`test_raw.c`, `snd.c`'s own ring turn and `snd_quiet` against a model of the ring (the turn at every
place for 1, 2 and 4 bytes a frame; a stretch of silence counted once). `make prg` and `run.py`:
`RAWT.PRG` from `C:\AUTO` on an STE (TOS 1.62), a TT (3.06), a Falcon (4.04) and the FireBee stand-in,
each form at a rate of the machine's: frames numbered as written, the frame the DMA reads at its
place against `snd_played()` (within 16 frames, a 200 Hz tick's on the XBIOS's sound alone), before
a pause and after the resume; the count still and the sound free while paused; `snd_quiet`'s
silence played, one underrun (5 Dec 2026: all passed). EPlay's rigs play through the rest on the
Falcon, the STE, the TT and the FireBee stand-in.

## The media library (6 Dec 2026, from EPlay)

EPlay's library, for every program that browses a media server (EVideo first): `src/medialib.c/.h`
(the table of adapters, list lines, the text of requests), `src/libjf.c/.h` (Jellyfin) and
`src/json.c/.h` (the JSON reader that walks an answer in place). An adapter makes requests
(`ML_REQ`: path, Authorization, body) and reads the answers; the app sends them, as its network is
its own. `medialib.h` names no adapter: an app registers those it links at its start
(`ml_register(&ml_jellyfin)`, at most `ML_MAX`) and gives its name and version (`ml_app("EVideo",
"0.4")`), which the server is told. Kinds: music (artist, album, playlist, song), the Podcasts
tab's, and video (series, season, episode as `MK_SHOW`, film, other video), each with what it plays
as (`MM_AUDIO`, `MM_VIDEO`, `MM_NONE` for a folder of others). Lists: music's, `MQ_SERIES`,
`MQ_MOVIES`, a series' seasons and a season's episodes (`MQ_IN`), and `MQ_RESUME` (those stopped
part way, audio or video). An item carries where it was stopped (`resume_ms`) and `played`;
`details` reads one with its words (a film's story); `report(id, at_ms, ended)` tells the server
where play stopped (Jellyfin: `POST /Sessions/Playing/Stopped` with `PositionTicks`; one that ended,
`POST /UserPlayedItems/{id}`), 0 for a server that keeps no place. `stream` gives audio's address,
MP3 at the account's kbit/s; a video has none: it plays through the Gateway's video service by its
id and the account's token (`jf=`), so the key never goes into an address. Jellyfin's paths are
10.9's and later's. `tests/medialib`: the table with a stand-in adapter beside Jellyfin, every
request, answers in Jellyfin's shape read, then every answer cut short at every length and changed
at random, under AddressSanitizer and as 68000 code under qemu-m68k.

**The window's logic** (`ui/libwin.c/.h`, 6 Dec 2026, EPlay's): the tabs and Find, the path with
<< Back, the rows (a picture and two lines, or the gallery's tiles), the paging, the buttons Open,
Play, Add, Close (Played on a tab whose source has it), what a click or a key does. No C library:
everything outside it goes through the `ML_HOST` the app gives (drawing, the window's title and
slider, requests, files, alerts, and `play(lines, items, n, ML_REPLACE or ML_ADD)` for the app's
list), so EPlay keeps it in LIBRARY.OVL and EVideo links it; the app's GEM side calls it through
`ML_WINOPS` (`ml_winops`, or the overlay's copy). The tabs are the app's table, `ML_TAB { name,
what, media, src }`: EPlay's Artists, Albums, Playlists, Songs and Podcasts; a video viewer's
Continue watching (`MQ_RESUME`, `MM_VIDEO`), Movies, Shows, each one row. What holds others opens
(artist, album, playlist, series, season, podcast); what has media plays, the item handed over with
its place (`resume_ms`); an album, a playlist or a season also plays whole where the app keeps a
list (`ML_HOST`'s `list` 1, EPlay's). An app that plays one item at a time (`list` 0, EVideo's) has
no Add button, Play only on what has media, and `play()` given one item with `ML_REPLACE`. A video's
row says how much of it was seen in words of its own (`V_DONE`, `V_PART`; EPlay's for now, the
owner's to choose). `report(line, at_ms,
ended)` tells the line's server where it stopped. A tab's rows can come from a source of the app's
side (`ML_SOURCE`): the podcasts (`ui/libpod.c/.h`, `ml_podcasts`, with `src/pod.c/.h`, the
podcasts and what has been heard of them, and `src/rss.c/.h`, a feed read as it comes); an app
that names no source links none of it. `tests/libwin`: EPlay's window cases with its tabs, the
podcasts, a video viewer's tabs (resume, films, a series' seasons and episodes, a season played,
places reported), an app that plays one item at a time, a stand-in adapter that lists songs alone, and 20000 clicks, keys, scrolls and
sizes at random, under AddressSanitizer; `test_pod.c` and `test_rss.c` as EPlay's.

**The window on GEM** (`ui/libgem.c/.h`, 6 Dec 2026, EPlay's `libhost.c`): the `ML_HOST` an app
gives, made once from its `ML_GEMDEF` (its name and version, tabs, title, its settings and the INF's
place for the window, its list, its log, its drawing's `forget` and font hooks, and where the
window's logic is: `&ml_winops`, or its overlay's). The window and its messages, the redraws asked in
one turn drawn once, a press and its double click timed as `click.c` does, the slider; keys only
when it is on top, Control's left to the app. The rows' pictures are fetched one a turn after the
rows, unpacked by `pic.c` at their size, and made once into the screen's own form: in true colour
each pixel as the VDI describes it (`src/scrfmt.c/.h`, EPlay's, with `tests/scrfmt`), else dithered
to the pens as the VDI has them at that moment and blitted a pen at a time; on 256 colours the pens a
picture holds (`picpens.h`, 192 on) are left out. An app that sets pens calls
`mlg_palette_changed()`, and the pictures are made again from the pens as they are then. Requests and
documents go through `src/http.c`; the app's `feed` hook (its sound) is called every 30 ms while one
waits, as `pf_idle`, which is given back after. `mlg_signin` names the Atari to the server once
(`atari-` and eight hex digits). `tests/libgem`: the host test against a stand-in AES and VDI, a
scripted network and a stand-in window logic; `run.py` runs MLTEST.PRG (`make prg`: the window, its
logic and `libjf.c` linked as EVideo links them) against a stand-in Jellyfin of its own through
FAKESTNG: the sign-in's POST, the rows asked with its key, the row's picture in the screen's
colours, an artist, album and song opened and played, a series, season and episode, the sound fed
while the requests waited, a wrong password refused, on a Falcon with 256 colours and an STE in mono.

**The HTTP client** (`src/http.c/.h`, 6 Dec 2026): EUpdate's, the better base (kept connections and
a second try on a new one, chunks and their trailer, gzip, redirects to addresses of thousands of
characters, every length bounded, the rate limit, a download to a sink 16 KB at a time, the
Gateway's proxy form), with EPlay's needs folded in: a POST with its body, `Content-Type` and
`Content-Length` (a redirect after it is a GET, but for 307 and 308; the body is not logged), an
`Authorization` sent to its own host only and never past a redirect, `Accept: */*` for any
document, a sink that says it has enough (`HTTP_SINK_ENOUGH`: done, the connection closed), and a
wait's most per request. The request is zeroed in memory once sent. EUpdate and EWeb move onto it
later. `tests/http`: EUpdate's cases and EPlay's against a scripted network, under
AddressSanitizer.

## QR codes (12 Dec 2026, for EChat)

EChat's QR sign-in shows its token (`tg://login?token=...`, base64url, about 120 bytes) as a QR code.

| Files | From | What they are |
|---|---|---|
| `src/qr.c/.h` | Project Nayuki's QR Code generator library (C, MIT licence) | `qr_encode(data, len, modules, &size)` (0, or -1 past `QR_MAX_LEN`, 213 bytes) and `qr_module(modules, size, x, y)`: byte mode, level M, versions 1 to 10 (21 to 57 modules a side), the smallest that holds the data, the mask chosen by Nayuki's penalty. All in the caller's `QR_BUF` (1258 bytes: the modules, `QR_ROW` bytes a row, and its work space); no malloc, float, 64-bit sum or static data but constant tables, and no multiply or divide: the field's products from log and antilog tables, each mask laid over a byte at a time from a pattern of 12 rows. 4452 bytes of 68000 code |
| `ui/qrdraw.c/.h` | | `qr_draw(modules, size, x, y, scale)`: the code through gemui.h's `fill`, the ground with the 4-module quiet zone in pen 0, each run of dark modules in a row one fill in pen 1; a module `scale` pixels high, twice that wide where the pixels are twice as tall (`gl_hchar` under 16: ST medium, the Falcon's 640 x 200), so square on every screen. `qr_scale_for(size, room_w, room_h)` gives the largest scale that fits (0 if none), `qr_extent` the size drawn. The caller clips |
| `third_party/qrcodegen/` | | Nayuki's MIT notice (`LICENSE.txt`) and where qr.c came from (`README.txt`); none of its files is kept |

`tests/qr`: `make test` runs every length from 0 to 213 and sign-in tokens through `qr_encode` (AddressSanitizer
and UBSan) and checks each code against Nayuki's python version (`qrcodegen`, the whole code), python's
`qrcode` (the same bytes made with each mask; ours the one Nayuki's penalty picks) and `zbarimg` (read back),
those there are; lengths past 213 refused. `qr_draw`'s fills against a stand-in `fill`. Where the cross
compiler and `qemu-m68k` are: `qr.o` and `qrdraw.o` built for the 68000 (sizes, no multiply or divide routine,
`oddaccess.py`), and the same codes made by the 68000 build under `qemu-m68k -cpu m68000`, byte for byte.

## A long job on its own stack (12 Dec 2026, from EPDF, for EChat)

A job too long for one turn (a photo's decode through `pic_decode`, whose `pic_poll` is called every
block of a JPEG and every row of its scaler) runs on a stack of its own: its `pic_poll` calls
`coro_yield()`, which goes back to the main stack, and the event loop resumes it from its idle turn. The
loop's turns are its own, never nested inside the job's (keys, clicks and redraws found half way).

| Files | From | What they are |
|---|---|---|
| `atari/coro.S`, `atari/coro.h` | EPDF (`src/gem/coro.S`, `coro.h`) | `coro_start(fn, arg, stack, size)` (1, or 0 while a job is under way or under `CORO_MIN`, 512 bytes; the stack filled with 0xA5 a long at a time), `coro_resume()` (1 the job yielded, 0 it has ended or there was none: its stack may then be freed), `coro_yield()` (from the job; nothing outside one), `coro_used(stack, size)`. One job at a time; it makes no event call. A job is ended early by a flag its `pic_poll` answers 0 to, then resumed until `coro_resume()` says 0, so it gives back what it holds. Beneath them EPDF's `coro_switch` unchanged (d2-d7 and a2-a6; fp2-fp7 too on the FireBee's edition), for a program with several jobs |
| `atari/pic_ovl.c` `pic_ovl_dither` | EChat (12 Dec 2026) | PIC.OVL's `dither` of a whole picture once `pic_ovl_step` said 1: 1 the DSP did it, 0 the program does it. `pic_poll` every 4 rows, its answer not taken (the DSP's job ends cleanly); a yielding `pic_poll` gives the event loop its turns there. Its error carried down every row, where `dither_cells` in bands starts each band afresh |

`tests/coro`: `make test` on the build machine with `coro_host.c`, the same calls on ucontext (a program's
host tests may link it too): turns between the job and the main stack, a yield 31 calls down, refusals, a
job ended early and drained, a stack reused, `coro_used`. `make test68k`: the same with the real `coro.S`
under `qemu-m68k` as a 68000, a 68030 and a ColdFire V4e (built without a C library), with `regs.S`
checking that each switch keeps d2-d7, a2-a6 (and fp2-fp7 on the ColdFire). `tests/picsteps`:
`pic_ovl_dither` against the 68000's `pic_dither` in Hatari, the same pens with its poll answering 1 and 0.

## Coming next

| Area | Files | Plan |
|---|---|---|
| GEM building blocks | tooltips, the toolbar | the guidelines' reference copies |
