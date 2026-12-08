# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# atari/sndvol.c, the family's volume, on the build machine: make test.
# VOLT.PRG, snd_scale's time on an 8 MHz ST: make prg, then python3 run.py
B := build
$(B)/test_sndvol: test_sndvol.c ../../atari/sndvol.c ../../atari/snd.h | $(B)
	cc -O2 -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=all -I../../atari -o $@ test_sndvol.c ../../atari/sndvol.c
$(B):
	mkdir -p $@
test: $(B)/test_sndvol
	./$(B)/test_sndvol
clean:
	rm -rf $(B)
.PHONY: test clean

CROSS   ?= m68k-linux-gnu-
GCCINC  := $(shell $(CROSS)gcc -print-file-name=include 2>/dev/null)
A       := ../../atari
TCFLAGS := -m68000 -O2 -fomit-frame-pointer -ffreestanding -fno-builtin -fno-pic -fno-pie \
           -fno-tree-loop-distribute-patterns -fno-store-merging -fdisable-tree-bswap -fno-asynchronous-unwind-tables \
           -Wall -nostdinc -isystem $(GCCINC) -I$(A)/include -I$(A)
TLDFLAGS := -m68000 -nostdlib -static -no-pie -Wl,--emit-relocs -Wl,-T,$(A)/link.ld \
            -Wl,--build-id=none -Wl,-z,noexecstack -Wl,--no-warn-rwx-segments
T       := $(B)/atari
prg: $(T)/VOLT.PRG
$(T)/VOLT.PRG: $(T)/volt.elf ../../tools/elf2tos.py
	python3 ../../tools/elf2tos.py $< $@
$(T)/volt.elf: $(T)/crt0.o $(T)/voltime.o $(T)/sndvol.o $(T)/tos.o $(T)/libc.o $(T)/nf.o
	$(CROSS)gcc $(TLDFLAGS) -o $@ $^ -lgcc
$(T)/voltime.o: voltime.c $(A)/snd.h | $(T)
	$(CROSS)gcc $(TCFLAGS) -Wextra -Werror -c -o $@ $<
$(T)/%.o: $(A)/%.c | $(T)
	$(CROSS)gcc $(TCFLAGS) -c -o $@ $<
$(T)/%.o: $(A)/%.S | $(T)
	$(CROSS)gcc -m68000 -c -o $@ $<
$(T):
	mkdir -p $@
.PHONY: prg
