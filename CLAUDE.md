# Notes for working on ClaudeST

ClaudeST is one of the AERA Atari apps (ECal, EContact, EMail, EFTP, EHypView, ClaudeST). They are meant to
look and behave as one family.

## For every AERA app

These come from AERA-Atari's repo template and are the same in every app's CLAUDE.md.

- **Follow the AERA Atari app guidelines** ([ATARI-APP-GUIDELINES.md](https://github.com/whomper/AERA-Atari/blob/main/standards/ATARI-APP-GUIDELINES.md)). Pay most
  attention to:
  - About box
  - family shortcuts
  - PRG/ACC rules
  - context menus
  - VA_START, help, alerts
  - INF location

  When a change touches one of these, do it the guideline's way, even if the old code here did it
  differently.
- **Speed is set by the stock machines** (26 Oct 2026; the guidelines' "Speed"): an 8 MHz ST
  and a stock Falcon (`ST`, `ST-1`, `Falcon-4`), not the DFB1. Design and code for them: draw only
  what changed, keep the 68000's slow operations out of inner loops, do work once. A change to
  drawing, a loop over the data or the start gives its `AESGAP` stretches on `ST` and `Falcon-4`,
  before and after, in its commit message. A GEM release passes the speed rig within the
  guidelines' times. Here the rig is `python3 tests/hatari/speed.py WORK --machine M`, on
  `ST:mono`, `ST:med` and `Falcon-4:16` (and `--nvdi`).
  **Accepted over-limit rows** (decided 24 Dec 2026, relayed by the AERA Orchestrator): the gate's
  standing rows stay as they are, listed as standing with their figures in each candidate: a long chat's
  slice (100 ms limit; 120 reference, 140 Falcon-4:16, 215 ST:mono), a line up or down (50;
  80/55/80 up, 75/55/85 down), About opened (150; 160/165/170) and a streamed piece on `TT:ttmed`
  (50; 70). Measured on 2.29. Nothing to change in the program; the limits do not move.
- **Shared code lives in [AERA-Atari](https://github.com/whomper/AERA-Atari).** Files under `common/` come from it. Change them
  there, not here, and pull them in with `tools/sync-common.sh`. A fix made only in this repo will drift
  again.
- **Build and test before every push:** `make` with no warnings and `make test`, plus this repo's
  own checks (below): `make itest` when network code changed, the Hatari rigs in `tests/hatari/` when
  the GEM side changed.
- **Versions and releases:** `VERSION` changes only in a release commit. A release: `tools/bump.py`,
  commit, push, then run the Release workflow on `main` with the notes (or push a tag `vX.Y` made with
  `git tag -a`); it tests, builds, tags vX.Y and publishes the two zips (no loose files; the FireBee zip first, the standard one last, the order checked through the API) as a
  GitHub Release. A normal build must leave every tracked file unchanged and shows the version as it
  is (there is no `-dev` label). Don't commit built programs, help files or certificates (`binary/`, `dist/`). Never reuse a number.
- **Only formal releases leave the build machine.** The owner gets vX.Y releases made by the Release
  workflow from `main`, nothing else: no test builds, no CI artifacts, no builds
  from a branch. Work lands on `main`; to try a fix on real hardware, release it. A fault found after a
  release (by a user, the AERA Orchestrator or the owner) is fixed forward in the next release; the old release stays, and
  the new one's notes say in one line what it fixes (no revert, no "withdrawn" notice).
- **The regression gate** (17 Nov 2026; the guidelines 1.2, AERA-Atari a22574e;
  `standards/TEST-MATRIX.md`'s gate table): "we need to be extra careful with regression issues as there
  are users of our software. This means testing across all configurations" and "make sure we don't loose
  performance". Every candidate that changes code goes through, in order:
  1. this repo's checks (`make` with no warnings, `make test`, `make itest` when network code changed);
  2. the rigs (`tests/hatari/`) on **the core six** (30 Nov 2026; AERA-Atari cf6a516, `standards/TEST-MATRIX.md`'s
     "The regression gate's six"), on real TOS images and NVDI (never EmuTOS as evidence), each named in the
     report with `describe()`: the reference configuration (`Falcon-4:256` + NVDI), `Falcon-4:16`, `ST:mono`
     (TOS 1.04), `TT:ttmed`, MiNT + XaAES on a 32-bit screen (row 5, decided 8 Dec 2026, AERA-Atari 5ee1613b:
     `common/tests/aranym/run.py WORK CLAUDEST.PRG --copy FILES... --steps "..." --expect "QUITSTEP out of
     the AES"` (with NATFEATS=1 in the INF; common 915b6cd7: without it a bus error under MiNT, an XaAES
     alert only, reads as passed), ARAnyM's 68040 with
     EmuTOS 1.4, FreeMiNT 1.17.0, XaAES and fVDI at 800x600x32, failing on a CRASH.LOG or a bus or address
     error; `apt install aranym`; EmuTOS is this row's one exception to real TOS; also `--depth 16` and
     `--depth 24`, as ClaudeST keeps screen areas at the screen's own depth, the tooltip's; the TT stays in
     row 4, and `common/tests/xaaes` stays for ClaudeST's own MiNT rigs), with one boot
     with NatFeats off folded into one of them; the sixth, the accessories' boots, ClaudeST can't run (it has
     no accessory edition), named with why. The other rows run only when the change touches what they test,
     and the report names the trigger: the FireBee stand-in when the ColdFire build changes; the network path
     (STinG through the Gateway) when network code, the bridge, `gateway/` or TLS.OVL changes; `ST:med`,
     `ST:low`, `STE` and `ST-1` when drawing on a 68000, memory or the start changes; `Falcon:65536`,
     `TT:ttlow` and TT with NVDI when drawing, colors or the palette change; a 68060 and `--ext2` when
     68030-specific code, the overlays, file names or file access change. Where in doubt, the row runs. A sync
     of `common/` alone is no trigger; a shared fix names its rows (TEST-MATRIX 5a6a5ad). How deep (AERA-Atari
     2bbd3ef): one boot a rig a configuration, a second only to confirm a failure; long rigs once, and only
     when their code changes; nothing run again for a commit that changes only docs or rigs;
  3. the paired speed run against the last release on `Falcon-4:256` + NVDI, `Falcon-4:16` and `ST:mono`,
     one interleaved pair each (the minimum of each), a second and third only for a row the first flags,
     the timed build at the shipped layout (`make prof`: `common/tools/profpad.py`): no row slower beyond
     one tick (5 ms) on any; a slower row is fixed first, and only the owner accepts one;
  4. the candidate commit with the results to the AERA Orchestrator, which runs the family check and answers with go or
     the faults it found.

  Only then is it released. **A fault a user reports becomes a case in the rigs** in the same release
  that fixes it.
- **Fewer releases, each carrying more** (decided 26 Nov 2026; guidelines 1.2, AERA-Atari 9da7632): no
  release for every single fix or feature. Changes gather on `main` and go out together when a body of work
  is complete (the fixes known by then and the phase's features), as one candidate through the gate and the
  AERA Orchestrator's family check. Only a fault that loses or damages data, a security fault, or a crash or breakage that
  stops users working goes out on its own at once, with only that fix, and its notes say why. A fault a user
  reports is fixed with its rig case and rides the next release unless it is one of those. Docs and rig
  changes need no release; the AERA Orchestrator's shared fixes ride the next release unless the AERA Orchestrator names one as the
  exception. Nothing known is left in a queue behind a release (decided 26 Nov 2026; AERA-Atari bf0b8d5,
  c8429a7): a candidate takes every known fault and pending item this session can finish within a few
  days, and its message to the AERA Orchestrator lists what was left out and why (the AERA Orchestrator checks that list before its
  go). A reported fault that is waiting goes into the release being prepared, not the one after. In
  maintenance this decides what a release carries, not whether there is one.
- **A feature ships whole** (decided 6 Dec 2026; guidelines 1.2, AERA-Atari fc654ca): a body of work is
  never split across releases to get part of it out sooner, and this session never proposes such a split. A
  feature goes out complete, with the fixes made meanwhile, in one release. Only a fault that loses data, a
  security fault or a crash still goes out on its own (Fewer releases, above).
- **Releases go out without asking the owner** (decided 23 Oct 2026; guidelines 1.2) once a body of work
  on `main` is ready, the gate above has passed and the AERA Orchestrator said go. Then give the owner the link in one line, with anything the owner has to
  do, and send the AERA Orchestrator the link. Said again by the owner on 15 Dec 2026, for the Release
  workflow itself: run it on the AERA Orchestrator's go without waiting for the owner's word in the
  session, from now on.
- **Who decides what** (31 Oct 2026; the guidelines' "Who decides what"). The owner's part, put
  to the owner before the work as a decision with a short context:
  - new programs and ideas, their core capabilities, and how they work with the other programs;
  - the user experience: the look, the layout, the way through a task, the words, the icons, the
    defaults;
  - phases: work stays inside the phase the owner approved; at its end, one phase report (what it set out
    to do, what was done with the release links, what is left, the next phase as a proposal), and
    the next phase starts when the owner says so;
  - priorities and conflicts between programs or sessions (through the AERA Orchestrator, with its options and
    recommendation);
  - packages on the AERA Gateway and ports.

  How it is made is the team's, without asking: code, structure, shared code, tests, measurements,
  fixes, docs and releases inside an approved phase.
- **ClaudeST's tests run ClaudeST alone** (8 Nov 2026; guidelines 1.2, AERA-Atari 76417f7):
  make test, the bridge's tests and the Hatari rigs load, start and fetch no other AERA program or
  accessory (no `getrelease.py`). What ClaudeST does with another (the Help key and EHypView, the
  family) is tested against a stand-in this repo owns, or by the AERA Orchestrator's family checks (acc_all.py,
  joint scenarios). FAKESTNG.PRG (common's test stand-in for STinG) and NVDI are not AERA programs.
- **Every new source file starts with the SPDX line and copyright** (see any `.c` file); a generator
  writes them into the files it makes.
- **The name** reads "AERA | Erez Yaary" wherever it is given: copyright lines
  (`Copyright (C) 2026 AERA | Erez Yaary`), the About box, the help file's `@author`, the docs, and as
  the author of every commit: `git commit --author="AERA | Erez Yaary <yaary@me.com>"`, with Claude as
  the signing committer, so GitHub shows the commits as Verified (AERA-Atari,
  `standards/GITHUB-IDENTITY.md`).
- **Elsewhere on GitHub the owner is named only as the maker** (AERA-Atari 37e434d,
  `GITHUB-IDENTITY.md`, Commits; 22 Nov 2026): no release note, commit message, comment, doc or code
  comment says who asked for a change or decided it ("decided 22 Nov 2026", or what the program does
  and why); the test machine is "the reference configuration (Falcon-4:256, TOS 4.04, NVDI)" or "real
  TOS 1.04 and 4.04". Old text is cleaned when its file is next touched.
- **Never commit:**
  - real addresses from the owner's network: use `192.168.1.x`, `PI_IP`, `ATARI_IP`
  - passwords, session keys, `.KEY` / `.INF` files from a test run
  - photos that still carry EXIF/GPS data
  - anything the owner provides: his files, logs, screenshots, share links or file IDs, his words
    (`standards/GITHUB-IDENTITY.md`, Commits; a reported fault becomes a case made from scratch)
- **README:** keep the section order from the template (Highlights, Getting started, How it reaches the
  servers, Building, Source, Tests, License, family footer). Use US English (guidelines 1.8, decided 25 Dec 2026).

## Maintenance mode (1 Nov 2026; 17 Nov 2026)

ClaudeST is in maintenance mode while EWeb, EPDF and EPlay go to 1.0 (AERA-Atari, ATARI-APP-GUIDELINES.md,
section 8, and AERA-Atari 8ddb463). Decided 17 Nov 2026: maintenance does not mean faults are left in place.
Until the owner ends it:
- No new features and no speed rounds of ClaudeST's own (13 Nov 2026).
- **Every family rule holds for ClaudeST as for the focus apps.** The AERA Orchestrator notifies ClaudeST of each new or changed
  rule and each shared fix; ClaudeST takes them (the rules in its code, the shared code by a `common/` sync).
  Section 8's table ("Where each app stands") is ClaudeST's work list: each row it does not meet is fixed, or
  the commit that meets it goes to the AERA Orchestrator to check off.
- Whether a change needs a release of its own is reviewed with the owner through the AERA Orchestrator; a fault fix rides
  the next release unless it is one of the faults that go out at once (Fewer releases, above).
- Before any release, send the AERA Orchestrator the candidate commit with the checks and wait for its go from the family
  check (TOS 1.04 and 4.04, NVDI); releasing first and checking after is not for ClaudeST.
- Nothing runs in the background; the session waits for the owner or the AERA Orchestrator between tasks.

## Talking with the owner

- No progress or in-between messages: write only when the owner has a decision to make, with short context
  and the decision.
- Findings: the information, your assessment and what the owner should do. Nothing more.
- **Messages to the owner** (decided 12 Dec 2026; the guidelines' "Messages to the owner"): only when a
  milestone is reached (a release out, a phase done, a body of work finished), an analysis has reached its
  conclusion, or the owner has a decision to make. No intermediate steps or progress logs; work between
  milestones goes to the AERA Orchestrator. A turn that reaches none of these (a rig ended, a message read)
  ends with no text at all: no "still running" or "nothing needs your decision" line, never the same status
  twice, no summary of what was just checked.
- Messages to the AERA Orchestrator session stay complete, with the evidence.

## ClaudeST

- **The version** is `#define VERSION` in `st/claudest.c`, not a `VERSION` file: `tools/bump.py`
  raises it (1.34 -> 1.35), and `tools/check_version.sh` fails when vX.Y is out already (the
  release workflow runs it). A release carries `CLAUDEST.PRG`, `CLAUDEST.HYP` and `.REF` and the
  icon (`icons/`); no example `CLAUDEST.INF` (20 Oct 2026): ClaudeST writes its own.
- The bridge lives in `gateway/claude-st/bridge/`; `gateway/` is a read-only copy of
  [AERA-Gateway](https://github.com/whomper/AERA-Gateway)'s, whose
  `aera-gateway install claude` sets the bridge up (`pi/install.sh` hands
  on to it). Change the bridge and the installer there, with that repository's owner
  session, and bring it here with `tools/sync-gateway.sh`. ClaudeST says
  what the `claude` recipe needs (packages, settings, the unit, port 2323).
- Commit and push to `main`. A change to the Atari side rides the next release (Fewer releases, above);
  when it goes out (the AERA Gateway takes the bridge from AERA-Gateway's release, never from `main`), give the
  user the release's link and say
  whether the AERA Gateway needs `./update-pi.sh` in its AERA-Gateway folder.
- Run `make test` (the bridge's tests and the layout's) and build (`make`)
  before pushing.
