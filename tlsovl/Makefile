# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# TLS.OVL: the family's Direct connection (src/tlsovl.h), 68030 code.
# TLS.OVL here is the committed one, the same bytes in every app: each
# takes it with common/ (as certs/CACERT.PEM) and its release carries it.
#   make          build/TLS.OVL from the sources
#   make check    build/TLS.OVL is TLS.OVL byte for byte (the build is
#                 reproducible: the sources say what the committed file is)
#   make release  after raising VERSION: build/TLS.OVL becomes TLS.OVL
#   make test     the loader on the build machine (tests/tlsovl)
CROSS   ?= m68k-linux-gnu-
CC      := $(CROSS)gcc
GCCINC  := $(shell $(CC) -print-file-name=include 2>/dev/null)
C       := ..
# CPU=5475: TLS.OVL for the ColdFire (the FireBee) in build-5475/, committed
# as tlsfb.ovl (every app with TLS ships it: tls_ovl.c loads it on a FireBee): ColdFire
# code throughout, no DSP (a FireBee has none: BearSSL's curves, rsa030 and
# the i31 loop in ColdFire assembly), and ll64.c for the 64-bit arithmetic
# the 68020 libgcc would give
# CPU=68060: TLS.OVL for a 68060 (CT60, CT63) in build-060/, committed as
# tls060.ovl: the 68030 build's, the DSP's code too, but with no instruction
# a 68060 traps (its 64-bit mulu.l: 582 places in the 68030 build, each a
# trap into the 060 support package on a real CT6x, an exception where there
# is none): -m68060 code, the montgomery loops' 16-bit products (the
# ColdFire's) and ll64.c. tls_ovl.c loads it on _CPU 60 without _CF_ where
# it is beside the program, else tls.ovl (8 Dec 2026)
CPU     ?= 68030
ifeq ($(CPU),68060)
B       := build-060
OUT     := tls060.ovl
MCPU    := -m68060
LIBGCC  := $(B)/ll64.o
DSPSRC  := $(C)/src/ecdsp.c $(C)/src/dspmodexp.c $(C)/ui/dsp.c $(C)/ui/dsp_ec.c $(C)/atari/dsprsa.c $(C)/atari/dspec.c \
           $(C)/src/polydsp.c $(C)/atari/dsppoly.c
GCMOBJ  := $(B)/gcm030.o $(B)/ige030.o
else ifeq ($(CPU),5475)
B       := build-5475
OUT     := tlsfb.ovl
MCPU    := -mcpu=5475
LIBGCC  := $(B)/ll64.o
DSPSRC  :=
GCMOBJ  :=
else
B       := build
OUT     := tls.ovl
MCPU    := -m68030
LIBGCC  := -lgcc
DSPSRC  := $(C)/src/ecdsp.c $(C)/src/dspmodexp.c $(C)/ui/dsp.c $(C)/ui/dsp_ec.c $(C)/atari/dsprsa.c $(C)/atari/dspec.c \
           $(C)/src/polydsp.c $(C)/atari/dsppoly.c
# AES-GCM's AES rounds in 68030 assembly (src/gcmfast.c's; the ColdFire
# build takes gcmfast.c's C); AES-256-IGE's too (src/tlscrypto.c's, the
# 68060 build's as well)
GCMOBJ  := $(B)/gcm030.o $(B)/ige030.o
endif
VERSION := $(shell cat VERSION)

