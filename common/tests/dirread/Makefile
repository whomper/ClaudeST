# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# atari/dirread.c's dir_read: make, then python3 run.py WORK [tos MACHINE...] [ext2] [vfat]
CROSS   ?= m68k-linux-gnu-
GCCINC  := $(shell $(CROSS)gcc -print-file-name=include 2>/dev/null)
A       := ../../atari
CFLAGS  := -m68000 -Os -fomit-frame-pointer -ffreestanding -fno-builtin -fno-pic -fno-pie \
           -fno-tree-loop-distribute-patterns -fno-store-merging -fdisable-tree-bswap -fno-asynchronous-unwind-tables \
           -Wall -Wextra -Werror -nostdinc -isystem $(GCCINC) -I$(A)/include -I$(A)
LDFLAGS := -m68000 -nostdlib -static -no-pie -Wl,--emit-relocs -Wl,-T,$(A)/link.ld \
           -Wl,--build-id=none -Wl,-z,noexecstack -Wl,--no-warn-rwx-segments
B       := build

all: $(B)/DIRTEST.PRG
$(B)/DIRTEST.PRG: $(B)/DIRTEST.elf ../../tools/elf2tos.py
	python3 ../../tools/elf2tos.py $< $@
$(B)/DIRTEST.elf: $(B)/crt0.o $(B)/dirtest.o $(B)/dirread.o $(B)/tos.o $(B)/libc.o $(B)/nf.o
	$(CROSS)gcc $(LDFLAGS) -o $@ $^ -lgcc
$(B)/dirtest.o: dirtest.c $(A)/dirread.h | $(B)
	$(CROSS)gcc $(CFLAGS) -c -o $@ $<
$(B)/dirread.o: $(A)/dirread.c $(A)/dirread.h | $(B)
	$(CROSS)gcc $(CFLAGS) -c -o $@ $<
$(B)/%.o: $(A)/%.c | $(B)
	$(CROSS)gcc $(subst -Wextra -Werror,,$(CFLAGS)) -c -o $@ $<
$(B)/crt0.o: $(A)/crt0.S | $(B)
	$(CROSS)gcc -m68000 -c -o $@ $<
$(B)/nf.o: $(A)/nf.S | $(B)
	$(CROSS)gcc -m68000 -c -o $@ $<
$(B):
	mkdir -p $@
clean:
	rm -rf $(B)
.PHONY: all clean
