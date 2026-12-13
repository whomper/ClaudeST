# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# the pictures (src/pic.c, png.c, jpegdc.c, inflate.c, TJpgDec, libnsgif)
# on the build machine, against Pillow: make test (fetch.sh first);
# make test68k runs the same as 68030 code under qemu-m68k. Both JPEG
# decoders: TJpgDec (test_pic, the 68000 programs') and libjpeg-turbo
# (test_pic_lj, -DPIC_LIBJPEG: EWeb's, with libwebp's WebP, -DPIC_LIBWEBP);
# make testdsp, EWeb's with the transform and colours on the Falcon's DSP
# (dsp/jpeg.a56 on Hatari's core), and the dither on it (dsp/dither.a56)
# against the 68030's; make pens, aerapens (tools/pens) against the
# Atari's own code; make slim, png.c's -DPNG_SLIM against the full one;
# make quant, quant.c's colours (pens 192-255, the guidelines 5.2)
S      := ../../src
T      := ../../third_party
SRC    := test_pic.c $(S)/pic.c $(S)/png.c $(S)/jpegdc.c $(S)/inflate.c $(S)/util.c \
          $(T)/nsgif/src/gif.c $(T)/nsgif/src/lzw.c
# TJpgDec's IDCT overflows on damaged data, as it is meant to on a 68000
# (the sums wrap): -fwrapv, as EContact builds it
TJPGD  := $(T)/tjpgd/tjpgd.c
HDR    := $(wildcard $(S)/*.h) $(wildcard $(T)/tjpgd/*.h) $(T)/nsgif/include/nsgif.h
INC    := -I$(S) -I$(T)/tjpgd -I$(T)/nsgif/include -Istub
CFLAGS := -O2 -g -Wall -Wextra -Wno-sign-compare -Wno-unused-parameter
B      := build

SAN    := -fsanitize=address,undefined -fno-sanitize-recover=undefined
LJ     := $(T)/libjpeg-turbo
LJ_C   := jaricom jcomapi jdapimin jdapistd jdarith jdcoefct jdcolor jddctmgr jdhuff jdinput jdmainct jdmarker \
          jdmaster jdmerge jdphuff jdpostct jdsample jdtrans jidctfst jidctint jidctred jmemmgr jmemnobs \
          jquant1 jquant2 jutils
LJ_SRC := $(addprefix $(LJ)/src/,$(addsuffix .c,$(LJ_C)))
LJ_INC := -DPIC_LIBJPEG -DNO_GETENV -DNO_PUTENV -DAERA_NO_FLOAT -I$(LJ)/src -I$(LJ)/config
SRC_LJ := $(filter-out $(S)/jpegdc.c,$(SRC)) $(S)/pic_lj8.c
# libwebp's decoder (-DPIC_LIBWEBP), in EWeb's builds (those with libjpeg-turbo)
WP     := $(T)/libwebp
WP_C   := dec/alpha_dec dec/buffer_dec dec/frame_dec dec/io_dec dec/quant_dec dec/tree_dec dec/vp8_dec dec/vp8l_dec \
          dec/webp_dec dsp/alpha_processing dsp/cpu dsp/dec dsp/dec_clip_tables dsp/filters dsp/lossless dsp/rescaler \
          dsp/upsampling dsp/yuv utils/bit_reader_utils utils/color_cache_utils utils/filters_utils \
          utils/huffman_utils utils/palette utils/quant_levels_dec_utils utils/rescaler_utils utils/thread_utils \
          utils/utils
# (and AERA's random_utils.c, without floats: AERA.md)
WP_SRC := $(addprefix $(WP)/src/,$(addsuffix .c,$(WP_C))) $(WP)/aera/random_utils.c
WP_INC := -DPIC_LIBWEBP -DHAVE_CONFIG_H -I$(WP)
LJ_INC += $(WP_INC)

$(B)/test_pic: $(SRC) $(HDR) $(B)/tjpgd.o | $(B)
	cc $(CFLAGS) $(SAN) $(INC) -o $@ $(SRC) $(B)/tjpgd.o
$(B)/tjpgd.o: $(TJPGD) $(HDR) | $(B)
	cc $(CFLAGS) $(SAN) -fwrapv -w $(INC) -c -o $@ $(TJPGD)
$(B)/test_pic68k: $(SRC) $(TJPGD) $(HDR) | $(B)
	m68k-linux-gnu-gcc $(CFLAGS) -fwrapv -m68030 -static $(INC) -o $@ $(SRC) $(TJPGD)
$(B)/libjpeg.a: $(LJ_SRC) | $(B)
	mkdir -p $(B)/lj && cd $(B)/lj && cc -O2 -g $(SAN) -w -DNO_GETENV -DNO_PUTENV -DAERA_NO_FLOAT -I../../$(LJ)/src -I../../$(LJ)/config \
		-c $(addprefix ../../,$(LJ_SRC))
	rm -f $@ && ar rcs $@ $(B)/lj/*.o
$(B)/libwebp.a: $(WP_SRC) | $(B)
	mkdir -p $(B)/wp && cd $(B)/wp && cc -O2 -g $(SAN) -w -DHAVE_CONFIG_H -I../../$(WP) -c $(addprefix ../../,$(WP_SRC))
	rm -f $@ && ar rcs $@ $(B)/wp/*.o
$(B)/test_pic_lj: $(SRC_LJ) $(HDR) $(B)/libjpeg.a $(B)/libwebp.a | $(B)
	cc $(CFLAGS) $(SAN) $(INC) $(LJ_INC) -o $@ $(SRC_LJ) $(B)/libjpeg.a $(B)/libwebp.a
$(B)/test_pic_lj68k: $(SRC_LJ) $(LJ_SRC) $(WP_SRC) $(HDR) | $(B)
	m68k-linux-gnu-gcc $(CFLAGS) -w -m68030 -static $(INC) $(LJ_INC) -o $@ $(SRC_LJ) $(LJ_SRC) $(WP_SRC)
# the same with jpeg.a56 on Hatari's DSP core (../ec/fetch-hatari.sh)
HAT    := ../ec/build/hatari
$(B)/hatari.a: | $(B)
	test -f $(HAT)/dsp_core.c || ../ec/fetch-hatari.sh
	mkdir -p $(B)/hat && cd $(B)/hat && cc -O2 -w -I../../$(HAT) -I../../$(HAT)/stub \
		-c ../../$(HAT)/dsp_core.c ../../$(HAT)/dsp_cpu.c
	rm -f $@ && ar rcs $@ $(B)/hat/*.o
$(B)/test_pic_dsp: $(SRC_LJ) dsp_sim.c ../../dsp/jpeg_prog.h ../../dsp/dither_prog.h ../../dsp/png_prog.h $(HDR) $(B)/libjpeg.a $(B)/libwebp.a \
		$(B)/hatari.a | $(B)
	cc $(CFLAGS) $(SAN) $(INC) $(LJ_INC) -DWITH_DSP_SIM -DPIC_CHECK_HEADERS -I$(HAT) -I$(HAT)/stub -o $@ $(SRC_LJ) dsp_sim.c \
		$(B)/libjpeg.a $(B)/libwebp.a $(B)/hatari.a
# a 68000 program's way on a Falcon (TJpgDec with PIC_TJPGD_DSP): the baseline
# JPEGs jpeg.a56 takes from pic.c's own header reader, the rest TJpgDec's
$(B)/test_pic_tjdsp: $(SRC) dsp_sim.c ../../dsp/jpeg_prog.h ../../dsp/dither_prog.h ../../dsp/png_prog.h $(HDR) $(B)/tjpgd.o $(B)/hatari.a | $(B)
	cc $(CFLAGS) $(SAN) $(INC) -DPIC_TJPGD_DSP -DWITH_DSP_SIM -I$(HAT) -I$(HAT)/stub -o $@ $(SRC) dsp_sim.c \
		$(B)/tjpgd.o $(B)/hatari.a
# PIC.OVL's build (common/picovl): the same with -DPIC_OVL_BUILD, its
# entries (pic_dither_dsp_prepare, pic_dither_dsp) against the 68030's
$(B)/test_pic_ovldsp: $(SRC) dsp_sim.c ../../dsp/jpeg_prog.h ../../dsp/dither_prog.h ../../dsp/png_prog.h $(HDR) $(B)/tjpgd.o $(B)/hatari.a | $(B)
	cc $(CFLAGS) $(SAN) $(INC) -DPIC_TJPGD_DSP -DPIC_OVL_BUILD -DWITH_DSP_SIM -I$(HAT) -I$(HAT)/stub -o $@ $(SRC) dsp_sim.c \
		$(B)/tjpgd.o $(B)/hatari.a
$(B):
	mkdir -p $@
# aerapens (../../tools/pens), the Pi gateway's pens, against the Atari's
# code under qemu-m68k: here, arm64 and armhf, every picture and screen
pens:
	python3 pens.py -q
# aerapens' requests fuzzed (clang's libFuzzer, AddressSanitizer, UBSan),
# from fuzz/pens (its seeds: requests for the pictures here, both builds,
# each depth): FUZZ_TIME seconds; what it finds goes in fuzz/pens too
FUZZ_TIME ?= 600
$(B)/fuzz/aerapens: ../../tools/pens/aerapens.c $(wildcard $(S)/*.c) | $(B)
	$(MAKE) -s -C ../../tools/pens CC=clang B=$(CURDIR)/$(B)/fuzz PENS_BUILD=fuzz \
		EXTRA="-g -fsanitize=fuzzer-no-link,address,undefined -fno-sanitize-recover=undefined -DPENS_FUZZ" \
		LDFLAGS="-fsanitize=fuzzer,address,undefined"
fuzzpens: $(B)/fuzz/aerapens
	mkdir -p $(B)/fuzz/corpus
	$(B)/fuzz/aerapens -max_total_time=$(FUZZ_TIME) -max_len=65536 -rss_limit_mb=1024 \
		-artifact_prefix=fuzz/pens/crash- $(B)/fuzz/corpus fuzz/pens
# the seeds again on any build (each must run clean): make pensseeds
pensseeds: $(B)/fuzz/aerapens
	$(B)/fuzz/aerapens -runs=0 fuzz/pens
testdsp: $(B)/test_pic_dsp $(B)/test_pic_tjdsp $(B)/test_pic_ovldsp
	python3 run.py $(B)/test_pic_dsp
	python3 run.py $(B)/test_pic_tjdsp
	python3 run.py $(B)/test_pic_ovldsp
test: $(B)/test_pic $(B)/test_pic_lj
	python3 run.py $(B)/test_pic
	python3 run.py $(B)/test_pic_lj
test68k: $(B)/test_pic $(B)/test_pic68k $(B)/test_pic_lj $(B)/test_pic_lj68k
	python3 run.py --same $(B)/test_pic "qemu-m68k -cpu m68030 $(B)/test_pic68k"
	python3 run.py --same $(B)/test_pic_lj "qemu-m68k -cpu m68030 $(B)/test_pic_lj68k"
# -DPNG_SLIM with -DPNG_STEPS (png.c) gives the very rows of the full build,
# in one go and 3 rows a step, ASan clean
PNGSRC := png_slim.c $(S)/png.c $(S)/inflate.c $(S)/util.c
slim: $(PNGSRC)
	@mkdir -p $(B)
	cc -O2 -w -Istub -I$(S) -o $(B)/png_full $(PNGSRC)
	cc -O2 -w -Istub -I$(S) -DPNG_SLIM -DPNG_STEPS -fsanitize=address,undefined -o $(B)/png_slim $(PNGSRC)
	find $(B)/images -name '*.png' | sort > $(B)/png.list
	$(B)/png_full $$(cat $(B)/png.list) > $(B)/png_full.txt
	$(B)/png_slim $$(cat $(B)/png.list) > $(B)/png_slim.txt
	cmp $(B)/png_full.txt $(B)/png_slim.txt && echo "slim: $$(wc -l < $(B)/png.list) pictures the same"
# quant.c's colours against NVDI's palette as it is (test_quant.c): the
# error after a blur lower on every picture (PPMs in build/quant); and the
# same colours as 68030 code as here (qdump.c)
QSRC := test_quant.c $(S)/quant.c $(S)/pic.c $(S)/png.c $(S)/jpegdc.c $(S)/inflate.c $(S)/util.c \
        $(T)/nsgif/src/gif.c $(T)/nsgif/src/lzw.c $(TJPGD)
quant: $(QSRC) qdump.c
	@mkdir -p $(B)/quant
	cc -O2 -w -fwrapv $(INC) -o $(B)/test_quant $(QSRC)
	$(B)/test_quant $(B)/quant $(B)/images/basn2c08.png $(B)/images/basn6a08.png $(B)/gen/big.jpg
	cc -O2 -I$(S) -o $(B)/qdump qdump.c $(S)/quant.c
	m68k-linux-gnu-gcc -m68030 -Os -static -I$(S) -o $(B)/qdump68 qdump.c $(S)/quant.c
	$(B)/qdump > $(B)/qdump.txt
	qemu-m68k -cpu m68030 $(B)/qdump68 | cmp - $(B)/qdump.txt && echo "quant: the same colours as 68030 code"
clean:
	rm -rf $(B)
.PHONY: quant slim test test68k testdsp pens fuzzpens pensseeds clean
