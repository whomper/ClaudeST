# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# PICSLICE (picslice.c): pic.c's JPEG decodes on one of the family's
# machines, the longest stretch between pic_poll's turns and the DSP's
# stops. Each built from this tree's pic.c (..A.PRG) and from another's
# (..B.PRG: BEFORE=path/to/common/src, its pic.c and pic.h):
#   SLA, SLB    68030, libjpeg-turbo (-DPIC_LIBJPEG, EWeb's, with PNG; no
#               GIF), the DSP's JPEGs through atari/dspjpeg.c
#   SL0A, SL0B  68000, TJpgDec and jpegdc (the 68000 programs'), no DSP
#   SLDA, SLDB  68000, TJpgDec and jpegdc with the DSP's baseline JPEGs
#               through atari/dspjpeg.c (-DPIC_TJPGD_DSP: a 68000 program's
#               way on a Falcon, as tests/pic's test_pic_tjdsp; run.py --tjdsp)
#   make BEFORE=...; python3 run.py WORK MACHINE
CROSS   ?= m68k-linux-gnu-
CC      := $(CROSS)gcc
GCCINC  := $(shell $(CC) -print-file-name=include 2>/dev/null)
C       := ../../..
A       := $(C)/atari
S       := $(C)/src
T       := $(C)/third_party
LJ      := $(T)/libjpeg-turbo
BEFORE  ?= $(S)
BASE    := -Os -fomit-frame-pointer -ffreestanding -fno-builtin -fno-pic -fno-pie \
           -fno-tree-loop-distribute-patterns -fno-store-merging -fdisable-tree-bswap -fno-asynchronous-unwind-tables \
           -ffunction-sections -fdata-sections -Wall -nostdinc -isystem $(GCCINC) -Istub -I$(A)/include -I$(A) \
           -I$(T)/nsgif/include -I$(T)/tjpgd
F030    := -m68030 -msoft-float $(BASE) -DPIC_NO_GIF -DPIC_LIBJPEG -DNO_GETENV -DNO_PUTENV -DAERA_NO_FLOAT -I$(LJ)/src -I$(LJ)/config -DPSL_DSP
F000    := -m68000 $(BASE) -DPIC_NO_PNG -DPIC_NO_GIF
FTJD    := -m68000 $(BASE) -DPIC_NO_PNG -DPIC_NO_GIF -DPIC_TJPGD_DSP -DPSL_DSP
LDFLAGS := -nostdlib -static -no-pie -Wl,--emit-relocs -Wl,-T,$(A)/link.ld -Wl,--gc-sections \
           -Wl,--build-id=none -Wl,-z,noexecstack -Wl,--no-warn-rwx-segments
B       := build
LJ_C    := jaricom jcomapi jdapimin jdapistd jdarith jdcoefct jdcolor jddctmgr jdhuff jdinput jdmainct jdmarker \
           jdmaster jdmerge jdphuff jdpostct jdsample jdtrans jidctfst jidctint jidctred jmemmgr jmemnobs \
           jquant1 jquant2 jutils
LJ_O    := $(addprefix $(B)/lj/,$(addsuffix .o,$(LJ_C)))
RT030   := $(B)/030/crt0.o $(B)/030/tos.o $(B)/030/libc.o $(B)/030/nf.o $(B)/030/util.o $(B)/030/dspjpeg.o \
           $(B)/030/pic_lj8.o $(B)/030/png.o $(B)/030/inflate.o
RT000   := $(B)/000/crt0.o $(B)/000/tos.o $(B)/000/libc.o $(B)/000/nf.o $(B)/000/util.o $(B)/000/jpegdc.o \
           $(B)/000/tjpgd.o
RTTJD   := $(B)/tjd/crt0.o $(B)/tjd/tos.o $(B)/tjd/libc.o $(B)/tjd/nf.o $(B)/tjd/util.o $(B)/tjd/jpegdc.o \
           $(B)/tjd/tjpgd.o $(B)/tjd/dspjpeg.o

all: $(B)/SLA.PRG $(B)/SLB.PRG $(B)/SL0A.PRG $(B)/SL0B.PRG $(B)/SLDA.PRG $(B)/SLDB.PRG
$(B)/%.PRG: $(B)/%.elf $(C)/tools/elf2tos.py
	python3 $(C)/tools/elf2tos.py $< $@
$(B)/SLA.elf: $(RT030) $(B)/030/sla.o $(B)/030/pic_a.o $(LJ_O)
	$(CC) -m68030 -msoft-float $(LDFLAGS) -o $@ $^ -lgcc
$(B)/SLB.elf: $(RT030) $(B)/030/slb.o $(B)/030/pic_b.o $(LJ_O)
	$(CC) -m68030 -msoft-float $(LDFLAGS) -o $@ $^ -lgcc
$(B)/SL0A.elf: $(RT000) $(B)/000/sla.o $(B)/000/pic_a.o
	$(CC) -m68000 $(LDFLAGS) -o $@ $^ -lgcc
