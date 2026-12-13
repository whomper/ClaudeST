# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# ui/backrun.c, the round trip on a single-tasking AES, on the build machine
# against a stand-in AES and GEMDOS (stub/), with AddressSanitizer: make test
CFLAGS := -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -Istub -I../../ui
build/test_backrun: test_backrun.c ../../ui/backrun.c ../../ui/backrun.h | build
	cc $(CFLAGS) -o $@ test_backrun.c ../../ui/backrun.c
build:
	mkdir -p $@
test: build/test_backrun
	./build/test_backrun
clean:
	rm -rf build
.PHONY: test clean
