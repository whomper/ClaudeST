# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# TLS.OVL's 68030 assembly (atari/mont030.S, tlsovl/mont31_030.S) against
# BearSSL's C, as 68030 code under qemu-m68k: make test
CROSS  ?= m68k-linux-gnu-
CC     := $(CROSS)gcc
GCCINC := $(shell $(CC) -print-file-name=include 2>/dev/null)
C      := ../..
BSSL   := $(C)/third_party/bearssl
# CPU=68060: the same against TLS.OVL's 68060 build (tls060.ovl: the loops'
# 16-bit products), under qemu -cpu m68060
CPU    ?= 68030
ifeq ($(CPU),68060)
B      := build-060
LIB    := build-060
else
B      := build
LIB    := build
endif
CF     := -m$(CPU) -O2 -fomit-frame-pointer -ffreestanding -fno-builtin -fno-pic -fno-pie \
          -fno-tree-loop-distribute-patterns -nostdinc -isystem $(GCCINC) -I$(C)/atari/include \
          -I$(BSSL)/inc -I$(BSSL)/src -I$(C)/src -Wno-stringop-overflow
OBJS   := $(B)/test_030.o $(B)/rsa030.o $(B)/mont030.o $(B)/i31_montmul_030.o $(B)/mont31_030.o \
          $(B)/i31_montmul_c.o

$(B)/test_030: $(OBJS) $(C)/tlsovl/$(LIB)/libbearssl.a
	$(CC) -m$(CPU) -nostdlib -static -no-pie -Wl,-z,noexecstack -o $@ $(OBJS) $(C)/tlsovl/$(LIB)/libbearssl.a $(if $(filter 68060,$(CPU)),$(C)/tlsovl/build-060/ll64.o,-lgcc)
$(C)/tlsovl/$(LIB)/libbearssl.a:
	$(MAKE) -C $(C)/tlsovl CPU=$(CPU) $(LIB)/libbearssl.a
$(B)/test_030.o: test_030.c | $(B)
	$(CC) $(CF) -Wall -c -o $@ $<
$(B)/rsa030.o: $(C)/src/rsa030.c $(C)/src/rsa030.h | $(B)
	$(CC) $(CF) -Wall -c -o $@ $<
$(B)/i31_montmul_030.o: $(C)/tlsovl/i31_montmul_030.c | $(B)
	$(CC) $(CF) -w -c -o $@ $<
$(B)/i31_montmul_c.o: $(BSSL)/src/int/i31_montmul.c | $(B)
	$(CC) $(CF) -w -Dbr_i31_montymul=br_i31_montymul_c -c -o $@ $<
$(B)/mont030.o: $(C)/atari/mont030.S | $(B)
	$(CC) -m$(CPU) -c -o $@ $<
$(B)/mont31_030.o: $(C)/tlsovl/mont31_030.S | $(B)
	$(CC) -m$(CPU) -c -o $@ $<
$(B):
	mkdir -p $@
test: $(B)/test_030
	qemu-m68k -cpu m$(CPU) ./$(B)/test_030 2>/dev/null || qemu-m68k ./$(B)/test_030
clean:
	rm -rf $(B)
.PHONY: test clean
