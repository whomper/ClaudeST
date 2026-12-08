# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# src/gcmfast.c against BearSSL's br_aes_big_ctr and br_ghash_ctmul: here
# (its C), as 68030 code under qemu-m68k (its C, then atari/gcm030.S, as
# TLS.OVL has it): make test
CROSS ?= m68k-linux-gnu-
BSSL  := ../../third_party/bearssl
B     := build
SRC   := $(BSSL)/src/symcipher/aes_big_ctr.c $(BSSL)/src/symcipher/aes_big_enc.c \
         $(BSSL)/src/symcipher/aes_common.c $(BSSL)/src/hash/ghash_ctmul.c
CF    := -O2 -Wall -Wextra -I$(BSSL)/inc -I$(BSSL)/src
DEP   := test_gcm.c ../../src/gcmfast.c

$(B)/test_host: $(DEP) | $(B)
	cc $(CF) -o $@ test_gcm.c $(SRC)
$(B)/test_c030: $(DEP) | $(B)
	$(CROSS)gcc -m68030 $(CF) -static -o $@ test_gcm.c $(SRC)
$(B)/test_030: $(DEP) ../../atari/gcm030.S | $(B)
	$(CROSS)gcc -m68030 $(CF) -DTLS_030 -static -o $@ test_gcm.c ../../atari/gcm030.S $(SRC)
$(B):
	mkdir -p $@
test: $(B)/test_host $(B)/test_c030 $(B)/test_030
	./$(B)/test_host
	qemu-m68k ./$(B)/test_c030
	qemu-m68k ./$(B)/test_030
clean:
	rm -rf $(B)
.PHONY: test clean
