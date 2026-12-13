# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# src/urlhist.c, the last addresses opened, on the build machine, with
# AddressSanitizer: make test
CFLAGS := -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -I../../src
build/test_urlhist: test_urlhist.c ../../src/urlhist.c ../../src/urlhist.h | build
	cc $(CFLAGS) -o $@ test_urlhist.c ../../src/urlhist.c
build:
	mkdir -p $@
test: build/test_urlhist
	./build/test_urlhist
clean:
	rm -rf build
.PHONY: test clean
