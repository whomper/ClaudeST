# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# VIDBENCH.TTP: video a Pi has made ready (videnc.py's .VID) shown on an
# Atari as fast as it goes (vidbench.c, vidcopy.S's copy), 68000 code for
# every machine:
#   make; python3 run.py WORK MACHINE [FORMAT...]
#   make test: vid_frame and vid_frame6 under qemu-m68k against videnc.py
# The clips (build/src) and the .VIDs (build/vid) stay in build/, which
# git leaves out (common/tests/*/build/).
CROSS   ?= m68k-linux-gnu-
CC      := $(CROSS)gcc
GCCINC  := $(shell $(CC) -print-file-name=include 2>/dev/null)
A       := ../../atari
CFLAGS  := -m68000 -O2 -fomit-frame-pointer -ffreestanding -fno-builtin -fno-pic -fno-pie \
           -fno-tree-loop-distribute-patterns -fno-store-merging -fdisable-tree-bswap -fno-asynchronous-unwind-tables \
           -ffunction-sections -fdata-sections -Wall -nostdinc -isystem $(GCCINC) -I$(A)/include -I$(A)
LDFLAGS := -m68000 -nostdlib -static -no-pie -Wl,--emit-relocs -Wl,-T,$(A)/link.ld -Wl,--gc-sections \
           -Wl,--build-id=none -Wl,-z,noexecstack -Wl,--no-warn-rwx-segments
B       := build
RT      := $(B)/crt0.o $(B)/tos.o $(B)/libc.o $(B)/nf.o

all: $(B)/VIDBENCH.TTP
$(B)/VIDBENCH.TTP: $(B)/vidbench.elf ../../tools/elf2tos.py
	python3 ../../tools/elf2tos.py $< $@
$(B)/vidbench.elf: $(RT) $(B)/vidbench.o $(B)/vidcopy.o
	$(CC) $(LDFLAGS) -o $@ $^ -lgcc
$(B)/vidbench.o: vidbench.c | $(B)
	$(CC) $(CFLAGS) -c -o $@ $<
$(B)/vidcopy.o: $(A)/vidcopy.S | $(B)
	$(CC) -m68000 -c -o $@ $<
$(B)/%.o: $(A)/%.c | $(B)
	$(CC) $(CFLAGS) -c -o $@ $<
$(B)/crt0.o: $(A)/crt0.S | $(B)
	$(CC) -m68000 -DSTACK_SIZE=8192 -c -o $@ $<
$(B)/nf.o: $(A)/nf.S | $(B)
	$(CC) -m68000 -c -o $@ $<
# vid_frame and vid_frame6 on videnc.py's frames, as 68000 code under qemu-m68k -cpu m68000 (the
# ColdFire tests' Linux runtime, ../coldfire, built for the 68000): make test
CF      := ../coldfire
TCFLAGS := -m68000 -O2 -ffunction-sections -fdata-sections -fomit-frame-pointer -ffreestanding -fno-builtin -fno-pic -fno-pie -nostdinc -isystem $(GCCINC) \
           -I$(CF) -I../../src -Wall
$(B)/q_rt.o: $(CF)/rt.S | $(B)
	$(CC) -m68000 -c -o $@ $<
$(B)/q_libc.o: $(CF)/libc.c $(CF)/rt.h | $(B)
	$(CC) $(TCFLAGS) -c -o $@ $<
$(B)/q_test.o: test_vidcopy.c $(A)/vidcopy.h | $(B)
	$(CC) $(TCFLAGS) -c -o $@ $<
# (tos.o for the 68000's multiply and divide helpers, libgcc's being 68020 code; the rest of it left out)
$(B)/test_vidcopy: $(B)/q_rt.o $(B)/q_libc.o $(B)/q_test.o $(B)/vidcopy.o $(B)/tos.o
	$(CC) -m68000 -nostdlib -static -no-pie -Wl,-z,noexecstack -Wl,--gc-sections -o $@ $^
# and the same test built for the ColdFire (-mcpu=5475, the FireBee: vidcopy_cf.c in place of vidcopy.S,
# whose code is then empty) under qemu-m68k -cpu cfv4e
CFFLAGS := -mcpu=5475 -O2 -ffunction-sections -fdata-sections -fomit-frame-pointer -ffreestanding -fno-builtin -fno-pic -fno-pie \
           -nostdinc -isystem $(GCCINC) -I$(CF) -I../../src -I$(A) -Wall
$(B)/cf_rt.o: $(CF)/rt.S | $(B)
	$(CC) -mcpu=5475 -c -o $@ $<
$(B)/cf_libc.o: $(CF)/libc.c $(CF)/rt.h | $(B)
	$(CC) $(CFFLAGS) -c -o $@ $<
$(B)/cf_test.o: test_vidcopy.c $(A)/vidcopy.h | $(B)
	$(CC) $(CFFLAGS) -c -o $@ $<
$(B)/cf_vidcopy.o: $(A)/vidcopy_cf.c $(A)/vidcopy.h | $(B)
	$(CC) $(CFFLAGS) -c -o $@ $<
$(B)/cf_vidcopy_s.o: $(A)/vidcopy.S | $(B)
	$(CC) -mcpu=5475 -c -o $@ $<
$(B)/test_vidcopy_cf: $(B)/cf_rt.o $(B)/cf_libc.o $(B)/cf_test.o $(B)/cf_vidcopy.o $(B)/cf_vidcopy_s.o
	$(CC) -mcpu=5475 -nostdlib -static -no-pie -Wl,-z,noexecstack -Wl,--gc-sections -o $@ $^ -lgcc
test: $(B)/test_vidcopy $(B)/test_vidcopy_cf
	python3 test_vidcopy.py $(B)/test_vidcopy
	VIDCOPY_CPU=cfv4e python3 test_vidcopy.py $(B)/test_vidcopy_cf
$(B):
	mkdir -p $@
clean:
	rm -rf $(B)/*.o $(B)/*.elf $(B)/*.TTP
.PHONY: all clean test
