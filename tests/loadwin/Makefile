# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# ui/loadwin.c, a player's Performance window, on the build machine against a stand-in AES, VDI and app
# drawing that record what it draws, with AddressSanitizer and UndefinedBehaviorSanitizer: make test.
# Its pixels on the Atari: make prg, then python3 run.py WORK (LWTEST.PRG, a stand-in app with EPlay's rows
# and figures, against EPlay's own window's shots in ref/, pixel for pixel)
CFLAGS := -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=all \
          -Istub -I../../ui -I../../atari -I../../src
build/test_loadwin: test_loadwin.c ../../ui/loadwin.c ../../ui/loadwin.h | build
	cc $(CFLAGS) -o $@ test_loadwin.c ../../ui/loadwin.c
build:
	mkdir -p $@
test: build/test_loadwin
	./build/test_loadwin
clean:
	rm -rf build
.PHONY: test clean

# ---- LWTEST.PRG, the window on its own on the Atari (lwtest.c; run.py) ----
CROSS   ?= m68k-linux-gnu-
GCCINC  := $(shell $(CROSS)gcc -print-file-name=include 2>/dev/null)
A       := ../../atari
U       := ../../ui
TCFLAGS := -m68000 -Os -fomit-frame-pointer -ffreestanding -fno-builtin -fno-pic -fno-pie \
           -fno-tree-loop-distribute-patterns -fno-store-merging -fdisable-tree-bswap -fno-asynchronous-unwind-tables \
           -Wall -nostdinc -isystem $(GCCINC) -I$(A)/include -I$(A) -I../langs/stub -I$(U) -I../../src
STRICT  := -Wextra -Wno-unused-parameter -Werror
TLDFLAGS := -m68000 -nostdlib -static -no-pie -Wl,--emit-relocs -Wl,-T,$(A)/link.ld \
            -Wl,--build-id=none -Wl,-z,noexecstack -Wl,--no-warn-rwx-segments
L       := build/lib
LIB     := loadwin click alert dialog crash_none text bidi gem libc tos
LOBJS   := $(L)/crt0.o $(L)/nf.o $(L)/draw.o $(addprefix $(L)/,$(addsuffix .o,$(LIB)))
prg: build/LWTEST.PRG
build/LWTEST.PRG: build/lwtest.elf ../../tools/elf2tos.py
	python3 ../../tools/elf2tos.py $< $@
build/lwtest.elf: $(L)/lwtest.o $(LOBJS)
	$(CROSS)gcc $(TLDFLAGS) -o $@ $^ -lgcc
$(L)/lwtest.o: lwtest.c $(U)/loadwin.h
	mkdir -p $(L)
	$(CROSS)gcc $(TCFLAGS) $(STRICT) -c -o $@ $<
$(L)/loadwin.o: $(U)/loadwin.c $(U)/loadwin.h
	mkdir -p $(L)
	$(CROSS)gcc $(TCFLAGS) $(STRICT) -c -o $@ $<
$(L)/draw.o: ../langs/stub/draw.c ../langs/stub/ui.h
	mkdir -p $(L)
	$(CROSS)gcc $(TCFLAGS) -c -o $@ $<
$(L)/%.o: ../../src/%.c
	mkdir -p $(L)
	$(CROSS)gcc $(TCFLAGS) -c -o $@ $<
$(L)/%.o: $(U)/%.c
	mkdir -p $(L)
	$(CROSS)gcc $(TCFLAGS) -c -o $@ $<
$(L)/%.o: $(A)/%.c
	mkdir -p $(L)
	$(CROSS)gcc $(TCFLAGS) -c -o $@ $<
$(L)/%.o: $(A)/%.S
	mkdir -p $(L)
	$(CROSS)gcc -m68000 -c -o $@ $<
.PHONY: prg
