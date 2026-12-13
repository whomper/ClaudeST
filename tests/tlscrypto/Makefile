# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# src/tlscrypto.c's tlsc_aead and tlsc_pbkdf2 against RFC 8439 and Python's
# hashlib, and tlsc_aes_ige against Python's (ige_vec.h, mkige.py) and the C
# path, here and as 68030 code under qemu-m68k (IGE there in TLS.OVL's
# assembly, atari/ige030.S, its calls counted): make test
CROSS ?= m68k-linux-gnu-
BSSL  := ../../third_party/bearssl
B     := build
SRC   := test_tlscrypto.c ../../src/tlscrypto.c $(wildcard $(BSSL)/src/*/*.c)
CF    := -O2 -Wall -I../../src -I$(BSSL)/inc -I$(BSSL)/src

$(B)/test_host: test_tlscrypto.c ige_vec.h ../../src/tlscrypto.c ../../src/tlscrypto.h | $(B)
	cc $(CF) -o $@ $(SRC)
$(B)/test_030: test_tlscrypto.c ige_vec.h ../../src/tlscrypto.c ../../src/tlscrypto.h ../../atari/ige030.S | $(B)
	$(CROSS)gcc -m68030 $(CF) -DTLSC_IGE030 -static -Wl,--wrap=ige030_enc,--wrap=ige030_dec -o $@ $(SRC) \
		../../atari/ige030.S
	$(CROSS)nm $@ | grep -q ' T ige030_enc$$' && $(CROSS)nm $@ | grep -q ' T ige030_dec$$'
$(B):
	mkdir -p $@
test: $(B)/test_host $(B)/test_030
	./$(B)/test_host
	qemu-m68k ./$(B)/test_030
clean:
	rm -rf $(B)
.PHONY: test clean
