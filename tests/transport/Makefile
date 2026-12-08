# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# ui/transport.c, a player's controls, on the build machine against a stand-in
# VDI that draws into memory, with AddressSanitizer and UndefinedBehaviorSanitizer:
# make test. Its pixels on the Atari: EPlay's tests/hatari/bar_shots.py, its bar
# before and after the move compared byte for byte (6 Dec 2026)
CFLAGS := -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=all \
          -Istub -I../../ui -I../../atari
build/test_transport: test_transport.c ../../ui/transport.c ../../ui/transport.h | build
	cc $(CFLAGS) -o $@ test_transport.c ../../ui/transport.c
build:
	mkdir -p $@
test: build/test_transport
	./build/test_transport
clean:
	rm -rf build
.PHONY: test clean
