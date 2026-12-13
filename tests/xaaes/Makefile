# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# FreeMiNT 1.17.0 with XaAES in Hatari: an AES that iconifies windows,
# multitasks and does drag and drop, for checking the apps where EmuTOS's
# AES can't (see run.py).
#   make base             fetch FreeMiNT (checked against its SHA-256) and
#                         make build/base, the C: drive run.py starts from
#   make check TOS=IMG    the rig's own check: ICONTEST.PRG iconified and
#                         restored with XaAES's gadgets (EmuTOS 512k image)
#   make ext2check TOS=IMG  the ext2 drive (run.py --ext2): EXT2TEST.PRG on a
#                         case-sensitive drive, as a tester's (guidelines 6.6)
#   make                  build/WINBOX.PRG too: another program's window over
#                         an app's (winbox.c): copy it and C:\WINBOX.TXT with
#                         run.py --copy, start it with --cnf "run c:\WINBOX.PRG",
#                         and look for its green in the screenshots
CROSS   ?= m68k-linux-gnu-
CC      := $(CROSS)gcc
GCCINC  := $(shell $(CC) -print-file-name=include 2>/dev/null)
A       := ../../atari
ACFLAGS := -m68000 -Os -fomit-frame-pointer -ffreestanding -fno-builtin -fno-pic -fno-pie \
           -fno-tree-loop-distribute-patterns -fno-store-merging -fdisable-tree-bswap -fno-asynchronous-unwind-tables \
           -Wall -nostdinc -isystem $(GCCINC) -I$(A)/include -I$(A)
LDFLAGS := -m68000 -nostdlib -static -no-pie -Wl,--emit-relocs -Wl,-T,$(A)/link.ld \
           -Wl,--build-id=none -Wl,-z,noexecstack -Wl,--no-warn-rwx-segments
B       := build

all: $(B)/ICONTEST.PRG $(B)/OPNWK.PRG $(B)/LATER.PRG $(B)/EXT2TEST.PRG $(B)/LFNTEST.PRG $(B)/TERMTEST.PRG $(B)/INTTEST.PRG $(B)/INTTESTG.PRG $(B)/AESPROBE.PRG $(B)/WINBOX.PRG
base: $(B)/OPNWK.PRG $(B)/0MMU040.PRG $(B)/ZCPU060.PRG
	python3 fetch.py
$(B)/%.PRG: $(B)/%.elf ../../tools/elf2tos.py
	python3 ../../tools/elf2tos.py $< $@
$(B)/ICONTEST.elf: $(B)/crt0.o $(B)/icontest.o $(B)/gem.o $(B)/tos.o $(B)/libc.o $(B)/nf.o
	$(CC) $(LDFLAGS) -o $@ $^ -lgcc
$(B)/LATER.elf: $(B)/crt0.o $(B)/later.o $(B)/gem.o $(B)/tos.o $(B)/libc.o $(B)/nf.o
	$(CC) $(LDFLAGS) -o $@ $^ -lgcc
$(B)/WINBOX.elf: $(B)/crt0.o $(B)/winbox.o $(B)/gem.o $(B)/tos.o $(B)/libc.o $(B)/nf.o
	$(CC) $(LDFLAGS) -o $@ $^ -lgcc
$(B)/AESPROBE.elf: $(B)/crt0.o $(B)/aesprobe.o $(B)/gem.o $(B)/tos.o $(B)/libc.o $(B)/nf.o
	$(CC) $(LDFLAGS) -o $@ $^ -lgcc
$(B)/EXT2TEST.elf: $(B)/crt0.o $(B)/ext2test.o $(B)/gem.o $(B)/tos.o $(B)/libc.o $(B)/nf.o
	$(CC) $(LDFLAGS) -o $@ $^ -lgcc
$(B)/LFNTEST.elf: $(B)/crt0.o $(B)/lfntest.o $(B)/gem.o $(B)/tos.o $(B)/libc.o $(B)/nf.o
	$(CC) $(LDFLAGS) -o $@ $^ -lgcc
$(B)/TERMTEST.elf: $(B)/crt0.o $(B)/termtest.o $(B)/crash.o $(B)/crash_s.o $(B)/gem.o $(B)/tos.o $(B)/libc.o $(B)/nf.o
	$(CC) $(LDFLAGS) -o $@ $^ -lgcc
