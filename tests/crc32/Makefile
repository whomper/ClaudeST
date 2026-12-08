# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# src/crc32.c against zlib's crc32 (make test), and its 68000 build calling
# no multiply or divide routine (__mulsi3, *di3): make m68k, part of make
# test where the cross compiler is
S      := ../../src
B      := build
CROSS  ?= m68k-linux-gnu-
CFLAGS := -O2 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=undefined -I$(S)

test: $(B)/test_crc32
	./$(B)/test_crc32
	@if command -v $(CROSS)gcc >/dev/null 2>&1; then $(MAKE) --no-print-directory m68k; \
	else echo "no $(CROSS)gcc: the 68000 check left out"; fi
$(B)/test_crc32: test_crc32.c $(S)/crc32.c $(S)/crc32.h | $(B)
	cc $(CFLAGS) -o $@ test_crc32.c $(S)/crc32.c -lz
m68k: | $(B)
	$(CROSS)gcc -m68000 -Os -fomit-frame-pointer -ffreestanding -fno-builtin -fdisable-tree-bswap -Wall \
		-c -o $(B)/crc32.o $(S)/crc32.c 2>&1 | grep -v 'note: disable pass' || true
	@if $(CROSS)objdump -dr $(B)/crc32.o | grep -E '__(mul|div|udiv|mod|umod)[sd]i3'; then \
	  echo "FAIL crc32.c calls a multiply or divide routine on a 68000"; exit 1; \
	else echo "ok   the 68000 build calls no multiply or divide routine"; fi
$(B):
	mkdir -p $@
clean:
	rm -rf $(B)
.PHONY: test m68k clean