$(B)/SL0B.elf: $(RT000) $(B)/000/slb.o $(B)/000/pic_b.o
	$(CC) -m68000 $(LDFLAGS) -o $@ $^ -lgcc
$(B)/SLDA.elf: $(RTTJD) $(B)/tjd/sla.o $(B)/tjd/pic_a.o
	$(CC) -m68000 $(LDFLAGS) -o $@ $^ -lgcc
$(B)/SLDB.elf: $(RTTJD) $(B)/tjd/slb.o $(B)/tjd/pic_b.o
	$(CC) -m68000 $(LDFLAGS) -o $@ $^ -lgcc
$(B)/030/sla.o: picslice.c $(S)/pic.h | $(B)/030
	$(CC) $(F030) -I$(S) -DPSL_NAME='"after, 68030"' -c -o $@ $<
$(B)/030/slb.o: picslice.c $(BEFORE)/pic.h | $(B)/030
	$(CC) $(F030) -I$(BEFORE) -I$(S) -DPSL_NAME='"before, 68030"' -c -o $@ $<
$(B)/000/sla.o: picslice.c $(S)/pic.h | $(B)/000
	$(CC) $(F000) -I$(S) -DPSL_NAME='"after, 68000"' -c -o $@ $<
$(B)/000/slb.o: picslice.c $(BEFORE)/pic.h | $(B)/000
	$(CC) $(F000) -I$(BEFORE) -I$(S) -DPSL_NAME='"before, 68000"' -c -o $@ $<
$(B)/tjd/sla.o: picslice.c $(S)/pic.h | $(B)/tjd
	$(CC) $(FTJD) -I$(S) -DPSL_NAME='"after, 68000 with the DSP"' -c -o $@ $<
$(B)/tjd/slb.o: picslice.c $(BEFORE)/pic.h | $(B)/tjd
	$(CC) $(FTJD) -I$(BEFORE) -I$(S) -DPSL_NAME='"before, 68000 with the DSP"' -c -o $@ $<
$(B)/tjd/pic_a.o: $(S)/pic.c $(S)/pic.h | $(B)/tjd
	$(CC) $(FTJD) -I$(S) -c -o $@ $<
$(B)/tjd/pic_b.o: $(BEFORE)/pic.c $(BEFORE)/pic.h | $(B)/tjd
	$(CC) $(FTJD) -I$(BEFORE) -I$(S) -c -o $@ $<
$(B)/tjd/%.o: $(A)/%.c | $(B)/tjd
	$(CC) $(FTJD) -I$(S) -c -o $@ $<
$(B)/tjd/%.o: $(S)/%.c | $(B)/tjd
	$(CC) $(FTJD) -I$(S) -c -o $@ $<
$(B)/tjd/tjpgd.o: $(T)/tjpgd/tjpgd.c | $(B)/tjd
	$(CC) $(FTJD) -fwrapv -c -o $@ $<
$(B)/030/pic_a.o: $(S)/pic.c $(S)/pic.h | $(B)/030
	$(CC) $(F030) -I$(S) -c -o $@ $<
$(B)/030/pic_b.o: $(BEFORE)/pic.c $(BEFORE)/pic.h | $(B)/030
	$(CC) $(F030) -I$(BEFORE) -I$(S) -c -o $@ $<
$(B)/000/pic_a.o: $(S)/pic.c $(S)/pic.h | $(B)/000
	$(CC) $(F000) -I$(S) -c -o $@ $<
$(B)/000/pic_b.o: $(BEFORE)/pic.c $(BEFORE)/pic.h | $(B)/000
	$(CC) $(F000) -I$(BEFORE) -I$(S) -c -o $@ $<
$(B)/030/%.o: $(A)/%.c | $(B)/030
	$(CC) $(F030) -I$(S) -c -o $@ $<
$(B)/030/%.o: $(S)/%.c | $(B)/030
	$(CC) $(F030) -I$(S) -c -o $@ $<
$(B)/000/%.o: $(A)/%.c | $(B)/000
	$(CC) $(F000) -I$(S) -c -o $@ $<
$(B)/000/%.o: $(S)/%.c | $(B)/000
	$(CC) $(F000) -I$(S) -c -o $@ $<
$(B)/000/tjpgd.o: $(T)/tjpgd/tjpgd.c | $(B)/000
	$(CC) $(F000) -fwrapv -c -o $@ $<
$(B)/lj/%.o: $(LJ)/src/%.c | $(B)/lj
	$(CC) $(F030) -w -c -o $@ $<
$(B)/030/crt0.o $(B)/000/crt0.o $(B)/tjd/crt0.o: $(A)/crt0.S
	mkdir -p $(dir $@)
	$(CC) -m68000 -c -o $@ $<
$(B)/030/nf.o $(B)/000/nf.o $(B)/tjd/nf.o: $(A)/nf.S
	mkdir -p $(dir $@)
	$(CC) -m68000 -c -o $@ $<
$(B)/030 $(B)/000 $(B)/tjd $(B)/lj:
	mkdir -p $@
clean:
	rm -rf $(B)
.PHONY: all clean
