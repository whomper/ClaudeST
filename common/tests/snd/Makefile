# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# atari/sndroute.h's routing against a model of the Falcon's matrix;
# snd_open_raw's ring turned at a pause and its silence (test_raw.c); and
# every Devconnect in atari/snd.c that names the codec on the external
# clock through it: make test. A program with its own work at the matrix
# runs route.py on its file as well (EPlay: route.py --plays 2
# common/atari/snd.c atari/snddsp.c)
B := build
$(B)/test_route: test_route.c ../../atari/sndroute.h | $(B)
	cc -O2 -Wall -Wextra -fsanitize=address,undefined -I../../atari -o $@ test_route.c
$(B)/raw.c: ../../atari/snd.c | $(B)
	sed -n -e '/^static void ring_rev(/,/^}/p' -e '/^static void ring_turn(/,/^}/p' \
		-e '/^void snd_quiet(/,/^}/p' $< > $@
$(B)/test_raw: test_raw.c $(B)/raw.c
	cc -O2 -Wall -Wextra -fsanitize=address,undefined -o $@ test_raw.c
$(B):
	mkdir -p $@
test: $(B)/test_route $(B)/test_raw
	./$(B)/test_route
	./$(B)/test_raw
	python3 route.py ../../atari/snd.c
clean:
	rm -rf $(B)
.PHONY: test clean

# RAWT.PRG, snd_open_raw on the machine: make prg, then python3 run.py
# (an STE with TOS 1.62 and a Falcon with TOS 4.04, machines.py's)
CROSS   ?= m68k-linux-gnu-
GCCINC  := $(shell $(CROSS)gcc -print-file-name=include 2>/dev/null)
A       := ../../atari
TCFLAGS := -m68000 -O2 -fomit-frame-pointer -ffreestanding -fno-builtin -fno-pic -fno-pie \
           -fno-tree-loop-distribute-patterns -fno-store-merging -fdisable-tree-bswap -fno-asynchronous-unwind-tables \
           -Wall -nostdinc -isystem $(GCCINC) -I$(A)/include -I$(A) -I../../src
TLDFLAGS := -m68000 -nostdlib -static -no-pie -Wl,--emit-relocs -Wl,-T,$(A)/link.ld \
            -Wl,--build-id=none -Wl,-z,noexecstack -Wl,--no-warn-rwx-segments
T       := $(B)/atari
TWARN   := -Wextra -Wno-unused-parameter -Werror
prg: $(T)/RAWT.PRG
$(T)/RAWT.PRG: $(T)/rawt.elf ../../tools/elf2tos.py
	python3 ../../tools/elf2tos.py $< $@
$(T)/rawt.elf: $(T)/crt0.o $(T)/rawtest.o $(T)/snd.o $(T)/sndxb.o $(T)/tos.o $(T)/libc.o $(T)/nf.o
	$(CROSS)gcc $(TLDFLAGS) -o $@ $^ -lgcc
$(T)/rawtest.o: rawtest.c $(A)/snd.h | $(T)
	$(CROSS)gcc $(TCFLAGS) $(TWARN) -c -o $@ $<
$(T)/sndxb.o: $(A)/sndfb.c $(A)/snd.h | $(T)
	$(CROSS)gcc $(TCFLAGS) $(TWARN) -DSND_XB_IN -c -o $@ $<
$(T)/snd.o: $(A)/snd.c $(A)/snd.h | $(T)
	$(CROSS)gcc $(TCFLAGS) $(TWARN) -c -o $@ $<
$(T)/%.o: $(A)/%.c | $(T)
	$(CROSS)gcc $(TCFLAGS) -c -o $@ $<
$(T)/%.o: $(A)/%.S | $(T)
	$(CROSS)gcc -m68000 -c -o $@ $<
$(T):
	mkdir -p $@
.PHONY: prg
