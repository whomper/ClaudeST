# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# ui/tcyuv.c: YUV 4:2:0 made each true-colour screen's form against BT.601 (ASan and UBSan), and
# the file built for the 68000 and the ColdFire with no warning; ui/tcyuv_s.S against the C, byte
# for byte, under qemu-m68k on a 68060, a 68040 and the ColdFire, and as a program's 68000 build
# has them (the C 68000 code, the assembly the 68020's) on a 68060 (test_asm.c): make test
CFLAGS := -O1 -g -std=gnu99 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=undefined -I../../ui
CROSS  ?= m68k-linux-gnu-
GCCINC := $(shell $(CROSS)gcc -print-file-name=include 2>/dev/null)
M68K   := -O2 -ffreestanding -fno-builtin -nostdinc -isystem $(GCCINC) -I../../atari/include -I../../ui -Wall -Wextra -Werror
B      := build
QEMU   ?= qemu-m68k
CFT    := ../coldfire
# (Linux programs with no C library: tests/coldfire's start and libc)
FREE   := -O2 -fomit-frame-pointer -ffreestanding -fno-builtin -fno-pic -fno-pie -fno-tree-loop-distribute-patterns \
          -ffunction-sections -nostdinc -isystem $(GCCINC) -I../../atari/include -I../../ui -I../../src -I$(CFT) -Wall -Werror
# (tcpix.c's tc_name left out: its snprintf, which the libc here hasn't)
FLINK  := -nostdlib -static -no-pie -Wl,-z,noexecstack -Wl,--gc-sections
ASMSRC := test_asm.c ../../ui/tcyuv.c ../../ui/tcpix.c ../../ui/tcyuv_s.S $(CFT)/libc.c $(CFT)/rt.S
ASMDEP := $(ASMSRC) ../../ui/tcyuv.h ../../ui/tcpix.h
O000   := $(B)/o000

$(B)/test_tcyuv: test_tcyuv.c ../../ui/tcyuv.c ../../ui/tcyuv.h ../../ui/tcpix.c ../../ui/tcpix.h
	@mkdir -p $(B)
	cc $(CFLAGS) -o $@ test_tcyuv.c ../../ui/tcyuv.c ../../ui/tcpix.c
$(B)/m68k: ../../ui/tcyuv.c ../../ui/tcyuv.h ../../ui/tcyuv_s.S
	@mkdir -p $(B)
	$(CROSS)gcc -m68000 $(M68K) -c ../../ui/tcyuv.c -o $(B)/tcyuv68000.o
	$(CROSS)gcc -mcpu=5475 $(M68K) -c ../../ui/tcyuv.c -o $(B)/tcyuvcf.o
	$(CROSS)gcc -m68000 $(M68K) -DTC_NO_DEEP -c ../../ui/tcyuv.c -o $(B)/tcyuvst.o
	$(CROSS)gcc -m68000 $(M68K) -DTC_NO_ASM -c ../../ui/tcyuv.c -o $(B)/tcyuvnoasm.o
	$(CROSS)gcc -m68000 -c ../../ui/tcyuv_s.S -o $(B)/tcyuv_s.o
	$(CROSS)gcc -mcpu=5475 -c ../../ui/tcyuv_s.S -o $(B)/tcyuv_scf.o
	touch $@
$(B)/asm_060: $(ASMDEP)
	@mkdir -p $(B)
	$(CROSS)gcc -m68060 $(FREE) $(FLINK) -o $@ $(ASMSRC) -lgcc
$(B)/asm_040: $(ASMDEP)
	@mkdir -p $(B)
	$(CROSS)gcc -m68040 $(FREE) $(FLINK) -o $@ $(ASMSRC) -lgcc
$(B)/asm_cf: $(ASMDEP)
	@mkdir -p $(B)
	$(CROSS)gcc -mcpu=5475 $(FREE) $(FLINK) -o $@ $(ASMSRC) -lgcc
# (a program's 68000 build: the C the 68000's, tcyuv_s.S as it assembles it there)
$(O000)/%.o: %.c | $(O000)
	$(CROSS)gcc -m68000 $(FREE) -c -o $@ $<
$(O000)/%.o: ../../ui/%.c ../../ui/tcyuv.h ../../ui/tcpix.h | $(O000)
	$(CROSS)gcc -m68000 $(FREE) -c -o $@ $<
$(O000)/%.o: $(CFT)/%.c | $(O000)
	$(CROSS)gcc -m68000 $(FREE) -c -o $@ $<
$(O000)/tcyuv_s.o: ../../ui/tcyuv_s.S | $(O000)
	$(CROSS)gcc -m68000 -c -o $@ $<
$(O000)/rt.o: $(CFT)/rt.S | $(O000)
	$(CROSS)gcc -m68000 -c -o $@ $<
$(O000):
	mkdir -p $@
$(B)/asm_000: $(O000)/test_asm.o $(O000)/tcyuv.o $(O000)/tcpix.o $(O000)/tcyuv_s.o $(O000)/libc.o $(O000)/rt.o
	$(CROSS)gcc -m68000 $(FLINK) -o $@ $^ -lgcc
test: $(B)/test_tcyuv $(B)/m68k $(B)/asm_060 $(B)/asm_040 $(B)/asm_cf $(B)/asm_000
	./$(B)/test_tcyuv
	$(QEMU) -cpu m68060 $(B)/asm_060
	$(QEMU) -cpu m68040 $(B)/asm_040
	$(QEMU) -cpu cfv4e $(B)/asm_cf
	$(QEMU) -cpu m68060 $(B)/asm_000
clean:
	rm -rf $(B)
.PHONY: test clean
