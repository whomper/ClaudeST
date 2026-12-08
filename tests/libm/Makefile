# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# third_party/libm (musl's) on the 68030 with its 68881 (EWeb's flags), the
# 68040, the 68060 and the ColdFire under qemu-m68k, against the host's C
# library: make test. common's atari/ll64.c gives the 64-bit multiply and
# divide (musl's sqrt.c's): libgcc's are 68020 code, which the 68060 and the
# ColdFire don't have
CROSS  ?= m68k-linux-gnu-
CC     := $(CROSS)gcc
GCCINC := $(shell $(CC) -print-file-name=include 2>/dev/null)
C      := ../..
L      := $(C)/third_party/libm
B      := build
SRC    := $(wildcard $(L)/src/*.c) $(L)/fpu.c
FREE   := -O2 -ffreestanding -fno-builtin -fno-pic -fno-pie -nostdinc -isystem $(GCCINC) -I$(L)/include -I$(C)/atari/include
NAMES  := 68030 68040 68060 cf
# (EWeb's TOSJS_FPU: the 68881 rounding to doubles while the code runs, its C
# built as for sums in doubles; test_libm.c sets the FPCR as EWeb's js_fpu.h does)
FLAGS_68030 := -m68030 -m68881 -DFPU_DOUBLE -U__FLT_EVAL_METHOD__ -D__FLT_EVAL_METHOD__=0
FLAGS_68040 := -m68040
FLAGS_68060 := -m68060
FLAGS_cf    := -mcpu=5475
QEMU_68030  := m68030
QEMU_68040  := m68040
QEMU_68060  := m68060
QEMU_cf     := cfv4e

all: $(B)/host $(addprefix $(B)/,$(NAMES))

$(B)/host: test_libm.c
	@mkdir -p $(B)
	cc -O1 -DON_HOST -o $@ $< -lm

define one
$(B)/$(1): test_libm.c $(SRC) $(C)/tests/coldfire/rt.S
	@mkdir -p $(B)/o$(1)
	for f in $(SRC); do n=$$$$(basename $$$$f .c); $(CC) $(FLAGS_$(1)) $(FREE) -include features.h -I$(L)/src -w -c $$$$f -o $(B)/o$(1)/$$$$n.o || exit 1; done
	$(CC) $(FLAGS_$(1)) $(FREE) -Wall -c test_libm.c -o $(B)/o$(1)/test_libm.o
	$(CC) $(FLAGS_$(1)) -c $(C)/tests/coldfire/rt.S -o $(B)/o$(1)/rt.o
	$(CC) $(FLAGS_$(1)) $(FREE) -Wall -c $(C)/atari/ll64.c -o $(B)/o$(1)/ll64.o
	$(CC) $(FLAGS_$(1)) -nostdlib -static -no-pie -Wl,-z,noexecstack -o $$@ $(B)/o$(1)/*.o -lgcc
endef
$(foreach n,$(NAMES),$(eval $(call one,$(n))))

test: all
	./$(B)/host > $(B)/host.txt
	for n in $(NAMES); do case $$n in 68030) q=m68030;; 68040) q=m68040;; 68060) q=m68060;; cf) q=cfv4e;; esac; \
	  qemu-m68k -cpu $$q $(B)/$$n > $(B)/$$n.txt || exit 1; done
	python3 compare.py $(B)/host.txt $(addprefix $(B)/,$(addsuffix .txt,$(NAMES)))

clean:
	rm -rf $(B)

.PHONY: all test clean
