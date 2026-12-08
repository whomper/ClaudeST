# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# VDEC.OVL (vdecovl/): vdec.c on the host under AddressSanitizer and UBSan
# against the ffmpeg program's own decoding, and the two overlays under
# qemu-m68k against the host's, picture for picture: make test (run.py;
# needs ffmpeg with libx264 for the clips it makes in build/, qemu-m68k)
CROSS  ?= m68k-linux-gnu-
CC     := $(CROSS)gcc
GCCINC := $(shell $(CC) -print-file-name=include 2>/dev/null)
C      := ../..
FF     := $(C)/third_party/ffmpeg
OVL    := $(C)/vdecovl
B      := build
include $(OVL)/ffsrc.mk

# the host's: FFmpeg's files as the overlay has them, with the host's configure
HOSTFL := -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer
# (FFmpeg's own build's, its ffbuild/config.mak)
FFDEF  := -D_ISOC11_SOURCE -D_FILE_OFFSET_BITS=64 -D_LARGEFILE_SOURCE -D_POSIX_C_SOURCE=200112 -D_XOPEN_SOURCE=600
HOSTFF := $(addprefix $(B)/host/ff/,$(FF_SRC:.c=.o))
$(B)/host/ff/%.o: $(FF)/%.c
	@mkdir -p $(@D)
	cc $(HOSTFL) -I$(OVL)/ffconfig/host -I$(FF) -DHAVE_AV_CONFIG_H $(FFDEF) -std=c17 -w -c $< -o $@
$(B)/host/vdec.o: $(OVL)/vdec.c $(C)/src/vdec.h
	@mkdir -p $(@D)
	cc $(HOSTFL) -I$(OVL)/ffconfig/host -I$(FF) -I$(C)/src -DHAVE_AV_CONFIG_H -Wall -Wextra -Wno-unused-parameter -c $< -o $@
$(B)/test_host: test_host.c $(B)/host/vdec.o $(HOSTFF)
	cc $(HOSTFL) -I$(FF) -I$(OVL)/ffconfig/host -I$(C)/src -Wall -Wextra -o $@ test_host.c $(B)/host/vdec.o $(HOSTFF) -lm

# the overlays, and test_ovl for each processor (tests/coldfire's rt.S, common's libc.c)
$(OVL)/build/vdec.ovl:
	$(MAKE) -C $(OVL)
# (vdec.ovl's harness built for the 68060, and run on a 68060 and a 68040)
NAMES     := 060 fb
FLAGS_060 := -m68060
FLAGS_fb  := -mcpu=5475
define one
$(B)/$(1)/test_ovl: test_ovl.c $(C)/src/ovl.c $(C)/atari/libc.c $(OVL)/build/vdec.ovl $(C)/tests/coldfire/rt.S
	@mkdir -p $(B)/$(1)
	$(CC) $(FLAGS_$(1)) $$(FREE) -Wall -c test_ovl.c -o $(B)/$(1)/test_ovl.o
	$(CC) $(FLAGS_$(1)) $$(FREE) -Wall -c $(C)/src/ovl.c -o $(B)/$(1)/ovl.o
	$(CC) $(FLAGS_$(1)) $$(FREE) -DLIBC_NO_HEAP -c $(C)/atari/libc.c -o $(B)/$(1)/libc.o
	$(CC) $(FLAGS_$(1)) $$(FREE) -c $(OVL)/build/vdec_imports.c -o $(B)/$(1)/imports.o
	$(CC) $(FLAGS_$(1)) -c $(C)/tests/coldfire/rt.S -o $(B)/$(1)/rt.o
	$(CC) $(FLAGS_$(1)) -nostdlib -static -no-pie -Wl,-N -Wl,--no-warn-rwx-segments -Wl,-z,noexecstack -o $$@ \
	  $(B)/$(1)/test_ovl.o $(B)/$(1)/ovl.o $(B)/$(1)/libc.o $(B)/$(1)/imports.o $(B)/$(1)/rt.o
endef
FREE := -O2 -fomit-frame-pointer -ffreestanding -fno-builtin -fno-pic -fno-pie -nostdinc -isystem $(GCCINC) \
        -I$(C)/atari/include -I$(C)/atari -I$(C)/src -I$(C)/tests/sbuf/stub
$(foreach n,$(NAMES),$(eval $(call one,$(n))))

all: $(B)/test_host $(addsuffix /test_ovl,$(addprefix $(B)/,$(NAMES)))

test: all
	python3 run.py $(B)

clean:
	rm -rf $(B)

.PHONY: all test clean
