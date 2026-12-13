# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# src/dspmodexp.c and dsp/rsa.a56's streamed exponents on Hatari's DSP core
# (./fetch-hatari.sh first), against BearSSL's modexp; and today's one-word
# exponents bit for bit: the words dsp_rsa_public makes, and the answers of
# the program before this change and after it.
#   ./fetch-hatari.sh && make test
BSSL   := ../../third_party/bearssl
B      := build
OLD    := $(B)/rsa_prog_old.h
SRC    := test_dspmodexp.c ../../src/dspmodexp.c

$(B)/libbearssl.a: | $(B)
	cd $(B) && for f in ../$(BSSL)/src/*/*.c; do cc -O2 -w -I../$(BSSL)/inc -I../$(BSSL)/src -c $$f; done && ar rcs libbearssl.a *.o
# the program as it was before the streamed exponents: the newest commit whose
# rsa.a56 hasn't them (OLD_REV= to name one)
$(OLD): | $(B)
	rev=$${OLD_REV:-$$(for c in $$(git log --format=%H -- ../../dsp/rsa.a56); do \
		git show $$c:common/dsp/rsa.a56 | grep -q 'ECC' || { echo $$c; break; }; done)}; \
	git show $$rev:common/dsp/rsa_prog.h | sed 's/dsp_rsa_prog\[/dsp_rsa_prog_old[/' > $@
$(B)/test_dspmodexp: $(SRC) ../../dsp/rsa_prog.h ../../atari/dsprsa.c $(OLD) $(B)/libbearssl.a $(B)/hatari
	cc -O2 -Wall -Istub -I../../src -I../../atari -I$(BSSL)/inc -I$(BSSL)/src -I$(B) -I$(B)/hatari -I$(B)/hatari/stub \
		-o $@ $(SRC) $(B)/hatari/dsp_core.c $(B)/hatari/dsp_cpu.c $(B)/libbearssl.a -Wno-unused-function
$(B):
	mkdir -p $@
test: $(B)/test_dspmodexp
	./$(B)/test_dspmodexp
clean:
	rm -rf build
.PHONY: test clean
