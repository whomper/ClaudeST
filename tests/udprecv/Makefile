# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# UDPRECV.TTP: common's UDP endpoint (atari/netudp.h, net_tos.c) receiving
# datagrams in Hatari through FAKESTNG, clean, with loss and reordered
# (run.py; the bridge's FAKESTING_UDPDROP and FAKESTING_UDPSWAP):
#   make; python3 run.py WORK [MACHINE]
CROSS   ?= m68k-linux-gnu-
CC      := $(CROSS)gcc
GCCINC  := $(shell $(CC) -print-file-name=include 2>/dev/null)
A       := ../../atari
CFLAGS  := -m68000 -Os -fomit-frame-pointer -ffreestanding -fno-builtin -fno-pic -fno-pie \
           -fno-tree-loop-distribute-patterns -fno-store-merging -fdisable-tree-bswap -fno-asynchronous-unwind-tables \
           -ffunction-sections -fdata-sections -Wall -Wextra -Wno-unused-parameter -nostdinc -isystem $(GCCINC) \
           -I$(A)/include -I$(A) -Istub/src -Istub -I../../src
LDFLAGS := -m68000 -nostdlib -static -no-pie -Wl,--emit-relocs -Wl,-T,$(A)/link.ld -Wl,--gc-sections \
           -Wl,--build-id=none -Wl,-z,noexecstack -Wl,--no-warn-rwx-segments
B       := build
OBJS    := $(B)/crt0.o $(B)/nf.o $(B)/tos.o $(B)/libc.o $(B)/net_tos.o $(B)/sting.o $(B)/sting_s.o $(B)/udprecv.o

all: $(B)/UDPRECV.TTP
$(B)/UDPRECV.TTP: $(B)/udprecv.elf ../../tools/elf2tos.py
	python3 ../../tools/elf2tos.py $< $@
$(B)/udprecv.elf: $(OBJS)
	$(CC) $(LDFLAGS) -o $@ $^ -lgcc
$(B)/udprecv.o: udprecv.c $(A)/netudp.h | $(B)
	$(CC) $(CFLAGS) -Werror -c -o $@ $<
$(B)/net_tos.o: $(A)/net_tos.c $(A)/netudp.h $(A)/sting.h | $(B)
	$(CC) $(CFLAGS) -Wno-sign-compare -c -o $@ $<
$(B)/%.o: $(A)/%.c | $(B)
	$(CC) $(CFLAGS) -c -o $@ $<
$(B)/sting_s.o: $(A)/sting.S | $(B)
	$(CC) -m68000 -c -o $@ $<
$(B)/crt0.o: $(A)/crt0.S | $(B)
	$(CC) -m68000 -DSTACK_SIZE=8192 -c -o $@ $<
$(B)/nf.o: $(A)/nf.S | $(B)
	$(CC) -m68000 -c -o $@ $<
$(B):
	mkdir -p $@
clean:
	rm -rf $(B)
.PHONY: all clean
