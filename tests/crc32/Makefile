# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# src/crc32.c against zlib's crc32 (make test), and its 68000 build calling
# no multiply or divide routine (__mulsi3, *di3): make m68k, part of make
# test where the cross compiler is. make qemu, part of make test where
# qemu-m68k is too: crc32.c built as the Atari builds it for the 68000, the
# 68030 and the ColdFire (-mcpu=5475), each run under qemu-m68k with its CPU
# against a CRC worked out a bit at a time (qemu_crc32.c). make bench, run
# with bench.py: the cycles a byte on the family's machines in Hatari.
S      := ../../src
B      := build
CROSS  ?= m68k-linux-gnu-
QEMU   ?= qemu-m68k
CFLAGS := -O2 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=undefined -I$(S)
QF     := -Os -fomit-frame-pointer -ffreestanding -fno-builtin -fno-pic -fno-pie -nostdlib -static -no-pie \
          -fdisable-tree-bswap -Wall -I$(S) -Wl,-z,noexecstack

test: $(B)/test_crc32
	./$(B)/test_crc32
	@if command -v $(CROSS)gcc >/dev/null 2>&1; then $(MAKE) --no-print-directory m68k; \
	else echo "no $(CROSS)gcc: the 68000 check left out"; fi
	@if command -v $(CROSS)gcc >/dev/null 2>&1 && command -v $(QEMU) >/dev/null 2>&1; then \
	  $(MAKE) --no-print-directory qemu; else echo "no $(QEMU): the qemu runs left out"; fi
$(B)/test_crc32: test_crc32.c $(S)/crc32.c $(S)/crc32.h | $(B)
	cc $(CFLAGS) -o $@ test_crc32.c $(S)/crc32.c -lz
m68k: | $(B)
	$(CROSS)gcc -m68000 -Os -fomit-frame-pointer -ffreestanding -fno-builtin -fdisable-tree-bswap -Wall \
		-c -o $(B)/crc32.o $(S)/crc32.c 2>&1 | grep -v 'note: disable pass' || true
	@if $(CROSS)objdump -dr $(B)/crc32.o | grep -E '__(mul|div|udiv|mod|umod)[sd]i3'; then \
	  echo "FAIL crc32.c calls a multiply or divide routine on a 68000"; exit 1; \
	else echo "ok   the 68000 build calls no multiply or divide routine"; fi

$(B)/qemu_68000: qemu_crc32.c $(S)/crc32.c $(S)/crc32.h | $(B)
	$(CROSS)gcc -m68000 $(QF) -o $@ qemu_crc32.c $(S)/crc32.c 2>&1 | grep -v 'note: disable pass' || true
$(B)/qemu_68030: qemu_crc32.c $(S)/crc32.c $(S)/crc32.h | $(B)
	$(CROSS)gcc -m68030 $(QF) -o $@ qemu_crc32.c $(S)/crc32.c 2>&1 | grep -v 'note: disable pass' || true
$(B)/qemu_cf: qemu_crc32.c $(S)/crc32.c $(S)/crc32.h | $(B)
	$(CROSS)gcc -mcpu=5475 $(QF) -o $@ qemu_crc32.c $(S)/crc32.c 2>&1 | grep -v 'note: disable pass' || true
qemu: $(B)/qemu_68000 $(B)/qemu_68030 $(B)/qemu_cf
	@printf "68000  "; $(QEMU) -cpu m68000 $(B)/qemu_68000
	@printf "68030  "; $(QEMU) -cpu m68030 $(B)/qemu_68030
	@printf "cfv4e  "; $(QEMU) -cpu cfv4e $(B)/qemu_cf
	@if $(CROSS)objdump -d $(B)/qemu_cf | grep -E '\sdb(ra|f)\s'; then \
	  echo "FAIL the ColdFire build has a dbra"; exit 1; \
	else echo "ok   the ColdFire build has no dbra"; fi
# the bench: CRCA.PRG from this tree's crc32.c, CRCB.PRG from BEFORE's (a
# folder holding the crc32.c to compare, origin/main's by default:
# make bench fetches it there), run by bench.py in Hatari
CC      := $(CROSS)gcc
GCCINC  := $(shell $(CC) -print-file-name=include 2>/dev/null)
A       := ../../atari
BEFORE  ?= $(B)/before
BF      := -m68000 -Os -fomit-frame-pointer -ffreestanding -fno-builtin -fno-pic -fno-pie \
           -fno-tree-loop-distribute-patterns -fno-store-merging -fdisable-tree-bswap -fno-asynchronous-unwind-tables \
           -ffunction-sections -fdata-sections -Wall -nostdinc -isystem $(GCCINC) -Istub -I$(A)/include -I$(A) -I$(S)
BL      := -m68000 -nostdlib -static -no-pie -Wl,--emit-relocs -Wl,-T,$(A)/link.ld -Wl,--gc-sections \
           -Wl,--build-id=none -Wl,-z,noexecstack -Wl,--no-warn-rwx-segments
RT      := $(B)/crt0.o $(B)/tos.o $(B)/libc.o $(B)/nf.o
bench: $(B)/CRCA.PRG $(B)/CRCB.PRG
$(B)/before/crc32.c: | $(B)
	mkdir -p $(B)/before
	git show origin/main:common/src/crc32.c > $@
$(B)/%.PRG: $(B)/%.elf ../../tools/elf2tos.py
	python3 ../../tools/elf2tos.py $< $@
$(B)/CRCA.elf: $(RT) $(B)/bench_a.o $(B)/crc_a.o
	$(CC) $(BL) -o $@ $^ -lgcc
$(B)/CRCB.elf: $(RT) $(B)/bench_b.o $(B)/crc_b.o
	$(CC) $(BL) -o $@ $^ -lgcc
$(B)/bench_a.o: crcbench.c | $(B)
	$(CC) $(BF) -DCRB_NAME='"after"' -c -o $@ $< 2>&1 | grep -v 'note: disable pass' || true
$(B)/bench_b.o: crcbench.c | $(B)
	$(CC) $(BF) -DCRB_NAME='"before"' -c -o $@ $< 2>&1 | grep -v 'note: disable pass' || true
$(B)/crc_a.o: $(S)/crc32.c $(S)/crc32.h | $(B)
	$(CC) $(BF) -c -o $@ $< 2>&1 | grep -v 'note: disable pass' || true
$(B)/crc_b.o: $(BEFORE)/crc32.c | $(B)
	$(CC) $(BF) -c -o $@ $< 2>&1 | grep -v 'note: disable pass' || true
$(B)/%.o: $(A)/%.c stub/plat.h | $(B)
	$(CC) $(BF) -c -o $@ $< 2>&1 | grep -v 'note: disable pass' || true
$(B)/crt0.o: $(A)/crt0.S | $(B)
	$(CC) -m68000 -DSTACK_SIZE=8192 -c -o $@ $<
$(B)/nf.o: $(A)/nf.S | $(B)
	$(CC) -m68000 -c -o $@ $<
$(B):
	mkdir -p $@
clean:
	rm -rf $(B)
.PHONY: test m68k qemu bench clean
