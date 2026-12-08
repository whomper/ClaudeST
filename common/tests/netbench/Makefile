# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# NETTEST.TOS (NETTEST 2): the NetUSBee (or EtherNEC) measured with no STinG, a network
# stack of its own against netbench.py on the Pi (UDP port 8799), 68000
# code for every machine:
#   make            build/NETTEST.TOS and build/NETTEST4.TTP (NETTEST 4:
#                   the same through STinG and its driver; its rig is
#                   stingrig.py, root, real STinG in Hatari with the card;
#                   NETTEST 7's web mode's, webrig.py: stand-ins for the
#                   DNS and HTTP servers at the Pi's address)
#   make test       the host build (on model.c, a DP8390) against this
#                   computer's own network stack through a TAP interface
#                   (root), netbench.py serving: fakewire.py, whole and
#                   with every 37th frame lost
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

all: $(B)/NETTEST.TOS $(B)/NETTEST4.TTP
$(B)/NETTEST.TOS: $(B)/nettest.elf ../../tools/elf2tos.py
	python3 ../../tools/elf2tos.py $< $@
$(B)/nettest.elf: $(RT) $(B)/nettest.o $(B)/netcopy.o
	$(CC) $(LDFLAGS) -o $@ $^ -lgcc
# NETTEST4.TTP: the same measurements through STinG and its driver
$(B)/NETTEST4.TTP: $(B)/stnettest.elf ../../tools/elf2tos.py
	python3 ../../tools/elf2tos.py $< $@
$(B)/stnettest.elf: $(RT) $(B)/stnettest.o $(B)/sting_s.o
	$(CC) $(LDFLAGS) -o $@ $^ -lgcc
$(B)/stnettest.o: stnettest.c | $(B)
	$(CC) $(CFLAGS) -c -o $@ $<
$(B)/sting_s.o: $(A)/sting.S | $(B)
	$(CC) -m68000 -c -o $@ $<
$(B)/nettest.o: nettest.c | $(B)
	$(CC) $(CFLAGS) -c -o $@ $<
$(B)/netcopy.o: netcopy.S | $(B)
	$(CC) -m68000 -c -o $@ $<
$(B)/%.o: $(A)/%.c | $(B)
	$(CC) $(CFLAGS) -c -o $@ $<
$(B)/crt0.o: $(A)/crt0.S | $(B)
	$(CC) -m68000 -DSTACK_SIZE=8192 -c -o $@ $<
$(B)/nf.o: $(A)/nf.S | $(B)
	$(CC) -m68000 -c -o $@ $<
$(B)/nettest_host: nettest.c model.c model.h | $(B)
	cc -O2 -Wall -Wextra -DHOST -fsanitize=address,undefined -o $@ nettest.c model.c
test: $(B)/nettest_host
	python3 fakewire.py $(B)/nettest_host
	NETDROP=37 python3 fakewire.py $(B)/nettest_host
$(B):
	mkdir -p $@
clean:
	rm -rf $(B)
.PHONY: all clean test
