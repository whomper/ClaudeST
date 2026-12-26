#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# ClaudeST's disk work against its budget (the guidelines, 6.5), counted
# from Hatari's GEMDOS trace:
#   start            the settings read once: 1 Fopen
#   20 replies       no file calls at all
#   idle             no file calls at all (IDLE seconds, 120 by default)
#   Save to disk     a 50 KB artifact: 1 Fcreate, written in one go
#                    (up to 4 Fwrites if only the 16 KB buffer is free)
#   Attach           a 40 KB file: 1 Fopen, read in 16 KB pieces (4 Freads
#                    with the end-of-file one)
#   Settings, OK     nothing changed: no file calls (the guidelines, 6.1)
#   Settings, a check box Use the system file selector checked, OK: the INF
#                    written once (1 Fcreate, 1 Frename), saying SYSFSEL=1
#   Save again       through the AES's selector: "Replace it?", Cancel:
#                    nothing written
#   Settings, a check box Write a log checked, OK: the INF written once (1 Fcreate,
#                    1 Frename), and CLAUDEST.INF then says LOG=1
#
#   tests/hatari/disk_budget.sh          the ST (4 MB); MACHINE=ST-1, TT...
# Needs binary/CLAUDEST.PRG (make) and Hatari; runs without a display.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
HERE=$ROOT/tests/hatari
MACHINE=${MACHINE:-ST}
IDLE=${IDLE:-120}
W=$(mktemp -d)
fail=0
# the logs and the trace stay for a run that failed
trap 'kill $(jobs -p) 2>/dev/null; if [ $fail = 0 ]; then rm -rf "$W"; else echo "logs in $W"; fi' EXIT

mkdir -p "$W/drive"
cp "$ROOT/binary/CLAUDEST.PRG" "$W/drive/"
# over STinG, as on a real Atari: common's FAKESTNG.PRG stands in for it
# in Hatari, tunnelling the TCP connection over the emulated serial port
mkdir -p "$W/drive/AUTO"
make -s -C "$ROOT/common/tools/fakesting"
cp "$ROOT/common/tools/fakesting/FAKESTNG.PRG" "$W/drive/AUTO/"
printf '[OPTIONS]\r\nHOST=127.0.0.1\r\nPORT=2323\r\nNATFEATS=1\r\n' > "$W/drive/claudest.inf"
head -c 40960 /dev/urandom > "$W/drive/BIG.TXT"
mkfifo "$W/out" "$W/in"
python3 "$HERE/disk_bridge.py" --backend demo --tcp 127.0.0.1:2323 > "$W/bridge.log" 2>&1 &
python3 "$ROOT/common/tools/fakesting/serial_bridge.py" "$W/out" "$W/in" > "$W/tunnel.log" 2>&1 &
LINES=$(python3 "$ROOT/common/tools/machines.py" args "$MACHINE" "$W/drive")
ARGS=()
while IFS= read -r line; do ARGS+=("$line"); done <<< "$LINES"
HOME="$W/drive.home" SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy hatari "${ARGS[@]}" \
  --auto 'C:\CLAUDEST.PRG' --fast-boot yes --rs232-out "$W/out" --rs232-in "$W/in" \
  --cmd-fifo "$W/fifo" ${XARGS:-} --trace gemdos --trace-file "$W/trace" > "$W/hatari.log" 2>&1 &

key() { echo "hatari-event keypress $1" > "$W/fifo"; sleep "${2:-0.6}"; }
ctrl() { echo "hatari-event keydown 0x1d" > "$W/fifo"; sleep 0.3; key "$1" 0.3
         echo "hatari-event keyup 0x1d" > "$W/fifo"; sleep "${2:-2}"; }
mark() { wc -l < "$W/trace"; }
wait_for() {	# wait_for SECONDS COMMAND...
  local t=$1; shift
  until "$@"; do t=$((t - 1)); [ $t -gt 0 ] || return 1; sleep 1; done
}
count() { python3 "$HERE/disk_count.py" "$W/trace" "$@" || fail=1; }