$(B)/INTTEST.elf: $(B)/crt0.o $(B)/inttest.o $(B)/gem.o $(B)/tos.o $(B)/libc.o $(B)/nf.o
	$(CC) $(LDFLAGS) -o $@ $^ -lgcc
# the same program with the two flag sets: 7 (private memory under MiNT's protection) and 0x17 (global)
$(B)/INTTEST.PRG: $(B)/INTTEST.elf ../../tools/elf2tos.py
	PRGFLAGS=7 python3 ../../tools/elf2tos.py $< $@
$(B)/INTTESTG.PRG: $(B)/INTTEST.elf ../../tools/elf2tos.py
	PRGFLAGS=0x17 python3 ../../tools/elf2tos.py $< $@
# run.py --machine ct60's two AUTO programs, 68040 code alone (no crt0):
# the MMU on with page tables before MiNT, _CPU 60 after it
$(B)/0MMU040.elf: mmu040.S ../../atari/link.ld | $(B)
	$(CC) -m68040 -nostdlib -static -no-pie -Wl,--emit-relocs -Wl,-T,$(A)/link.ld -Wl,--build-id=none \
	    -Wl,-z,noexecstack -Wl,--no-warn-rwx-segments -o $@ $<
$(B)/ZCPU060.elf: cpu060.S ../../atari/link.ld | $(B)
	$(CC) -m68040 -nostdlib -static -no-pie -Wl,--emit-relocs -Wl,-T,$(A)/link.ld -Wl,--build-id=none \
	    -Wl,-z,noexecstack -Wl,--no-warn-rwx-segments -o $@ $<
$(B)/OPNWK.elf: $(B)/crt0.o $(B)/opnwk.o $(B)/tos.o $(B)/libc.o $(B)/nf.o
	$(CC) $(LDFLAGS) -o $@ $^ -lgcc
$(B)/opnwk.o: opnwk.c | $(B)
	$(CC) $(ACFLAGS) -c -o $@ $<
$(B)/ext2test.o: ext2test.c | $(B)
	$(CC) $(ACFLAGS) -c -o $@ $<
$(B)/inttest.o: inttest.c | $(B)
	$(CC) $(ACFLAGS) -c -o $@ $<
$(B)/lfntest.o: lfntest.c | $(B)
	$(CC) $(ACFLAGS) -c -o $@ $<
$(B)/termtest.o: termtest.c | $(B)
	$(CC) $(ACFLAGS) -c -o $@ $<
$(B)/later.o: later.c | $(B)
	$(CC) $(ACFLAGS) -c -o $@ $<
$(B)/winbox.o: winbox.c | $(B)
	$(CC) $(ACFLAGS) -c -o $@ $<
$(B)/aesprobe.o: aesprobe.c | $(B)
	$(CC) $(ACFLAGS) -c -o $@ $<
$(B)/icontest.o: icontest.c | $(B)
	$(CC) $(ACFLAGS) -c -o $@ $<
$(B)/%.o: $(A)/%.c | $(B)
	$(CC) $(ACFLAGS) -c -o $@ $<
$(B)/crt0.o: $(A)/crt0.S | $(B)
	$(CC) -m68000 -DSTACK_SIZE=8192 -c -o $@ $<
$(B)/crash_s.o: $(A)/crash.S | $(B)
	$(CC) -m68000 -c -o $@ $<
$(B)/nf.o: $(A)/nf.S | $(B)
	$(CC) -m68000 -c -o $@ $<
$(B):
	mkdir -p $@
check: all base
	@test -n "$(TOS)" || { echo "make check TOS=/path/to/etos512us.img"; exit 1; }
	python3 run.py $(B)/check $(TOS) $(B)/ICONTEST.PRG --steps "until ICT opened 90; wait 1; shot; \
	  click 447 112; until ICT iconified 20; wait 1; shot; click 58 419; until ICT uniconified 20; \
	  wait 1; shot; click 131 112; until ICT done 20"
	@echo "xaaes: ICONTEST.PRG iconified and restored"
ext2check: all base
	@test -n "$(TOS)" || { echo "make ext2check TOS=/path/to/etos512us.img"; exit 1; }
	python3 ext2check.py $(B)/ext2check $(TOS)
clean:
	rm -rf $(B)
.PHONY: all base check ext2check clean
.PRECIOUS: $(B)/%.elf
