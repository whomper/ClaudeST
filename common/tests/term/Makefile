# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# atari/term.c's walk off the terminate vector (test_term.c, its function
# cut out of term.c: the rest is the 68000's): make test.
# TERMSND.PRG, the handler on a machine: make prg, then python3 run.py
# (a Falcon and an STE under plain TOS, a crash; a Falcon under FreeMiNT,
# a SIGTERM and a bus error: ../xaaes's base, make base there first)
B := build
$(B)/walk.c: ../../atari/term.c | $(B)
	(echo '#define XBRA 0x58425241L'; sed -n -e '/^int term_unhook_at(/,/^}/p' $<) > $@
$(B)/test_term: test_term.c $(B)/walk.c
	cc -O2 -Wall -Wextra -fsanitize=address,undefined -o $@ test_term.c $(B)/walk.c
$(B):
	mkdir -p $@
test: $(B)/test_term
	./$(B)/test_term
clean:
	rm -rf $(B)
.PHONY: test clean

CROSS   ?= m68k-linux-gnu-
GCCINC  := $(shell $(CROSS)gcc -print-file-name=include 2>/dev/null)
A       := ../../atari
TCFLAGS := -m68000 -O2 -fomit-frame-pointer -ffreestanding -fno-builtin -fno-pic -fno-pie \
           -fno-tree-loop-distribute-patterns -fno-store-merging -fdisable-tree-bswap -fno-asynchronous-unwind-tables \
           -ffunction-sections -fdata-sections -Wall -nostdinc -isystem $(GCCINC) -I$(A)/include -I$(A) -I../../src
TLDFLAGS := -m68000 -nostdlib -static -no-pie -Wl,--emit-relocs -Wl,-T,$(A)/link.ld \
            -Wl,--gc-sections -Wl,--build-id=none -Wl,-z,noexecstack -Wl,--no-warn-rwx-segments
T       := $(B)/atari
TWARN   := -Wextra -Wno-unused-parameter -Werror
prg: $(T)/TERMSND.PRG
$(T)/TERMSND.PRG: $(T)/termsnd.elf ../../tools/elf2tos.py
	python3 ../../tools/elf2tos.py $< $@
$(T)/termsnd.elf: $(T)/crt0.o $(T)/termsnd.o $(T)/term.o $(T)/crash.o $(T)/crash_s.o $(T)/snd.o $(T)/sndxb.o \
                  $(T)/feed.o $(T)/feed_s.o $(T)/feedxb.o $(T)/tos.o $(T)/libc.o $(T)/nf.o
	$(CROSS)gcc $(TLDFLAGS) -o $@ $^ -lgcc
$(T)/termsnd.o: termsnd.c $(A)/term.h $(A)/snd.h | $(T)
	$(CROSS)gcc $(TCFLAGS) $(TWARN) -c -o $@ $<
$(T)/term.o: $(A)/term.c $(A)/term.h | $(T)
	$(CROSS)gcc $(TCFLAGS) $(TWARN) -c -o $@ $<
$(T)/sndxb.o: $(A)/sndfb.c $(A)/snd.h | $(T)
	$(CROSS)gcc $(TCFLAGS) $(TWARN) -DSND_XB_IN -c -o $@ $<
$(T)/feedxb.o: $(A)/feedfb.c $(A)/feed.h | $(T)
	$(CROSS)gcc $(TCFLAGS) -DFEED_XB_IN -c -o $@ $<
$(T)/%_s.o: $(A)/%.S | $(T)
	$(CROSS)gcc -m68000 -c -o $@ $<
$(T)/%.o: $(A)/%.c | $(T)
	$(CROSS)gcc $(TCFLAGS) -c -o $@ $<
$(T)/%.o: $(A)/%.S | $(T)
	$(CROSS)gcc -m68000 -c -o $@ $<
$(T):
	mkdir -p $@
.PHONY: prg
