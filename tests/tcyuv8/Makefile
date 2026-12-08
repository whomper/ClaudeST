# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# ui/tcyuv8.c: YUV 4:2:0 made the family's 64 picture pens, against BT.601
# (ASan and UBSan), and the file built for the 68000 and the ColdFire with
# no warning: make test
CFLAGS := -O1 -g -std=gnu99 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -I../../ui
CROSS  ?= m68k-linux-gnu-
GCCINC := $(shell $(CROSS)gcc -print-file-name=include 2>/dev/null)
M68K   := -O2 -ffreestanding -fno-builtin -nostdinc -isystem $(GCCINC) -I../../atari/include -I../../ui -Wall -Wextra -Werror
B      := build
SRC    := test_tcyuv8.c ../../ui/tcyuv8.c ../../ui/tcyuv.c ../../ui/tcpix.c

$(B)/test_tcyuv8: $(SRC) ../../ui/tcyuv8.h ../../ui/tcyuv.h
	@mkdir -p $(B)
	cc $(CFLAGS) -o $@ $(SRC)
$(B)/m68k: ../../ui/tcyuv8.c ../../ui/tcyuv8.h
	@mkdir -p $(B)
	$(CROSS)gcc -m68000 $(M68K) -c ../../ui/tcyuv8.c -o $(B)/tcyuv8_68000.o
	$(CROSS)gcc -mcpu=5475 $(M68K) -c ../../ui/tcyuv8.c -o $(B)/tcyuv8cf.o
	touch $@
test: $(B)/test_tcyuv8 $(B)/m68k
	./$(B)/test_tcyuv8
