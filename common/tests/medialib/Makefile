# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# The media library (src/medialib.c), its Jellyfin adapter and its JSON
# reader: here under AddressSanitizer, and as 68000 code under qemu-m68k:
# make test
CROSS ?= m68k-linux-gnu-
B     := build
SRC   := test_medialib.c ../../src/medialib.c ../../src/libjf.c ../../src/json.c ../../src/charset.c ../../src/bidi.c
HDR   := ../../src/medialib.h ../../src/libjf.h ../../src/json.h ../../src/charset.h
CF    := -O2 -Wall -Wextra -I../../src

$(B)/test_host: $(SRC) $(HDR) | $(B)
	cc $(CF) -fsanitize=address,undefined -o $@ $(SRC)
$(B)/test_000: $(SRC) $(HDR) | $(B)
	$(CROSS)gcc -m68000 $(CF) -static -o $@ $(SRC)
$(B):
	mkdir -p $@
test: $(B)/test_host $(B)/test_000
	./$(B)/test_host
	qemu-m68k ./$(B)/test_000
clean:
	rm -rf $(B)
.PHONY: test clean
