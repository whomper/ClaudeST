# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# VDEC.OVL (README.md): FFmpeg's MOV demuxer, H.264 and AAC decoders
# (third_party/ffmpeg) in an overlay, built freestanding with
# third_party/libm; what it takes of the program (24 of common libc's calls)
# placed by tools/mkovl.py's list (tag VDCI). Two, as the program's two
# packages (decided 8 Dec 2026), each shipped as VDEC.OVL:
#   make          build/vdec.ovl (-m68040 -mtune=68060: a 68060, the CT63, and
#                 the V4SA's 68080; the standard package's), build/vdecfb.ovl
#                 (the FireBee's ColdFire; its package's), build/vdec_imports.c
#                 (the program's list)
#   make check    each overlay's SHA-256 is SUMS': the same bytes from the same commit
#   make sums     SUMS written again, after a change meant to change them
CROSS   ?= m68k-linux-gnu-
CC      := $(CROSS)gcc
GCCINC  := $(shell $(CC) -print-file-name=include 2>/dev/null)
C       := ..
FF      := $(C)/third_party/ffmpeg
LIBM    := $(C)/third_party/libm
B       := build
VERSION := $(shell cat VERSION)

include ffsrc.mk
# musl's maths, but its sqrt: vdec_libc.c's is the FPU's own instruction
LIBM_SRC := $(filter-out %/sqrt.c %/sqrt_data.c,$(wildcard $(LIBM)/src/*.c))

BASE  = -O2 -fomit-frame-pointer -ffreestanding -fno-builtin -fno-pic -fno-pie -fno-common \
        -ffunction-sections -fdata-sections -fno-asynchronous-unwind-tables \
        -fno-tree-loop-distribute-patterns -nostdinc -isystem $(GCCINC)
FFINC = -Iinclude -I$(LIBM)/include -I$(C)/atari/include -Iffconfig/m68k -I$(FF) -include vdec_libc.h \
        -DHAVE_AV_CONFIG_H -std=c17 -Werror=implicit-function-declaration -Werror=int-conversion \
        -Werror=incompatible-pointer-types -Werror=return-type
# (FFmpeg's own files: its warnings left as they are, but never -w, which
# silences even the errors above: a function called undeclared is an int
# one, and sqrtf's answer was read from d0)
FFWARN = -Wno-attributes -Wno-deprecated-declarations -Wno-switch-unreachable
LDOVL = -nostdlib -static -no-pie -Wl,--emit-relocs -Wl,-T,ovl.ld -Wl,-e,vdecovl -Wl,--gc-sections \
        -Wl,--build-id=none -Wl,-z,noexecstack -Wl,--no-warn-rwx-segments -Wl,--unresolved-symbols=ignore-all

# (-m68040 -mtune=68060: the -m68060 build's code byte for byte, and no
# 64-bit multiply or divide, which a 68060 traps; no060.py checks)
CPUS    := 040 fb
CPU_040 := -m68040 -mtune=68060
CPU_fb  := -mcpu=5475
HDRS    := $(wildcard include/*.h include/sys/*.h) $(C)/src/vdec.h $(C)/src/vdecovl.h ffsrc.mk

all: $(B)/vdec.ovl

# one processor's objects and ELF ($(1): 040 or fb)
define cpu
$(1)_FF   := $(addprefix $(B)/$(1)/ff/,$(FF_SRC:.c=.o))
$(1)_LIBM := $(addprefix $(B)/$(1)/libm/,$(notdir $(LIBM_SRC:.c=.o)))
$(1)_OWN  := $(B)/$(1)/head.o $(B)/$(1)/vdec.o $(B)/$(1)/vdec_libc.o $(B)/$(1)/ll64.o
$(B)/$(1)/ff/%.o: $(FF)/%.c $(HDRS)
	@mkdir -p $$(@D)
	$(CC) $$(CPU_$(1)) $$(BASE) $$(FFINC) $$(FFWARN) -c $$< -o $$@
$(B)/$(1)/libm/%.o: $(LIBM)/src/%.c
	@mkdir -p $$(@D)
	$(CC) $$(CPU_$(1)) $$(BASE) -I$(LIBM)/include -I$(C)/atari/include -include features.h -I$(LIBM)/src -w -c $$< -o $$@
$(B)/$(1)/head.o: head.c VERSION $(HDRS)
	@mkdir -p $$(@D)
	$(CC) $$(CPU_$(1)) $$(BASE) $$(FFINC) -I$(C)/src -DVDECOVL_VERSION=\"$(VERSION)\" -Wall -Wextra -c $$< -o $$@
$(B)/$(1)/vdec.o: vdec.c $(HDRS)
	@mkdir -p $$(@D)
	$(CC) $$(CPU_$(1)) $$(BASE) $$(FFINC) -I$(C)/src -Wall -Wextra -Wno-unused-parameter -c $$< -o $$@
$(B)/$(1)/vdec_libc.o: vdec_libc.c
	@mkdir -p $$(@D)
	$(CC) $$(CPU_$(1)) $$(BASE) -fno-math-errno -Iinclude -I$(C)/atari/include -Wall -Wextra -c $$< -o $$@
$(B)/$(1)/ll64.o: $(C)/atari/ll64.c
	@mkdir -p $$(@D)
	$(CC) $$(CPU_$(1)) $$(BASE) -Wall -c $$< -o $$@
$(B)/$(1)/vdec.elf: $$($(1)_OWN) $$($(1)_FF) $$($(1)_LIBM) ovl.ld
	$(CC) $$(CPU_$(1)) $$(LDOVL) -Wl,-Map,$$@.map -o $$@ $$($(1)_OWN) $$($(1)_FF) $$($(1)_LIBM)
endef
$(foreach c,$(CPUS),$(eval $(call cpu,$(c))))

# nothing in the standard one's code that a 68060 traps (no060.py: each
# object's code, before the link puts read-only data among it)
$(B)/040/no060: $(040_OWN) $(040_FF) $(040_LIBM) no060.py
	python3 no060.py $(040_OWN) $(040_FF) $(040_LIBM)
	touch $@

# (one list of imports for the two: mkovl.py's from both)
$(B)/vdec.ovl $(B)/vdecfb.ovl $(B)/vdec_imports.c &: $(B)/040/vdec.elf $(B)/040/no060 $(B)/fb/vdec.elf \
  $(C)/tools/mkovl.py $(C)/tools/elf2tos.py
	python3 $(C)/tools/mkovl.py --tag VDCI --list vdec_imports --program "the program" \
	  $(B)/040/vdec.elf $(B)/vdec.ovl $(B)/fb/vdec.elf $(B)/vdecfb.ovl $(B)/vdec_imports.c

check: $(B)/vdec.ovl
	cd $(B) && sha256sum -c ../SUMS

sums: $(B)/vdec.ovl
	cd $(B) && sha256sum vdec.ovl vdecfb.ovl > ../SUMS

clean:
	rm -rf $(B)

.PHONY: all check sums clean
