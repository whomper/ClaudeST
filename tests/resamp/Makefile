# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# src/resamp.c against EPlay's cmp_put as it was, byte for byte, and a sine
# (ASan and UBSan); and the file built for the 68000 and the ColdFire with
# no warning and no call to libgcc's 64-bit division (its 68020 divu.l, which
# a 68000 can't run): make test
CFLAGS := -O1 -g -std=gnu99 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -I../../src
CROSS  ?= m68k-linux-gnu-
GCCINC := $(shell $(CROSS)gcc -print-file-name=include 2>/dev/null)
M68K   := -O2 -ffreestanding -fno-builtin -nostdinc -isystem $(GCCINC) -I../../atari/include -I../../src -Wall -Wextra -Werror
B      := build

$(B)/test_resamp: test_resamp.c ../../src/resamp.c ../../src/resamp.h
	@mkdir -p $(B)
	cc $(CFLAGS) -o $@ test_resamp.c ../../src/resamp.c -lm
$(B)/m68k: ../../src/resamp.c ../../src/resamp.h
	@mkdir -p $(B)
	$(CROSS)gcc -m68000 $(M68K) -c ../../src/resamp.c -o $(B)/resamp68000.o
	$(CROSS)gcc -mcpu=5475 $(M68K) -c ../../src/resamp.c -o $(B)/resampcf.o
	! $(CROSS)nm -u $(B)/resamp68000.o $(B)/resampcf.o | grep -q 'di3'
	touch $@
test: $(B)/test_resamp $(B)/m68k
	./$(B)/test_resamp
