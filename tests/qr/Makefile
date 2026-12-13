# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# src/qr.c and ui/qrdraw.c: make test
# - qrdump (every length 0 to 213, sign-in tokens, the lengths refused) on
#   this computer with AddressSanitizer and UBSan, its codes checked by
#   test_qr.py against python's qrcode, Nayuki's qrcodegen and zbarimg
#   (those there are; one of the first two at least);
# - test_qrdraw: qr_draw's fills against a stand-in for gemui.h's fill;
# - make m68k, where the cross compiler is: qr.o and qrdraw.o for the 68000
#   with the family's flags and -Werror, their sizes, no multiply or divide
#   in qr.o (no mulu, muls, divu or divs), no __mulsi3 or *di3 called by
#   either, oddaccess.py;
# - make qemu, where qemu-m68k is too: qrdump built for the 68000 (no C
#   library) and run under qemu-m68k -cpu m68000, its output the same as
#   this computer's, byte for byte.
S      := ../../src
U      := ../../ui
A      := ../../atari
B      := build
CROSS  ?= m68k-linux-gnu-
QEMU   ?= qemu-m68k
CFLAGS := -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
          -Istub -I$(S) -I$(U) -I$(A)

test: $(B)/qrdump $(B)/test_qrdraw
	./$(B)/qrdump > $(B)/host.txt
	python3 test_qr.py $(B)/host.txt
	./$(B)/test_qrdraw
	@if command -v $(CROSS)gcc >/dev/null 2>&1; then $(MAKE) --no-print-directory m68k; \
	else echo "no $(CROSS)gcc: the 68000 build left out"; fi
	@if command -v $(CROSS)gcc >/dev/null 2>&1 && command -v $(QEMU) >/dev/null 2>&1; then \
	  $(MAKE) --no-print-directory qemu; else echo "no $(QEMU): the 68000 run left out"; fi
$(B)/qrdump: qrdump.c $(S)/qr.c $(S)/qr.h | $(B)
	cc $(CFLAGS) -o $@ qrdump.c $(S)/qr.c
$(B)/test_qrdraw: test_qrdraw.c $(U)/qrdraw.c $(U)/qrdraw.h $(S)/qr.c $(S)/qr.h stub/ui.h | $(B)
	cc $(CFLAGS) -o $@ test_qrdraw.c $(U)/qrdraw.c $(S)/qr.c

GCCINC  := $(shell $(CROSS)gcc -print-file-name=include 2>/dev/null)
TCFLAGS := -m68000 -Os -fomit-frame-pointer -ffreestanding -fno-builtin -fno-pic -fno-pie \
           -fno-tree-loop-distribute-patterns -fno-store-merging -fdisable-tree-bswap -fno-asynchronous-unwind-tables \
           -Wall -Wextra -Werror -nostdinc -isystem $(GCCINC) -I$(A)/include -I$(A) -Istub -I$(S) -I$(U)
m68k: | $(B)
	$(CROSS)gcc $(TCFLAGS) -c -o $(B)/qr.o $(S)/qr.c 2>&1 | grep -v 'note: disable pass' || true
	$(CROSS)gcc $(TCFLAGS) -c -o $(B)/qrdraw.o $(U)/qrdraw.c 2>&1 | grep -v 'note: disable pass' || true
	$(CROSS)size $(B)/qr.o $(B)/qrdraw.o
	@if $(CROSS)objdump -dr $(B)/qr.o | grep -E '\s(mul[su]|div[su])[.lw]*\s'; then \
	  echo "FAIL a multiply or divide in qr.o"; exit 1; \
	else echo "ok   qr.o has no multiply or divide instruction"; fi
	@if $(CROSS)objdump -dr $(B)/qr.o $(B)/qrdraw.o | grep -E '__(mul|div|udiv|mod|umod)[sd]i3'; then \
	  echo "FAIL a multiply or divide routine called on the 68000"; exit 1; \
	else echo "ok   qr.o and qrdraw.o call no multiply or divide routine (qrdraw.o's muls.w are once a code, before its loops)"; fi
	python3 ../../tools/oddaccess.py $(B)/qr.o $(B)/qrdraw.o

QF := -m68000 -DQEMU -Os -fomit-frame-pointer -ffreestanding -fno-builtin -fno-pic -fno-pie -nostdlib -static -no-pie \
      -fno-tree-loop-distribute-patterns -fdisable-tree-bswap -Wall -Wextra -I$(S) -Wl,-z,noexecstack
$(B)/qrdump_68000: qrdump.c $(S)/qr.c $(S)/qr.h | $(B)
	$(CROSS)gcc $(QF) -o $@ qrdump.c $(S)/qr.c 2>&1 | grep -v 'note: disable pass' || true
qemu: $(B)/qrdump_68000 $(B)/qrdump
	$(QEMU) -cpu m68000 $(B)/qrdump_68000 > $(B)/m68000.txt
	./$(B)/qrdump > $(B)/host.txt
	@if cmp -s $(B)/host.txt $(B)/m68000.txt; then \
	  echo "ok   the 68000 build under qemu-m68k: every code the same as this computer's"; \
	else echo "FAIL the 68000 build's codes differ from this computer's"; exit 1; fi
$(B):
	mkdir -p $@
clean:
	rm -rf $(B)
.PHONY: test m68k qemu clean
