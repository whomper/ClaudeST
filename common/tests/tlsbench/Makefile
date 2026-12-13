# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# TLSBENCH.PRG: a TLS record's ChaCha20, Poly1305, AES-CTR and GHASH on the
# CPU, BearSSL built as TLS.OVL builds it, and AES-GCM as TLS.OVL 1.22
# does it (src/gcmfast.c, atari/gcm030.S), and EChat's AES-256-IGE, C and
# 68030 assembly (src/tlscrypto.c, atari/ige030.S), and tlsc_random against
# tlsc_random_fast for 64 bytes a call (tlsbench.c):
#   make; python3 run.py WORK MACHINE
CROSS   ?= m68k-linux-gnu-
CC      := $(CROSS)gcc
GCCINC  := $(shell $(CC) -print-file-name=include 2>/dev/null)
A       := ../../atari
S       := ../../src
BSSL    := ../../third_party/bearssl
CFLAGS  := -m68030 -O2 -fomit-frame-pointer -ffreestanding -fno-builtin -fno-pic -fno-pie \
           -fno-tree-loop-distribute-patterns -fno-asynchronous-unwind-tables \
           -Wall -Wno-pointer-sign -nostdinc -isystem $(GCCINC) -Istub -I$(A)/include -I$(A) -I$(S) -I$(BSSL)/inc
LDFLAGS := -m68030 -nostdlib -static -no-pie -Wl,--emit-relocs -Wl,-T,$(A)/link.ld \
           -Wl,--build-id=none -Wl,-z,noexecstack -Wl,--no-warn-rwx-segments
B       := build
RT      := $(B)/crt0.o $(B)/tos.o $(B)/libc.o $(B)/nf.o

all: $(B)/TLSBENCH.PRG
$(B)/TLSBENCH.PRG: $(B)/tlsbench.elf ../../tools/elf2tos.py
	python3 ../../tools/elf2tos.py $< $@
DSPO    := $(B)/polydsp.o $(B)/dsppoly.o $(B)/gcm030.o $(B)/tlscrypto.o $(B)/ige030.o \
           ../../tlsovl/build/i31_montmul_030.o ../../tlsovl/build/mont31_030.o
$(B)/tlsbench.elf: $(RT) $(B)/tlsbench.o $(DSPO) ../../tlsovl/build/libbearssl.a
	$(CC) $(LDFLAGS) -o $@ $(RT) $(B)/tlsbench.o $(DSPO) ../../tlsovl/build/libbearssl.a -lgcc
../../tlsovl/build/libbearssl.a ../../tlsovl/build/i31_montmul_030.o ../../tlsovl/build/mont31_030.o: FORCE
	$(MAKE) -C ../../tlsovl build/$(notdir $@)
FORCE:
# GCMFLAG=-DGCM_C_ONLY times gcmfast.c's C in place of atari/gcm030.S
$(B)/tlsbench.o: tlsbench.c $(S)/chapol.c $(S)/gcmfast.c | $(B)
	$(CC) $(CFLAGS) -DTLS_030 $(GCMFLAG) -c -o $@ $<
$(B)/gcm030.o: $(A)/gcm030.S | $(B)
	$(CC) -m68030 -c -o $@ $<
$(B)/ige030.o: $(A)/ige030.S | $(B)
	$(CC) -m68030 -c -o $@ $<
$(B)/tlscrypto.o: $(S)/tlscrypto.c $(S)/tlscrypto.h | $(B)
	$(CC) $(CFLAGS) -DTLSC_IGE030 -c -o $@ $<
$(B)/%.o: $(A)/%.c stub/plat.h | $(B)
	$(CC) $(CFLAGS) -c -o $@ $<
$(B)/polydsp.o: $(S)/polydsp.c $(S)/polydsp.h | $(B)
	$(CC) $(CFLAGS) -c -o $@ $<
$(B)/crt0.o: $(A)/crt0.S | $(B)
	$(CC) -m68030 -DSTACK_SIZE=16384 -c -o $@ $<
$(B)/nf.o: $(A)/nf.S | $(B)
	$(CC) -m68030 -c -o $@ $<
$(B):
	mkdir -p $@
clean:
	rm -rf $(B)
.PHONY: all clean FORCE