# online: the bridge has sent the usage after the Atari's HELLO
wait_for 180 grep -q "session usage" "$W/bridge.log" || { echo "FAIL ClaudeST didn't come online in 180 s"; fail=1; exit 1; }
sleep 3
# from ClaudeST's own start: what AUTO's programs (FAKESTNG) did at boot isn't its
s=$(grep -n 'Pexec(0, "C:\\CLAUDEST.PRG"' "$W/trace" | head -1 | cut -d: -f1)
a=$(mark); count "${s:-0}" "$a" start Fopen=1 Fcreate=0 Fwrite=0

for i in $(seq 20); do key 0x23 0.3; key 0x17 0.3; key 0x1c 6; done	# "hi", Return
b=$(mark); count "$a" "$b" "20 replies" any=0

sleep "$IDLE"
c=$(mark); count "$b" "$c" "idle ${IDLE}s" any=0

# Artifacts (F4), the first one's menu (Tab, Insert), Save to disk..., OK
key 0x3e 8; key 0x0f; key 0x52 1.5; key 0x50; key 0x50; key 0x1c 4; key 0x1c 1
saved() { test "$(stat -c %s "$W/drive/BIG.BIN" 2>/dev/null)" = 51200; }
wait_for 120 saved || { echo "FAIL BIG.BIN not saved"; fail=1; }
python3 -c 'import sys; sys.stdout.buffer.write(bytes(i & 255 for i in range(51200)))' |
  cmp -s - "$W/drive/BIG.BIN" || { echo "FAIL BIG.BIN isn't what the bridge sent"; fail=1; }
sleep 3; key 0x1c 2		# the "Saved" alert
d=$(mark); count "$c" "$d" "Save to disk 50 KB" Fcreate=1 Fopen=0 Fwrite\<=4

# File > Attach file... (^O): the file selector, BIG.TXT typed in
ctrl 0x18 3; key 0x01; for k in 0x30 0x17 0x22 0x34 0x14 0x2d 0x14; do key $k 0.3; done
key 0x1c 1
wait_for 120 grep -q "attached BIG.TXT" "$W/bridge.log" || { echo "FAIL BIG.TXT not attached"; fail=1; }
sleep 2
e=$(mark); count "$d" "$e" "Attach 40 KB" Fopen=1 Fread\<=4 Fcreate=0

# Options > Settings... (^,) and OK with nothing changed: no INF written
ctrl 0x33 3; key 0x1c 3
f=$(mark); count "$e" "$f" "Settings OK, unchanged" any=0

# Settings again (it opens on Secure, in the address): Tab, Tab to its
# "Use the system file selector" check box (5.12), Space, OK: written once
ctrl 0x33 3; key 0x0f 0.5; key 0x0f 0.5; key 0x39 0.6; key 0x1c 3
g=$(mark); count "$f" "$g" "Settings OK, system selector checked" Fcreate=1 Frename=1
grep -q "^SYSFSEL=1" "$W/drive/CLAUDEST.INF" 2>/dev/null || grep -q "^SYSFSEL=1" "$W/drive/claudest.inf" ||
  { echo "FAIL CLAUDEST.INF doesn't say SYSFSEL=1"; fail=1; }

# Save to disk again, now through the AES's selector (Return takes its
# name, BIG.BIN): the file is there, so "Replace it?", whose Return is
# Cancel: nothing written
key 0x3e 8; key 0x0f; key 0x52 1.5; key 0x50; key 0x50; key 0x1c 4; key 0x1c 3; key 0x1c 2
h=$(mark); count "$g" "$h" "Save to disk again, not replaced" Fcreate=0 Fwrite=0
saved || { echo "FAIL BIG.BIN changed"; fail=1; }

# Settings: Tab past the address, the port and the check box to the list of
# pages, Down to Advanced, Tab to its Write a log check box, Space, OK: written once
ctrl 0x33 3; key 0x0f 0.5; key 0x0f 0.5; key 0x0f 0.5; key 0x50 1.5; key 0x0f 0.5; key 0x39 0.6; key 0x1c 3
i=$(mark); count "$h" "$i" "Settings OK, log checked" Fcreate=1 Frename=1
grep -q "^LOG=1" "$W/drive/CLAUDEST.INF" 2>/dev/null || grep -q "^LOG=1" "$W/drive/claudest.inf" ||
  { echo "FAIL CLAUDEST.INF doesn't say LOG=1"; fail=1; }

exit $fail
