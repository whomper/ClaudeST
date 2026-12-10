# ClaudeST

<img src="docs/icon.png" width="96" align="right" alt="ClaudeST icon: a terminal window with Claude's orange spark and a green prompt">

Talk to Claude on your Atari. ClaudeST puts claude.ai in a proper GEM window on your ST, STE, TT,
Falcon, CT60 or FireBee: the same account, the same chats, and Claude's answers streaming in as it writes.

**Highlights**

- **Claude, as on the website:** your chats, projects and search, from the same account you use on
  claude.ai; pick Opus, Sonnet or Haiku and how hard it thinks from the chip by the reply line.
- **Claude Code, from an ST:** open your Claude Code sessions, watch each step as Claude works, and
  answer it when it waits for you, with the same dots as claude.ai.
- **Keep what Claude makes:** save its artifacts to disk, from a Python script to a Word cover letter,
  under a proper 8.3 name.
- **Send it anything:** attach text, pictures, PDFs or archives, or drop a file on the window from
  Thing, jinnee or Gemini; **Edit ▸ Copy Claude's answer** has it ready to paste into EMail.
- **Hebrew, right to left:** chats in Hebrew read the right way round, with English and numbers kept in
  order, and `F10` turns any Atari keyboard into a Hebrew one.
- **Never in your way:** type, open another chat or start a new one while Claude is still answering;
  your plan's usage and when it resets are always in the corner.
- **Your Atari, whichever it is:** a 1 MB ST in monochrome, a TT, a Falcon in true colour, a Falcon
  with a CT60 or CT63, or a FireBee with a build of its own; under TOS, EmuTOS, MagiC or MiNT.

![ClaudeST on a Falcon in 256 colours](docs/falcon-colour.png)

## Getting started

Download the latest `claudest-x.y.zip` from **[Releases](../../releases/latest)** (on a FireBee,
`claudest-x.y-firebee.zip`) and unpack it:

| File | What it is |
|---|---|
| `CLAUDEST.PRG` | the program |
| `CLAUDEST.HYP`, `CLAUDEST.REF` | the help, for EHypView or ST-Guide |
| `CLAUDEST.RSC`, `CLSTNV.RSC` | the desktop icon (`CLSTNV.RSC` for NVDI's own palette) |

1. Set up the [AERA Gateway](https://github.com/whomper/AERA-Gateway#getting-started), with its `claude`
   recipe and your claude.ai [session key](docs/GUIDE.md#1-get-your-claudeai-session-key).
2. Copy `CLAUDEST.PRG`, `CLAUDEST.HYP` and `CLAUDEST.REF` into one folder on the Atari and run it.
3. Choose **Options ▸ Settings…** (`Ctrl+,`) and type the AERA Gateway's address (port 2323). The status line
   shows *Online* with a green dot.

**Needs:** TOS 1.04 or newer, EmuTOS or MiNT; 640×200 or larger; about 370 KB free RAM; STinG with a
network (Ethernet or WiFi); a claude.ai account or an Anthropic API key.
[Installing](docs/GUIDE.md#installing) has every step and why.

## The AERA Gateway

An 8 MHz 68000 can't do modern HTTPS, so the AERA apps reach the internet through
[the AERA Gateway](https://github.com/whomper/AERA-Gateway#readme) on your network. ClaudeST's bridge is
part of it: ClaudeST reaches the AERA Gateway over STinG, and the bridge talks to claude.ai for it
([how](docs/GUIDE.md#how-it-reaches-claudeai)).

## Building

```sh
sudo apt install gcc-m68k-linux-gnu python3 zip   # Debian/Ubuntu; no MiNTLib needed
make                         # binary/CLAUDEST.PRG, and the FireBee's binary/fb/CLAUDEST.PRG
make help HCP=/path/to/hcp   # binary/CLAUDEST.HYP and .REF (common/tools/build-hcp.sh DIR builds hcp)
make dist                    # dist/claudest-x.y.zip and -firebee.zip, as on the Releases page
```

[More](docs/GUIDE.md#building).

## Source

`st/` is the Atari program, `help/` its help, `gateway/` a read-only copy of the AERA Gateway (the bridge),
and `common/` the family's shared code from AERA-Atari. The [source's layout](docs/GUIDE.md#source-layout)
has the rest.

## Tests

ClaudeST is tested on a real Falcon (TOS 4.04, NVDI, an accelerated 68030) before and after each release,
and is in daily use there; the family's emulated machines add the ST, STE, TT, the CT60 and the FireBee.
`make test` runs the bridge's tests, the right-to-left layout's and the ColdFire's; the emulated rigs are in
the [guide](docs/GUIDE.md#the-hatari-rigs).

## Licence

ClaudeST is free software: you can redistribute it and/or modify it under the terms of the GNU General
Public License as published by the Free Software Foundation, either version 2 of the License, or (at
your option) any later version. It is distributed in the hope that it will be useful, but WITHOUT ANY
WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See
[COPYING](COPYING).

Copyright (C) 2026 AERA | Erez Yaary.

Not affiliated with Anthropic or Atari; Claude is a trademark of Anthropic PBC, Atari of Atari
Interactive. `common/` also carries [BearSSL](common/third_party/bearssl) (MIT) for the other apps.

---

Part of **AERA** for Atari: [ECal](https://github.com/whomper/ECal) · [EContact](https://github.com/whomper/EContact) · [EMail](https://github.com/whomper/EMail) · [EFTP](https://github.com/whomper/EFTP) · [EHypView](https://github.com/whomper/EHypView) · [ClaudeST](https://github.com/whomper/ClaudeST) · [EWeb](https://github.com/whomper/EWeb) · [EUpdate](https://github.com/whomper/EUpdate) · [EPDF](https://github.com/whomper/EPDF) · [EBackup](https://github.com/whomper/EBackup) · [EPlay](https://github.com/whomper/EPlay) · [EVideo](https://github.com/whomper/EVideo) · 8-bit: [EDOS](https://github.com/whomper/EDOS) · [EFTP_XL](https://github.com/whomper/EFTP_XL) · Gateway: [AERA-Gateway](https://github.com/whomper/AERA-Gateway)
