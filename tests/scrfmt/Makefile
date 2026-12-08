# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# src/scrfmt.c, a picture's pixels in a true colour screen's own format (EPlay's, for the library's pictures in
# ui/libgem.c too): make test
CFLAGS := -O1 -Wall -Wextra -I../../src
build/test_scrfmt: test_scrfmt.c ../../src/scrfmt.c ../../src/scrfmt.h
	@mkdir -p build
	cc $(CFLAGS) -fsanitize=address,undefined -o $@ test_scrfmt.c ../../src/scrfmt.c
test: build/test_scrfmt
	./build/test_scrfmt
clean:
	rm -rf build
.PHONY: test clean
