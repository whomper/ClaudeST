# ClaudeST's test corpus

The conversations ClaudeST's rigs and speed rows run on (the guidelines 1.7,
decided 10 Dec 2026): made to match what users open, real in shape and size.
Every one is made up for the tests, in this repository; none is anyone's own
chat, and none is fetched. Small made-up inputs stay in the unit tests.

| Case | What it exercises | Typical or heavy | Source |
|---|---|---|---|
| **Long conversation**: 40 questions on making 68000 code faster, each answered in about 1 KB with bold, a list and an assembler code block | opening a long chat (its last 14 messages), a line, a page, the top and the end, a long chat arriving through STinG | heavy | `tests/hatari/speed_bridge.py` (`SpeedBackend`) |
| **A streamed reply**: 1,856 characters with a heading, a list and a code block, in pieces of 12 characters every 40 ms | a reply streaming in, the scroll stopping at its first line | typical | `tests/hatari/speed_bridge.py` (`REPLY`) |
| **A chat with files**, *Fix my GFA BASIC loop*: a code block, the file you attached (LOOP.LST) and two files Claude made (a listing and a PNG) | the file lines, saving a text file (CR/LF) and a binary one (byte for byte) | typical | the demo backend's chat `d2`, in AERA-Gateway's `backends.py` (`DemoBackend`) |
| **A Hebrew chat**, *שאלה על Atari Falcon*: right-to-left paragraphs with English words and numbers, a heading and a list | the right-to-left layout, Hebrew in the system font | typical | the demo backend's chat `d4` |
| **Claude Code sessions**: your messages, Claude's replies and its tool steps folded into grey lines, one session working | the Code list's dots, the grey lines, a session followed as it works | typical | the demo backend's `session_d1` and `session_d2` |
| **The showcase account**: seven chats in three projects (a 68000 screen clear with its code and file, a Falcon recap, Cubase, a Hebrew recipe) | the README's and the guide's pictures, the demo video | (pictures) | `tools/reel/reel_bridge.py` |

## Where the speed rows use them

`tests/hatari/speed.py` times, on each machine: the long conversation
arriving and scrolled (heavy), the streamed reply (typical), and, from
ClaudeST 2.26's gate on, the chat with files and the Hebrew chat opened
from Recents (typical). Each row's name in the report says which case it
is; the rig keeps a picture of the last two (`corpus-files.png`,
`corpus-hebrew.png`).

## The pictures' content

The showcase pictures (`docs/falcon-colour.png` and the others,
`tools/docshots.py`) show only the showcase account above and the demo
backend: every chat, name and answer in them was written for them.
