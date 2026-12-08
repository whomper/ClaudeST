# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# src/dsptrust.h's decisions (when TLS.OVL stops trusting the DSP): make test
B := build
$(B)/test_dsptrust: test_dsptrust.c ../../src/dsptrust.h | $(B)
	cc -O1 -Wall -Wextra -o $@ test_dsptrust.c
$(B):
	mkdir -p $@
test: $(B)/test_dsptrust
	./$(B)/test_dsptrust
clean:
	rm -rf $(B)
.PHONY: test clean