BSSL    := $(C)/third_party/bearssl
# BearSSL's br_i31_montymul is i31_montmul_030.c here, its loop in 68030
# assembly (mont31_030.S): RSA's i31 code, the prime curves and ECDSA
BSSLSRC := $(filter-out $(BSSL)/src/int/i31_montmul.c,$(wildcard $(BSSL)/src/*/*.c))
BSSLDEF := -DBR_USE_URANDOM=0 -DBR_USE_GETENTROPY=0 -DBR_USE_UNIX_TIME=0 \
           -DBR_USE_WIN32_TIME=0 -DBR_USE_WIN32_RAND=0 -DBR_RDRAND=0
# BearSSL as the programs built it for Falcon mode
BSSLCF  := $(MCPU) -O2 -fomit-frame-pointer -ffreestanding -fno-builtin -fno-pic -fno-pie \
           -fno-tree-loop-distribute-patterns -fno-asynchronous-unwind-tables -w \
           -nostdinc -isystem $(GCCINC) -I$(C)/atari/include -I$(BSSL)/inc -I$(BSSL)/src $(BSSLDEF)
# the rest small, as the programs' own code is
CFLAGS  := $(MCPU) -Os -fomit-frame-pointer -ffreestanding -fno-builtin -fno-pic -fno-pie \
           -fno-tree-loop-distribute-patterns -fno-asynchronous-unwind-tables -Wall -Wno-pointer-sign \
           -nostdinc -isystem $(GCCINC) -I$(C)/atari/include -Isrc -I$(C)/src -I$(C)/atari -I$(C)/ui \
           -I$(BSSL)/inc -DTLSOVL_BUILD -DTLS_030 -DLIBC_NO_HEAP -DTLSOVL_VERSION=\"$(VERSION)\"
# a build that writes where its time goes into the program's log (src/trail.h):
#   make B=build-trail TRAILFLAG=-DTLS_TRAIL
CFLAGS  += $(TRAILFLAG)
LDFLAGS := $(MCPU) -nostdlib -static -no-pie -Wl,--emit-relocs -Wl,-T,ovl.ld \
           -Wl,--build-id=none -Wl,-z,noexecstack -Wl,--no-warn-rwx-segments

SRC     := head.c $(C)/src/tls.c $(C)/src/tlscrypto.c $(C)/src/util.c $(DSPSRC) $(C)/atari/libc.c $(C)/src/rsa030.c
OBJS    := $(addprefix $(B)/,$(notdir $(SRC:.c=.o))) $(B)/mont030.o $(B)/i31_montmul_030.o $(B)/mont31_030.o $(GCMOBJ)
BSSLOBJ := $(patsubst $(BSSL)/src/%.c,$(B)/bssl/%.o,$(BSSLSRC))
HDRS    := $(wildcard src/*.h $(C)/src/*.h $(C)/atari/*.h $(C)/atari/include/*.h $(C)/dsp/*.h)

all: $(B)/tls.ovl

$(B)/tls.ovl: $(B)/tlsovl.elf $(C)/tools/elf2tos.py
	python3 $(C)/tools/elf2tos.py $< $@

$(B)/tlsovl.elf: $(OBJS) $(B)/libbearssl.a ovl.ld $(filter %.o,$(LIBGCC))
	$(CC) $(LDFLAGS) -o $@ $(OBJS) $(B)/libbearssl.a $(LIBGCC)

$(B)/libbearssl.a: $(BSSLOBJ)
	rm -f $@
	$(CROSS)ar rcs $@ $^

$(B)/bssl/%.o: $(BSSL)/src/%.c
	@mkdir -p $(dir $@)
	@$(CC) $(BSSLCF) -c -o $@ $<

$(B)/i31_montmul_030.o: i31_montmul_030.c | $(B)
	$(CC) $(BSSLCF) -Wall -c -o $@ $<
$(B)/mont31_030.o: mont31_030.S | $(B)
	$(CC) $(MCPU) -c -o $@ $<
$(B)/gcm030.o: $(C)/atari/gcm030.S | $(B)
	$(CC) $(MCPU) -c -o $@ $<
$(B)/ige030.o: $(C)/atari/ige030.S | $(B)
	$(CC) $(MCPU) -c -o $@ $<
$(B)/mont030.o: $(C)/atari/mont030.S | $(B)
	$(CC) $(MCPU) -c -o $@ $<
$(B)/ll64.o: $(C)/atari/ll64.c | $(B)
	$(CC) $(BSSLCF) -c -o $@ $<
$(B)/head.o: head.c $(HDRS) VERSION | $(B)
	$(CC) $(CFLAGS) -c -o $@ $<
$(B)/%.o: $(C)/src/%.c $(HDRS) | $(B)
	$(CC) $(CFLAGS) -c -o $@ $<
$(B)/%.o: $(C)/ui/%.c $(HDRS) | $(B)
	$(CC) $(CFLAGS) -c -o $@ $<
$(B)/%.o: $(C)/atari/%.c $(HDRS) | $(B)
	$(CC) $(CFLAGS) -c -o $@ $<

$(B):
	mkdir -p $@

check: $(B)/tls.ovl
	@cmp $(B)/tls.ovl $(OUT) && echo "$(OUT) $(VERSION): the committed file is its sources' build"

release: $(B)/tls.ovl
	@if cmp -s $(B)/tls.ovl $(OUT); then echo "TLS.OVL unchanged"; else \
	  if [ -f $(OUT) ] && [ "$$(dd if=$(OUT) bs=1 skip=36 count=7 2>/dev/null | tr -d '\0')" = "$(VERSION)" ]; then \
	    echo "raise VERSION first: TLS.OVL $(VERSION) is out already"; exit 1; fi; \
	  cp $(B)/tls.ovl $(OUT); echo "TLS.OVL $(VERSION) made: commit it with VERSION"; fi

test:
	$(MAKE) -C $(C)/tests/tlsovl test

clean:
	rm -rf $(B)

.PHONY: all check release test clean
