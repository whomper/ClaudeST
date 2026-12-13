# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# src/g711.c: its tables against G.711's formula and against FFmpeg's own
# decode of a tone it encoded (-f mulaw, -f alaw), byte for byte (make test,
# FFmpeg where it is); the table again from tools/mkg711.py, the same; and its
# 68000 build calling no multiply or divide routine (make m68k)
S      := ../../src
B      := build
CROSS  ?= m68k-linux-gnu-
CFLAGS := -O2 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=undefined -I$(S)
TONE   := sine=frequency=440:sample_rate=12292:duration=3,volume=0.9

test: $(B)/test_g711
	python3 ../../tools/mkg711.py $(B)/g711.c && cmp $(B)/g711.c $(S)/g711.c && echo "ok   src/g711.c is mkg711.py's"
	@if command -v ffmpeg >/dev/null 2>&1; then \
	  ffmpeg -v error -y -f lavfi -i "$(TONE)" -f mulaw $(B)/u.raw && \
	  ffmpeg -v error -y -f mulaw -ar 12292 -ac 1 -i $(B)/u.raw -f s16le $(B)/u.s16 && \
	  ffmpeg -v error -y -f lavfi -i "$(TONE)" -f alaw $(B)/a.raw && \
	  ffmpeg -v error -y -f alaw -ar 12292 -ac 1 -i $(B)/a.raw -f s16le $(B)/a.s16 && \
	  ./$(B)/test_g711 $(B)/u.raw $(B)/u.s16 $(B)/a.raw $(B)/a.s16; \
	else ./$(B)/test_g711; fi
	@if command -v $(CROSS)gcc >/dev/null 2>&1; then $(MAKE) --no-print-directory m68k; \
	else echo "no $(CROSS)gcc: the 68000 check left out"; fi
$(B)/test_g711: test_g711.c $(S)/g711.c $(S)/g711.h | $(B)
	cc $(CFLAGS) -o $@ test_g711.c $(S)/g711.c
m68k: | $(B)
	$(CROSS)gcc -m68000 -Os -ffreestanding -fno-builtin -Wall -Wextra -Werror -c -o $(B)/g711.o $(S)/g711.c
	@if $(CROSS)objdump -dr $(B)/g711.o | grep -E '__(mul|div|udiv|mod|umod)[sd]i3'; then \
	  echo "FAIL g711.c calls a multiply or divide routine on a 68000"; exit 1; \
	else echo "ok   the 68000 build: a table, no routine"; fi
$(B):
	mkdir -p $@
clean:
	rm -rf $(B)
.PHONY: test m68k clean
