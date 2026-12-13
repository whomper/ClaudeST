# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# AERANEC.STX, the STinG driver for an EtherNEC or NetUSBee (aeranec.S),
# and its tests:
#   make            build/AERANEC.STX
#   make sttest     build/STTEST.PRG, the STinG client the tests run, and
#                   STTESTE.PRG, TCP in taken as EFTP takes it (run.py --eftp),
#                   and CHAIN.PRG, a slow Timer C hook below STinG (--chain)
#   make necduplx   build/NECDUPLX.TTP, the duplex in the card's EEPROM
#                   (necduplx.c); its rig: test/necrig.py
#   make hatari     Hatari 2.4.1 with the card on its cartridge port
#   make test STING=DIR ENEC=FILE
#                   (root) both drivers under real STinG 1.26 in that
#                   Hatari, on an ST (TOS 1.04) and a stock Falcon (TOS
#                   4.04), against this computer through a TAP interface
#                   at 10 Mbit/s: test/run.py
CROSS   ?= m68k-linux-gnu-
CC      := $(CROSS)gcc
GCCINC  := $(shell $(CC) -print-file-name=include 2>/dev/null)
A       := ../../atari
CFLAGS  := -m68000 -O2 -fomit-frame-pointer -ffreestanding -fno-builtin -fno-pic -fno-pie \
           -fno-tree-loop-distribute-patterns -fno-store-merging -fdisable-tree-bswap -fno-asynchronous-unwind-tables \
           -ffunction-sections -fdata-sections -Wall -nostdinc -isystem $(GCCINC) -I$(A)/include -I$(A)
LDFLAGS := -m68000 -nostdlib -static -no-pie -Wl,--emit-relocs -Wl,--gc-sections \
           -Wl,--build-id=none -Wl,-z,noexecstack -Wl,--no-warn-rwx-segments
B       := build
RT      := $(B)/crt0.o $(B)/tos.o $(B)/libc.o $(B)/nf.o $(B)/sting_s.o

all: $(B)/AERANEC.STX
$(B)/AERANEC.STX: $(B)/aeranec.elf ../../tools/elf2tos.py
	python3 ../../tools/elf2tos.py $< $@
$(B)/aeranec.elf: $(B)/aeranec.o aeranec.ld
	$(CC) $(LDFLAGS) -Wl,-T,aeranec.ld -o $@ $(B)/aeranec.o
$(B)/aeranec.o: aeranec.S | $(B)
	$(CC) -m68000 -c -o $@ $<

sttest: $(B)/STTEST.PRG $(B)/STTESTE.PRG $(B)/CHAIN.PRG
$(B)/CHAIN.PRG: $(B)/chain.elf ../../tools/elf2tos.py
	python3 ../../tools/elf2tos.py $< $@
$(B)/chain.elf: $(B)/chain.o
	$(CC) $(LDFLAGS) -Wl,-T,$(A)/link.ld -o $@ $<
$(B)/chain.o: test/chain.S | $(B)
	$(CC) -m68000 -c -o $@ $<
$(B)/STTEST.PRG: $(B)/sttest.elf ../../tools/elf2tos.py
	python3 ../../tools/elf2tos.py $< $@
$(B)/sttest.elf: $(RT) $(B)/sttest.o
	$(CC) $(LDFLAGS) -Wl,-T,$(A)/link.ld -o $@ $^ -lgcc
$(B)/sttest.o: test/sttest.c | $(B)
	$(CC) $(CFLAGS) -c -o $@ $<
$(B)/STTESTE.PRG: $(B)/sttest_e.elf ../../tools/elf2tos.py
	python3 ../../tools/elf2tos.py $< $@
$(B)/sttest_e.elf: $(RT) $(B)/sttest_e.o
	$(CC) $(LDFLAGS) -Wl,-T,$(A)/link.ld -o $@ $^ -lgcc
$(B)/sttest_e.o: test/sttest.c | $(B)
	$(CC) $(CFLAGS) -DEFTPLIKE -c -o $@ $<
$(B)/sting_s.o: $(A)/sting.S | $(B)
	$(CC) -m68000 -c -o $@ $<
$(B)/%.o: $(A)/%.c | $(B)
	$(CC) $(CFLAGS) -c -o $@ $<
$(B)/crt0.o: $(A)/crt0.S | $(B)
	$(CC) -m68000 -DSTACK_SIZE=8192 -c -o $@ $<
$(B)/nf.o: $(A)/nf.S | $(B)
	$(CC) -m68000 -c -o $@ $<

necduplx: $(B)/NECDUPLX.TTP
$(B)/NECDUPLX.TTP: $(B)/necduplx.elf ../../tools/elf2tos.py
	python3 ../../tools/elf2tos.py $< $@
$(B)/necduplx.elf: $(B)/crt0.o $(B)/tos.o $(B)/libc.o $(B)/nf.o $(B)/necduplx.o
	$(CC) $(LDFLAGS) -Wl,-T,$(A)/link.ld -o $@ $^ -lgcc
$(B)/necduplx.o: necduplx.c | $(B)
	$(CC) $(CFLAGS) -c -o $@ $<

hatari:
	sh hatari/build.sh $(B)/hatari-src
# STING= the folder sting126.zip (STinG 1.26's release) was unpacked into,
# ENEC= ENEC.STX from the EtherNEC release; neither is kept here
test: all sttest
	python3 test/run.py --hatari $(B)/hatari-src/hatari/build/src/hatari --sting $(STING) --enec $(ENEC)
$(B):
	mkdir -p $@
clean:
	rm -rf $(B)
.PHONY: all sttest necduplx hatari test clean
