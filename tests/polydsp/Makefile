# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# src/polydsp.c's Poly1305 on dsp/ec.a56 against chapol.c's MAC: make test
# (ec.a56's C model); make sim (ec.a56 on Hatari's DSP core: run
# ../ec/fetch-hatari.sh first)
BSSL   := ../../third_party/bearssl
EC     := ../ec
CFLAGS := -O2 -Wall -Wextra -fsanitize=address,undefined -I$(EC)/stub -I../../src -I$(BSSL)/inc -I$(BSSL)/src
B      := build
SRC    := test_polydsp.c ../../src/polydsp.c $(EC)/model.c $(BSSL)/src/symcipher/chacha20_ct.c

$(B)/test_polydsp: $(SRC) ../../src/polydsp.h ../../src/chapol.c | $(B)
	cc $(CFLAGS) -o $@ $(SRC)
$(B)/test_polydsp_sim: $(SRC) $(EC)/sim.c ../../dsp/ec_prog.h | $(B)
	cc -O2 -DWITH_SIM -I$(EC)/stub -I../../src -I$(BSSL)/inc -I$(BSSL)/src -I$(EC)/build/hatari -I$(EC)/build/hatari/stub \
		-o $@ $(SRC) $(EC)/sim.c $(EC)/build/hatari/dsp_core.c $(EC)/build/hatari/dsp_cpu.c -w
$(B):
	mkdir -p $@
test: $(B)/test_polydsp
	./$(B)/test_polydsp 400
sim: $(B)/test_polydsp_sim
	./$(B)/test_polydsp_sim -s 60
clean:
	rm -rf build
.PHONY: test sim clean
