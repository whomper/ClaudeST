# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# ui/libgem.c, the media library's window on GEM, on the build machine against a stand-in AES and VDI,
# a scripted network (the plat.h of tests/connslice, common's http.c over it) and a stand-in window
# logic, with AddressSanitizer and UndefinedBehaviorSanitizer: make test
CFLAGS := -O1 -g -Wall -Wextra -Wno-unused-parameter -fsanitize=address,undefined -fno-sanitize-recover=all \
          -Istub -I../connslice/stub -I../../ui -I../../atari -I../../src
SRC    := ../../ui/libgem.c ../../src/http.c ../../src/conn.c ../../src/tls_none.c ../../src/util.c \
          ../../src/inflate.c ../../src/scrfmt.c ../../src/medialib.c ../../src/charset.c
build/test_libgem: test_libgem.c $(SRC) ../../ui/libgem.h ../../ui/libwin.h ../../src/http.h | build
	cc $(CFLAGS) -o $@ test_libgem.c $(SRC)
build:
	mkdir -p $@
test: build/test_libgem
	./build/test_libgem
clean:
	rm -rf build
.PHONY: test clean

# ---- MLTEST.PRG, the window and common's Jellyfin adapter on the Atari (mltest.c; run.py) ----
CROSS   ?= m68k-linux-gnu-
GCCINC  := $(shell $(CROSS)gcc -print-file-name=include 2>/dev/null)
A       := ../../atari
U       := ../../ui
S       := ../../src
TCFLAGS := -m68000 -Os -fomit-frame-pointer -ffreestanding -fno-builtin -fno-pic -fno-pie \
           -fno-tree-loop-distribute-patterns -fno-store-merging -fdisable-tree-bswap -fno-asynchronous-unwind-tables \
           -Wall -Wextra -Wno-unused-parameter -nostdinc -isystem $(GCCINC) -I$(A)/include -I$(A) -Iprg -I../langs/stub \
           -I../langs/stub/src -I$(U) -I$(S) -I../../third_party/tjpgd -I../../third_party/nsgif/include -DPIC_NO_GIF
TLDFLAGS := -m68000 -nostdlib -static -no-pie -Wl,--emit-relocs -Wl,-T,$(A)/link.ld \
            -Wl,--build-id=none -Wl,-z,noexecstack -Wl,--no-warn-rwx-segments
T       := build/atari
# the window's own parts (-Werror), and the rest of what an app links them with
OWN     := libgem libwin medialib libjf json http scrfmt
LIB     := picpens click alert busy av dialog text bidi gem libc tos conn tls_none util charset inflate pic png jpegdc
OBJS    := $(T)/crt0.o $(T)/nf.o $(T)/mltest.o $(T)/draw.o $(T)/plat.o $(T)/net_tos.o $(T)/sting.o $(T)/sting_asm.o \
           $(T)/tjpgd.o $(addprefix $(T)/,$(addsuffix .o,$(OWN) $(LIB)))
prg: $(T)/MLTEST.PRG
$(T)/MLTEST.PRG: $(T)/mltest.elf ../../tools/elf2tos.py
	python3 ../../tools/elf2tos.py $< $@
$(T)/mltest.elf: $(OBJS)
	$(CROSS)gcc $(TLDFLAGS) -o $@ $^ -lgcc
$(T)/mltest.o: mltest.c $(U)/libgem.h $(U)/libwin.h | $(T)
	$(CROSS)gcc $(TCFLAGS) -Werror -c -o $@ $<
$(addprefix $(T)/,$(addsuffix .o,libgem libwin)): $(T)/%.o: $(U)/%.c $(U)/%.h | $(T)
	$(CROSS)gcc $(TCFLAGS) -Werror -c -o $@ $<
$(addprefix $(T)/,$(addsuffix .o,medialib libjf json http scrfmt)): $(T)/%.o: $(S)/%.c $(S)/%.h | $(T)
	$(CROSS)gcc $(TCFLAGS) -Werror -c -o $@ $<
$(T)/draw.o: ../langs/stub/draw.c ../langs/stub/ui.h | $(T)
	$(CROSS)gcc $(TCFLAGS) -c -o $@ $<
$(T)/plat.o: prg/plat.c prg/plat.h | $(T)
	$(CROSS)gcc $(TCFLAGS) -c -o $@ $<
$(T)/tjpgd.o: ../../third_party/tjpgd/tjpgd.c | $(T)
	$(CROSS)gcc $(TCFLAGS) -c -o $@ $<
$(T)/sting_asm.o: $(A)/sting.S | $(T)
	$(CROSS)gcc -m68000 -c -o $@ $<
$(T)/%.o: $(U)/%.c | $(T)
	$(CROSS)gcc $(TCFLAGS) -c -o $@ $<
$(T)/%.o: $(S)/%.c | $(T)
	$(CROSS)gcc $(TCFLAGS) -c -o $@ $<
$(T)/%.o: $(A)/%.c | $(T)
	$(CROSS)gcc $(TCFLAGS) -c -o $@ $<
$(T)/%.o: $(A)/%.S | $(T)
	$(CROSS)gcc -m68000 -c -o $@ $<
$(T):
	mkdir -p $@
.PHONY: prg
